#pragma once
#include "JobSystem.h"
#include "JudasEditorPlugin.h"

class EditorPluginHost;
struct EditorContext;

// Main-thread owner. Each submitted batch owns its world until the scheduler
// publishes a terminal state. No plugin or project object crosses threads.
class EditorSimulationJob {
  public:
    void Draw(EditorPluginHost &, EditorContext &);
    void Reset();
    uint32_t State() const { return state; }
    uint32_t Completed() const { return completed; }
    float Height() const { return height; }
    float PeakSpeed() const { return peak; }
    const std::string &Error() const { return error; }

  private:
    struct Drop;
    void Submit();
    void Poll();
    void Stop(uint32_t terminal, std::string message = {});
    JobSystem *jobs = nullptr;
    JobHandle handle;
    std::shared_ptr<Drop> drop;
    uint32_t state = JUDAS_DROP_IDLE, completed = 0, total = 0;
    float height = 0, peak = 0;
    std::string error;
};
