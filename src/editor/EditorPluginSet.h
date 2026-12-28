#pragma once
#include "EditorPluginHost.h"
#include "EditorAction.h"
#include "EditorProcessJob.h"
#include "EditorPluginSelection.h"
#include "EditorSimulationJob.h"
#include <memory>
#include <vector>

// Immutable for an editor session. Only activation and per-panel state change.
class EditorPluginSet {
  public:
    struct Entry {
        std::string id, path;
        unsigned version = 1;
        std::vector<Entry *> dependencies;
        EditorSimulationJob simulation;
        EditorProcessJob process;
        EditorPluginSelection selection;
        EditorPluginHost host;
    };
    ~EditorPluginSet();
    void Configure(const char *single, const char *list);
    bool Configured() const;
    void DrawMenu();
    void AppendActions(std::vector<EditorAction> &, const EditorContext &) const;
    void DrawInspector(EditorContext &);
    bool OpenTool(const std::string &, EditorContext &);
    bool Reveal(const std::string &id, std::string &focus);
    void Draw(EditorContext &);
    void ResetJobs();
    void Shutdown();

  private:
    friend class EditorAutomation;
    Entry *Find(const std::string &) const;
    std::string Blocker(const Entry &) const;
    bool Act(Entry &, EditorPluginHost::Action);
    void Retire(Entry &);
    std::vector<std::unique_ptr<Entry>> entries;
    std::vector<Entry *> order;
    std::string error;
};
