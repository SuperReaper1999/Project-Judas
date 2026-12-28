#pragma once
#include "JudasEditorPlugin.h"
#include <chrono>
#include <string>
#include <vector>

class EditorPluginHost;
struct EditorContext;

class EditorProcessJob {
  public:
    EditorProcessJob() = default;
    EditorProcessJob(const EditorProcessJob &) = delete;
    EditorProcessJob &operator=(const EditorProcessJob &) = delete;
    ~EditorProcessJob();
    void Configure(std::vector<std::string> args);
    void StartNavigation(int snapshot);
    void Reset();
    void Draw(EditorPluginHost &, EditorContext &);
    void Poll();
    void Request(uint32_t action);
    uint32_t State() const { return state; }
    uint32_t Completed() const { return completed; }
    const std::string &Error() const { return error; }

  private:
    using Clock = std::chrono::steady_clock;
    std::vector<std::string> command;
    int pid = -1, channel = -1;
    uint32_t state = JUDAS_JOB_IDLE, completed = 0, total = 0, sequence = 0;
    double metric = 0;
    std::string error;
    Clock::time_point deadline{}, heartbeat{}, transition{};
    bool finalPacket = false;
    void Start(int snapshot=-1);
    void Stop(uint32_t result, const char *message);
    bool Receive(const char *data, size_t length);
};
