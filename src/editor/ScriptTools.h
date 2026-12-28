#pragma once
#include "ScriptSystem.h"
#include <functional>
#include <string>
#include <vector>
class AssetDatabase;
class EngineHost;
class RuntimeWorld;
// Editor-owned tools. No ImGui/SDL dependency in ScriptSystem or exported games.
struct ScriptTools {
    bool pendingBreak=false,breakOnException=false;
    bool visible=false,enabled=false,preserve=true,reloadRequested=false,stopRequested=false,quitRequested=false,clockReset=false;
    std::string file,sourcePath,status,loadedBytes,checkedAsset,checkedMeta;
    std::vector<char> edit;
    std::vector<ScriptDiagnostic> projectDiagnostics;
    std::vector<std::string> restoreWarnings;
    std::vector<ScriptBreakpoint> points;
    int requestedLine=1,selectedFrame=0;
    bool editing=false,scrollToLine=false;
    // Safe stopped-mode shell hooks. Implementations may draw cached views and
    // layout UI only: never advance the world, publish jobs, save or call JS.
    // Empty callbacks retain the standalone fullscreen debugger used by tools/tests.
    std::function<void()> drawStoppedShell;
    std::function<void()> presentStoppedShell;
    // Qualification can activate the actual stopped-window controls.
    std::function<void(const ScriptDebugStop&,unsigned)> stoppedFrame;

    void Attach(RuntimeWorld&,EngineHost&);
    void CheckProject(const AssetDatabase&,bool fullWorld);
    void Panel(RuntimeWorld*,const AssetDatabase&,bool fullWorld=true);
    // Publish a new status to the editor footer only when a request finishes.
    bool ApplyReload(RuntimeWorld&,bool fullWorld=true);
    bool SaveSourceEdits(const AssetDatabase&);
    bool OpenForEditing(const std::string& relativePath, const AssetDatabase&);
    ScriptDebugAction Pause(const ScriptDebugStop&,EngineHost&,bool online=false);
private:
    void Open(const std::string&,const AssetDatabase&);
    void OpenDiagnostic(const ScriptDiagnostic&,const AssetDatabase&);
    void Source(const AssetDatabase&,int activeLine=0,const std::string* compiled=nullptr, const std::string& stoppedFile={});
    void Variables(const ScriptDebugVariable&);
};
