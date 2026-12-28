#pragma once
#include "EditorContext.h"
#include "JudasEditorPlugin.h"
#include <memory>
#include <string>
#include <vector>

class EditorPluginHost;

class EditorPluginSelection {
  public:
    void Draw(EditorPluginHost &, EditorContext &);

    void ResetAuthor();
    uint32_t AuthorStatus() const { return status; }
    const std::string &AuthorMessage() const { return message; }
  private:
    void DrawAuthor(EditorPluginHost &, EditorContext &);
    std::string ProjectAction(EditorContext &, const JudasProjectEdit &, bool preview);
    std::shared_ptr<struct EditorBakeJob> bake;
    std::shared_ptr<struct EditorScriptProposal> script;
    std::string diagnostic;
    std::string OutdoorAction(EditorContext &, const JudasOutdoorEdit &, bool preview);
    JudasOutdoorEdit outdoorEdit{};
    JudasProjectEdit projectEdit{};
    std::string resultId, assetCursor, projectReceipt;
    std::vector<JudasObjectEdit> pending;
    std::vector<JudasComponentEdit> components;
    std::vector<std::string> dependencies;
    std::vector<uint64_t> selection;
    std::string projectPath, scenePath, message;
    uint64_t authorEpoch = 0, revision = 0, ticket = 0;
    uint32_t status = JUDAS_SCENE_IDLE, offset = 0;
    uint64_t sequence = 0;
};
