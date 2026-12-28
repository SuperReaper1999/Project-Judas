#pragma once
#include <chrono>
#include "AssetDatabase.h"
#include "JudasEditorPlugin.h"
#include "scripting/compiled/ModuleHost.h"

class Project;
struct EditorContext;

// One private source overlay per checking panel. The compiler sees logical
// project paths and IDs. The live database and Play image remain untouched.
struct EditorScriptProposal {
    std::string id, original, proposed, destination, baseline, receipt, scratch;
    std::chrono::steady_clock::time_point deadline{};
    AssetDatabase overlay;
    JudasCompiled::ModuleHost::Lease compiler;
    ~EditorScriptProposal();
    std::string Read(EditorContext &, const std::string &);
    std::string Check(EditorContext &, const JudasScriptEdit &);
    std::string Verify(EditorContext &) const;
    std::string Apply(EditorContext &);
    bool PublishNew(const Project &, std::string &) const;
};
