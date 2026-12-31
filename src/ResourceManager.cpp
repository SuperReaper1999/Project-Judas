#include "GraphicsApi.h"
#include "Tangents.h"
#include "PerformanceProfiler.h"
#include "ResourceManager.h"
#include "AssetCook.h"
#include "CookedTexture.h"
#include <fstream>
#include <cstring>
#include "SceneFingerprint.h"
#include "deformables/PanelCook.h"
#include "deformables/StructuralSkin.h"

#include <algorithm>
#include <filesystem>
#include <set>
#include <system_error>
#include <limits>

#include "AsyncFile.h"
#include "ModelLoader.h"
#include "SkeletalAnimation.h"
#include "render/DrawPalette.h"
#include "RadialTerrain.h"
#include "TextureLoader.h"

const char* ResourceStateName(ResourceState state) {
    switch (state) {
        case ResourceState::Unloaded: return "unloaded";
        case ResourceState::Queued: return "queued";
        case ResourceState::Loading: return "loading";
        case ResourceState::CpuReady: return "cpu-ready";
        case ResourceState::Ready: return "ready";
        case ResourceState::Failed: return "failed";
        case ResourceState::Cancelled: return "cancelled";
    }
    return "?";
}

ResourceManager::ResourceManager(Renderer* renderer, const AssetDatabase* assets, JobSystem* jobs, AudioSystem* audio)
    : m_audio(audio), m_renderer(renderer), m_assets(assets), m_jobs(jobs), m_ownerThread(std::this_thread::get_id()),
      m_graphicsContext(renderer ? GraphicsContextIdentity() : 0) {if(m_audio)m_audio->SetJobSystem(m_jobs);}

ResourceManager::~ResourceManager() {
    Shutdown();
}

std::uint64_t ResourceManager::EstimateMeshBytes(const MeshData& data) {
    uint64_t bytes=static_cast<uint64_t>(data.vertices.size())*sizeof(MeshVertex)+static_cast<uint64_t>(data.skinVertices.size())*sizeof(MeshSkinVertex)+static_cast<uint64_t>(data.indices.size()+data.lodIndices.size())*sizeof(uint32_t);
    for(auto& material:data.materials)for(auto& map:material.maps)bytes+=EstimateTextureBytes(map.embedded)+map.encodedImage.size();
    if(data.skeletal){const auto& s=data.skeletal->skeleton;bytes+=(data.skeletal->drawSlots.size()+data.skeletal->sourceToDraw.size())*sizeof(unsigned)+s.rest.local.size()*sizeof(JointTransform)+(s.parents.size()+s.order.size()+s.skinNodes.size())*sizeof(int)+s.inverseBind.size()*sizeof(glm::mat4);for(const auto& name:s.names)bytes+=name.size();for(const auto& clip:data.skeletal->clips){bytes+=clip.name.size();for(const auto& track:clip.tracks)bytes+=track.times.size()*sizeof(float)+track.values.size()*sizeof(glm::vec4);}}
    return bytes;
}

std::uint64_t ResourceManager::EstimateTextureBytes(const TextureData& data) {
    if(!data.levels.empty())return TexturePayloadBytes(data);
    // RGBA plus the mipmap chain the renderer generates (~1/3 more).
    const std::uint64_t base = static_cast<std::uint64_t>(data.width) * static_cast<std::uint64_t>(data.height) * 4ull;
    return base + base / 3ull;
}

void ResourceManager::Fail(Entry& entry, const std::string& message) {
    entry.state = ResourceState::Failed;
    entry.error = message;
    entry.task.reset();
}

bool ResourceManager::Resolve(const AssetId& id, AssetType expected, Entry& entry, std::string& outPath) {
    entry.type = expected;
    if (!m_assets) { Fail(entry, "no asset database"); return false; }
    const AssetRecord* record = m_assets->Find(id);
    if (!record) { Fail(entry, "unknown asset id " + id); return false; }
    if (record->missing) { Fail(entry, "asset file is missing: " + record->relativePath); return false; }
    if (record->type != expected) {
        Fail(entry, "asset " + record->relativePath + " is a " + AssetTypeName(record->type) + ", not a " +
                        AssetTypeName(expected));
        return false;
    }
    outPath = record->path;
    return true;
}

void ResourceManager::TraceTask(const LoadTask& task, ResourceTracePoint point, std::size_t bytes) {
    if (task.trace) task.trace(ResourceTraceEvent{point, task.id, task.path, task.generation, bytes});
}

// DecodeCookedTexture has already validated every level through 1x1.
// Retain a complete suffix so both graphics backends upload from level zero.
// Source images have no authored chain and keep their normal upload path.
static void LimitCookedColour(TextureData& image, unsigned maxEdge) {
    if (!maxEdge || image.levels.empty()) return;
    auto first = std::find_if(image.levels.begin(), image.levels.end(), [maxEdge](const TextureMip& mip) {
        return unsigned(std::max(mip.width, mip.height)) <= maxEdge;
    });
    image.levels.erase(image.levels.begin(), first);
    image.width = image.levels.front().width;
    image.height = image.levels.front().height;
}

// Consecutive asynchronous material requests can bind the same source image.
// Share only successful source decodes for the lifetime of that in-flight batch.
// Every binding still reads the file (including cancellation and error handling)
// and owns its own upload data. Never hold the lock while decoding or wait on
// another task: simultaneous first misses may do duplicate work.
struct ResourceManager::MaterialDecodes {
    explicit MaterialDecodes(std::uint64_t budget)
        : limit(std::min<std::uint64_t>(budget / 32, 8u << 20)) {}

    bool decode(std::vector<uint8_t>& bytes, const std::string& path, TextureData& out, std::string& error) {
        if (bytes.size() > limit || (bytes.size() >= 4 && !std::memcmp(bytes.data(), "JTX1", 4)))
            return DecodeTextureFromMemory(bytes.data(), bytes.size(), path, out, error);
        {
            std::lock_guard lock(mutex);
            for (const auto& image : images)
                if (image.encoded == bytes) {
                    out = image.decoded;
                    return true;
                }
        }
        if (!DecodeTextureFromMemory(bytes.data(), bytes.size(), path, out, error)) return false;
        const auto payload = bytes.capacity() + out.pixels.size();
        std::lock_guard lock(mutex);
        if (images.size() < 8 && payload <= limit - used &&
            std::none_of(images.begin(), images.end(), [&](const auto& i) { return i.encoded == bytes; })) {
            images.push_back({std::move(bytes), out});
            used += payload;
        }
        return true;
    }
    struct Image { std::vector<uint8_t> encoded; TextureData decoded; };
    std::vector<Image> images;
    std::mutex mutex;
    const std::uint64_t limit;
    std::atomic<std::size_t> used{0};

    // Owner thread only. A published replacement closes this batch to new
    // consumers. The worker's parsed bindings are inspected only after join.
    std::set<AssetId> replacedImages;
    bool superseded(const LoadTask& task) const {
        if (replacedImages.empty()) return false;
        if (task.material)
            for (const auto& map : task.material->maps)
                if (replacedImages.count(map.asset)) return true;
        return task.spriteSheet && replacedImages.count(task.spriteSheet->texture);
    }
};

// The CPU stage: file read + decode. Runs on a worker (async) or on the
// caller (blocking). A task may share batch scratch, never manager state.
void ResourceManager::RunLoadTask(LoadTask& task, const JobContext* context) {
    JUDAS_PROFILE_SCOPE("Resource load");
    task.stage.store(1, std::memory_order_release);
    std::vector<std::uint8_t> bytes;
    std::string error;
    bool cancelled = false;
    static ProfileLabel ioLabel("Resource file IO"), decodeLabel("Resource decode");
    ProfileScope ioScope(ioLabel);
    TraceTask(task, ResourceTracePoint::FileReadBegin);
    const bool read = ReadWholeFile(task.path, bytes, error, context, &cancelled,
        task.trace ? std::function<void(std::size_t)>([&task](std::size_t count) {
            TraceTask(task, ResourceTracePoint::FileReadChunk, count);
        }) : std::function<void(std::size_t)>{});
    ioScope.End();
    JUDAS_PROFILE_COUNTER("Resource bytes read",double(bytes.size()),ProfileCounterMode::Sum);
    TraceTask(task, ResourceTracePoint::FileReadEnd, bytes.size());
    if (!read) {
        task.cancelled = cancelled;
        task.error = cancelled ? std::string() : error;
        task.stage.store(2, std::memory_order_release);
        TraceTask(task, ResourceTracePoint::LoadComplete, bytes.size());
        return;
    }
    if (context && context->CancelRequested()) {
        task.cancelled = true;
        task.stage.store(2, std::memory_order_release);
        TraceTask(task, ResourceTracePoint::LoadComplete, bytes.size());
        return;
    }
    task.decodeThread = std::this_thread::get_id();
    ProfileScope decodeScope(decodeLabel);
    TraceTask(task, ResourceTracePoint::DecodeBegin, bytes.size());
    if(task.type==AssetType::Font){task.succeeded=DecodeTextFont(std::move(bytes),task.path,task.font,task.error);
    } else if(task.type==AssetType::Catalog){task.catalog=std::make_shared<Catalog>();task.succeeded=ParseCatalog(std::string(bytes.begin(),bytes.end()),*task.catalog,task.error);
    } else if (task.type == AssetType::Mesh) {
        task.succeeded = ParseModelMesh(reinterpret_cast<const char*>(bytes.data()), bytes.size(), task.path, task.mesh, task.error);
        if(task.succeeded&&task.mesh.materials.empty()&&task.mesh.lods.empty()&&!GenerateMeshTangents(task.mesh)){task.succeeded=false;task.error="could not generate mesh tangents";}
        if (task.succeeded) JudasRender::PrepareDrawPalette(task.mesh);
    } else if(task.type==AssetType::Material){
        // Do not publish a parsed material if a worker fails while copying
        // or decoding a subsequent map.
        task.material = std::make_shared<MaterialDefinition>();
        bool complete = ParseMaterial(std::string(bytes.begin(),bytes.end()),*task.material,task.error);
        for (size_t slot = 0; complete && slot < task.material->maps.size(); ++slot) {
            auto& map = task.material->maps[slot];
            if (map.asset.empty()) continue;
            const auto path = task.dependencies->find(map.asset);
            if (path == task.dependencies->end()) {
                complete = false;
                task.error = "missing/wrong-type material texture " + map.asset;
                break;
            }
            std::vector<uint8_t> imageBytes;
            if (!ReadWholeFile(path->second, imageBytes, task.error, context, &cancelled) ||
                !(task.materialDecodes.use_count() > 1
                      ? task.materialDecodes->decode(imageBytes, path->second, map.embedded, task.error)
                      : DecodeTextureFromMemory(imageBytes.data(), imageBytes.size(), path->second, map.embedded, task.error))) {
                task.cancelled = cancelled;
                complete = false;
                break;
            }
            if ((slot == 0 || slot == 4) && task.material->model != MaterialModel::Legacy)
                LimitCookedColour(map.embedded, task.cookedColourMaxEdge);
        }
        task.succeeded = complete;
    } else if(task.type==AssetType::Environment){task.succeeded=DecodeEnvironment(bytes,task.environment,task.error);
    } else if(task.type==AssetType::SpriteSheet){task.spriteSheet=std::make_shared<SpriteSheet>();task.succeeded=ParseSpriteSheet(std::string(bytes.begin(),bytes.end()),*task.spriteSheet,task.error);
        if(task.succeeded){auto image=task.dependencies->find(task.spriteSheet->texture);TextureData decoded;std::vector<uint8_t> imageBytes;
            if(image==task.dependencies->end()){task.succeeded=false;task.error="sprite sheet references missing/wrong-type texture";}
            else if(!ReadWholeFile(image->second,imageBytes,task.error,context,&cancelled)||!DecodeTextureFromMemory(imageBytes.data(),imageBytes.size(),image->second,decoded,task.error)){task.cancelled=cancelled;task.succeeded=false;}
            else if(decoded.width!=task.spriteSheet->width||decoded.height!=task.spriteSheet->height){task.succeeded=false;task.error="sprite sheet dimensions no longer match source image; re-slice explicitly";}
        }
    } else if(task.type==AssetType::PhysicalMaterial){task.physicalMaterial=std::make_shared<PhysicalMaterial>();task.succeeded=ParsePhysicalMaterial(std::string(bytes.begin(),bytes.end()),*task.physicalMaterial,task.error);
    } else if(task.type==AssetType::Collision){task.collision=std::make_shared<CollisionAsset>();task.succeeded=DecodeCollisionAsset(bytes,*task.collision,task.error);
        if(task.succeeded&&!task.collision->sourceAsset.empty()){auto found=task.dependencies->find(task.collision->sourceAsset);if(found==task.dependencies->end()||CollisionAssetStale(*task.collision,found->second,task.error)){task.succeeded=false;task.error="stale/missing collision source; recook "+task.collision->sourceAsset;}}
    } else if(task.type==AssetType::Deformable){task.deformable=std::make_shared<DeformableAsset>();task.succeeded=DecodeDeformableAsset(bytes,*task.deformable,task.error);
        if(task.succeeded&&!task.deformable->sourceAsset.empty()){
            const auto& asset=*task.deformable;
            auto found=task.dependencies->find(asset.sourceAsset);
            std::vector<uint8_t> sourceBytes;
            if(found==task.dependencies->end()){
                task.succeeded=false;task.error="missing/wrong-type deformable source "+asset.sourceAsset;
            }else if(!ReadWholeFile(found->second,sourceBytes,task.error,context,&cancelled)){
                task.cancelled=cancelled;task.succeeded=false;
            }else if(SceneFingerprintSha256(std::string_view(reinterpret_cast<const char*>(sourceBytes.data()),sourceBytes.size()))!=asset.sourceFingerprint){
                task.succeeded=false;task.error="stale deformable binding: rebake source "+asset.sourceAsset;
            }else if(asset.fracture&&asset.fracture->rigid){
                MeshData source,rest;auto skin=std::make_shared<StructuralSkin>();
                task.succeeded=ParseModelMesh(reinterpret_cast<const char*>(sourceBytes.data()),sourceBytes.size(),found->second,source,task.error)
                    &&SelectDeformablePanelRegion(source,"",rest,task.error)&&skin->Bind(asset,rest,task.error,true);
                if(task.succeeded)task.deformable->structuralSkin=std::move(skin);
            }
        }
    } else if (task.type == AssetType::Navigation) {
        task.navigation=std::make_shared<NavigationData>();task.succeeded=DecodeNavigation(bytes,*task.navigation,task.error);
    } else if(task.type==AssetType::AudioEffect){task.audioEnvironment=std::make_shared<AudioEnvironmentSettings>();task.succeeded=ParseAudioEnvironment(std::string(bytes.begin(),bytes.end()),*task.audioEnvironment,task.error);
    } else if (task.type == AssetType::Audio) {
        task.succeeded = DecodeAudioFromMemory(bytes.data(),bytes.size(),task.audio,task.error);
    } else {
        task.succeeded = DecodeTextureFromMemory(bytes.data(), bytes.size(), task.path, task.texture, task.error);
    }
    TraceTask(task, ResourceTracePoint::DecodeEnd, bytes.size());
    task.stage.store(2, std::memory_order_release);
    TraceTask(task, ResourceTracePoint::LoadComplete, bytes.size());
}

ResourceManager::Entry& ResourceManager::Begin(const AssetId& id, AssetType expected, JobPriority priority, bool rig) {
    Entry& entry = m_entries[id];
    // A visual-only reference may have requested the same mesh first.
    if (rig && !m_renderer && entry.state == ResourceState::Failed && entry.error == "no renderer (headless)")
        entry.state = ResourceState::Unloaded;
    entry.lastUse = ++m_useClock;
    switch (entry.state) {
        case ResourceState::Ready:
        case ResourceState::Failed:
        case ResourceState::Queued:
        case ResourceState::Loading:
        case ResourceState::CpuReady:
            ++m_stats.hits;  // answered from cache or joined the in-flight load
            return entry;
        case ResourceState::Unloaded:
        case ResourceState::Cancelled:
            break;
    }
    if (m_graphicsDetached) return entry;
    ++m_stats.misses;
    entry.error.clear();
    if (m_shutDown) { Fail(entry, "resource manager is shut down"); return entry; }
    if (!rig && expected != AssetType::SpriteSheet && expected != AssetType::PhysicalMaterial && expected != AssetType::Collision && expected != AssetType::Deformable && expected != AssetType::AudioEffect && expected != AssetType::Font && expected != AssetType::Catalog && expected != AssetType::Navigation && (expected == AssetType::Audio ? !m_audio : (!m_renderer && !m_headlessResidency))) { Fail(entry, expected == AssetType::Audio ? "no audio system" : "no renderer (headless)"); return entry; }
    std::string path;
    if (!Resolve(id, expected, entry, path)) return entry;

    auto task = std::make_shared<LoadTask>();
    task->id = id;
    task->type = expected;
    task->path = path;
    task->generation = entry.generation;
    task->priority=priority;
    task->cookedColourMaxEdge = m_cookedColourMaxEdge;
    std::error_code sizeError;auto size=std::filesystem::file_size(path,sizeError);
    task->admissionBytes=sizeError?1:std::max<std::uint64_t>(1,size>std::numeric_limits<std::uint64_t>::max()/8?std::numeric_limits<std::uint64_t>::max():size*8);
    if(std::filesystem::path(path).extension()==".judasmesh"){
        std::ifstream f(path,std::ios::binary);unsigned char header[40];if(f.read(reinterpret_cast<char*>(header),40)&&!std::memcmp(header,"JMS1",4)){auto u=[&](unsigned p){uint32_t v=0;for(unsigned k=0;k<4;++k)v|=uint32_t(header[p+k])<<(k*8);return v;};auto vertices=u(32),indices=u(36);if(vertices<=2000000&&indices<=12000000)task->admissionBytes=std::max(task->admissionBytes,uint64_t(vertices)*56+uint64_t(indices)*4);}
    }
    if (expected == AssetType::Collision || expected == AssetType::Deformable)
        task->dependencies = m_assets->CaptureMeshPaths();
    if (expected == AssetType::Material || expected == AssetType::SpriteSheet)
        task->dependencies = m_assets->CaptureTexturePaths();
    task->requested = std::chrono::steady_clock::now();
    task->trace = m_trace;
    entry.task = task;

    if (m_blocking || !m_jobs) {
        RunLoadTask(*task, nullptr);
        CompleteTask(entry, task);
        return entry;
    }
    entry.state = ResourceState::Queued;
    if (expected == AssetType::Material || expected == AssetType::SpriteSheet) {
        if (!m_inFlight.empty() && m_inFlight.back()->type == expected &&
            m_inFlight.back()->dependencies == task->dependencies &&
            m_inFlight.back()->materialDecodes->replacedImages.empty())
            task->materialDecodes = m_inFlight.back()->materialDecodes;
        if (!task->materialDecodes)
            task->materialDecodes = std::make_shared<MaterialDecodes>(m_budgetBytes);
    }
    m_inFlight.push_back(task);
    AdmitPending();
    return entry;
}

// Bound CPU/decode and private GPU staging together. Completed jobs continue
// occupying admission until publication/discard, providing owner-thread
// backpressure. One oversized asset may run alone, so it cannot starve.
void ResourceManager::AdmitPending(){
    if(!m_jobs)return;
    size_t active=0;std::uint64_t bytes=0;
    for(const auto& task:m_inFlight)if(task->job.IsValid()){++active;bytes+=task->admissionBytes;}
    for(const auto& task:m_inFlight){
        if(task->job.IsValid())continue;
        auto it=m_entries.find(task->id);
        if(it==m_entries.end()||it->second.task!=task||task->generation!=it->second.generation)continue;
        if(active>=3||(active&& (bytes>=m_budgetBytes||task->admissionBytes>m_budgetBytes-bytes)))break;
        task->job=m_jobs->Submit([task](JobContext& context){
            RunLoadTask(*task,&context);
            if(task->cancelled)context.ReportCancelled();else if(!task->succeeded)context.SetError(task->error);
        },task->priority,std::string("load ")+AssetTypeName(task->type)+" "+task->path);
        if(!task->job.IsValid()){task->error="job system is shut down";task->stage.store(2,std::memory_order_release);}
        else{++active;bytes+=task->admissionBytes;}
    }
}

// GL thread only: installs a finished task into its entry — or discards
// it when the entry moved on (generation mismatch) or the load was
// cancelled/failed.
void ResourceManager::CompleteTask(Entry& entry, const std::shared_ptr<LoadTask>& task) {
    JUDAS_PROFILE_SCOPE("Resource installation");
    if (entry.task != task || task->generation != entry.generation) {
        ++m_stats.staleDiscarded;
        TraceTask(*task, ResourceTracePoint::StaleDiscarded);
        return;
    }
    entry.task.reset();
    entry.decodeThread = task->decodeThread;
    if (task->cancelled) {
        entry.state = ResourceState::Cancelled;
        ++m_stats.cancelled;
        return;
    }
    if (!task->succeeded) {
        // Failed loads are cached too. Keep only dependency metadata so a
        // repaired image can invalidate the failure without retaining pixels.
        if (task->material)
            entry.materialDefinition = std::make_shared<MaterialDefinition>(MaterialSettings(*task->material));
        if (task->spriteSheet) {
            auto binding = std::make_shared<SpriteSheet>();
            binding->texture = task->spriteSheet->texture;
            entry.spriteSheet = std::move(binding);
        }
        Fail(entry, task->error.empty() ? std::string("load failed") : task->error);
        return;
    }
    const bool cpuRig = !m_renderer && task->type == AssetType::Mesh && task->mesh.skeletal;
    if (!cpuRig && task->type != AssetType::SpriteSheet && task->type != AssetType::PhysicalMaterial && task->type != AssetType::Collision && task->type != AssetType::Deformable && task->type != AssetType::AudioEffect && task->type != AssetType::Font && task->type != AssetType::Catalog && task->type != AssetType::Navigation && (task->type == AssetType::Audio ? !m_audio : (!m_renderer && !m_headlessResidency))) { Fail(entry, task->type == AssetType::Audio ? "no audio system" : "no renderer (headless)"); return; }
    if(task->type==AssetType::Font){entry.font=task->font;entry.bytes=entry.font->bytes.size();
    } else if(task->type==AssetType::Catalog){entry.catalog=task->catalog;entry.bytes=0;for(auto& p:entry.catalog->messages)entry.bytes+=p.first.size()+p.second.size();
    } else if (task->type == AssetType::Mesh) {
        if (m_renderer) { entry.mesh=task->stagedMesh;task->stagedMesh={};if(!entry.mesh.IsValid())entry.mesh=m_renderer->CreateMesh(task->mesh); }
        VisualBounds bounds;for(auto& vertex:task->mesh.vertices)bounds.Include(vertex.position);m_visualBounds[task->id]=bounds;
        entry.bytes = EstimateMeshBytes(task->mesh);
        for(auto& warning:task->mesh.importWarnings)std::fprintf(stderr,"asset %s: %s\n",task->id.c_str(),warning.c_str());
        for(auto& part:task->mesh.primitives)
            if(part.material>=0 && size_t(part.material)<task->mesh.materialKeys.size())
                part.sourceMaterialKey=task->mesh.materialKeys[part.material];
        entry.skeletal=task->mesh.skeletal;entry.meshMaterials=std::move(task->mesh.materials);entry.meshPrimitives=std::move(task->mesh.primitives);for(auto& m:entry.meshMaterials)for(auto& map:m.maps){map.embedded=TextureData{};std::vector<uint8_t>().swap(map.encodedImage);}
    } else if(task->type==AssetType::Material){
        entry.bytes = sizeof(MaterialDefinition);
        if (m_renderer) {
            entry.material = m_renderer->CreateMaterial(*task->material);
            if (!entry.material.IsValid()) {
                entry.bytes = 0;
                entry.materialDefinition = std::make_shared<MaterialDefinition>(MaterialSettings(*task->material));
                Fail(entry, "material upload failed");
                return;
            }
            // Charge the uploaded format immediately, including BC expansion.
            entry.bytes += m_renderer->MaterialResidentBytes(entry.material);
        }
        for (auto& map : task->material->maps) {
            if (!m_renderer) entry.bytes += EstimateTextureBytes(map.embedded) + map.encodedImage.size();
            map.embedded = {};
            std::vector<uint8_t>().swap(map.encodedImage);
        }
        entry.materialDefinition = task->material;
    } else if(task->type==AssetType::Environment){if(m_renderer)entry.environment=m_renderer->CreateEnvironment(task->environment);entry.bytes=0;for(auto& level:task->environment.specular)entry.bytes+=level.pixels.size()*6;entry.bytes+=task->environment.diffuse.pixels.size()*6+task->environment.brdf.size()*4;
    } else if(task->type==AssetType::SpriteSheet){entry.spriteSheet=task->spriteSheet;entry.bytes=EncodeSpriteSheet(*entry.spriteSheet).size();
    } else if(task->type==AssetType::PhysicalMaterial){entry.physicalMaterial=task->physicalMaterial;entry.bytes=sizeof(PhysicalMaterial)+entry.physicalMaterial->surface.size();
    } else if(task->type==AssetType::Collision){entry.collision=task->collision;const auto& a=*entry.collision;entry.bytes=a.vertices.size()*sizeof(glm::dvec3)+a.faces.size()*sizeof(CollisionFace)+a.nodes.size()*sizeof(CollisionNode)+a.order.size()*sizeof(uint32_t);
    } else if(task->type==AssetType::Deformable){
        entry.deformable=task->deformable;const auto& a=*entry.deformable;
        entry.bytes=EstimateMeshBytes(a.render)+a.nodes.size()*sizeof(glm::dvec3)+a.solids.size()*sizeof(DeformableTet)+a.cloth.size()*sizeof(DeformableTriangle)
            +(a.massWeights.size()+a.measures.size())*sizeof(double)+a.triangles.size()*sizeof(glm::uvec3)+a.tetrahedra.size()*sizeof(glm::uvec4)
            +a.edges.size()*sizeof(glm::uvec2)+a.bends.size()*sizeof(DeformableBend)+a.binding.size()*sizeof(DeformableBinding);
        entry.bytes+=a.panelRenderGroups.capacity()*sizeof(DeformableAsset::PanelRenderGroup);
        for(const auto& group:a.panelRenderGroups)entry.bytes+=group.vertices.capacity()*sizeof(unsigned);
        for(const auto& rows:{&a.neighbors,&a.excludedFaces,&a.excludedEdges}){entry.bytes+=rows->size()*sizeof(std::vector<unsigned>);for(const auto& row:*rows)entry.bytes+=row.size()*sizeof(unsigned);}
        for(const auto& [name,nodes]:a.groups)entry.bytes+=name.size()+nodes.size()*sizeof(unsigned);
        if(a.structuralSkin)entry.bytes+=a.structuralSkin->Bytes();

    } else if (task->type == AssetType::Navigation) {
        entry.navigation=task->navigation;entry.bytes=0;for(auto& layer:entry.navigation->layers)entry.bytes+=layer.size();
    } else if(task->type==AssetType::AudioEffect){entry.audioEnvironment=task->audioEnvironment;entry.bytes=sizeof(AudioEnvironmentSettings);
    } else if (task->type == AssetType::Audio) {
        entry.bytes=task->audio.samples.size()*sizeof(float);
        entry.audio=m_audio->CreateClip(std::move(task->audio));
        if(!entry.audio.IsValid()){Fail(entry,"audio clip installation failed");return;}
    } else {
        if (m_renderer) entry.texture = m_renderer->CreateTexture(task->texture);
        entry.bytes = EstimateTextureBytes(task->texture);
    }
    entry.state = ResourceState::Ready;
    entry.loadMilliseconds =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - task->requested).count();
    if(!cpuRig&&task->type!=AssetType::Collision&&task->type!=AssetType::Deformable&&task->type!=AssetType::Font&&task->type!=AssetType::Catalog&&task->type!=AssetType::Navigation)++m_stats.uploads;
    m_stats.bytesResident += entry.bytes;
    m_stats.peakBytesResident = std::max(m_stats.peakBytesResident, m_stats.bytesResident);
}

namespace {
// An id has one type; asking for a loaded (or loading) entry as another
// type is a caller error reported as Failed without disturbing the entry.
bool TypeMismatch(ResourceState state, AssetType actual, AssetType expected) {
    return state != ResourceState::Unloaded && state != ResourceState::Cancelled && actual != expected;
}
}  // namespace

ResourceState ResourceManager::RequestMaterial(const AssetId& id,JobPriority priority){if(id.empty())return ResourceState::Unloaded;auto& e=Begin(id,AssetType::Material,priority);return TypeMismatch(e.state,e.type,AssetType::Material)?ResourceState::Failed:e.state;}
ResourceState ResourceManager::RequestEnvironment(const AssetId& id,JobPriority priority){if(id.empty())return ResourceState::Unloaded;auto& e=Begin(id,AssetType::Environment,priority);return TypeMismatch(e.state,e.type,AssetType::Environment)?ResourceState::Failed:e.state;}
MaterialHandle ResourceManager::TryGetMaterial(const AssetId& id){auto it=m_entries.find(id);if(it==m_entries.end()||it->second.state!=ResourceState::Ready)return {};it->second.lastUse=++m_useClock;return it->second.material;}
EnvironmentHandle ResourceManager::TryGetEnvironment(const AssetId& id){auto it=m_entries.find(id);if(it==m_entries.end()||it->second.state!=ResourceState::Ready)return {};it->second.lastUse=++m_useClock;return it->second.environment;}
std::shared_ptr<const MaterialDefinition> ResourceManager::TryGetMaterialDefinition(const AssetId& id)const{auto it=m_entries.find(id);return it!=m_entries.end()&&it->second.state==ResourceState::Ready?it->second.materialDefinition:nullptr;}
ResourceState ResourceManager::RequestAudio(const AssetId& id, JobPriority priority) {
    if(id.empty())return ResourceState::Unloaded;
    const auto& e=Begin(id,AssetType::Audio,priority);
    return TypeMismatch(e.state,e.type,AssetType::Audio)?ResourceState::Failed:e.state;
}
AudioClipHandle ResourceManager::GetAudio(const AssetId& id,std::string& error,JobPriority priority) {
    if(id.empty()){error="no audio asset selected";return {};}
    const auto& e=Begin(id,AssetType::Audio,priority);
    if(TypeMismatch(e.state,e.type,AssetType::Audio)){error="asset is not audio";return {};}
    if(e.state==ResourceState::Failed)error=e.error;
    else if(e.state!=ResourceState::Ready)error="loading";
    else error.clear();
    return e.state==ResourceState::Ready?e.audio:AudioClipHandle{};
}

ResourceState ResourceManager::RequestRig(const AssetId& id, JobPriority priority) {
    if (id.empty()) return ResourceState::Unloaded;
    const auto& entry = Begin(id, AssetType::Mesh, priority, true);
    return TypeMismatch(entry.state, entry.type, AssetType::Mesh) ? ResourceState::Failed : entry.state;
}

ResourceState ResourceManager::RequestMesh(const AssetId& id, JobPriority priority) {
    if (id.empty()) return ResourceState::Unloaded;
    const Entry& entry = Begin(id, AssetType::Mesh, priority);
    return TypeMismatch(entry.state, entry.type, AssetType::Mesh) ? ResourceState::Failed : entry.state;
}

ResourceState ResourceManager::RequestTexture(const AssetId& id, JobPriority priority) {
    if (id.empty()) return ResourceState::Unloaded;
    const Entry& entry = Begin(id, AssetType::Texture, priority);
    return TypeMismatch(entry.state, entry.type, AssetType::Texture) ? ResourceState::Failed : entry.state;
}

MeshHandle ResourceManager::GetMesh(const AssetId& id, std::string& outError, JobPriority priority) {
    if (id.empty()) return MeshHandle{};
    const Entry& entry = Begin(id, AssetType::Mesh, priority);
    if (TypeMismatch(entry.state, entry.type, AssetType::Mesh)) { outError = "asset " + id + " is not a mesh"; return MeshHandle{}; }
    if (entry.state == ResourceState::Failed) outError = entry.error;
    else if (entry.state != ResourceState::Ready) outError = "loading";
    return entry.state == ResourceState::Ready ? entry.mesh : MeshHandle{};
}

TextureHandle ResourceManager::GetTexture(const AssetId& id, std::string& outError, JobPriority priority) {
    if (id.empty()) return TextureHandle{};
    const Entry& entry = Begin(id, AssetType::Texture, priority);
    if (TypeMismatch(entry.state, entry.type, AssetType::Texture)) { outError = "asset " + id + " is not a texture"; return TextureHandle{}; }
    if (entry.state == ResourceState::Failed) outError = entry.error;
    else if (entry.state != ResourceState::Ready) outError = "loading";
    return entry.state == ResourceState::Ready ? entry.texture : TextureHandle{};
}

MeshHandle ResourceManager::TryGetMesh(const AssetId& id, MeshHandle hint) {
    if (id.empty()) return {};
    auto* node = hint.id < m_meshLookups.size() ? m_meshLookups[hint.id] : nullptr;
    if (!node || node->first != id) {
        const auto it = m_entries.find(id);
        if (it == m_entries.end() || it->second.state != ResourceState::Ready) return {};
        node = &*it;
        const auto mesh = node->second.mesh;
        if (mesh.IsValid()) {
            if (mesh.id >= m_meshLookups.size()) m_meshLookups.resize(mesh.id + 1);
            m_meshLookups[mesh.id] = node;
        }
    }
    auto& entry = node->second;
    if (entry.state != ResourceState::Ready) return {};
    entry.lastUse = ++m_useClock;
    ++m_stats.hits;
    return entry.mesh;
}

bool ResourceManager::ShadowMeshUsesCamera(const AssetId& id) const {
    const auto it = m_entries.find(id);
    return !m_renderer || it == m_entries.end() || it->second.state != ResourceState::Ready ||
           m_renderer->ShadowMeshUsesCamera(it->second.mesh);
}

MeshHandle ResourceManager::TryGetCollisionMesh(const AssetId& id) {
 RequestCollision(id);auto it=m_entries.find(id);if(!m_renderer||it==m_entries.end()||it->second.state!=ResourceState::Ready||!it->second.collision)return {};
 auto& entry=it->second;entry.lastUse=++m_useClock;
 if(!entry.mesh.IsValid()){MeshData mesh;for(auto& face:entry.collision->faces)for(auto v:face.vertices){MeshVertex vertex;vertex.position=glm::vec3(entry.collision->vertices[v]);vertex.normal=glm::vec3(face.normal);mesh.vertices.push_back(vertex);}entry.mesh=m_renderer->CreateMesh(mesh);entry.bytes+=mesh.vertices.size()*sizeof(MeshVertex);}
 return entry.mesh;
}

TextureHandle ResourceManager::TryGetTexture(const AssetId& id) {
    if (id.empty()) return {};
    const auto it = m_entries.find(id);
    if (it == m_entries.end() || it->second.state != ResourceState::Ready) return TextureHandle{};
    it->second.lastUse = ++m_useClock;
    ++m_stats.hits;
    return it->second.texture;
}



void ResourceManager::AddRef(const AssetId& id) {
    if (id.empty()) return;
    ++m_entries[id].refs;
}

void ResourceManager::ReleaseRef(const AssetId& id) {
    const auto it = m_entries.find(id);
    if (it == m_entries.end() || it->second.refs == 0) return;
    Entry& entry = it->second;
    --entry.refs;
    if (entry.refs > 0) return;
    // Nobody needs it: cancel queued/running work and discard prepared
    // CPU data that is still waiting for an upload slot. CpuReady has no
    // GPU resource yet; uploading it after demand ended wastes residency.
    // The generation bump rejects completion through the same stale path.
    if (entry.task && (entry.state == ResourceState::Queued || entry.state == ResourceState::Loading ||
                       entry.state == ResourceState::CpuReady)) {
        if (m_jobs) {
            m_jobs->Cancel(entry.task->job);
            TraceTask(*entry.task, ResourceTracePoint::CancelRequested);
        }
        DropUpload(*entry.task);
        ++entry.generation;
        entry.task.reset();
        entry.state = ResourceState::Cancelled;
        ++m_stats.cancelled;
    }
}

unsigned int ResourceManager::RefCount(const AssetId& id) const {
    const auto it = m_entries.find(id);
    return it == m_entries.end() ? 0u : it->second.refs;
}

void ResourceManager::DropUpload(LoadTask& task){
    if(m_renderer&&task.stagedMesh.IsValid())m_renderer->DestroyMesh(task.stagedMesh);
    task.stagedMesh={};
}
bool ResourceManager::AdvanceUpload(const std::shared_ptr<LoadTask>& task,double budgetMs){
    if(!m_renderer||task->type!=AssetType::Mesh)return true;
    auto start=std::chrono::steady_clock::now();
    if(!task->stagedMesh.IsValid()){
        task->stagedMesh=m_renderer->BeginMeshUpload(task->mesh);
        if(!task->stagedMesh.IsValid()){task->succeeded=false;task->error="mesh geometry upload failed";return true;}
    }
    const size_t maps=task->mesh.materials.size()*6;
    while(task->uploadCursor<maps){
        if(std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count()>=budgetMs)return false;
        auto cursor=task->uploadCursor++;
        if(!m_renderer->UploadMeshMap(task->stagedMesh,task->mesh,cursor/6,cursor%6)){
            DropUpload(*task);task->succeeded=false;task->error="mesh material upload failed";return true;
        }
    }
    return true;
}

void ResourceManager::Pump(std::size_t maxUploads) {
    JUDAS_PROFILE_SCOPE("Resource completion and budget");
    if (m_shutDown || m_graphicsDetached) return;
    // Completion adds to the current total. An idle pump only needs the
    // accounting pass below, which also observes renderer-side LOD changes.
    if (!m_inFlight.empty()) RefreshResidentBytes();
    const auto pumpStart=std::chrono::steady_clock::now();
    AdmitPending();
    std::size_t uploads = 0;
    const bool unlimited=maxUploads==std::numeric_limits<std::size_t>::max();
    for (std::size_t i = 0; i < m_inFlight.size();) {
        const std::shared_ptr<LoadTask>& task = m_inFlight[i];
        const int stage = task->stage.load(std::memory_order_acquire);
        auto entryIt = m_entries.find(task->id);
        Entry* entry = entryIt == m_entries.end() ? nullptr : &entryIt->second;
        // Reflect the worker's progress.
        if (entry && entry->task == task && stage == 1 && entry->state == ResourceState::Queued) {
            entry->state = ResourceState::Loading;
        }
        bool finished = false;
        if(m_jobs&&!task->job.IsValid()){
            if(entry&&entry->task==task&&stage!=2){++i;continue;}
            finished=true;
        }else if (m_jobs) {
            const JobState jobState = m_jobs->StateOf(task->job);
            finished = jobState == JobState::Completed || jobState == JobState::Failed ||
                       jobState == JobState::Cancelled || jobState == JobState::Unknown;
            if (jobState == JobState::Cancelled && stage == 0) task->cancelled = true;
        } else {
            finished = stage == 2;
        }
        if (!finished) { ++i; continue; }
        if (entry && entry->task == task && !task->cancelled && task->materialDecodes &&
            task->materialDecodes->superseded(*task)) {
            // Preserve the outstanding request (including a caller that only
            // polls StateOf). Retire it before Begin can reallocate m_inFlight.
            const auto stale = task;
            ++m_stats.staleDiscarded;
            TraceTask(*stale, ResourceTracePoint::StaleDiscarded);
            if (m_jobs && stale->job.IsValid()) m_jobs->Forget(stale->job);
            m_inFlight.erase(m_inFlight.begin() + static_cast<std::ptrdiff_t>(i));
            entry->task.reset();
            ++entry->generation;
            entry->state = ResourceState::Unloaded;
            Begin(stale->id, stale->type, stale->priority);
            continue;
        }
        if (entry && entry->task == task && task->succeeded && !task->cancelled && uploads >= maxUploads) {
            // Upload budget for this frame spent; the data waits.
            if (entry->state != ResourceState::CpuReady) {
                entry->state = ResourceState::CpuReady;
                TraceTask(*task, ResourceTracePoint::CpuReady);
            }
            ++i;
            continue;
        }
        const double elapsed=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-pumpStart).count();
        if(entry&&entry->task==task&&task->succeeded&&!task->cancelled){
            if(!unlimited&&elapsed>=2.0){entry->state=ResourceState::CpuReady;++i;continue;}
            if(!AdvanceUpload(task,unlimited?std::numeric_limits<double>::max():2.0-elapsed)){
                entry->state=ResourceState::CpuReady;++i;continue;
            }
        }
        if (entry && entry->task == task) {
            if (task->succeeded && !task->cancelled) ++uploads;
            if(!task->succeeded||task->cancelled)DropUpload(*task);
            CompleteTask(*entry, task);
        } else {
            DropUpload(*task);
            ++m_stats.staleDiscarded;  // released/invalidated meanwhile
            TraceTask(*task, ResourceTracePoint::StaleDiscarded);
        }
        if (m_jobs&&task->job.IsValid()) m_jobs->Forget(task->job);
        m_inFlight.erase(m_inFlight.begin() + static_cast<std::ptrdiff_t>(i));
    }
    AdmitPending();
    RefreshResidentBytes();
    if (m_stats.bytesResident > m_budgetBytes && EvictToFit(m_budgetBytes)) RefreshResidentBytes();
    m_stats.overBudgetBytes=m_stats.bytesResident>m_budgetBytes?m_stats.bytesResident-m_budgetBytes:0;
    JUDAS_PROFILE_COUNTER("Resource GPU payload bytes",double(m_stats.gpuBytesResident),ProfileCounterMode::Latest);
    JUDAS_PROFILE_COUNTER("Resource prepared CPU bytes",double(m_stats.preparedBytes),ProfileCounterMode::Latest);
    JUDAS_PROFILE_COUNTER("Resource over budget bytes",double(m_stats.overBudgetBytes),ProfileCounterMode::Latest);
    m_stats.lastPumpMs=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-pumpStart).count();
    m_stats.peakPumpMs=std::max(m_stats.peakPumpMs,m_stats.lastPumpMs);
    JUDAS_PROFILE_COUNTER("Resource resident byte estimate",double(m_stats.bytesResident),ProfileCounterMode::Latest);
    JUDAS_PROFILE_COUNTER("Resource budget bytes",double(m_budgetBytes),ProfileCounterMode::Latest);
    JUDAS_PROFILE_COUNTER("Resource in flight",double(m_inFlight.size()),ProfileCounterMode::Latest);
    JUDAS_PROFILE_COUNTER("Resource uploads",double(uploads),ProfileCounterMode::Sum);
}

void ResourceManager::WaitForAll() {
    JUDAS_PROFILE_SCOPE("Resource wait");
    if (m_graphicsDetached) return;
    while (!m_inFlight.empty()) {
        AdmitPending();
        if (m_jobs) {
            for (const std::shared_ptr<LoadTask>& task : m_inFlight) m_jobs->Wait(task->job);
        }
        Pump(std::numeric_limits<std::size_t>::max());
    }
}

std::size_t ResourceManager::EvictToFit(std::uint64_t targetBytes) {
    JUDAS_PROFILE_SCOPE("Resource eviction");
    if (m_stats.bytesResident <= targetBytes) return 0;
    const auto eligible = [&](const Entry& entry) {
        return entry.state == ResourceState::Ready && !entry.restoreGraphics && entry.refs == 0 &&
               !(m_visualStreaming && entry.visualDemand && m_visualFrame <= entry.visualDemand + 2);
    };
    const auto older = [](const Entry* a, const Entry* b) { return a->lastUse < b->lastUse; };
    std::size_t evicted = 0;
    const auto evict = [&](Entry& entry) {
        DestroyGpu(entry);
        ++entry.generation;
        entry.state = ResourceState::Unloaded;
        ++evicted;
        ++m_stats.evictions;
    };

    Entry* oldest = nullptr;
    for (auto& [_, entry] : m_entries)
        if (eligible(entry) && (!oldest || older(&entry, oldest))) oldest = &entry;
    if (!oldest) return 0;
    evict(*oldest);
    if (m_stats.bytesResident <= targetBytes) return evicted;

    // Large budget cuts can evict many entries. Sort once and preserve
    // entry traversal order for equal recency, as in the single-victim scan.
    std::vector<Entry*> candidates;
    for (auto& [_, entry] : m_entries)
        if (eligible(entry)) candidates.push_back(&entry);
    std::stable_sort(candidates.begin(), candidates.end(), older);
    for (Entry* entry : candidates) {
        if (m_stats.bytesResident <= targetBytes) break;
        evict(*entry);
    }
    return evicted;
}

void ResourceManager::DestroyGpu(Entry& entry) {
    if (entry.state == ResourceState::Ready) {
        if(m_renderer){m_renderer->DestroyMaterial(entry.material);m_renderer->DestroyEnvironment(entry.environment);}
        if (m_renderer && entry.mesh.IsValid()) m_renderer->DestroyMesh(entry.mesh);
        if (m_renderer && entry.texture.IsValid()) m_renderer->DestroyTexture(entry.texture);
        if (m_audio && entry.audio.IsValid()) m_audio->DestroyClip(entry.audio);
        m_stats.bytesResident -= std::min(m_stats.bytesResident, entry.bytes);
    }
    entry.material={};entry.environment={};entry.materialDefinition.reset();
    std::vector<MaterialDefinition>().swap(entry.meshMaterials);std::vector<MeshPrimitive>().swap(entry.meshPrimitives);
    entry.mesh = MeshHandle{};
    entry.spriteSheet.reset();entry.skeletal.reset();entry.deformable.reset();entry.collision.reset();entry.navigation.reset();entry.font.reset();entry.catalog.reset();
    entry.texture = TextureHandle{};
    entry.audio = AudioClipHandle{};entry.audioEnvironment.reset();
    entry.bytes = 0;
}

ResourceState ResourceManager::StateOf(const AssetId& id) const {
    const auto it = m_entries.find(id);
    if (it == m_entries.end()) return ResourceState::Unloaded;
    const Entry& entry = it->second;
    if (entry.task && entry.state == ResourceState::Queued && entry.task->stage.load(std::memory_order_acquire) >= 1) {
        return ResourceState::Loading;
    }
    return entry.state;
}

std::string ResourceManager::ErrorOf(const AssetId& id) const {
    const auto it = m_entries.find(id);
    return it == m_entries.end() ? std::string() : it->second.error;
}

std::uint64_t ResourceManager::BytesOf(const AssetId& id) const {
    const auto it = m_entries.find(id);
    return it == m_entries.end() || it->second.state != ResourceState::Ready ? 0ull : it->second.bytes;
}

std::thread::id ResourceManager::DecodeThreadOf(const AssetId& id) const {
    const auto it = m_entries.find(id);
    return it == m_entries.end() ? std::thread::id() : it->second.decodeThread;
}

void ResourceManager::Release(const AssetId& id) {
    const auto it = m_entries.find(id);
    if (it == m_entries.end()) return;
    Entry& entry = it->second;
    entry.restoreGraphics = false;
    if (entry.task && m_jobs) {
        m_jobs->Cancel(entry.task->job);
        TraceTask(*entry.task, ResourceTracePoint::CancelRequested);
    }
    if(entry.task)DropUpload(*entry.task);
    DestroyGpu(entry);
    ++entry.generation;  // any completion for the old generation is stale
    entry.task.reset();
    entry.error.clear();
    entry.state = ResourceState::Unloaded;
    entry.decodeThread = std::thread::id();
    entry.loadMilliseconds = 0.0;
    // Keep the entry (its refs and generation) so demand bookkeeping survives.
}

bool ResourceManager::DetachGraphics(std::string& error) {
    error.clear();
    if (std::this_thread::get_id() != m_ownerThread || m_shutDown || !m_renderer ||
        !m_graphicsContext || GraphicsContextIdentity() != m_graphicsContext) {
        error = "Detach graphics requires the live resource manager on its graphics owner thread";
        return false;
    }
    // Decode jobs own CPU data. Upload cursors and staged handles exclusively
    // belong to this thread. Keep the jobs, but restart any partial upload.
    for (const auto& task : m_inFlight) {
        DropUpload(*task);
        task->uploadCursor = 0;
    }
    for (auto& [id, entry] : m_entries) {
        if (entry.state != ResourceState::Ready) continue;
        if (entry.type == AssetType::Mesh || entry.type == AssetType::Texture ||
            entry.type == AssetType::Material || entry.type == AssetType::Environment) {
            m_renderer->DestroyMesh(entry.mesh);
            m_renderer->DestroyTexture(entry.texture);
            m_renderer->DestroyMaterial(entry.material);
            m_renderer->DestroyEnvironment(entry.environment);
            entry.mesh = {};
            entry.texture = {};
            entry.material = {};
            entry.environment = {};
            entry.state = ResourceState::Unloaded;
            entry.restoreGraphics = true;
            entry.bytes = 0;
        } else if (entry.collision && entry.mesh.IsValid()) {
            // A lazily created collision-view mesh borrows the CPU asset.
            m_renderer->DestroyMesh(entry.mesh);
            entry.mesh = {};
            const auto bytes = entry.collision->faces.size() * 3 * sizeof(MeshVertex);
            entry.bytes -= std::min<std::uint64_t>(entry.bytes, bytes);
        }
    }
    m_renderer = nullptr;
    m_graphicsContext = 0;
    m_graphicsDetached = true;
    RefreshResidentBytes();
    return true;
}

bool ResourceManager::AttachGraphics(Renderer& renderer, std::string& error) {
    error.clear();
    if (std::this_thread::get_id() != m_ownerThread || m_shutDown || !m_graphicsDetached ||
        !GraphicsContextCurrent()) {
        error = "Attach graphics requires a detached resource manager on the replacement graphics thread";
        return false;
    }
    m_renderer = &renderer;
    m_graphicsContext = GraphicsContextIdentity();
    m_graphicsDetached = false;
    for (auto& [id, entry] : m_entries) {
        if (!entry.restoreGraphics) continue;
        // Failed installation on a rejected device must be retried on the
        // recovery device. CPU metadata and references are still present.
        if (entry.state == ResourceState::Failed) entry.state = ResourceState::Unloaded;
        Begin(id, entry.type, JobPriority::High);
    }
    return true;
}

bool ResourceManager::GraphicsRestorationReady(bool& ready, std::string& error) {
    ready = false;
    if (m_graphicsDetached) { error = "Graphics assets are detached"; return false; }
    bool allResident = true;
    for (auto& [id, entry] : m_entries) {
        if (!entry.restoreGraphics) continue;
        if (entry.state == ResourceState::Failed || entry.state == ResourceState::Cancelled) {
            error = "Graphics restoration failed for asset " + id + ": " + entry.error;
            return false;
        }
        if (entry.state != ResourceState::Ready) {
            allResident = false;
            continue;
        }
        if (!entry.mesh.IsValid() && !entry.texture.IsValid() &&
            !entry.material.IsValid() && !entry.environment.IsValid()) {
            error = "Graphics restoration published no device resource for asset " + id;
            return false;
        }
    }
    if (allResident)
        for (auto& [id, entry] : m_entries) entry.restoreGraphics = false;
    ready = allResident;
    return true;
}

void ResourceManager::ReleaseAll() {
    m_visualBounds.clear();
    JUDAS_PROFILE_SCOPE("Resource release");
    for (auto& [id, entry] : m_entries) {
        if (entry.task && m_jobs) {
            m_jobs->Cancel(entry.task->job);
            TraceTask(*entry.task, ResourceTracePoint::CancelRequested);
        }
        DestroyGpu(entry);
        ++entry.generation;
        entry.task.reset();
        entry.error.clear();
        entry.state = ResourceState::Unloaded;
        entry.restoreGraphics = false;
    }
    // Project handoff/shutdown drains synchronously: workers finish their
    // current cooperative unit, then these old results are discarded here.
    if (m_jobs) {
        for (const std::shared_ptr<LoadTask>& task : m_inFlight) m_jobs->Wait(task->job);
        for (const std::shared_ptr<LoadTask>& task : m_inFlight) m_jobs->Forget(task->job);
    }
    for (const std::shared_ptr<LoadTask>& task : m_inFlight){DropUpload(*task);TraceTask(*task, ResourceTracePoint::StaleDiscarded);}
    m_inFlight.clear();
    m_stats.loadedMeshes = m_stats.loadedTextures = m_stats.loadedAudio = m_stats.failed = 0;
    m_stats.bytesResident = 0;
}

void ResourceManager::Shutdown() {
    if (m_shutDown) return;
    if (m_trace) m_trace(ResourceTraceEvent{ResourceTracePoint::ManagerShutdownBegin, {}, {}});
    ReleaseAll();
    m_meshLookups.clear();
    m_entries.clear();
    m_shutDown = true;
    if (m_trace) m_trace(ResourceTraceEvent{ResourceTracePoint::ManagerShutdownEnd, {}, {}});
}

void ResourceManager::RefreshCounts() const {
    std::size_t loading = 0, ready = 0, failed = 0, meshes = 0, textures = 0, audio = 0, navigation = 0;
    for (const auto& [id, entry] : m_entries) {
        switch (entry.state) {
            case ResourceState::Queued:
            case ResourceState::Loading:
            case ResourceState::CpuReady: ++loading; break;
            case ResourceState::Ready:
                ++ready;
                if (entry.mesh.IsValid()) ++meshes;
                if (entry.texture.IsValid()) ++textures;
                if (entry.audio.IsValid()) ++audio;
                if(entry.navigation)++navigation;
                break;
            case ResourceState::Failed: ++failed; break;
            default: break;
        }
    }
    m_stats.loading = loading;
    m_stats.ready = ready;
    m_stats.failed = failed;
    m_stats.loadedMeshes = meshes;
    m_stats.loadedTextures = textures;
    m_stats.loadedAudio = audio;
    m_stats.loadedNavigation=navigation;
    m_stats.budgetBytes = m_budgetBytes;
    m_stats.admittedRequests=0;m_stats.admittedBytesEstimate=0;m_stats.preparedMeshBytes=0;
    for(const auto& task:m_inFlight){if(task->job.IsValid()){++m_stats.admittedRequests;m_stats.admittedBytesEstimate+=task->admissionBytes;}
        if(task->stage.load(std::memory_order_acquire)==2&&task->type==AssetType::Mesh)m_stats.preparedMeshBytes+=EstimateMeshBytes(task->mesh);}

}

const ResourceStats& ResourceManager::Stats() const {
    const_cast<ResourceManager*>(this)->RefreshResidentBytes();
    RefreshCounts();
    return m_stats;
}

std::vector<ResourceManager::EntryView> ResourceManager::Entries() const {
    std::vector<EntryView> out;
    for (const auto& [id, entry] : m_entries) {
        EntryView view;
        view.id = id;
        view.type = entry.type;
        view.state = StateOf(id);
        view.bytes = entry.bytes;
        view.refs = entry.refs;
        view.loadMilliseconds = entry.loadMilliseconds;
        out.push_back(view);
    }
    return out;
}

std::shared_ptr<const SkeletalAsset> ResourceManager::TryGetSkeletal(const AssetId& id) const{
 auto it=m_entries.find(id);return it!=m_entries.end()&&it->second.state==ResourceState::Ready?it->second.skeletal:nullptr;
}

ResourceState ResourceManager::RequestNavigation(const AssetId& id,JobPriority p){auto& e=Begin(id,AssetType::Navigation,p);return TypeMismatch(e.state,e.type,AssetType::Navigation)?ResourceState::Failed:e.state;}
std::shared_ptr<const NavigationData> ResourceManager::GetNavigation(const AssetId& id,std::string& error){auto& e=Begin(id,AssetType::Navigation,JobPriority::Normal);if(e.type!=AssetType::Navigation){error="asset is not navigation";return nullptr;}if(e.state!=ResourceState::Ready){error=e.state==ResourceState::Failed?e.error:"loading";return nullptr;}error.clear();return e.navigation;}




std::optional<MaterialDefinition> ResourceManager::TryGetMeshMaterial(const AssetId& id,unsigned slot)const{auto it=m_entries.find(id);if(it==m_entries.end()||it->second.state!=ResourceState::Ready||slot>=it->second.meshPrimitives.size())return {};int index=it->second.meshPrimitives[slot].material;if(index<0||size_t(index)>=it->second.meshMaterials.size())return {};return it->second.meshMaterials[index];}

void ResourceManager::Invalidate(const AssetId& id) {
    m_visualBounds.erase(id);
    const auto* current = m_assets ? m_assets->Find(id) : nullptr;
    for (const auto& task : m_inFlight)
        if (task->materialDecodes &&
            ((current && current->type == AssetType::Texture) || task->dependencies->count(id)))
            task->materialDecodes->replacedImages.insert(id);
    std::vector<AssetId> dependent;
    for (const auto& [key, entry] : m_entries) {
        if (entry.spriteSheet && entry.spriteSheet->texture == id) dependent.push_back(key);
        if (entry.materialDefinition)
            for (const auto& map : entry.materialDefinition->maps)
                if (map.asset == id) { dependent.push_back(key); break; }
    }
    Release(id);
    for (const auto& key : dependent) Release(key);
}

ResourceState ResourceManager::RequestFont(const AssetId& id,JobPriority p){if(id.empty())return ResourceState::Unloaded;auto& e=Begin(id,AssetType::Font,p);return TypeMismatch(e.state,e.type,AssetType::Font)?ResourceState::Failed:e.state;}
ResourceState ResourceManager::RequestCatalog(const AssetId& id,JobPriority p){if(id.empty())return ResourceState::Unloaded;auto& e=Begin(id,AssetType::Catalog,p);return TypeMismatch(e.state,e.type,AssetType::Catalog)?ResourceState::Failed:e.state;}
std::shared_ptr<const TextFont> ResourceManager::TryGetFont(const AssetId& id){auto it=m_entries.find(id);if(it==m_entries.end()||it->second.state!=ResourceState::Ready)return {};it->second.lastUse=++m_useClock;return it->second.font;}
std::shared_ptr<const Catalog> ResourceManager::TryGetCatalog(const AssetId& id){auto it=m_entries.find(id);if(it==m_entries.end()||it->second.state!=ResourceState::Ready)return {};it->second.lastUse=++m_useClock;return it->second.catalog;}

std::shared_ptr<const AudioEnvironmentSettings> ResourceManager::GetAudioEnvironment(const AssetId& id,std::string& error){auto& e=Begin(id,AssetType::AudioEffect,JobPriority::Normal);error=e.state==ResourceState::Failed?e.error:e.state==ResourceState::Ready?"":"loading";return e.state==ResourceState::Ready?e.audioEnvironment:nullptr;}
std::string ResourceManager::GetStreamAudioPath(const AssetId& id,std::string& error)const{
 auto* record=m_assets?m_assets->Find(id):nullptr;if(!record||record->missing||record->type!=AssetType::Audio){error="Missing/wrong-type streamed audio asset: "+id;return {};}
 error.clear();return record->path;
}

ResourceState ResourceManager::RequestDeformable(const AssetId& id,JobPriority p){auto& e=Begin(id,AssetType::Deformable,p);return TypeMismatch(e.state,e.type,AssetType::Deformable)?ResourceState::Failed:e.state;}
std::shared_ptr<const DeformableAsset> ResourceManager::GetDeformable(const AssetId& id,std::string& error){auto& e=Begin(id,AssetType::Deformable,JobPriority::Normal);if(e.type!=AssetType::Deformable){error="asset is not deformable data";return nullptr;}if(e.state!=ResourceState::Ready){error=e.state==ResourceState::Failed?e.error:"loading";return nullptr;}error.clear();return e.deformable;}

ResourceState ResourceManager::RequestCollision(const AssetId& id,JobPriority priority){auto& e=Begin(id,AssetType::Collision,priority);return TypeMismatch(e.state,e.type,AssetType::Collision)?ResourceState::Failed:e.state;}
std::shared_ptr<const CollisionAsset> ResourceManager::GetCollision(const AssetId& id,std::string& error){auto& e=Begin(id,AssetType::Collision,JobPriority::High);if(e.type!=AssetType::Collision){error="asset is not cooked collision";return nullptr;}error=e.state==ResourceState::Failed?e.error:e.state==ResourceState::Ready?"":"loading";return e.state==ResourceState::Ready?e.collision:nullptr;}
std::shared_ptr<const CollisionAsset> ResourceManager::RequireCollision(const AssetId& id,std::string& error){
 auto& e=Begin(id,AssetType::Collision,JobPriority::High);if(e.type!=AssetType::Collision){error="asset is not cooked collision";return nullptr;}
 auto task=e.task;if(e.state!=ResourceState::Ready&&e.state!=ResourceState::Failed&&task){if(m_jobs&&task->job.IsValid())m_jobs->Wait(task->job);else if(task->stage.load()==0)RunLoadTask(*task,nullptr);CompleteTask(e,task);if(m_jobs)m_jobs->Forget(task->job);m_inFlight.erase(std::remove(m_inFlight.begin(),m_inFlight.end(),task),m_inFlight.end());}
 error=e.state==ResourceState::Ready?"":e.error;return e.state==ResourceState::Ready?e.collision:nullptr;
}

const PhysicalMaterial* ResourceManager::TryGetPhysicalMaterial(const AssetId& id) const {
    auto it=m_entries.find(id);
    return it!=m_entries.end() && it->second.state==ResourceState::Ready ? it->second.physicalMaterial.get() : nullptr;
}
ResourceState ResourceManager::RequestPhysicalMaterial(const AssetId& id,JobPriority priority){auto& e=Begin(id,AssetType::PhysicalMaterial,priority);return TypeMismatch(e.state,e.type,AssetType::PhysicalMaterial)?ResourceState::Failed:e.state;}
std::shared_ptr<const PhysicalMaterial> ResourceManager::RequirePhysicalMaterial(const AssetId& id,std::string& error){
 auto& e=Begin(id,AssetType::PhysicalMaterial,JobPriority::High);if(e.type!=AssetType::PhysicalMaterial){error="asset is not physical material";return nullptr;}
 auto task=e.task;if(e.state!=ResourceState::Ready&&e.state!=ResourceState::Failed&&task){if(m_jobs&&task->job.IsValid())m_jobs->Wait(task->job);else if(task->stage.load()==0)RunLoadTask(*task,nullptr);CompleteTask(e,task);if(m_jobs)m_jobs->Forget(task->job);m_inFlight.erase(std::remove(m_inFlight.begin(),m_inFlight.end(),task),m_inFlight.end());}
 error=e.state==ResourceState::Ready?"":e.error;return e.state==ResourceState::Ready?e.physicalMaterial:nullptr;
}

const std::vector<MeshPrimitive>* ResourceManager::TryGetModelParts(const AssetId& id)const{auto it=m_entries.find(id);return it!=m_entries.end()&&it->second.state==ResourceState::Ready?&it->second.meshPrimitives:nullptr;}

bool ResourceManager::StreamableVisual(const AssetId &id) const {
    if (!m_visualStreaming || !m_assets)
        return false;
    const auto *a = m_assets->Find(id);
    if (!a || a->missing)
        return false;
    auto ext = std::filesystem::path(a->path).extension();
    return (a->type == AssetType::Mesh && ext == ".judasmesh") ||
           (a->type == AssetType::Texture && ext == ".judastex");
}
VisualBounds ResourceManager::VisualMeshBounds(const AssetId &id) {
    auto found = m_visualBounds.find(id);
    if (found != m_visualBounds.end())
        return found->second;
    VisualBounds bounds;
    const auto *a = m_assets ? m_assets->Find(id) : nullptr;
    std::string error;
    if (a && std::filesystem::path(a->path).extension() == ".judasmesh")
        ReadCookedMeshBounds(a->path, bounds, error);
    m_visualBounds.emplace(id, bounds);
    return bounds;
}
void ResourceManager::DemandVisual(const AssetId &id) {
    if (id.empty())
        return;
    auto *a = m_assets ? m_assets->Find(id) : nullptr;
    if (!a)
        return;
    // Begin already returns the same indexed entry and records its use.
    // The frame tag is read later, when the streaming budget is enforced.
    auto& entry = (a->type==AssetType::Mesh || a->type==AssetType::Texture)
        ? Begin(id,a->type,JobPriority::Normal) : m_entries[id];
    entry.visualDemand=m_visualFrame;
}
void ResourceManager::RefreshResidentBytes() {
    m_stats.bytesResident = 0;
    m_stats.gpuBytesResident = 0;
    m_stats.pinnedBytes = 0;
    m_stats.preparedBytes = 0;
    for (auto &[_, e] : m_entries)
        if (e.state == ResourceState::Ready) {
            size_t gpu = 0;
            if (m_renderer) {
                if (e.type == AssetType::Mesh)
                    gpu = m_renderer->MeshResidentBytes(e.mesh);
                if (e.type == AssetType::Texture)
                    gpu = m_renderer->TextureResidentBytes(e.texture);
                if (e.type == AssetType::Material)
                    gpu = m_renderer->MaterialResidentBytes(e.material);
                if (e.type == AssetType::Environment)
                    gpu = m_renderer->EnvironmentResidentBytes(e.environment);
                if (gpu) {
                    e.bytes = gpu;
                    if (e.type == AssetType::Material)
                        e.bytes += sizeof(MaterialDefinition);
                    if (e.skeletal) {
                        MeshData metadata;
                        metadata.skeletal = e.skeletal;
                        e.bytes += EstimateMeshBytes(metadata);
                    }
                }
            }
            m_stats.bytesResident += e.bytes;
            m_stats.gpuBytesResident += gpu;
            if (e.refs)
                m_stats.pinnedBytes += e.bytes;
        }
    const MaterialDecodes* previous = nullptr;
    for (auto &task : m_inFlight) {
        // Tasks sharing scratch form a contiguous run, even after erasures.
        if (task->materialDecodes && task->materialDecodes.get() != previous)
            m_stats.preparedBytes += task->materialDecodes->used.load(std::memory_order_relaxed);
        previous = task->materialDecodes.get();
        if (task->stage.load(std::memory_order_acquire) == 2 && task->succeeded) {
            if (task->type == AssetType::Material && task->material)
                for (const auto& map : task->material->maps)
                    m_stats.preparedBytes += TexturePayloadBytes(map.embedded);
            m_stats.preparedBytes += task->type == AssetType::Mesh
                                         ? EstimateMeshBytes(task->mesh)
                                     : task->type == AssetType::Texture
                                         ? TexturePayloadBytes(task->texture)
                                         : 0;
        }
    }
    m_stats.peakBytesResident =
        std::max(m_stats.peakBytesResident, m_stats.bytesResident);
}

std::shared_ptr<const SpriteSheet> ResourceManager::GetSpriteSheet(const AssetId& id,std::string& error){
 auto& e=Begin(id,AssetType::SpriteSheet,JobPriority::Normal);if(e.type!=AssetType::SpriteSheet){error="asset is not a sprite sheet";return nullptr;}error=e.state==ResourceState::Ready?"":e.state==ResourceState::Failed?e.error:"loading";return e.state==ResourceState::Ready?e.spriteSheet:nullptr;
}
