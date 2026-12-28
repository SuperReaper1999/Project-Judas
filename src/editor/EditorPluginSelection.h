#pragma once
#include "EditorContext.h"
#include "JudasEditorPlugin.h"
#include <string>
#include <vector>

class EditorPluginHost;

class EditorPluginSelection {
  public:
    void Draw(EditorPluginHost &, EditorContext &);

    void ResetAuthor();
  private:
    void DrawAuthor(EditorPluginHost &, EditorContext &);
    std::string ProjectAction(EditorContext &, const JudasProjectEdit &, bool preview);
    JudasProjectEdit projectEdit{};
    std::string resultId, assetCursor, projectReceipt;
    std::vector<JudasObjectEdit> pending;
    std::vector<JudasComponentEdit> components;
    std::vector<std::string> dependencies;
    std::vector<uint64_t> selection;
    std::string projectPath, scenePath, message;
    uint64_t revision = 0, ticket = 0;
    uint32_t status = JUDAS_SCENE_IDLE, offset = 0;
    uint64_t sequence = 0;
};
