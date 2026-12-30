#include "CompoundPrimitive.h"
#include "PhysicsCastGeometry.h"
#include "Contacts.h"
#include "EditorPicking.h"

#include <algorithm>
#include <cmath>

#include "AssetDatabase.h"
#include "CollisionAsset.h"
#include "ModelLoader.h"
#include "Prefab.h"
#include "RadialTerrain.h"
#include "ResourceManager.h"
#include "RuntimeWorld.h"
#include "SkeletalAnimation.h"
#include "TextureLoader.h"
#include "CookedTexture.h"

namespace {
struct Ray { glm::dvec3 origin, direction; };

bool Finite(glm::dvec3 value) {
    return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
}

bool LocalRay(const Ray& world, glm::vec3 position, glm::quat rotation, glm::vec3 scale, Ray& local) {
    if (!Finite(scale) || glm::any(glm::lessThanEqual(glm::abs(scale), glm::vec3(1e-8f))) ||
        !Finite(position) || !std::isfinite(glm::dot(rotation, rotation)) ||
        glm::dot(rotation, rotation) < 1e-12f) return false;
    const auto inverse = glm::conjugate(glm::normalize(glm::dquat(rotation)));
    local.origin = (inverse * (world.origin - glm::dvec3(position))) / glm::dvec3(scale);
    local.direction = (inverse * world.direction) / glm::dvec3(scale);
    // Do not normalize: the parameter remains a world-space distance after
    // inverse nonuniform scale, so nearest hits on different objects compare.
    return Finite(local.origin) && Finite(local.direction);
}

bool BoxHit(const Ray& ray, glm::dvec3 minimum, glm::dvec3 maximum, double& distance) {
    double near = -std::numeric_limits<double>::infinity();
    double far = std::numeric_limits<double>::infinity();
    for (int axis = 0; axis < 3; ++axis) {
        if (std::abs(ray.direction[axis]) < 1e-14) {
            if (ray.origin[axis] < minimum[axis] || ray.origin[axis] > maximum[axis]) return false;
            continue;
        }
        double a = (minimum[axis] - ray.origin[axis]) / ray.direction[axis];
        double b = (maximum[axis] - ray.origin[axis]) / ray.direction[axis];
        if (a > b) std::swap(a, b);
        near = std::max(near, a);
        far = std::min(far, b);
        if (near > far) return false;
    }
    distance = near >= 0 ? near : far;
    return distance >= 0 && std::isfinite(distance);
}

bool SphereHit(const Ray& ray, double radius, double& distance) {
    if (!(radius > 0) || !std::isfinite(radius)) return false;
    const double a = glm::dot(ray.direction, ray.direction);
    const double b = glm::dot(ray.origin, ray.direction);
    const double c = glm::dot(ray.origin, ray.origin) - radius * radius;
    const double discriminant = b * b - a * c;
    if (discriminant < 0 || !(a > 0)) return false;
    const double root = std::sqrt(discriminant);
    distance = (-b - root) / a;
    if (distance < 0) distance = (-b + root) / a;
    return distance >= 0 && std::isfinite(distance);
}

bool TriangleHit(const Ray& ray, glm::dvec3 a, glm::dvec3 b, glm::dvec3 c,
                 bool cullBack, double& distance) {
    const auto edge = b - a, other = c - a;
    const auto p = glm::cross(ray.direction, other);
    const double determinant = glm::dot(edge, p);
    const double epsilon = 1e-12 * std::sqrt(glm::dot(edge, edge) * glm::dot(p, p));
    if ((cullBack && determinant <= epsilon) || std::abs(determinant) <= epsilon) return false;
    const auto v = ray.origin - a;
    const double u = glm::dot(v, p) / determinant;
    if (u < -1e-10 || u > 1 + 1e-10) return false;
    const auto q = glm::cross(v, edge);
    const double w = glm::dot(ray.direction, q) / determinant;
    if (w < -1e-10 || u + w > 1 + 1e-10) return false;
    distance = glm::dot(other, q) / determinant;
    return distance >= 0 && std::isfinite(distance);
}

bool BackfaceCulling(const MeshData& mesh, std::size_t part, const SceneRenderComponent& render,
                     bool linear, const ResourceManager* resources) {
    const auto* primitive = part < mesh.primitives.size() ? &mesh.primitives[part] : nullptr;
    const auto index = primitive ? std::size_t(primitive->material) : mesh.materials.size();
    const auto binding = ResolveRenderMaterial(render, unsigned(part), primitive ? primitive->part : "",
        index < mesh.materialKeys.size() ? mesh.materialKeys[index] : "");
    std::shared_ptr<const MaterialDefinition> explicitMaterial;
    const MaterialDefinition* material = nullptr;
    if (!binding.asset.empty()) {
        if (resources) explicitMaterial = resources->TryGetMaterialDefinition(binding.asset);
        // Pending/failed explicit materials use the single-sided Unlit fallback.
        if (!explicitMaterial) return !binding.overrides.doubleSided.value_or(false);
        material = explicitMaterial.get();
    } else if (linear && index < mesh.materials.size()) {
        material = &mesh.materials[index];
    }
    return material && material->model != MaterialModel::Legacy &&
           !binding.overrides.doubleSided.value_or(material->doubleSided);
}

glm::mat4 SkinMatrix(const MeshSkinVertex& skin, const std::vector<glm::mat4>& palette) {
    glm::mat4 matrix(0);
    for (int k = 0; k < 4; ++k) {
        if (skin.joints[k] < palette.size()) matrix += palette[skin.joints[k]] * skin.weights[k];
        if (skin.joints1[k] < palette.size()) matrix += palette[skin.joints1[k]] * skin.weights1[k];
    }
    return matrix;
}

bool MeshHit(const MeshData& mesh, const Ray& ray, const SceneRenderComponent& render,
             bool linear, const ResourceManager* resources, double& distance,
             const std::vector<bool>* mirroredParts = nullptr, const std::vector<glm::mat4>* skin = nullptr) {
    // The same asset may be drawn with two entirely different poses. Skin
    // into click-local scratch, never into the shared asset or the live rig.
    std::vector<glm::vec3> posed;
    if (skin && !skin->empty() && mesh.skinVertices.size() == mesh.vertices.size()) {
        posed.reserve(mesh.vertices.size());
        for (std::size_t i = 0; i < mesh.vertices.size(); ++i)
            posed.emplace_back(SkinMatrix(mesh.skinVertices[i], *skin) * glm::vec4(mesh.vertices[i].position, 1));
    }
    const auto position = [&](std::size_t i) { return posed.empty() ? mesh.vertices[i].position : posed[i]; };
    const auto count = mesh.indices.empty() ? mesh.vertices.size() : mesh.indices.size();
    bool hit = false;
    distance = std::numeric_limits<double>::infinity();
    const auto range = [&](std::size_t first, std::size_t size, bool cullBack, bool mirrored) {
        if (first > count) return;
        const auto end = first + std::min(size, count - first);
        for (auto n = first; n + 2 < end; n += 3) {
            const auto index = [&](std::size_t entry) { return mesh.indices.empty() ? entry : mesh.indices[entry]; };
            const auto a = index(n);
            auto b = index(n + 1), c = index(n + 2);
            if (a >= mesh.vertices.size() || b >= mesh.vertices.size() || c >= mesh.vertices.size()) continue;
            if (mirrored) std::swap(b, c);
            double candidate = 0;
            if (TriangleHit(ray, position(a), position(b), position(c), cullBack, candidate) && candidate < distance) {
                distance = candidate;
                hit = true;
            }
        }
    };
    if (mesh.primitives.empty()) range(0, count, BackfaceCulling(mesh, 0, render, linear, resources), false);
    else for (std::size_t n = 0; n < mesh.primitives.size(); ++n) {
        const auto& part = mesh.primitives[n];
        if (std::find(render.hiddenParts.begin(), render.hiddenParts.end(), part.part) == render.hiddenParts.end())
            range(part.first, part.count, BackfaceCulling(mesh, n, render, linear, resources),
                  mirroredParts && n < mirroredParts->size() && (*mirroredParts)[n]);
    }
    return hit;
}

void PrepareMesh(MeshData& mesh, std::vector<bool>& mirroredParts, std::vector<glm::mat4>& palette) {
    if (mesh.skeletal && mesh.skinVertices.size() == mesh.vertices.size()) {
        palette = ResolveSkinMatrices(mesh.skeletal->skeleton, mesh.skeletal->skeleton.rest);
        // Renderer::DrawMesh corrects winding per primitive using the first
        // vertex's rest-skin matrix, even when an animation is running.
        mirroredParts.resize(mesh.primitives.size(), false);
        for (std::size_t n = 0; !palette.empty() && n < mesh.primitives.size(); ++n) {
            const auto& part = mesh.primitives[n];
            if (!part.count) continue;
            const auto count = mesh.indices.empty() ? mesh.vertices.size() : mesh.indices.size();
            if (part.first >= count) continue;
            const auto vertex = mesh.indices.empty() ? part.first : mesh.indices[part.first];
            if (vertex >= mesh.skinVertices.size()) continue;
            mirroredParts[n] = glm::determinant(glm::mat3(SkinMatrix(mesh.skinVertices[vertex], palette))) < 0;
        }
    }
    mesh.skeletal.reset();
    for (auto& material : mesh.materials) material = MaterialSettings(material);
}
}

const MeshData* EditorScenePicker::AssetMesh(const std::string& id, bool collision, const AssetDatabase* assets) {
    if(!collision&&id==m_draftId&&m_draft)return m_draft.get();
    const auto* record = assets ? assets->Find(id) : nullptr;
    if (!record || record->missing || record->type != (collision ? AssetType::Collision : AssetType::Mesh)) return nullptr;
    std::error_code error;
    const auto modified = std::filesystem::last_write_time(record->path, error);
    if (error) return nullptr;
    const auto bytes = std::filesystem::file_size(record->path, error);
    if (error) return nullptr;
    auto found = m_meshes.find(id);
    if (found != m_meshes.end() && found->second.path == record->path &&
        found->second.modified == modified && found->second.bytes == bytes) return found->second.mesh.get();
    // Keep the click cache bounded across open projects. Callers can also
    // clear it on project changes to release abandoned entries immediately.
    if (found == m_meshes.end() && m_meshes.size() >= 64) m_meshes.erase(m_meshes.begin());
    CachedMesh entry;
    entry.path = record->path; entry.modified = modified; entry.bytes = bytes;
    auto mesh = std::make_shared<MeshData>();
    std::string reason;
    bool loaded = false;
    if (!collision) loaded = LoadModelMesh(record->path, *mesh, reason);
    else {
        CollisionAsset cooked;
        if (LoadCollisionAsset(record->path, cooked, reason)) {
            for (auto position : cooked.vertices) { MeshVertex vertex; vertex.position = glm::vec3(position); mesh->vertices.push_back(vertex); }
            for (const auto& face : cooked.faces) mesh->indices.insert(mesh->indices.end(), face.vertices.begin(), face.vertices.end());
            loaded = true;
        }
    }
    if (loaded) {
        PrepareMesh(*mesh, entry.mirroredParts, entry.restSkin);
        // Bound each joint's influenced vertices in bind space once. A live
        // selection can then follow the pose without skinning every vertex
        // on every editor frame. Blends lie inside the combined bounds.
        entry.jointBounds.resize(entry.restSkin.size());
        for (size_t i = 0; i < mesh->vertices.size(); ++i) {
            const auto p = mesh->vertices[i].position;
            entry.bounds.Include(p);
            if (entry.jointBounds.empty()) continue;
            const auto &v = mesh->skinVertices[i];
            for (int k = 0; k < 4; ++k) {
                if (v.weights[k] > 0 && v.joints[k] < entry.jointBounds.size())
                    entry.jointBounds[v.joints[k]].Include(p);
                if (v.weights1[k] > 0 && v.joints1[k] < entry.jointBounds.size())
                    entry.jointBounds[v.joints1[k]].Include(p);
            }
        }
        entry.mesh = std::move(mesh);
    }
    return m_meshes.insert_or_assign(id, std::move(entry)).first->second.mesh.get();
}

VisualBounds EditorScenePicker::CachedMesh::PosedBounds(const std::vector<glm::mat4>* skin) const {
    if (jointBounds.empty()) return bounds;
    const auto &pose = skin && skin->size() == jointBounds.size() ? *skin : restSkin;
    VisualBounds result;
    for (size_t i = 0; i < jointBounds.size(); ++i) {
        if (!jointBounds[i].Valid()) continue;
        const auto joint = TransformBounds(jointBounds[i], pose[i]);
        result.Include(joint.min);
        result.Include(joint.max);
    }
    return result;
}

VisualBounds EditorScenePicker::SelectionBounds(const SceneObject& object, const AssetDatabase& assets,
                                                bool single, const std::vector<glm::mat4>* skin) {
    if (!object.render || object.render->shape != SceneShape::Mesh) return {};
    const auto &id = object.render->meshAsset;
    if (id == m_draftId && m_draft) return {};
    // A hierarchy selection can precede the first scene click. Do not
    // churn the bounded cache by loading an entire multi-selection.
    if (single && !m_meshes.count(id)) AssetMesh(id, false, &assets);
    const auto found = m_meshes.find(id);
    return found == m_meshes.end() ? VisualBounds{} : found->second.PosedBounds(skin);
}

const SceneObject* EditorPickPresentation::Object(SceneObjectId id) const {
    const auto* entity = world.FindEntity(id);
    // A plain static visual in an unscripted scene has a live definition
    // but need not have a lifecycle record. RuntimeDefinition also excludes
    // destroyed and unpublished entities.
    if (entity && (!entity->authored || entity->transient || entity->lifecycle != EntityLifecycle::Active))
        return nullptr;
    return world.RuntimeDefinition(id);
}

EditorPickHit EditorScenePicker::Pick(const Scene& authored, glm::vec3 origin, glm::vec3 direction,
                                     const AssetDatabase* assets, const ResourceManager* resources,
                                     std::string* error,const std::set<SceneObjectId>* excluded,
                                     const EditorPickPresentation* live) {
    if (error) error->clear();
    EditorPickHit best;
    struct SpriteHit {const SceneObject* object;float distance, y;};
    std::vector<SpriteHit> spriteHits;
    const double length = glm::length(glm::dvec3(direction));
    if (!Finite(origin) || !Finite(direction) || !(length > 1e-12)) return best;
    const Ray world{origin, glm::dvec3(direction) / length};
    Scene flat;
    std::string hierarchyError;
    if (!live && !FlattenHierarchy(authored, flat, hierarchyError)) {
        if (error) *error = hierarchyError;
        return best;
    }
    const auto accept = [&](SceneObjectId id, double distance) {
        if (distance < best.distance) best = {id, float(distance), true};
    };
    const auto& settings = live ? live->world.Settings() : flat.Settings();
    const auto& objects = live ? authored.Objects() : flat.Objects();
    for (const auto& source : objects) {
        if (excluded && excluded->count(source.id)) continue;
        const auto* current = live ? live->Object(source.id) : &source;
        if (!current || !current->renderVisible || (current->render && !current->render->visible)) continue;
        const auto& object = *current;
        const unsigned layer = live ? live->world.RenderLayerOf(object.id) : object.renderLayer;
        if (!(settings.mainCameraRenderMask & CategoryBit(layer))) continue;
        const auto transform = live ? live->world.PresentedTransform(object, live->alpha) : object.transform;
        const auto primitive = [&](glm::vec3 position, glm::quat rotation, glm::vec3 scale,
                                   glm::vec3 half, float radius, bool sphere) {
            Ray local; double distance = 0;
            if (LocalRay(world, position, rotation, scale, local) &&
                (sphere ? SphereHit(local, radius, distance) : BoxHit(local, -glm::dvec3(half), glm::dvec3(half), distance)))
                accept(object.id, distance);
        };
        if (object.render) {
            const auto& render = *object.render;
            if(render.shape==SceneShape::Sprite) {
                if(render.alpha*render.sprite.tint.a<=0||!ValidSprite(render.sprite))continue;
                Ray local;
                if(!LocalRay(world,transform.position,transform.rotation,transform.scale,local)||std::abs(local.direction.z)<1e-12)continue;
                const double distance=-local.origin.z/local.direction.z;
                const glm::vec2 point(local.origin+local.direction*distance);
                const auto centre=SpriteCentre(render.sprite),half=render.sprite.size*.5f;
                if(distance<0||glm::any(glm::greaterThan(glm::abs(point-centre),half)))continue;
                if(render.sprite.alphaPick&&!render.textureAsset.empty()) {
                    if(const auto* image=AssetImage(render.textureAsset,assets,error)) {
                        const auto uv=SpriteUV(render.sprite,point);
                        const auto x=std::clamp(int(uv.x*image->width),0,image->width-1),y=std::clamp(int(uv.y*image->height),0,image->height-1);
                        if(image->pixels[(size_t(y)*image->width+x)*4+3]==0)continue;
                    }
                }
                spriteHits.push_back({&object,float(distance),transform.position.y});
            } else if (render.shape == SceneShape::Mesh) {
                const bool placeholder = resources && resources->StateOf(render.meshAsset) != ResourceState::Ready;
                if (placeholder || (!assets && !resources))
                    primitive(transform.position, transform.rotation, transform.scale, glm::vec3(0.5f), 0, false);
                else if (const auto* mesh = AssetMesh(render.meshAsset, false, assets)) {
                    Ray local; double distance = 0;
                    const auto found = m_meshes.find(render.meshAsset);
                    const auto* entry = found != m_meshes.end() && found->second.mesh.get() == mesh ? &found->second : nullptr;
                    const auto* skin = live ? live->world.AnimationSkin(object.id, live->alpha) : nullptr;
                    if ((!skin || skin->empty()) && entry) skin = &entry->restSkin;
                    // DrawMesh skips a stale palette after a rig change.
                    if (entry && skin && skin->size() != entry->restSkin.size()) continue;
                    if (!LocalRay(world, transform.position, transform.rotation, transform.scale, local)) continue;
                    const auto bounds = entry ? entry->PosedBounds(skin) : VisualBounds{};
                    if (bounds.Valid() && !BoxHit(local, glm::dvec3(bounds.min) - 1e-5,
                                                  glm::dvec3(bounds.max) + 1e-5, distance)) continue;
                    if (MeshHit(*mesh, local, render, settings.linearRendering, resources, distance,
                                entry ? &entry->mirroredParts : nullptr, skin)) accept(object.id, distance);
                }
            } else if (render.shape == SceneShape::Compound && object.body) {
                for (const auto& child : object.body->compoundBoxes) {
                    const auto position = transform.position + glm::normalize(transform.rotation) * child.localCenter;
                    const auto rotation = glm::normalize(transform.rotation * child.rotation);
                    if (child.type == ShapeType::Box || child.type == ShapeType::Sphere)
                        primitive(position, rotation, glm::vec3(1), child.halfExtents, child.radius, child.type == ShapeType::Sphere);
                    else if (AxialShape(child.type)) {
                        PrimitivePose target;
                        target.shape=CompoundPrimitive(child);
                        target.parentPosition=position;
                        target.parentOrientation=rotation;
                        auto hit=CastAgainstPrimitive(Shape::Sphere(0),{glm::vec3(world.origin),{1,0,0,0}},
                            glm::vec3(world.direction),std::numeric_limits<float>::max(),target);
                        if(hit.hit)accept(object.id,hit.distance);
                    } else if (child.type == ShapeType::ConvexHull) {
                        if (resources && resources->StateOf(child.assetId) != ResourceState::Ready) continue;
                        const auto* mesh = AssetMesh(child.assetId, true, assets);
                        Ray local; double distance = 0;
                        if (mesh && LocalRay(world, position, rotation, glm::vec3(1), local) &&
                            MeshHit(*mesh, local, render, false, nullptr, distance)) accept(object.id, distance);
                    }
                }
            } else if (render.shape == SceneShape::Box || render.shape == SceneShape::Sphere) {
                primitive(transform.position, transform.rotation, transform.scale,
                          render.halfExtents, render.radius, render.shape == SceneShape::Sphere);
            }
        }
        if(object.basicWater&&object.basicWater->enabled){
            Ray local;double distance=0;
            if(LocalRay(world,transform.position,transform.rotation,glm::vec3(1),local)&&std::abs(local.direction.y)>1e-12){
                distance=-local.origin.y/local.direction.y;
                const auto p=local.origin+local.direction*distance;const auto h=object.basicWater->halfExtents;
                if(distance>=0&&std::abs(p.x)<=h.x&&std::abs(p.z)<=h.z)accept(object.id,distance);
            }
        }
        if(!object.render&&object.body&&object.body->shape==SceneShape::Planar&&object.body->planar) {
            Ray local;
            if(LocalRay(world,transform.position,transform.rotation,glm::vec3(1),local)&&std::abs(local.direction.z)>1e-12) {
                const double distance=-local.origin.z/local.direction.z;
                if(distance>=0) {
                    const auto point=local.origin+local.direction*distance;
                    PlanarCollider cursor{PlanarKind::Circle,{{0,0}},0,false};
                    const auto query=Shape::Planar(std::make_shared<const PlanarCollider>(cursor));
                    auto target=Shape::Planar(object.body->planar);
                    const auto count=target.planar->kind==PlanarKind::Chain?target.planar->vertices.size()-1:1;
                    for(size_t i=0;i<count;++i){target.planarSegment=int(i);
                        if(PlanarContacts(query,{{glm::vec3(point)},{1,0,0,0},{0,0,0}},target,{{0,0,0},{1,0,0,0},{0,0,0}},.06).count){accept(object.id,distance);break;}}
                }
            }
        }
        if (object.fluidVolume) {
            const auto& fluid = *object.fluidVolume;
            const auto scale=transform.scale;
            primitive(transform.position + glm::normalize(transform.rotation) * (fluid.LocalCenter()*scale),
                      transform.rotation, glm::vec3(1), fluid.HalfExtents()*scale, 0, false);
        }
    }
    const float opaqueDistance=best.distance;
    const SpriteHit* front=nullptr;
    const auto less=[](const SpriteHit& a,const SpriteHit& b){
        const auto& x=a.object->render->sprite;const auto& y=b.object->render->sprite;
        return SpriteSortKey(x,a.y,a.object->id)<SpriteSortKey(y,b.y,b.object->id);
    };
    for(const auto& hit:spriteHits)if(hit.distance<=opaqueDistance&&(!front||less(*front,hit)))front=&hit;
    if(front)best={front->object->id,front->distance,true};
    // Empty/light/body-only objects remain accessible through a small pivot
    // proxy, but cannot steal any actual rendered surface on this ray.
    if (best.id != kInvalidSceneObjectId || live) return best;
    for (const auto& object : flat.Objects()) {
        if(excluded&&excluded->count(object.id))continue;
        if (object.render || object.fluidVolume) continue;
        const Ray local{world.origin - glm::dvec3(object.transform.position), world.direction};
        double distance = 0;
        if (SphereHit(local, 0.25, distance) && distance < best.distance)
            best = {object.id, float(distance), false};
    }
    return best;
}

void EditorScenePicker::Clear() { m_meshes.clear();m_images.clear();m_draft.reset();m_draftId.clear(); }

const TextureData* EditorScenePicker::AssetImage(const std::string& id,const AssetDatabase* assets,std::string* error) {
    const auto* record=assets?assets->Find(id):nullptr;
    if(!record||record->missing)return nullptr; // placeholder remains selectable
    std::error_code ec;const auto modified=std::filesystem::last_write_time(record->path,ec);
    if(ec)return nullptr;
    const auto bytes=std::filesystem::file_size(record->path,ec);if(ec)return nullptr;
    if(auto it=m_images.find(id);it!=m_images.end()&&it->second.path==record->path&&it->second.modified==modified&&it->second.bytes==bytes)return &it->second.data;
    TextureData image;std::string message;
    if(!LoadTextureFromFile(record->path,image,message))return nullptr;
    if(!image.levels.empty()){image.pixels=ExpandTextureMip(image.levels.front(),image.storage).bytes;image.levels.clear();image.storage=TextureStorage::Rgba8;}
    constexpr size_t budget=64*1024*1024;
    if(image.pixels.size()>budget){if(error)*error="Image exceeds the 64 MiB pixel-picking budget; choose bounds picking.";return nullptr;}
    size_t used=0;for(const auto& [_,cached]:m_images)used+=cached.data.pixels.size();
    if(used+image.pixels.size()>budget)m_images.clear();
    auto& cached=m_images[id];cached={record->path,modified,bytes,std::move(image)};
    return &cached.data;
}

std::vector<EditorPickHit> EditorScenePicker::PickAll(const Scene& scene,glm::vec3 origin,glm::vec3 direction,
                                                   const AssetDatabase* assets,const ResourceManager* resources,std::string* error,
                                                   const EditorPickPresentation* live) {
    std::vector<EditorPickHit> hits;std::set<SceneObjectId> excluded;
    for(unsigned i=0;i<64;++i){auto hit=Pick(scene,origin,direction,assets,resources,error,&excluded,live);if(!hit.id)break;hits.push_back(hit);excluded.insert(hit.id);}
    return hits;
}
