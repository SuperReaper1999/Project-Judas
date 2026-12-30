#include "EditorPluginSelection.h"
#include "EditorBakeJob.h"
#include "EditorPluginScript.h"
#include <chrono>
#include "EditorPluginComponents.h"
#include "EditorDocumentActions.h"
#include "EditorPluginHost.h"
#include "Project.h"
#include "TextLayout.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <imgui.h>

const char *PluginComponents::Blocker(const EditorContext &c) {
    const auto &session = c.panels.session;
    if (!c.project.IsLoaded()) return "Open a project first.";
    if (c.preparingPlay || c.requests.play) return "Wait for Play to finish starting.";
    if (c.requests.open || c.requests.newScene || c.requests.quit || c.requests.save || c.requests.saveAs)
        return "Finish the pending document action first.";
    if (c.phase != EditorPanelPhase::Edit || c.panels.mode != EditorMode::Edit) return "Stop Play before editing.";
    if (c.document.EditInProgress() || session.text || session.requested ||
        session.roadDirty || session.waterDirty ||
        (session.active != EditorToolSession::Select && session.active != EditorToolSession::Transform) ||
        EditorDocumentActions::Target(c.document, c.panels).kind != EditorHistoryTarget::Scene)
        return "Finish the active edit and return to the scene first.";
    return nullptr;
}

namespace {
bool SingleLine(const char *s, size_t capacity) {
    if (!s || !std::memchr(s, 0, capacity)) return false;
    for (const auto *p = s; *p; ++p)
        if (static_cast<unsigned char>(*p) < 32 || *p == 127) return false;
    std::string error;
    return ValidTextUTF8(s, error);
}

int InputText(const char *label, char *value, uint32_t capacity) {
    if (capacity < 2 || capacity > JUDAS_TEXT_CAPACITY || !SingleLine(label, 97) ||
        !*label || !SingleLine(value, capacity)) return -1;
    char buffer[JUDAS_TEXT_CAPACITY];
    std::strcpy(buffer, value);
    if (!ImGui::InputText(label, buffer, capacity)) return 0;
    if (!SingleLine(buffer, capacity)) return -1;
    std::strcpy(value, buffer);
    return 1;
}

JudasLocalPose Pose(const SceneTransform &t) {
    JudasLocalPose pose{};
    const auto angles = EditorDocument::LocalValues(t, EditorDocument::LocalField::RotationDegrees);
    for (int i = 0; i < 3; ++i) {
        pose.position[i] = t.position[i];
        pose.rotation_degrees[i] = angles[i];
        pose.scale[i] = t.scale[i];
    }
    return pose;
}

bool SetPose(SceneTransform &t, const JudasLocalPose &pose) {
    glm::vec3 angles;
    for (int i = 0; i < 3; ++i) {
        if (!std::isfinite(pose.position[i]) || !std::isfinite(pose.rotation_degrees[i]) ||
            !std::isfinite(pose.scale[i]) || pose.scale[i] <= 0) return false;
        t.position[i] = pose.position[i];
        angles[i] = pose.rotation_degrees[i];
        t.scale[i] = pose.scale[i];
    }
    t.rotation = glm::normalize(glm::quat(glm::radians(angles)));
    return true;
}

bool SetName(SceneObject &object, const JudasObjectEdit &edit) {
    if (!edit.length || edit.length > sizeof(edit.name)) return false;
    std::string name(edit.name, edit.length), error;
    if (!ValidTextUTF8(name, error) || name.find_first_not_of(' ') == std::string::npos ||
        std::any_of(name.begin(), name.end(), [](unsigned char c){ return c < 32 || c == 127; })) return false;
    object.name = name;
    return true;
}

// Use the ordinary document operations on an isolated scene. No intermediate
// selection, validation failure or undo entry is visible to the live editor.
std::string Stage(EditorDocument &work, const JudasObjectEdit &edit, const EditorContext &context,
                  const JudasComponentEdit &component, std::string &receipt) {
    auto &scene = work.GetScene();
    auto leaf = [&](uint64_t id) {
        return std::none_of(scene.Objects().begin(), scene.Objects().end(),
                            [id](const auto &o){ return o.parent == id; });
    };
    auto ordinary = [&](uint64_t id) {
        auto *o = scene.Find(id);
        work.Select(id);
        return o && !o->prefabRoot && !o->landscape && !o->basicWater && !o->fluidVolume &&
               !work.SelectionHasPlanetAnchor();
    };
    const bool create = edit.op == JUDAS_CREATE_EMPTY || edit.op == JUDAS_CREATE_BOX;
    if (!edit.id) return "An object ID is required.";
    if (create || edit.op == JUDAS_DUPLICATE) {
        if (!scene.NextId() || scene.NextId() >= INT64_MAX || scene.Find(scene.NextId()))
            return "No valid next ID.";
    }
    if ((create || edit.op == JUDAS_SET_PARENT) && edit.parent && !ordinary(edit.parent))
        return "Missing or protected parent.";
    if (create) {
        if (edit.id != scene.NextId()) return "Creation must use the next available ID.";
        auto &o = scene.CreateObject("");
        o.parent = edit.parent;
        if (!SetName(o, edit)) return "Invalid object name.";
        if (!SetPose(o.transform, edit.local)) return "Invalid local pose.";
        if (edit.op == JUDAS_CREATE_BOX) {
            auto &box = o.render.emplace();
            for (int i = 0; i < 3; ++i) {
                if (!std::isfinite(edit.half_extents[i]) || edit.half_extents[i] <= 0)
                    return "Box half extents must be finite and positive.";
                box.halfExtents[i] = edit.half_extents[i];
            }
        }
        return {};
    }
    if (!ordinary(edit.id)) return "Missing or protected object.";
    auto &o = *scene.Find(edit.id);
    std::string error;
    switch (edit.op) {
    case JUDAS_SET_COMPONENT:
        return PluginComponents::Stage(work, o, component, context, receipt);
    case JUDAS_RENAME:
        if (!SetName(o, edit)) return "Invalid object name.";
        break;
    case JUDAS_SET_LOCAL:
        if (!SetPose(o.transform, edit.local)) return "Invalid local pose.";
        break;
    case JUDAS_SET_PARENT:
        for (auto id = edit.parent; id; ) {
            if (id == edit.id) return "Parenting cycle.";
            auto *p = scene.Find(id);
            if (!p) return "Broken parent chain.";
            id = p->parent;
        }
        if (!work.ReparentSelection(edit.parent, error, false)) return "Cannot reparent. " + error;
        break;
    case JUDAS_DUPLICATE:
    case JUDAS_REMOVE:
        if (!leaf(edit.id)) return "Only individual leaves can be duplicated or removed.";
        if (edit.op == JUDAS_DUPLICATE ? !work.DuplicateSelection(error) : !work.DeleteSelection(error, &context.assets))
            return "Cannot change this object. " + error;
        break;
    default: return "Unknown scene operation.";
    }
    return {};
}
}

void EditorPluginSelection::ResetAuthor() {
    bake.reset();
    script.reset();
    diagnostic.clear();
    ticket = offset = 0;
    projectEdit = {};
    resultId.clear();
    assetCursor.clear();
    projectReceipt.clear();
    pending.clear();
    components.clear();
    dependencies.clear();
    selection.clear();
    projectPath.clear();
    scenePath.clear();
    message.clear();
    status = JUDAS_SCENE_IDLE;
}

void EditorPluginSelection::DrawAuthor(EditorPluginHost &host, EditorContext &c) {
    auto &doc = c.document;
    auto &scene = doc.GetScene();
    const auto &objects = scene.Objects();
    auto reject = [&](std::string reason) {
        ResetAuthor();
        status = JUDAS_SCENE_REJECTED;
        c.panels.status = message = std::move(reason);
    };
    auto stale = [&] {
        return authorEpoch != doc.ContextEpoch() || revision != doc.Generation() || projectPath != c.project.ProjectFile() ||
               scenePath != doc.Path() || selection != doc.Selection();
    };
    const auto *block = PluginComponents::Blocker(c);
    if (ticket && (block || stale())) reject("Scene or selection changed. Preview again.");
    if (script && (block || stale() || !host.Visible())) reject("Script context changed. Check again.");
    if (bake && (block || stale() || !host.Visible())) reject("Navigation context changed. Start again.");
    if (!host.Visible()) return;
    if (bake && !ticket) {
        bool finished=false;
        auto error=bake->Poll(finished);
        if (!error.empty()) reject(error);
        else if (finished) {
            if (bake->kind==JUDAS_CHECK_NAVIGATION) {
                bake.reset();
                status=JUDAS_SCENE_DONE;
                message="Navigation geometry collected. Bake to check walkability.";
            } else {
                ticket=++sequence;
                status=JUDAS_SCENE_READY;
                message=std::to_string(bake->layers)+" layers ready. Apply creates a new asset. Undo restores the binding.";
            }
        }
    }
    if (script && script->compiler) {
        std::string error;
        if (std::chrono::steady_clock::now()>script->deadline) {
            reject("Script check timed out.");
        } else if (script->compiler->Poll(script->overlay,error,false)) {
            if (error.empty()) error=script->Verify(c);
            if (!error.empty()) {
                reject("Script check failed. Nothing applied.");
                diagnostic=error.substr(0,4096);
            } else {
                if (c.project.Settings().saveMode=="world") for (const auto &line : script->compiler->restoreWarnings) {
                    diagnostic+=(line+"\n").substr(0,4096-diagnostic.size());
                    if (diagnostic.size()==4096) break;
                }
                script->compiler.reset();
                ticket=++sequence;
                status=JUDAS_SCENE_READY;
                message=script->destination.empty() ? "Checked. Apply opens a draft. Save source separately." :
                    "Checked. Apply creates a new source and ID on disk, outside Scene Undo.";
            }
        }
    }

    if (offset >= objects.size()) offset = 0;
    const auto count = std::min<size_t>(objects.size() - offset, JUDAS_SCENE_PAGE);
    JudasComponentView descriptions[JUDAS_SCENE_PAGE]{};
    JudasComponentEdit changes[JUDAS_SCENE_BATCH]{};
    JudasObjectView rows[JUDAS_SCENE_PAGE]{};
    for (size_t i = 0; i < count; ++i) {
        const auto &o = objects[offset + i];
        descriptions[i] = PluginComponents::Describe(o, scene);
        rows[i] = {o.id, o.parent, o.name.c_str(), Pose(o.transform), doc.IsSelected(o.id)};
    }
    const auto token = block ? 0 : ++sequence;
    const auto generation = doc.Generation();
    JudasSceneRequest request{};
    const auto *asset = c.assets.Find(c.panels.browserSelection);
    const auto kind = PluginComponents::AssetKind(asset);
    JudasOutdoorEdit proposal{};
    uint32_t taskKind=0;
    JudasTextUI text{};
    text.version = JUDAS_TEXT_SERVICE_V1;
    text.input_text = InputText;
    text.context.version = JUDAS_CONTEXT_SERVICE_V1;
    text.context.context_epoch = token ? doc.ContextEpoch() : 0;
    auto &task = text.context.tasks;
    task.version=JUDAS_TASK_SERVICE_V1;
    task.start_kind=&taskKind;
    if (bake) {
        task.kind=bake->kind;
        task.completed=bake->process.Completed();
        task.layers=bake->layers;
    }
    auto &outdoor=task.outdoor;
    outdoor.version=JUDAS_OUTDOOR_SERVICE_V1;
    outdoor.edit=&proposal;
    auto &source=outdoor.script;
    JudasScriptEdit edit{};
    char buffer[JUDAS_SCRIPT_BYTES]{};
    edit.buffer=buffer;
    source.edit=&edit;
    source.version=JUDAS_SCRIPT_SERVICE_V1;
    source.source_id=script ? script->id.c_str() : "";
    source.original=script ? script->original.c_str() : "";
    source.proposed=script ? script->proposed.c_str() : "";
    source.diagnostic=diagnostic.c_str();
    auto &library=source.project;
    JudasProjectEdit intent{};
    library.edit = &intent;
    library.version = JUDAS_PROJECT_SERVICE_V1;
    library.dirty = c.project.IsDirty();
    library.startup = c.project.Settings().startupScene.c_str();
    library.icon = c.project.Settings().iconAsset.c_str();
    library.selected = asset ? asset->id.c_str() : nullptr;
    library.result_id = resultId.c_str();
    JudasLibraryEntry entries[JUDAS_SCENE_PAGE]{};
    library.assets = entries;
    const auto &records = c.assets.Records();
    auto it = records.upper_bound(assetCursor);
    for (; it != records.end() && library.count < JUDAS_SCENE_PAGE; ++it) {
        const auto &a = it->second;
        auto type = JUDAS_LIBRARY_OTHER;
        if (a.type == AssetType::Texture) type = JUDAS_LIBRARY_TEXTURE;
        if (a.type == AssetType::Material) type = JUDAS_LIBRARY_MATERIAL;
        if (a.type == AssetType::Audio) type = JUDAS_LIBRARY_AUDIO;
        if (a.type == AssetType::Script) type = JUDAS_LIBRARY_SCRIPT;
        entries[library.count++] = {a.id.c_str(), a.relativePath.c_str(), uint32_t(type),
                                    uint32_t(a.missing || a.readOnly || !a.owner.empty())};
    }
    library.more = it != records.end();
    auto &extension = library.components;
    extension = {{{}, JUDAS_SCENE_SERVICE_V1, sizeof(JudasTextUI),
                     c.project.IsLoaded() ? c.project.Settings().name.c_str() : nullptr,
                     scene.Settings().name.c_str(), block, message.c_str(), token, generation,
                     scene.NextId(), doc.Selected(), ticket, uint32_t(objects.size()), offset,
                     uint32_t(count), doc.IsDirty(), status, rows, &request},
                     JUDAS_COMPONENT_SERVICE_V1, descriptions, changes, kind, kind ? asset->id.c_str() : nullptr};
    auto &ui = extension.author;
    if (!host.DrawPanel(&ui.panel) || !host.Visible() || !request.action) {
        if (bake && (!host.Enabled() || !host.Visible())) ResetAuthor();
        return;
    }
    if (!token || request.token != token || request.revision != generation ||
        generation != doc.Generation() || PluginComponents::Blocker(c)) return reject("Stale or unavailable scene request.");
    if (request.action == JUDAS_SCENE_DISCARD) return ResetAuthor();
    if (bake) {
        if (request.action!=JUDAS_SCENE_APPLY || request.count || intent.op || !ticket ||
            request.ticket!=ticket || stale()) return reject("Wait for a matching bake or discard it.");
        std::string asset;
        auto error=bake->Apply(c,asset);
        if (!error.empty()) return reject(error);
        ResetAuthor();
        resultId=asset;
        status=JUDAS_SCENE_DONE;
        c.panels.status=message="Navigation baked. Save the scene to keep the binding.";
        return;
    }
    if (request.action==JUDAS_START_TASK) {
        if (request.count || intent.op || script || ticket) return reject("Finish the current preview first.");
        ResetAuthor();
        bake=std::make_shared<EditorBakeJob>();
        auto error=bake->Start(c,taskKind);
        if (!error.empty()) return reject(error);
        authorEpoch = doc.ContextEpoch();
        revision = generation;
        selection=doc.Selection();
        projectPath=c.project.ProjectFile();
        scenePath=doc.Path();
        status=JUDAS_TASK_RUNNING;
        message="Checking navigation geometry…";
        return;
    }
    if (script && script->compiler) return reject("Wait for the source check or discard it.");
    if (request.action==JUDAS_SCRIPT_READ || request.action==JUDAS_SCRIPT_CHECK) {
        if (request.count || intent.op || edit.id[32] || edit.buffer!=buffer || doc.ExternalChanged())
            return reject("Invalid or mixed source request.");
        const bool read=request.action==JUDAS_SCRIPT_READ;
        auto draft=(!read && edit.id[0] && script && script->proposed.empty()) ? script :
                   std::make_shared<EditorScriptProposal>();
        ResetAuthor();
        try {
            auto error=read ? draft->Read(c,edit.id) : draft->Check(c,edit);
            if (!error.empty()) return reject(error);
        } catch (const std::exception &e) { return reject(e.what()); }
        script=std::move(draft);
        authorEpoch = doc.ContextEpoch();
        revision = generation;
        selection=doc.Selection();
        projectPath=c.project.ProjectFile();
        scenePath=doc.Path();
        status=read ? JUDAS_SCENE_DONE : JUDAS_SCRIPT_CHECKING;
        message=read ? "Source read." : "Checking source without running gameplay...";
        return;
    }
    if (request.action==JUDAS_SCENE_APPLY && script) {
        if (!ticket || request.ticket!=ticket || request.count || intent.op || stale() || doc.ExternalChanged())
            return reject("No matching source preview.");
        try {
            auto error=script->Apply(c);
            if (!error.empty()) return reject(error);
        } catch (const std::exception &e) { return reject(e.what()); }
        const bool created=!script->destination.empty();
        auto id=script->id;
        ResetAuthor();
        resultId=id;
        status=JUDAS_SCENE_DONE;
        c.panels.status=message=created ? "Script created. Attach separately." : "Review and Save source in JudasJS tools.";
        return;
    }
    if (request.action==JUDAS_SCENE_PREVIEW && script) ResetAuthor();
    if (request.action == JUDAS_LIBRARY_PAGE) {
        if (intent.after[32] || (intent.after[0] && !IsValidAssetId(intent.after)))
            return reject("Invalid library cursor.");
        assetCursor = intent.after;
        return;
    }
    if (request.action == JUDAS_SCENE_READ_PAGE) {
        if (request.offset >= objects.size()) return reject("Invalid page offset.");
        offset = request.offset;
        return;
    }
    if (request.action == JUDAS_SCENE_SELECT || request.action == JUDAS_SCENE_FRAME) {
        if (!scene.Find(request.target)) return reject("Select an existing object.");
        ResetAuthor();
        doc.Select(request.target);
        if (request.action == JUDAS_SCENE_FRAME) {
            c.panels.showSceneView = true;
            c.panels.focusCommandWindow = "Scene###Judas.Scene";
            c.requests.focusSelection = true;
        }
        status = JUDAS_SCENE_DONE;
        return;
    }
    const bool preview = request.action == JUDAS_SCENE_PREVIEW;
    if (preview) {
        projectEdit = {};
        resultId.clear();
        if (intent.op && request.count) return reject("Preview one document at a time.");
        if ((!intent.op && !request.count) || request.count > JUDAS_SCENE_BATCH) return reject("Submit 1 to 32 edits.");
        components.assign(changes, changes + request.count);
        dependencies.assign(request.count, {});
        pending.assign(request.edits, request.edits + request.count);
    } else if (request.action != JUDAS_SCENE_APPLY || !ticket || request.ticket != ticket ||
               request.count || stale()) return reject("No matching preview. Preview again.");

    if (doc.ExternalChanged()) return reject("Scene changed on disk. Reload before editing.");
    if ((preview && intent.op) || (!preview && projectEdit.op)) {
        const auto &operation=preview ? intent : projectEdit;
        if (preview) outdoorEdit=proposal;
        auto error = operation.op==JUDAS_OUTDOOR ? OutdoorAction(c,outdoorEdit,preview)
                                                 : ProjectAction(c,operation,preview);
        if (!error.empty()) return reject(error);
        if (preview) {
            projectEdit = intent;
            ticket = token;
            authorEpoch = doc.ContextEpoch();
            revision = generation;
            selection = doc.Selection();
            projectPath = c.project.ProjectFile();
            scenePath = doc.Path();
            status = JUDAS_SCENE_READY;
        } else {
            projectEdit = {};
            ticket = 0;
            status = JUDAS_SCENE_DONE;
            c.panels.status = message;
        }
        return;
    }
    Scene candidate = scene;
    for (size_t i = 0; i < pending.size(); ++i) {
        // A duplicate, reparent or delete can itself make a history entry.
        // Release that isolated history before processing the next edit.
        EditorDocument work;
        work.GetScene() = std::move(candidate);
        std::string receipt;
        auto error = Stage(work, pending[i], c, components[i], receipt);
        if (preview) dependencies[i] = receipt;
        else if (dependencies[i] != receipt) return reject("Asset changed. Preview again.");
        candidate = std::move(work.GetScene());
        if (!error.empty()) return reject("Edit " + std::to_string(i + 1) + ": " + error);
    }
    // A later transform in the same transaction must not bypass admission.
    for (size_t i=0; i<pending.size(); ++i) {
        if (pending[i].op != JUDAS_SET_COMPONENT ||
            (components[i].kind != JUDAS_MOTOR && components[i].kind != JUDAS_BOX_BODY &&
             components[i].kind != JUDAS_CAPSULE_BODY && components[i].kind != JUDAS_CYLINDER_BODY)) continue;
        const auto *object = candidate.Find(pending[i].id);
        if (object && object->transform.scale != glm::vec3(1))
            return reject("Keep the local scale at one when editing a motor or body.");
    }
    if (preview) {
        EditorDocument validation;
        validation.BeginEdit();
        validation.GetScene() = std::move(candidate);
        validation.CommitEdit(false);
        if (!validation.ValidationError().empty()) return reject(validation.ValidationError());
        ticket = token;
        authorEpoch = doc.ContextEpoch();
        revision = generation;
        selection = doc.Selection();
        projectPath = c.project.ProjectFile();
        scenePath = doc.Path();
        status = JUDAS_SCENE_READY;
        message = std::to_string(pending.size()) + " edits validated. No changes applied.";
        return;
    }
    doc.BeginEdit();
    doc.GetScene() = std::move(candidate);
    doc.CommitEdit(false);
    if (!doc.ValidationError().empty()) return reject(doc.ValidationError());
    doc.PruneSelection();
    ResetAuthor();
    status = JUDAS_SCENE_DONE;
    c.panels.status = message = generation == doc.Generation() ? "Scene unchanged." : "Scene edited. Undo to revert.";
}
