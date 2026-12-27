#include "../SurfaceName.h"
#include "../PlanetMaterial.h"
#include "EditorLocalHistory.h"
#include "EditorContext.h"
#include "LandscapeScope.h"
#include "InspectorFieldLabel.h"
#include "TerrainV2Editor.h"
#include "../../third_party/nlohmann/json.hpp"
#include "EditorDesign.h"
#include "Project.h"
#include "SceneFingerprint.h"
#include "WorldPresentation.h"
#include "authoring/AuthoringDocument.h"
#include "imgui.h"
#include "terrain/TerrainCook.h"
#include "terrain/TerrainMesher.h"
#include <cstring>
#include <filesystem>
#include <fstream>
#include <glm/gtc/matrix_transform.hpp>

namespace fs = std::filesystem;
namespace {
void FocusBrushScene(EditorPanelState &state) {
    // Only one tool may consume the scene pointer. Closing the tool windows
    // retains their drafts. The separate Terrain window stays if it owns input.
    state.showRoadSpline = state.showLakeBrush = false;
    state.session.active = EditorToolSession::Brush;
    state.showSceneView = true;
    state.focusCommandWindow = "Scene###Judas.Scene";
}
std::string Read(const fs::path &path) {
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f || f.tellg() < 0 || f.tellg() > 64 * 1024 * 1024)
        return {};
    std::string bytes(size_t(f.tellg()), '\0');
    f.seekg(0);
    f.read(bytes.data(), bytes.size());
    return f ? bytes : std::string{};
}
std::vector<TerrainV2::ChunkKey> All(const TerrainV2::Source &s) {
    std::vector<TerrainV2::ChunkKey> keys;
    for (unsigned z = 0; z < s.ChunksZ(); ++z)
        for (unsigned x = 0; x < s.ChunksX(); ++x)
            keys.push_back({x, z});
    return keys;
}
} // namespace
void TerrainV2Editor::StartPairPreview(TerrainV2::Source combined, EditorPanelState &state) {
    activeProject = loaded = resetPending = appearanceDirty = true;
    error.clear();
    dirty = productsDirty = false;
    meshId = paired->tiles.front().mesh;
    path = "terrain-block:";
    for (const auto &tile : paired->tiles) path += std::to_string(tile.id) + "/" + tile.terrain + ";";
    source = std::move(combined);
    ++revision;
    ReadPalette();
    undo.clear();
    redo.clear();
    ClearPreview();
    brush.radius = std::clamp(std::max(brush.radius, source.spacing * 2), source.spacing, 128.f);
    Queue(All(source), state);
}

bool TerrainV2Editor::Open(EditorPanelState &state) {
    paired.reset();
    error.clear();
    TerrainV2::Source next;
    auto bytes = Read(path);
    if (!TerrainV2::Parse(bytes, next, error))
        return false;
    const auto model = fs::path(path).stem().string();
    meshId.clear();
    std::vector<std::string> exact, fallback;
    const auto relative =
        fs::path(path).lexically_relative(state.project->RootDir()).generic_string();
    for (const auto &[id, asset] : state.assets->Records())
        if (asset.type == AssetType::Mesh) {
            if (asset.source == relative)
                exact.push_back(id);
            if (fs::path(asset.path).stem() == model)
                fallback.push_back(id);
        }
    const auto &matches = exact.empty() ? fallback : exact;
    if (matches.size() == 1)
        meshId = matches.front();
    else if (matches.size() > 1) {
        error = "Multiple terrain previews match this source. Keep one registered editable preview "
                "per source, with project-relative source metadata.";
        return false;
    }
    if (meshId.empty()) {
        error = "Cook this source to a matching .judasmodel asset before viewport editing.";
        return false;
    }
    source = std::move(next);
    ReadPalette();
    brush.radius = std::clamp(std::max(brush.radius, source.spacing * 2), source.spacing, 128.f);
    ++revision;
    disk = std::move(bytes);
    loaded = true;
    editing = false;
    dirty = false;
    productsDirty = true;
    auto receipt = fs::path(state.assets->Find(meshId)->path);
    receipt.replace_extension(".terrain-v2-receipt.json");
    try {
        auto j = nlohmann::json::parse(Read(receipt));
        productsDirty = j.at("source") != SceneFingerprintSha256(disk);
    } catch (...) {
    }
    undo.clear();
    redo.clear();
    appearanceDirty = true;
    ClearPreview();
    Queue(All(source), state);
    return true;
}
void TerrainV2Editor::Queue(const std::vector<TerrainV2::ChunkKey> &keys, EditorPanelState &state) {
    if (keys.empty())
        return;
    if (!state.importJobs) {
        error = "Terrain preview needs the editor job system.";
        return;
    }
    auto work = std::make_shared<Task>();
    work->revision = revision;
    auto captured = std::make_shared<const TerrainV2::Source>(source);
    auto previous = previewData;
    work->job = state.importJobs->Submit(
        [work, captured, previous, keys](JobContext &context) {
            if (!TerrainV2::PrepareEditorPreview(*captured, keys, previous, work->preview,
                                                 work->error,
                                                 [&] { return context.CancelRequested(); })) {
                if (context.CancelRequested())
                    context.ReportCancelled();
                else
                    context.SetError(work->error);
                return;
            }
        },
        JobPriority::High, "Terrain V2 editor dirty chunks");
    if (work->job.IsValid())
        task = std::move(work);
    else
        error = "Terrain preview job could not be queued.";
}
void TerrainV2Editor::DiscoverSources(const EditorPanelState &state) {
    sources.clear();
    const auto root = fs::path(state.project->RootDir()) / "Authoring";
    std::error_code ec;
    if (fs::is_directory(root, ec))
        for (fs::recursive_directory_iterator it(root, ec), end; it != end && !ec; it.increment(ec))
            if (it->is_regular_file(ec) && !it->is_symlink(ec) &&
                it->path().extension() == ".judasterrain2") {
                sources.push_back(it->path().string());
                if (sources.size() == 512)
                    break;
            }
    std::sort(sources.begin(), sources.end());
}
void TerrainV2Editor::TrimHistory() {
    auto bytes = [](const auto &history) {
        size_t count = 0;
        for (const auto &s : history)
            count += s.heights.size() * 20 + s.edits.size() * sizeof(TerrainV2::Edit);
        return count;
    };
    // Keep the immediate undo/redo snapshot even at the maximum source size.
    // Other history is bounded by bytes as well as count, across BOTH stacks.
    while (undo.size() + redo.size() > 1 &&
           (bytes(undo) + bytes(redo) > 64 * 1024 * 1024 || undo.size() + redo.size() > 16)) {
        if (!undo.empty() && (undo.size() > 1 || redo.empty()))
            undo.erase(undo.begin());
        else if (!redo.empty())
            redo.erase(redo.begin());
    }
}
void TerrainV2Editor::ReadPalette() {
    paletteSurfaces = source.layerSurfaces;
    paletteTextures = source.layerTextures;
    paletteColours = source.layerColours;
    paletteDetail = source.materialDetail;
}
bool TerrainV2Editor::PaletteDirty() const {
    return loaded &&
           (paletteSurfaces != source.layerSurfaces ||
            paletteTextures != source.layerTextures || paletteColours != source.layerColours ||
            paletteDetail != source.materialDetail);
}
void TerrainV2Editor::ApplyPalette() {
    if (!PaletteDirty())
        return;
    undo.push_back(source);
    redo.clear();
    source.layerSurfaces = paletteSurfaces;
    source.layerTextures = paletteTextures;
    source.layerColours = paletteColours;
    source.materialDetail = paletteDetail;
    TrimHistory();
    dirty = productsDirty = appearanceDirty = true;
    ++revision;
}
void TerrainV2Editor::PalettePanel(const EditorPanelState &state, bool expanded) {
    if (!expanded && !ImGui::CollapsingHeader("Surface materials"))
        return;
    ImGui::TextWrapped("Select textures or drag them from Assets. Apply updates the preview; Save "
                       "and update also applies pending material choices.");
    for (unsigned i = 0; i < 4; ++i) {
        ImGui::PushID(int(i));
        const auto title = "Layer " + std::to_string(i + 1);
        if (!ImGui::CollapsingHeader(title.c_str(), i == 0 ? ImGuiTreeNodeFlags_DefaultOpen : 0)) {
            ImGui::PopID();
            continue;
        }
        const auto *current = state.assets->Find(paletteTextures[i]);
        if (InspectorFieldLabel field("Texture"); ImGui::BeginCombo(field, current ? current->relativePath.c_str() : "Colour only")) {
            if (ImGui::Selectable("Colour only", paletteTextures[i].empty()))
                paletteTextures[i].clear();
            for (const auto &[id, asset] : state.assets->Records())
                if (asset.type == AssetType::Texture && !asset.missing &&
                    ImGui::Selectable(asset.relativePath.c_str(), paletteTextures[i] == id))
                    paletteTextures[i] = id;
            ImGui::EndCombo();
        }
        if (ImGui::BeginDragDropTarget()) {
            if (const auto *payload = ImGui::AcceptDragDropPayload(kAssetDragPayload)) {
                std::string id(static_cast<const char *>(payload->Data), payload->DataSize);
                const auto *asset = state.assets->Find(id);
                if (asset && asset->type == AssetType::Texture && !asset->missing)
                    paletteTextures[i] = id;
            }
            ImGui::EndDragDropTarget();
        }
        char surface[49]{};
        paletteSurfaces[i].copy(surface, sizeof(surface) - 1);
        if (ImGui::InputTextWithHint(InspectorFieldLabel("Contact surface"), "Default", surface,
                sizeof(surface), ImGuiInputTextFlags_CallbackCharFilter,
                [](ImGuiInputTextCallbackData *data) -> int {
                    const char c = char(data->EventChar);
                    return data->EventChar > 127 || !ValidSurfaceName(std::string_view(&c, 1));
                }))
            paletteSurfaces[i] = surface;
        ImGui::TextWrapped(source.chart || !source.edits.empty()
            ? "Planet or volume terrain uses the collider default."
            : "Dominant paint names the hit for scripts, e.g. gravel. Blank uses the collider default.");
        ImGui::ColorEdit3(InspectorFieldLabel("Tint"), &paletteColours[i].x);
        ImGui::SliderFloat(InspectorFieldLabel("Tile size (metres)"), &paletteDetail.tileMetres[i], .125f, 1024.f,
                           "%.3f", ImGuiSliderFlags_Logarithmic);
        ImGui::SliderFloat(InspectorFieldLabel("PBR roughness multiplier"), &paletteDetail.roughness[i], 0.f, 1.f);
        ImGui::PopID();
    }
    if (ImGui::CollapsingHeader("Shared normal detail")) {
        ImGui::TextWrapped("Optional linear tangent-space normal texture. Adds surface detail to "
                           "every layer and cave wall without changing collision. PBR roughness "
                           "applies when the landscape owner uses a PBR material.");
        const auto *normal = state.assets->Find(paletteDetail.normalTexture);
        if (InspectorFieldLabel field("Normal texture"); ImGui::BeginCombo(field, normal ? normal->relativePath.c_str() : "None")) {
            if (ImGui::Selectable("None", paletteDetail.normalTexture.empty()))
                paletteDetail.normalTexture.clear();
            for (const auto &[id, asset] : state.assets->Records())
                if (asset.type == AssetType::Texture && !asset.missing &&
                    ImGui::Selectable(asset.relativePath.c_str(),
                                      paletteDetail.normalTexture == id))
                    paletteDetail.normalTexture = id;
            ImGui::EndCombo();
        }
        if (ImGui::BeginDragDropTarget()) {
            if (const auto *payload = ImGui::AcceptDragDropPayload(kAssetDragPayload)) {
                std::string id(static_cast<const char *>(payload->Data), payload->DataSize);
                const auto *asset = state.assets->Find(id);
                if (asset && asset->type == AssetType::Texture && !asset->missing)
                    paletteDetail.normalTexture = id;
            }
            ImGui::EndDragDropTarget();
        }
        ImGui::SliderFloat(InspectorFieldLabel("Normal tile size (metres)"), &paletteDetail.normalMetres, .125f, 1024.f,
                           "%.3f", ImGuiSliderFlags_Logarithmic);
        ImGui::SliderFloat(InspectorFieldLabel("Normal strength"), &paletteDetail.normalStrength, 0.f, 2.f);
    }
    if (ImGui::Button("Apply surface materials"))
        ApplyPalette();
    if (ImGui::Button("Revert material choices"))
        ReadPalette();
}
static void SelectTerrainOwner(EditorDocument &doc, const std::string &meshId) {
    const auto *selected = doc.GetScene().Find(doc.Selected());
    if (selected && selected->render && selected->render->meshAsset == meshId)
        return;
    for (const auto &object : doc.GetScene().Objects())
        if (object.render && object.render->meshAsset == meshId) {
            doc.Select(object.id);
            break;
        }
}
bool TerrainV2Editor::Panel(EditorDocument &doc, EditorPanelState &state,
                            EditorRequests &requests) {
    PollCook(doc, state, requests);
    if (!ProcessSource(doc, state))
        return false;
    return DrawWindow(doc, state);
}
bool TerrainV2Editor::ProcessSource(EditorDocument &doc, EditorPanelState &state) {
    if (!state.project || !state.assets)
        return false;
    if (projectKey != state.project->ProjectFile()) {
        if (dirty || Busy())
            return Active();
        paired.reset();
        projectKey = state.project->ProjectFile();

        activeProject = false;
        resetPending = true;
        ClearPreview();
        loaded = false;
        path.clear();
        DiscoverSources(state);
        if (!sources.empty()) {
            path = sources.front();
            activeProject = true;
        }
    }
    if (state.terrainCreateRequested) {
        if (dirty || PaletteDirty() || productsDirty || Busy() || gesture)
            state.status =
                "Save/update or discard current terrain edits before creating another source.";
        else {
            BeginCreation();
            state.terrainCreateRequested = false;
        }
    }
    if (!state.terrainEditAsset.empty()) {
        if (dirty || PaletteDirty() || productsDirty || Busy() || gesture)
            state.status =
                "Save/update or discard current terrain edits before opening another source.";
        else {
            const auto *asset = state.assets->Find(state.terrainEditAsset);
            DiscoverSources(state);
            auto found = sources.end();
            if (asset && asset->type == AssetType::Terrain)
                found = std::find_if(sources.begin(), sources.end(), [&](const auto &candidate) {
                    return fs::path(candidate)
                               .lexically_relative(state.project->RootDir())
                               .generic_string() == asset->source;
                });
            if (found == sources.end() && asset && asset->type == AssetType::Terrain) {
                const auto count =
                    std::count_if(sources.begin(), sources.end(), [&](const auto &candidate) {
                        return fs::path(candidate).stem() == fs::path(asset->path).stem();
                    });
                if (count == 1)
                    found =
                        std::find_if(sources.begin(), sources.end(), [&](const auto &candidate) {
                            return fs::path(candidate).stem() == fs::path(asset->path).stem();
                        });
            }
            if (found == sources.end())
                state.status = "This native terrain has no matching editable source under "
                               "Authoring. Keep the source files with your project.";
            else {
                path = *found;

                activeProject = true;
                ClearPreview();
                resetPending = true;
                loaded = false;
                if (Open(state))
                    SelectTerrainOwner(doc, meshId);
            }
            state.terrainEditAsset.clear();
        }
    }
    activeProject = true;
    frameState = &state;
    return true;
}
bool TerrainV2Editor::DrawWindow(EditorDocument &doc, EditorPanelState &state) {
    if (!state.showTerrain)
        return true;
    ImGui::SetNextWindowSize({480, 650}, ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Terrain - sculpt / paint", &state.showTerrain)) {
        ImGui::End();
        return true;
    }
    if (paired) {
        ImGui::TextWrapped("Connected terrain is open in the Inspector.");
        if (ImGui::Button("Show terrain") && Review(doc)) {
            state.showInspector = true;
            state.inspectorTask.clear();
            state.focusCommandWindow = "Inspector";
            state.showTerrain = false;
        }
        ImGui::BeginDisabled(Busy() || gesture);
        if (ImGui::Button(dirty ? "Discard terrain draft" : "Leave terrain")) ClosePair(state);
        ImGui::EndDisabled();
        ImGui::End();
        return true;
    }
    ImGui::TextUnformatted("Terrain V2 — landscape and caves");
    ImGui::TextWrapped("One source owns the landscape, painted materials and excavations. Save and "
                       "update publishes the editor preview and the playable source together.");
    ImGui::BeginDisabled(dirty || PaletteDirty() || productsDirty || Busy() || gesture ||
                         creation.Active());
    if (ImGui::Button("New landscape"))
        creation.Show();
    ImGui::SameLine();
    if (ImGui::Button("Refresh terrain sources"))
        DiscoverSources(state);
    if (!sources.empty() &&
        ImGui::BeginCombo("Source", fs::path(path).filename().string().c_str())) {
        for (const auto &candidate : sources)
            if (ImGui::Selectable(fs::path(candidate).filename().string().c_str(),
                                  candidate == path)) {
                path = candidate;
                ClearPreview();
                resetPending = true;
                loaded = false;
                if (Open(state))
                    SelectTerrainOwner(doc, meshId);
            }
        ImGui::EndCombo();
    }

    ImGui::EndDisabled();
    creation.Panel(doc, state);
    if (auto created = creation.TakeCreatedPath(); !created.empty()) {
        path = std::move(created);
        activeProject = true;
        ClearPreview();
        resetPending = true;
        loaded = false;
        DiscoverSources(state);
        Open(state);
    }
    if (creation.Active()) {
        ImGui::End();
        return true;
    }
    if (!loaded) {
        ImGui::TextWrapped("%s", path.c_str());
        if (ImGui::Button("Edit landscape") && Open(state)) {
            editing = true;
            FocusBrushScene(state);
            SelectTerrainOwner(doc, meshId);
        }
        if (!error.empty())
            ImGui::TextWrapped("%s", error.c_str());
        ImGui::End();
        return true;
    }
    auto *selected = doc.GetScene().Find(doc.Selected());
    const bool matching = selected && selected->render && selected->render->meshAsset == meshId;
    if (!matching && ImGui::Button("Select landscape")) {
        for (const auto &o : doc.GetScene().Objects())
            if (o.render && o.render->meshAsset == meshId) {
                doc.Select(o.id);
                break;
            }
    }
    ImGui::Text("%u x %u samples | %zu chunks", source.samplesX, source.samplesZ,
                previewData ? previewData->Chunks().size() : size_t(0));
    BrushControls(state);
    ImGui::End();
    return true;
}
void TerrainV2Editor::Prepare(Renderer &renderer, const EditorPanelState &state) {
    if (resetPending) {
        previewRenderer.Clear(renderer);
        if (weights.IsValid())
            renderer.DestroyTexture(weights);
        weights = {};
        resetPending = false;
    }
    if (task && state.importJobs->IsFinished(task->job)) {
        if (state.importJobs->StateOf(task->job) == JobState::Completed &&
            task->revision == revision) {
            previewRenderer.Publish(renderer, task->preview);
            previewData = task->preview;
            preview = previewData->Mesh();
            error.clear();
        } else
            error = state.importJobs->ErrorOf(task->job);
        const bool stale = task->revision != revision;
        state.importJobs->Forget(task->job);
        task.reset();
        if (stale)
            Queue(All(source), *frameState);
    }
    if (appearanceDirty && loaded) {
        TextureData image;
        image.width = int(source.samplesX);
        image.height = int(source.samplesZ);
        for (auto w : source.weights)
            for (unsigned k = 0; k < 4; ++k)
                image.pixels.push_back(uint8_t(std::lround(w[k] * 255)));
        if (weights.IsValid())
            renderer.DestroyTexture(weights);
        weights = renderer.CreateTexture(image);
        appearanceDirty = false;
    }
}
bool TerrainV2Editor::Dab(glm::vec3 point, EditorPanelState &state) {
    glm::vec3 samplePoint;
    if (!TerrainV2::SourcePoint(source, point, samplePoint, error))
        return false;
    std::vector<TerrainV2::ChunkKey> changed;
    if (strokeMode >= 5) {
        TerrainV2::Edit e;
        e.kind = strokeMode == 5 ? TerrainV2::Edit::Kind::Remove : TerrainV2::Edit::Kind::Add;
        e.point = samplePoint;
        e.radius = brush.radius;
        auto next = source;
        next.edits.push_back(e);
        if (!TerrainV2::Validate(next, error))
            return false;
        changed = TerrainV2::Affected(next, e);
        source = std::move(next);
    } else {
        brush.kind = TerrainV2::SurfaceBrush::Kind(strokeMode);
        auto applied = brush;
        if (source.chart)
            applied.height += float(source.chart->originHeight);
        if (!TerrainV2::ApplySurfaceBrush(source, samplePoint, applied, changed, error))
            return false;
        appearanceDirty |= strokeMode == 4;
    }
    dirty = true;
    productsDirty = true;
    ++revision;
    if (strokeMode != 4)
        Queue(changed, state); // Paint changes material samples, not triangles.
    lastDab = point;
    return true;
}
bool TerrainV2Editor::Stroke(const Scene &scene, SceneObjectId id, glm::vec3 origin,
                             glm::vec3 direction, bool pressed, bool down, bool cancel,
                             bool focused, std::string &status) {
    footprint.Clear();
    brushHint.reset();
    if (!activeProject || !loaded || !frameState)
        return false;
    if (cancel && gesture) {
        source = before;
        gesture = false;
        dirty = wasDirty;
        productsDirty = neededUpdate;
        ++revision;
        appearanceDirty = true;
        if (!Busy())
            Queue(All(source), *frameState);
        return true;
    }
    if ((!down || !focused) && gesture) {
        gesture = false;
        if (before.heights != source.heights || before.weights != source.weights ||
            before.edits.size() != source.edits.size()) {
            undo.push_back(std::move(before));
            redo.clear();
            TrimHistory();
        } else {
            dirty = wasDirty;
            productsDirty = neededUpdate;
            before = {};
        }
    }
    if (cancel && focused && editing) {
        editing = false;
        status = "Brush off. Select objects in Scene, or choose Sculpt or Paint to resume.";
        return true;
    }
    if (!editing || !focused)
        return false;
    if (paired && !PairValid(scene)) return false;
    auto *object = scene.Find(paired ? paired->tiles.front().id : id);
    if (!object || !object->render || object->render->meshAsset != meshId)
        return false;
    if (!previewData)
        return down;
    glm::vec3 hit;
    const auto inverse = glm::inverse(object->transform.rotation);
    const auto pivot = paired ? paired->centre : object->transform.position;
    if (!previewData->Pick(inverse * (origin - pivot), inverse * direction, hit))
        return gesture || down;
    brushHint = TerrainV2::Edit{TerrainV2::Edit::Kind::Remove, hit, brush.radius};
    const bool flat = gesture ? Flattening() : mode == 2 ||
                (mode == 0 && ImGui::GetCurrentContext() && ImGui::GetIO().KeyShift &&
                 !ImGui::GetIO().MouseDown[1] && frameState->sceneViewHovered);
    for (unsigned axis = 0; axis < 3; ++axis)
        for (unsigned i = 0; i < 48; ++i) {
            glm::vec3 p[2];
            for (unsigned j = 0; j < 2; ++j) {
                float a = (i + j) * 6.2831853f / 48;
                p[j] = hit;
                p[j][(axis + 1) % 3] += std::cos(a) * brush.radius;
                p[j][(axis + 2) % 3] += std::sin(a) * brush.radius;
                p[j] = pivot + object->transform.rotation * p[j];
            }
            footprint.Line(p[0], p[1], flat ? glm::vec3(1,.78f,.25f) : glm::vec3(.2f,.95f,.8f));
        }
    if (!down || Busy())
        return down;
    if (pressed) {
        before = source;
        wasDirty = dirty;
        neededUpdate = productsDirty;
        // Latch at the first accepted dab. Camera navigation never starts a stroke.
        strokeMode = mode == 0 && ImGui::GetCurrentContext() && ImGui::GetIO().KeyShift ? 2 : mode;
        gesture = true;
        glm::vec3 chartHit;
        if (!TerrainV2::SourcePoint(source, hit, chartHit, error))
            return down;
        brush.height = chartHit.y - (source.chart ? float(source.chart->originHeight) : 0.f);
        Dab(hit, *frameState);
    } else if (gesture && glm::length(hit - lastDab) > brush.radius * .2f)
        Dab(hit, *frameState);
    if (!error.empty())
        status = error;
    return down;
}
void TerrainV2Editor::HidePair(Scene &frame) {
    drawingPair = preview && PairValid(frame);
    if (!drawingPair) return;
    for (const auto &tile : paired->tiles) frame.Find(tile.id)->renderVisible = false;
}
void TerrainV2Editor::Draw(Renderer &renderer, const Scene &scene, ResourceManager &resources) {
    if (!loaded || !preview)
        return;
    std::array<TextureHandle, 4> layers;
    for (unsigned i = 0; i < 4; ++i)
        if (!source.layerTextures[i].empty()) {
            resources.RequestTexture(source.layerTextures[i]);
            layers[i] = resources.TryGetTexture(source.layerTextures[i]);
        }
    TextureHandle normal;
    if (!source.materialDetail.normalTexture.empty()) {
        resources.RequestTexture(source.materialDetail.normalTexture);
        normal = resources.TryGetTexture(source.materialDetail.normalTexture);
    }
    for (auto &object : scene.Objects())
        if ((paired ? drawingPair && object.id == paired->tiles.front().id : object.renderVisible) &&
            object.render && object.render->visible && object.render->meshAsset == meshId &&
            (!renderer.IsShadowPass() || object.render->castShadows)) {
            const auto pivot = paired ? paired->centre : object.transform.position;
            renderer.SetRenderLayer(object.renderLayer);
            renderer.SetMaterialBindings(BuildRenderMaterialBindings(&resources, *object.render));
            auto frame = glm::inverse(glm::translate(glm::mat4(1), pivot) *
                                      glm::mat4_cast(object.transform.rotation));
            if (object.landscape && object.landscape->planet)
                if (auto *parent=scene.Find(object.landscape->planet);
                    parent && parent->planet && HasPlanetTextures(*parent->planet))
                    frame = PlanetMaterialFrame(*parent->planet,scene.Settings().worldOrigin);
            renderer.BeginTerrainMaterial(weights,layers,source.layerColours,frame,source.materialDetail,normal);
            previewRenderer.Draw(renderer, pivot, object.transform.rotation,
                                 object.render->color, brushHint);
            renderer.EndTerrainMaterial();
        }
}
bool TerrainV2Editor::Guard(EditorPanelState &state) {
    if (Pending()) {
        if (!state.showInspector || !ImGui::GetCurrentContext() || inspectorFrame != ImGui::GetFrameCount())
            state.showTerrain = true;
        error = paired ? "Apply terrain or discard the brush draft before continuing." :
                         "Save and update terrain, or discard the source edits, before Play or closing.";
        state.status = error;
        return false;
    }
    return true;
}
void TerrainV2Editor::Shutdown(Renderer &renderer, JobSystem *jobs) {
    creation.Shutdown(jobs);
    for (auto h : {task ? task->job : JobHandle{}, cook ? cook->job : JobHandle{}})
        if (h.IsValid() && jobs) {
            jobs->Cancel(h);
            jobs->Wait(h);
            jobs->Forget(h);
        }
    task.reset();
    cook.reset();
    previewRenderer.Clear(renderer);
    if (weights.IsValid())
        renderer.DestroyTexture(weights);
    weights = {};
    ClearPreview();
}

void TerrainV2Editor::DispatchHistory(EditorPanelState &state) {
    auto &session = state.session;
    if (session.active != EditorToolSession::Brush) return;
    session.world = History();
    if (session.Take(session.world, false)) Undo(state);
    else if (session.Take(session.world, true)) Redo(state);
    session.world = History();
}

void TerrainV2Editor::Undo(EditorPanelState &state) {
    if (undo.empty() || Busy()) return;

        redo.push_back(source);
        source = std::move(undo.back());
        ReadPalette();
        undo.pop_back();
        productsDirty = dirty = !paired || PairChanged();
        ++revision;
        appearanceDirty = true;
        Queue(All(source), state);
        TrimHistory();
    }

void TerrainV2Editor::Redo(EditorPanelState &state) {
    if (redo.empty() || Busy()) return;

        undo.push_back(source);
        source = std::move(redo.back());
        ReadPalette();
        redo.pop_back();
        productsDirty = dirty = !paired || PairChanged();
        ++revision;
        appearanceDirty = true;
        Queue(All(source), state);
        TrimHistory();
    }

void TerrainV2Editor::PollCook(EditorDocument &doc, EditorPanelState &state, EditorRequests &requests) {
    neighbourPreview.Clear();
    creation.Poll(doc, state, requests);
    if (cook && state.importJobs->IsFinished(cook->job)) {
        if (state.importJobs->StateOf(cook->job) != JobState::Completed)
            error = state.importJobs->ErrorOf(cook->job);
        else {
            requests.rescanAssets = true;
            error.clear();
            productsDirty = false;
        }
        state.importJobs->Forget(cook->job);
        cook.reset();
    }
}

void TerrainV2Editor::Inspector(EditorContext &context, const SceneObject &object) {
    auto &doc = context.document;
    auto &state = context.panels;
    auto matches = [&] { return projectKey == state.project->ProjectFile() && Matches(doc); };
    if (!state.project || !object.landscape || !object.render || !state.importJobs)
        return;
    ImGui::PushID("Landscape tools");
    const auto *other = LandscapeScope::Partner(doc, object.id);
    ScopeControls(context, object, other);
    if (paired && !matches() && !Pending()) ClosePair(state);
    if (paired && !PairValid(doc.GetScene())) {
        ImGui::TextWrapped("The original terrain is no longer available. Undo the scene change or discard this draft.");
        ImGui::BeginDisabled(Busy() || gesture);
        if (ImGui::Button("Discard terrain draft")) ClosePair(state);
        ImGui::EndDisabled();
        ImGui::PopID();
        return;
    }
    ImGui::BeginDisabled(Busy() || gesture || creation.Active() || (!matches() && Pending()));
    auto *storage = ImGui::GetStateStorage();
    const auto materialsId = ImGui::GetID("Edit materials");
    const bool palette = matches() && !editing && storage->GetBool(materialsId);
    const float gap = ImGui::GetStyle().ItemSpacing.x;
    const float available = ImGui::GetContentRegionAvail().x;
    const float wide = ImGui::CalcTextSize("Materials").x + 2 * ImGui::GetStyle().FramePadding.x;
    const bool row = other || available >= wide + 2 * (gap + ImGui::CalcTextSize("Sculpt").x + 2 * ImGui::GetStyle().FramePadding.x);
    const float shortWidth = row && !other ? (available - wide - gap * 2) * .5f : (available - gap) * .5f;
    const auto tab = [](const char *label, bool active, float width) {
        return active ? EditorDesign::HighlightButton(label, {width, 0}) : ImGui::Button(label, {width, 0});
    };
    const bool sculpt = tab("Sculpt", matches() && editing && mode != 4, shortWidth);
    ImGui::SameLine();
    const bool paint = tab("Paint", matches() && editing && mode == 4, shortWidth);
    if (row && !other) ImGui::SameLine();
    ImGui::BeginDisabled(paired && Pending());
    const bool materials = !other && tab("Materials", palette, -1);
    ImGui::EndDisabled();
    ImGui::EndDisabled();
    const bool connected = !other && LandscapeScope::Tile(&object) &&
        std::any_of(doc.GetScene().Objects().begin(), doc.GetScene().Objects().end(),
                    [&](const auto &o) { return LandscapeScope::Edge(object,o) != nullptr; });
    const auto localId = ImGui::GetID(("Single terrain" + std::to_string(object.id)).c_str());
    bool local = storage->GetBool(localId);
    if (connected && !Pending() && !editing) {
        if (!local) ImGui::TextDisabled("Brush spans matching tiles");
        if (ImGui::Checkbox("Single tile (caves / rock)", &local)) storage->SetBool(localId, local);
        ImGui::SetItemTooltip("Local edits can separate shared edges. Leave off to sculpt or paint across tiles.");
    }
    const bool across = other || (connected && !local && !materials);
    if (sculpt || paint || materials) {
        if (matches() && paired && !across && !Pending()) ClosePair(state);
        if (across && !paired && !Pending()) {
            if (!ProcessSource(doc, state) || !OpenPair(context, object, other)) {
                ImGui::TextWrapped("%s", error.c_str());
                ImGui::PopID();
                return;
            }
        } else if (!matches() && !across) {
            state.terrainEditAsset = object.landscape->asset;
            ProcessSource(doc, state);
            state.terrainEditAsset.clear();
        }
        if (matches()) {
            mode = paint ? 4 : 0;
            editing = !materials;
            state.showTerrain = state.showWorldBuilding = false;
            if (editing) FocusBrushScene(state);
            storage->SetBool(materialsId, materials);
            if (materials) state.session.active = EditorToolSession::Select;
        }
    }
    if (!matches() && !error.empty())
        ImGui::TextWrapped("%s", error.c_str());
    if (matches()) {
        inspectorFrame = ImGui::GetFrameCount();
        BrushControls(state, true, !other && storage->GetBool(materialsId) && !editing, &context);
    }
    if (!other && creation.NeighbourControls(doc, state, object, Pending() || state.session.roadDirty ||
                                    state.session.waterDirty || doc.EditInProgress(), neighbourPreview)) {
        editing = false;
        storage->SetBool(materialsId, false);
        state.session.active = EditorToolSession::Select;
    }
    ImGui::PopID();
}

void TerrainV2Editor::BrushControls(EditorPanelState &state, bool inInspector, bool materials, EditorContext *context) {
    ImGui::Separator();
    if (!inInspector && ImGui::Checkbox("Brush in scene view", &editing) && editing)
        FocusBrushScene(state);
    ImGui::BeginDisabled(Busy() || gesture);
    if (!inInspector || editing) {
        ImGui::PushItemWidth(ImGui::GetContentRegionAvail().x * .56f);
        const char *modes[] = {"Raise", "Lower", "Flatten", "Smooth", "Paint", "Excavate", "Add rock"};
        if (ImGui::Combo(InspectorFieldLabel("Tool", nullptr, 7.f), &mode, modes, paired ? 5 : 7)) {
            editing = true;
            FocusBrushScene(state);
        }
        if (editing) state.session.brushLabel = modes[mode];
        if (editing && mode == 0) {
            const auto &io = ImGui::GetIO();
            const bool preview = !gesture && state.sceneViewHovered && io.KeyShift &&
                                 !io.MouseDown[1] && !io.MouseDown[2] && !io.WantTextInput;
            if (Flattening() || preview) state.session.brushLabel = "Flatten";
            ImGui::TextWrapped("%s", Flattening() || preview ? "Flatten to the first contact height" :
                                "Drag to raise. Shift + drag flattens.");
        } else if (mode == 2)
            ImGui::TextWrapped("Flatten to the height where you start each stroke.");
        const float maximumRadius = mode >= 5 ? 64.f : 128.f;
        if (source.spacing <= maximumRadius) {
            brush.radius = std::clamp(brush.radius, source.spacing, maximumRadius);
            ImGui::SliderFloat(InspectorFieldLabel("Radius (m)", nullptr, 7.f), &brush.radius, source.spacing, maximumRadius, "%.2f");
        } else
            ImGui::TextWrapped("This source is too coarse for excavation; use a local detailed "
                               "landscape patch with spacing of 64 metres or less.");
        ImGui::SliderFloat(InspectorFieldLabel("Strength", nullptr, 7.f), &brush.strength, .01f, 1);
        if (!inInspector) PalettePanel(state);
        if (mode == 4) {
            std::array<std::string, 4> names;
            for (unsigned i = 0; i < 4; ++i) {
                auto *a = state.assets->Find(source.layerTextures[i]);
                names[i] = a ? fs::path(a->path).stem().string() : "Material " + std::to_string(i + 1);
            }
            if (InspectorFieldLabel field("Paint material"); ImGui::BeginCombo(field, names[brush.layer].c_str())) {
                for (unsigned i = 0; i < 4; ++i) {
                    ImGui::PushID(int(i));
                    const auto c = source.layerColours[i];
                    ImGui::ColorButton("Colour", {c.r, c.g, c.b, 1});
                    ImGui::SameLine();
                    if (ImGui::Selectable(names[i].c_str(), brush.layer == i))
                        brush.layer = i;
                    ImGui::PopID();
                }
                ImGui::EndCombo();
            }
        }
        ImGui::PopItemWidth();
        ImGui::TextDisabled("Esc stops the brush");
    }
    if (paired)
        ImGui::TextWrapped("%zu connected tiles. %s", paired->tiles.size(),
                           dirty ? "Apply, then save the scene." : "Brush across shared edges.");
    else ImGui::TextWrapped("%s",
        cook ? "Updating playable terrain..." :
        PaletteDirty() ? "Material changes waiting to be applied." :
        dirty ? "Terrain draft. Save and update before Play." :
        productsDirty ? "Saved. Update before Play." : "Terrain up to date.");
    // The command strip owns active brush undo. An inactive terrain document
    // keeps its own history when the user returns after a different task.
    if (!inInspector || state.session.active != EditorToolSession::Brush) {
        const auto target = History();
        if (state.session.active == EditorToolSession::Brush) {
            auto &session = state.session;
            auto request = [&](bool next) {
                ImGui::BeginDisabled(session.text || !(next ? target.redo : target.undo));
                if (ImGui::Button(next ? "Redo terrain" : "Undo terrain")) {
                    session.pending = target;
                    session.forward = next;
                    session.requested = true;
                    DispatchHistory(state);
                }
                ImGui::EndDisabled();
            };
            request(false);
            if (ImGui::GetContentRegionAvail().x > 2 * ImGui::CalcTextSize("Redo terrain").x + 40) ImGui::SameLine();
            request(true);
        } else {
            // The terrain document is still editable after leaving the brush.
            EditorLocalHistory local(state, "terrain", path, target.revision, target.undo, target.redo);
            if (local.Button("Undo terrain")) Undo(state);
            if (ImGui::GetContentRegionAvail().x > 2 * ImGui::CalcTextSize("Redo terrain").x + 40) ImGui::SameLine();
            if (local.Button("Redo terrain", true)) Redo(state);
        }
    }
    const auto width = ImGui::GetContentRegionAvail().x;
    const char *save = paired ? "Apply terrain" : inInspector ? "Save & update" : "Save and update playable terrain";
    const bool pair = ImGui::CalcTextSize(save).x + ImGui::CalcTextSize("Discard").x +
                      ImGui::GetStyle().FramePadding.x * 4 + ImGui::GetStyle().ItemSpacing.x <= width;
    const float reserve = ImGui::CalcTextSize("Discard").x + ImGui::GetStyle().FramePadding.x * 2;
    if (paired) {
        ImGui::BeginDisabled(!dirty || !context);
        const bool apply = EditorDesign::HighlightButton(save, {pair ? width - reserve - ImGui::GetStyle().ItemSpacing.x : -1, 0});
        ImGui::EndDisabled();
        if (pair) ImGui::SameLine();
        const bool discard = ImGui::Button("Discard", {pair ? reserve : -1, 0});
        if (discard || (apply && context && PublishPair(*context))) ClosePair(state);
        ImGui::EndDisabled();
        if (!error.empty()) ImGui::TextWrapped("%s", error.c_str());
        return;
    }
    if (EditorDesign::HighlightButton(save, {pair ? width - reserve - ImGui::GetStyle().ItemSpacing.x : -1, 0})) {
        ApplyPalette();
        const auto bytes = TerrainV2::Serialize(source);
        const auto journal = fs::path(path).parent_path().string();
        const std::vector<AuthoringOutput> outputs{{path, bytes, disk, true}};
        if (ValidateTerrainWritePath(path, error) &&
            PublishAuthoringOutputs(journal, outputs, error)) {
            disk = bytes;
            dirty = false;
            const auto *asset = state.assets->Find(meshId);
            if (asset) {
                auto work = std::make_shared<Cook>();
                const auto sourcePath = path, output = asset->path;
                work->job = state.importJobs->Submit(
                    [work, sourcePath, output](JobContext &context) {
                        std::string a = "terrain", b = "v2-native",
                                    c = sourcePath, d = output;
                        char *argv[] = {a.data(), b.data(), c.data(), d.data()};
                        if (TerrainV2AuthorCommand(4, argv) != 0) {
                            work->error =
                                "Terrain cook failed; see the console. Saved source retained.";
                            context.SetError(work->error);
                        }
                    },
                    JobPriority::Normal, "Terrain V2 publish authoring products");
                cook = std::move(work);
            }
        }
    }
    ImGui::SetItemTooltip("Save the landscape source and rebuild the playable mesh and collision.");
    if (pair) ImGui::SameLine();
    if (ImGui::Button("Discard", {pair ? reserve : -1, 0})) Open(state);
    ImGui::SetItemTooltip("Reload this landscape from disk. Scene edits are separate.");
    if (materials) PalettePanel(state, true);
    ImGui::EndDisabled();
    if (Busy())
        ImGui::TextWrapped("Preparing changed chunks in the background…");
    if (!error.empty())
        ImGui::TextWrapped("%s", error.c_str());
}
