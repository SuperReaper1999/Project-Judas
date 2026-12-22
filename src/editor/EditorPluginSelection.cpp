#include "EditorPluginSelection.h"
#include "EditorDocument.h"
#include "EditorPanels.h"
#include "EditorPluginHost.h"
#include "Project.h"
#include "TextLayout.h"
#include <algorithm>

void EditorPluginSelection::Draw(EditorPluginHost &host, EditorContext &context) {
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
    const auto title = project.Settings().name;
    const std::string name = object ? object->name : "";
    JudasRenameRequest request{};
    JudasSelectionUI view{{}, project.IsLoaded() ? title.c_str() : nullptr,
                          object ? name.c_str() : nullptr, token, &request};
    if (!host.DrawPanel(&view) || (!request.token && !request.length))
        return;

    // Apply only after a successful callback. Never trust the returned view
    // or use a pointer retained across the plugin boundary.
    auto *current = doc.SelectedObject();
    if (!token || token != request.token || projectFile != project.ProjectFile() ||
        generation != doc.Generation() || doc.Selection().size() != 1 || doc.Selected() != selected ||
        !current || current->name != name || doc.EditInProgress()) {
        status = "Plugin rename rejected. Select one object in Edit mode and try again.";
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
