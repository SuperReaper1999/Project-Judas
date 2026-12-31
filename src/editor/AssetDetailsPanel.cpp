#include "EditorLocalHistory.h"
#include "InspectorFieldLabel.h"
#include "UIAssetEditor.h"
#include "Prefab.h"
#include "ComponentEditors.h"
#include "EditorPanelWidgets.h"
#include "EditorPanels.h"
#include "EditorWidgets.h"
#include "EditorWorkspace.h"
#include "Project.h"
#include "RuntimeWorld.h"
#include "imgui.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <glm/gtc/quaternion.hpp>
#include <set>
#include <sstream>
#include <stdexcept>

using namespace EditorPanelWidgets;
#include "../../third_party/nlohmann/json.hpp"
#include "../AssetCook.h"
#include "AssetBrowserPanel.h"
#include "AssetCookPanelTask.h"
#include "CollisionAsset.h"
#include "ContentReferences.h"
#include "EditorAssetActions.h"
#include "EditorScriptWorkflow.h"
#include "Environment.h"
#include "ModelCook.h"
#include "NamedAuthoring.h"
#include "PlatformServices.h"
#include "PoseComposition.h"
#include "SceneFingerprint.h"
#include "SpriteSheetEditor.h"

namespace {
bool ReadCatalogDraft(const AssetRecord &record, EditorCatalogDraft &draft) {
    // Read one byte beyond the parser limit. Never offer a truncated prefix as
    // an editable draft, including sources containing an embedded NUL.
    std::error_code ec;
    if (record.missing || !std::filesystem::is_regular_file(record.path, ec)) {
        draft.error = "Catalog source is missing or unavailable.";
        return false;
    }
    std::vector<char> bytes(2 * 1024 * 1024 + 1);
    std::ifstream input(record.path, std::ios::binary);
    input.read(bytes.data(), std::streamsize(bytes.size()));
    const auto count = input.gcount();
    if (!input.eof() || input.bad() || std::memchr(bytes.data(), 0, count)) {
        draft.error = "Cannot read the complete catalog (2 MiB maximum, no embedded NUL).";
        return false;
    }
    std::string meta;
    if (!record.readOnly && !SceneFingerprintSha256File(record.path + kAssetMetaExtension, meta, draft.error))
        return false;
    draft.metadataHash = std::move(meta);
    draft.sourceHash = SceneFingerprintSha256({bytes.data(), size_t(count)});
    draft.buffer = std::move(bytes);
    draft.error.clear();
    return true;
}

bool PublishCatalog(const AssetRecord &record, EditorCatalogDraft &draft) {
    auto &error = draft.error;
    if (record.missing || record.readOnly || draft.buffer.empty() || record.id != draft.id ||
        record.path != draft.path) {
        error = "Catalog is unavailable or read-only.";
        return false;
    }
    Catalog parsed;
    const std::string text(draft.buffer.data());
    if (!ParseCatalog(text, parsed, error)) return false;
    namespace fs = std::filesystem;
    std::string stage;
    try {
        stage = CreateImportStagingFile(record.path);
        std::ofstream file(stage, std::ios::binary);
        file.write(text.data(), std::streamsize(text.size()));
        file.close();
        if (!file) throw std::runtime_error("Cannot stage the complete catalog.");
        // A rescan or preview refresh is not permission to replace new bytes.
        const auto sidecar = record.path + kAssetMetaExtension;
        std::string source, meta, id, provenance;
        AssetType type;
        if (!fs::is_regular_file(fs::symlink_status(record.path)) ||
            !fs::is_regular_file(fs::symlink_status(sidecar)) ||
            !AssetDatabase::ReadMeta(sidecar, id, type, provenance, error) ||
            id != record.id || type != AssetType::Catalog || provenance != record.source ||
            !SceneFingerprintSha256File(sidecar, meta, error) || meta != draft.metadataHash ||
            !SceneFingerprintSha256File(record.path, source, error) || source != draft.sourceHash)
            throw std::runtime_error("Catalog or metadata changed. Draft retained. Reload before saving.");
        ReplaceStagedFile(stage, record.path);
    } catch (const std::exception &e) {
        std::error_code ignored;
        if (!stage.empty()) fs::remove(stage, ignored);
        error = e.what();
        return false;
    }
    draft.sourceHash = SceneFingerprintSha256(text);
    error.clear();
    return true;
}
} // namespace

void DrawAssetDetails(EditorDocument &doc, EditorPanelState &state, EditorRequests &requests,
                      const AssetDatabase &db) {
    ImGui::BeginChild("assetDetails", {0, 0});
    if (state.browserSelection.empty())
        ImGui::TextWrapped("Select an asset to inspect its source, dependencies and editing actions.");
    if (!state.browserSelection.empty()) {
        if (const AssetRecord *record = db.Find(state.browserSelection)) {
            ImGui::Separator();
            ImGui::TextWrapped("Selected: %s", record->relativePath.c_str());
            ImGui::BeginDisabled(record->missing);
            if (ImGui::Button("Open file"))
                requests.openExternalPath = record->path;
            ImGui::EndDisabled();
            ToolbarHint("Open this file with your desktop's associated application");
            ImGui::SameLine();
            if (ImGui::Button("Copy path"))
                ImGui::SetClipboardText(record->path.c_str());
            ImGui::TextWrapped("Provenance: %s",
                               record->source.empty() ? "project-owned" : record->source.c_str());
            if ((record->type == AssetType::Mesh || record->type == AssetType::Texture) &&
                ImGui::TreeNode("Cook / LOD / residency")) {
                static int maxSize = 2048, levels = 4, semantic = 0;
                static float error = .1f, pixels = .5f;
                static bool lossless = false;
                auto ext = std::filesystem::path(record->path).extension();
                bool cooked = ext == ".judasmesh" || ext == ".judastex";
                static std::string recipeSelection;
                if (recipeSelection != record->id) {
                    recipeSelection = record->id;
                    if (cooked)
                        try {
                            std::ifstream f(record->path + ".judascook");
                            nlohmann::json j;
                            f >> j;
                            maxSize = j.at("textureMax");
                            levels = j.at("levels");
                            semantic = j.at("semantic");
                            error = j.at("error");
                            pixels = j.at("pixels");
                            lossless = j.at("textureMode").get<unsigned>() != 0;
                        } catch (...) {
                        }
                }
                ImGui::TextWrapped(
                    "Cooked resources are separate assets. Source files and existing scene references "
                    "remain intact. Drag the cooked asset onto a normal mesh/texture field.");
                if (record->type == AssetType::Texture) {
                    ImGui::InputInt("Maximum dimension", &maxSize);
                    ImGui::Combo("Texture role", &semantic, "sRGB colour\0Linear data\0Tangent normal\0");
                    ImGui::Checkbox("Lossless RGBA (no BC)", &lossless);
                } else {
                    ImGui::SliderInt("LOD levels", &levels, 1, 8);
                    ImGui::DragFloat("Maximum object-space error", &error, .005f, 0, 10);
                    ImGui::DragFloat("Screen error pixels", &pixels, .1f, 0, 32);
                }
                ImGui::BeginDisabled(record->missing || record->readOnly || state.mode != EditorMode::Edit ||
                                     bool(state.assetCookTask) || !state.importJobs);
                if (ImGui::Button(cooked ? "Recook recorded source" : "Cook optimized copy")) {
                    auto task = std::make_shared<AssetCookPanelTask>();
                    task->root = state.project->RootDir();
                    task->source = record->path;
                    if (cooked) {
                        try {
                            std::ifstream f(record->path + ".judascook");
                            nlohmann::json j;
                            f >> j;
                            task->source = (std::filesystem::path(record->path).parent_path() /
                                            j.at("source").get<std::string>())
                                               .lexically_normal()
                                               .string();
                            task->destination = record->path;
                        } catch (...) {
                            state.status = "No authoring cook recipe; use the original source asset";
                        }
                    } else {
                        auto path = std::filesystem::path(record->path);
                        task->destination = (path.parent_path() /
                                             (path.stem().string() + ".packed" +
                                              (record->type == AssetType::Mesh ? ".judasmesh" : ".judastex")))
                                                .string();
                    }
                    if (!task->destination.empty()) {
                        AssetCookSettings settings;
                        settings.maxTextureSize = unsigned(std::max(1, maxSize));
                        settings.lodLevels = unsigned(levels);
                        settings.lodMaxError = error;
                        settings.lodPixels = pixels;
                        settings.textureSemantic = unsigned(semantic);
                        settings.textureMode = lossless ? 1 : 0;
                        task->job = state.importJobs->Submit(
                            [task, settings](JobContext &context) {
                                if (!context.CancelRequested())
                                    PrepareAssetCook(task->source, task->destination, settings, task->bytes,
                                                     task->recipe, task->error);
                                else
                                    task->error = "Cook cancelled";
                                task->ready.store(true, std::memory_order_release);
                            },
                            JobPriority::Normal, "Asset pipeline cook");
                        if (task->job.IsValid())
                            state.assetCookTask = task;
                        else
                            state.status = "Cook worker unavailable";
                    }
                }
                ImGui::EndDisabled();
                if (state.assetCookTask)
                    ImGui::TextDisabled("Cooking on a worker; publication waits for Edit mode.");
                if (cooked && ImGui::Button("Verify cook source/generation")) {
                    std::string reason;
                    bool fresh = CookedAssetFresh(record->path, reason);
                    state.status =
                        fresh ? "Cook generation current (or runtime-only asset without authoring recipe)"
                              : reason;
                }
                ImGui::TreePop();
            }

            static uint64_t usersGeneration = ~uint64_t(0);
            static std::string usersAsset;
            static std::vector<SceneObjectId> users;
            if (usersGeneration != doc.Generation() || usersAsset != record->id) {
                users.clear();
                usersGeneration = doc.Generation();
                usersAsset = record->id;
                for (auto &o : doc.GetScene().Objects())
                    for (auto &[key, value] : ObjectProperties(o))
                        if (value.find(record->id) != std::string::npos) {
                            users.push_back(o.id);
                            break;
                        }
            }
            if (ImGui::TreeNode("Current scene users")) {
                for (auto id : users)
                    if (auto *user = doc.GetScene().Find(id))
                        if (ImGui::Selectable((user->name + " ##asset-user" + std::to_string(id)).c_str()))
                            doc.Select(id);
                ImGui::TreePop();
            }
            if (ImGui::TreeNode("Asset dependencies")) {
                static std::string dependencyKey, dependencyError;
                static std::set<AssetId> dependencies;
                auto key = record->id + record->path;
                if (dependencyKey != key) {
                    dependencyKey = key;
                    DirectAssetDependencies(*record, dependencies, dependencyError);
                }
                if (ImGui::SmallButton("Refresh dependency source"))
                    DirectAssetDependencies(*record, dependencies, dependencyError);
                for (auto &id : dependencies) {
                    auto *target = db.Find(id);
                    ImGui::TextWrapped("%s / %s", id.c_str(),
                                       target ? target->relativePath.c_str() : "MISSING");
                }
                if (!dependencyError.empty())
                    ImGui::TextWrapped("%s", dependencyError.c_str());
                ImGui::TextWrapped("Typed prefab/UI/material/model/collision references. Dynamic script "
                                   "IDs use the registered-asset export policy.");
                ImGui::TreePop();
            }
            if (record->type == AssetType::Mesh && state.resources) {
                if (state.revealModelStructure)
                    state.resources->RequestMesh(record->id);
                if (auto model = state.resources->TryGetSkeletal(record->id)) {
                    const bool reveal = state.revealModelStructure;
                    if (reveal) ImGui::SetNextItemOpen(true);
                    const bool open = ImGui::TreeNode("Shared skeleton");
                    if (reveal) {
                        ImGui::SetScrollHereY(.1f);
                        state.revealModelStructure = false;
                    }
                    if (open) {
                        ImGui::Text("%zu model nodes / joints  |  %zu animation clips",
                                    model->skeleton.names.size(), model->clips.size());
                        ImGui::TextWrapped("Read-only model structure. These joints live inside the model; "
                                           "they are not separate scene objects or parenting targets.");
                        for (const int node : model->skeleton.order) {
                            const auto i = std::size_t(node);
                            unsigned depth = 0;
                            auto parent = model->skeleton.parents[i];
                            while (parent >= 0 && std::size_t(parent) < model->skeleton.parents.size() &&
                                   depth < model->skeleton.parents.size()) {
                                ++depth;
                                parent = model->skeleton.parents[std::size_t(parent)];
                            }
                            const float indent = std::min(float(depth) * 10.f,
                                std::max(0.f, ImGui::GetContentRegionAvail().x - 120.f));
                            if (indent > 0) ImGui::Indent(indent);
                            ImGui::TextUnformatted(model->skeleton.names[i].c_str());
                            if (indent > 0) ImGui::Unindent(indent);
                        }
                        ImGui::TreePop();
                    }
                } else if (state.revealModelStructure) {
                    const auto status = state.resources->StateOf(record->id);
                    if (status == ResourceState::Failed) {
                        ImGui::TextWrapped("Model structure could not be loaded: %s",
                                           state.resources->ErrorOf(record->id).c_str());
                        state.revealModelStructure = false;
                    } else if (status == ResourceState::Ready) {
                        ImGui::TextWrapped("This is a static mesh. It has no skeleton to inspect.");
                        state.revealModelStructure = false;
                    } else {
                        ImGui::TextWrapped("Model structure is loading. Keep this asset selected to inspect it.");
                    }
                }
            }

            if (record->type == AssetType::Collision && state.mode == EditorMode::Edit) {
                CollisionAsset asset;
                std::string error;
                if (LoadCollisionAsset(record->path, asset, error)) {
                    ImGui::Text("Physical %s: %zu vertices / %zu faces",
                                asset.convex ? "hull" : "triangle surface", asset.vertices.size(),
                                asset.faces.size());
                    auto source = db.Find(asset.sourceAsset);
                    bool stale =
                        !source || source->missing || CollisionAssetStale(asset, source->path, error);
                    ImGui::TextWrapped("%s", stale ? error.c_str() : "Source/settings fingerprint current");
                    if (ImGui::Button("Rebake saved source/settings") && source) {
                        CollisionCookSettings settings;
                        settings.convex = asset.convex;
                        settings.twoSided = asset.twoSided;
                        settings.primitive = asset.selectedPrimitive;
                        settings.transform = asset.sourceTransform;
                        ModelCollisionCleanup cleanup;
                        ModelCollisionCleanupReport cleanupReport;
                        CollisionDiagnostic diagnostic;
                        if (ReadModelCollisionCleanup(record->path, cleanup, error) &&
                            CookImportedCollisionFile(source->path, source->id, settings, cleanup,
                                                      record->path, asset, cleanupReport, diagnostic,
                                                      error)) {
                            if (state.resources)
                                state.resources->Invalidate(record->id);
                            state.status = "Rebaked physical collider";
                        } else
                            state.status = error;
                    }
                    for (auto &warning : asset.warnings)
                        ImGui::TextWrapped("%s", warning.c_str());
                } else
                    ImGui::TextWrapped("%s", error.c_str());
            }
            if (record->type == AssetType::Material && state.mode == EditorMode::Edit) {
                if (!state.assetBrowser) state.assetBrowser = std::make_shared<EditorAssetBrowserState>();
                auto &browser = *state.assetBrowser;
                browser.BindLibrary(db.AssetsDir());
                auto [entry, fresh] = browser.drafts.try_emplace(record->id);
                auto &edit = entry->second;
                if (fresh) edit.Load(*record);
                EditorLocalHistory materialHistory(state, "material", record->id, edit.revision,
                                                   !edit.undo.empty(), !edit.redo.empty());
                auto &draft = edit.value;
                ImGui::PushID(record->id.c_str());
                if (edit.Dirty())
                    ImGui::TextWrapped("Unsaved shared draft. Kept while browsing this project. Save before closing.");
                ImGui::BeginDisabled(edit.saved.empty() || record->readOnly || record->missing);
                if (materialHistory.Button("Undo draft")) edit.Navigate(false);
                if (ImGui::GetContentRegionAvail().x > 200) ImGui::SameLine();
                if (materialHistory.Button("Redo draft", true)) edit.Navigate(true);
                const auto before = SerializeMaterial(draft);
                if (ImGui::CollapsingHeader("Edit SHARED material source", ImGuiTreeNodeFlags_DefaultOpen)) {
                    int model = int(draft.model), alpha = int(draft.alpha);
                    const char *models[] = {"Legacy", "PBR metallic / roughness", "Unlit"};
                    const char *modes[] = {"Opaque", "Alpha cutout", "Alpha blend"};
                    if (ImGui::Combo("Model", &model, models, 3))
                        draft.model = MaterialModel(model);
                    if (ImGui::Combo("Alpha mode", &alpha, modes, 3))
                        draft.alpha = MaterialAlpha(alpha);
                    ImGui::ColorEdit4("Base colour factor (linear)", &draft.baseColor.x);
                    ImGui::SliderFloat("Metallic", &draft.metallic, 0, 1);
                    ImGui::SliderFloat("Roughness", &draft.roughness, 0, 1);
                    if (draft.model == MaterialModel::PBR && ImGui::TreeNode("Wet surface")) {
                        auto response = [](const char *name, float &factor) {
                            ImGui::SliderFloat(InspectorFieldLabel(name), &factor, 0, 1, "%.2f",
                                               ImGuiSliderFlags_AlwaysClamp);
                        };
                        response("Wetness (0 dry, 1 soaked)", draft.wetness);
                        response("Darken colour", draft.wetDarkening);
                        response("Reduce roughness", draft.wetSmoothing);
                        ImGui::TextWrapped("At full wetness, 0.50 halves the dry value. Darken porous "
                                           "surfaces or smooth sealed ones. Grip stays unchanged.");
                        auto preview = MaterialSettings(draft);
                        ResolveMaterialWetness(preview);
                        ImGui::ColorButton("Wet colour factor", {preview.baseColor.x, preview.baseColor.y,
                                           preview.baseColor.z, preview.baseColor.w});
                        ImGui::SameLine();
                        ImGui::Text("Roughness %.3f", preview.roughness);
                        ImGui::TreePop();
                    }
                    ImGui::ColorEdit3("Emission (linear)", &draft.emissive.x);
                    ImGui::DragFloat("Emission intensity", &draft.emissiveIntensity, .05f, 0, 100000);
                    ImGui::SliderFloat("Normal strength", &draft.normalStrength, 0, 8);
                    ImGui::SliderFloat("Occlusion strength", &draft.occlusionStrength, 0, 1);
                    ImGui::SliderFloat("Alpha cutoff", &draft.alphaCutoff, 0, 1);
                    ImGui::Checkbox("Double sided", &draft.doubleSided);
                    ImGui::Checkbox("Flip texture V", &draft.flipV);
                    ImGui::DragFloat2("UV tiling", &draft.uvScale.x, .01f);
                    ImGui::DragFloat2("UV offset", &draft.uvOffset.x, .01f);
                    const char *labels[] = {"Base colour sRGB", "Metallic B / roughness G linear",
                                            "Normal linear", "Occlusion R linear", "Emission sRGB", "Height R linear"};
                    int relief=int(draft.relief);
                    if(ImGui::Combo("Height mode",&relief,"Off\0Parallax occlusion\0GPU displacement\0"))
                        draft.relief=MaterialDefinition::Relief(relief);
                    ImGui::SliderFloat("Height scale",&draft.heightScale,0.f,1.f,"%.4f");
                    for (size_t i = 0; i < draft.maps.size(); ++i) {
                        auto &map = draft.maps[i];
                        const auto *linked = db.Find(map.asset);
                        auto label = linked ? linked->relativePath : map.asset.empty() ? "(none)" : map.asset;
                        if (ImGui::BeginCombo(labels[i], label.c_str(), ImGuiComboFlags_HeightLarge)) {
                            if (ImGui::Selectable("(none)", map.asset.empty())) map.asset.clear();
                            std::string picked;
                            if (DrawTypedAssetRows(state, AssetType::Texture, map.asset, picked)) map.asset = picked;
                            ImGui::EndCombo();
                        }
                        ImGui::PushID(int(i));
                        const char *wrap[] = {"Repeat", "Clamp", "Mirror"};
                        int values[] = {10497, 33071, 33648};
                        int ws = map.sampler.wrapS == 33071   ? 1
                                 : map.sampler.wrapS == 33648 ? 2
                                                              : 0,
                            wt = map.sampler.wrapT == 33071   ? 1
                                 : map.sampler.wrapT == 33648 ? 2
                                                              : 0;
                        if (ImGui::Combo("Wrap U", &ws, wrap, 3))
                            map.sampler.wrapS = values[ws];
                        if (ImGui::Combo("Wrap V", &wt, wrap, 3))
                            map.sampler.wrapT = values[wt];
                        ImGui::PopID();
                    }
                    if (const auto *height = db.Find(draft.maps[5].asset);
                        height && browser.thumbnails && ImGui::IsRectVisible({128,128})) {
                        const auto image = browser.thumbnails->Resolve(*height);
                        if (image) {
                            ImGui::TextDisabled("Height source (red channel drives relief)");
                            const float scale = 128.f / std::max(image.width, image.height);
                            ImGui::Image(ImTextureID(image.image), {image.width * scale, image.height * scale},
                                         {0,1}, {1,0});
                        } else ImGui::Dummy({128,128});
                    }
                    ImGui::ColorButton("Base colour preview", {draft.baseColor.x, draft.baseColor.y,
                                        draft.baseColor.z, draft.baseColor.w}, 0, {64, 32});
                    ImGui::TextWrapped("Preview relief in Scene after saving. Use Make unique in the Inspector first to isolate changes.");
                    ImGui::BeginDisabled(!edit.Dirty());
                    if (ImGui::Button("Save shared material")) ImGui::OpenPopup("Shared changes");
                    ImGui::EndDisabled();
                    if (ImGui::BeginPopup("Shared changes")) {
                        ImGui::TextWrapped("Update all users of %s across scenes? Scene Undo cannot reverse a source save.",
                                           record->relativePath.c_str());
                        if (ImGui::Button("Update shared source")) {
                            if (edit.Publish(*record, db)) {
                                if (state.resources) state.resources->Invalidate(record->id);
                                state.status = "Saved shared material";
                            }
                            ImGui::CloseCurrentPopup();
                        }
                        if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
                        ImGui::EndPopup();
                    }
                }
                ImGui::EndDisabled();
                edit.Record(before, ImGui::GetActiveID());
                if (ImGui::Button(edit.Dirty() ? "Discard draft and reload" : "Reload source"))
                    edit.Load(*record);
                if (!edit.error.empty()) ImGui::TextWrapped("%s", edit.error.c_str());
                ImGui::PopID();
            }
            if (record->type == AssetType::AudioEffect && state.mode == EditorMode::Edit &&
                ImGui::CollapsingHeader("Edit shared reverb settings", ImGuiTreeNodeFlags_DefaultOpen)) {
                static std::string selected, error;
                static AudioEnvironmentSettings draft;
                if (selected != record->id) {
                    selected = record->id;
                    LoadAudioEnvironment(record->path, draft, error);
                }
                ImGui::SliderFloat("Room feedback", &draft.roomSize, 0, 1);
                ImGui::SliderFloat("High frequency damping", &draft.damping, 0, 1);
                ImGui::SliderFloat("Stereo width", &draft.width, 0, 1);
                ImGui::SliderFloat("Wet level", &draft.wet, 0, 1);
                if (ImGui::Button("Save shared reverb")) {
                    std::ofstream f(record->path);
                    f << SerializeAudioEnvironment(draft);
                    if (f) {
                        if (state.resources)
                            state.resources->Invalidate(record->id);
                        state.status = "Saved reverb settings";
                        error.clear();
                    } else
                        error = "Cannot write reverb settings";
                }
                ImGui::SameLine();
                if (ImGui::Button("Reload reverb"))
                    LoadAudioEnvironment(record->path, draft, error);
                if (!error.empty())
                    ImGui::TextWrapped("%s", error.c_str());
            }
            if (record->type == AssetType::World && state.mode == EditorMode::Edit &&
                ImGui::CollapsingHeader("World manifest source", ImGuiTreeNodeFlags_DefaultOpen)) {
                ImGui::TextWrapped(
                    "Edit this registered manifest through the shared named document editor. "
                    "Validation, undo and external-change protection use the same service as the CLI.");
                if (ImGui::Button("Open world/source authoring tools"))
                    state.showWorldBuilding = true;
                ImGui::TextWrapped("Path: %s", record->path.c_str());
            }
            if (record->type == AssetType::Catalog && state.mode == EditorMode::Edit &&
                ImGui::CollapsingHeader("Catalog UTF-8 source")) {
                if (!state.assetBrowser) state.assetBrowser = std::make_shared<EditorAssetBrowserState>();
                state.assetBrowser->BindLibrary(db.AssetsDir());
                auto &draft = state.assetBrowser->catalog;
                if (draft.id != record->id || draft.path != record->path) {
                    draft = {};
                    draft.id = record->id;
                    draft.path = record->path;
                    ReadCatalogDraft(*record, draft);
                }
                if (!draft.buffer.empty()) {
                    ImGui::PushID(draft.id.c_str());
                    ImGui::InputTextMultiline("ICU messages", draft.buffer.data(), draft.buffer.size(),
                                              {0, 220}, record->readOnly ? ImGuiInputTextFlags_ReadOnly : 0);
                    ImGui::PopID();
                }
                if (record->readOnly) ImGui::TextDisabled("Read-only catalog");
                ImGui::BeginDisabled(record->readOnly || record->missing || draft.buffer.empty());
                if (ImGui::Button("Validate and save catalog")) {
                    if (PublishCatalog(*record, draft)) {
                        state.status = "Saved UTF-8 catalog";
                        state.textReload = true;
                        if (state.resources)
                            state.resources->Invalidate(record->id);
                    } else
                        state.status = draft.error;
                }
                ImGui::EndDisabled();
                if (ImGui::Button("Discard edits and reload source"))
                    state.status = ReadCatalogDraft(*record, draft) ? "Reloaded catalog source" : draft.error;
                if (ImGui::Button("Reload preview catalog"))
                    state.textReload = true;
                if (!draft.error.empty()) ImGui::TextWrapped("%s", draft.error.c_str());
            }
            if (record->type == AssetType::UI && state.mode == EditorMode::Edit) {
                if (ImGui::Button("Edit UI document"))
                    OpenUIDocument(state, record->id);
            }
            if (record->type == AssetType::Prefab && state.mode == EditorMode::Edit &&
                ImGui::Button("Place prefab instance")) {
                Scene source;
                std::string error;
                SceneObjectId root = 0;
                if (LoadPrefab(db, record->id, source, error)) {
                    doc.BeginEdit();
                    if (InstantiatePrefab(doc.GetScene(), source, record->id, SceneTransform{}, root, error))
                        doc.Select(root);
                    doc.CommitEdit(false);
                }
                state.status = error.empty() ? "Placed linked prefab instance" : error;
            }
            if (ImGui::CollapsingHeader("Organize asset (rename / move / remove)")) {
                char moveTo[256];
                CopyToBuffer(state.moveAssetInput, moveTo, sizeof(moveTo));
                if (ImGui::InputText("Rename / move to (in assets)", moveTo, sizeof(moveTo)))
                    state.moveAssetInput = moveTo;
                if (ImGui::Button("Apply move") && !state.moveAssetInput.empty()) {
                    requests.moveAssetId = state.browserSelection;
                    requests.moveAssetTo = state.moveAssetInput;
                }
                ImGui::SameLine();
                ImGui::PushID(record->id.c_str());
                if (ImGui::Button("Remove asset")) ImGui::OpenPopup("Confirm removal");
                if (ImGui::BeginPopup("Confirm removal")) {
                    ImGui::TextWrapped("Removing %s can break references in scenes and scripts. This is outside Scene Undo.",
                                       record->relativePath.c_str());
                    if (ImGui::Button("Remove permanently")) {
                        requests.removeAssetId = record->id;
                        ImGui::CloseCurrentPopup();
                    }
                    if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
                    ImGui::EndPopup();
                }
                ImGui::PopID();
                ImGui::SameLine();
                ImGui::TextDisabled("Scene references use the id, so a move keeps them valid.");
            }
        }
    }
    ImGui::EndChild();
}
