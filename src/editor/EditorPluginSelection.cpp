#include "EditorPluginSelection.h"
#include "ComponentEditors.h"
#include "EditorDocument.h"
#include "EditorPanels.h"
#include "EditorPluginHost.h"
#include "Project.h"
#include "TextLayout.h"
#include <algorithm>
#include <filesystem>

namespace {
const AssetRecord *AudioChoice(const EditorContext &context) {
    const auto *record = context.assets.Find(context.panels.browserSelection);
    if (!context.project.IsLoaded() || !record || record->type != AssetType::Audio ||
        record->missing || !record->owner.empty() || record->readOnly)
        return nullptr;
    return record;
}

bool ValidProjectClip(const Project &project, const AssetRecord &clip) {
    // Resolve only on Apply, never per draw. Reject stale database paths and
    // links outside the current assets directory before opening a decoder.
    namespace fs = std::filesystem;
    std::error_code ec;
    auto root = fs::canonical(project.AssetsDir(), ec);
    if (ec)
        return false;
    auto path = fs::canonical(clip.path, ec);
    if (ec || !fs::is_regular_file(path, ec))
        return false;
    auto relative = path.lexically_relative(root);
    std::string error;
    return !relative.empty() && *relative.begin() != ".." &&
           AssetDatabase::ValidateAssetFile(path.string(), AssetType::Audio, error);
}
} // namespace

void EditorPluginSelection::Draw(EditorPluginHost &host, EditorContext &context) {
    if (host.AuthorPanel()) return DrawAuthor(host, context);
    if (!host.NeedsSelection()) {
        host.DrawPanel();
        return;
    }

    auto &doc = context.document;
    const auto &project = context.project;
    auto &status = context.panels.status;
    const auto *object = project.IsLoaded() && doc.Selection().size() == 1 ? doc.SelectedObject() : nullptr;
    const bool editable = object && context.phase == EditorPanelPhase::Edit && !doc.EditInProgress();
    const auto token = editable ? ++sequence : 0;
    const auto generation = doc.Generation();
    const auto selected = doc.Selected();
    const auto projectFile = project.ProjectFile();
    const std::string name = object ? object->name : "";
    JudasRenameRequest request{};
    uint64_t apply = 0;
    const bool audio = host.AudioPanel();
    std::string previous, proposed;
    if (audio) {
        const bool emitter = object && object->audioEmitter;
        const auto *choice = AudioChoice(context);
        if (emitter)
            previous = object->audioEmitter->asset;
        if (choice)
            proposed = choice->id;
        const auto *assigned = context.assets.Find(previous);
        const std::string before = assigned ? assigned->relativePath : "";
        const std::string after = choice ? choice->relativePath : "";
        JudasAudioUI view{{}, emitter ? name.c_str() : nullptr,
                          assigned ? before.c_str() : nullptr, choice ? after.c_str() : nullptr,
                          emitter && choice && previous != proposed ? token : 0, &apply};
        if (!host.DrawPanel(&view.panel) || !apply)
            return;
    } else {
        const auto title = project.Settings().name;
        JudasSelectionUI view{{}, project.IsLoaded() ? title.c_str() : nullptr,
                              object ? name.c_str() : nullptr, token, &request};
        if (!host.DrawPanel(&view.panel) || (!request.token && !request.length))
            return;
    }

    // Apply only after a successful callback. Never trust the returned view
    // or use a pointer retained across the plugin boundary.
    auto *current = doc.SelectedObject();
    if (!token || token != (audio ? apply : request.token) || projectFile != project.ProjectFile() ||
        generation != doc.Generation() || doc.Selection().size() != 1 || doc.Selected() != selected ||
        !current || current->name != name || doc.EditInProgress()) {
        status = "Plugin edit rejected. Select one object in Edit mode and try again.";
        return;
    }
    if (audio) {
        const auto *choice = AudioChoice(context);
        if (!current->audioEmitter || current->audioEmitter->asset != previous ||
            !choice || choice->id != proposed || previous == proposed || !ValidProjectClip(project, *choice)) {
            status = "Clip unavailable. Select a valid project audio clip and one audio emitter.";
            return;
        }
        CommitInspectorAsset(doc, current->audioEmitter->asset, proposed);
        if (doc.ValidationError().empty())
            context.panels.revealComponent = "Audio emitter";
        status = doc.ValidationError().empty() ? "Audio clip assigned. Undo to revert." : doc.ValidationError();
        return;
    }
    if (!request.length || request.length > sizeof(request.name)) {
        status = "Plugin names must contain 1 to 200 UTF-8 bytes.";
        return;
    }
    const std::string replacement(request.name, request.length);
    std::string error;
    if (!ValidTextUTF8(replacement, error) || replacement.find_first_not_of(' ') == std::string::npos ||
        std::any_of(replacement.begin(), replacement.end(), [](unsigned char c) { return c < 32 || c == 127; })) {
        status = "Plugin name must be valid single-line UTF-8 text.";
        return;
    }
    if (replacement == name)
        return;
    doc.BeginEdit();
    current->name = replacement;
    doc.CommitEdit();
    status = doc.ValidationError().empty() ? "Renamed selection. Undo to revert." : doc.ValidationError();
}
