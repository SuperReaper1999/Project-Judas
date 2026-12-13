#pragma once
#include <chrono>
#include <filesystem>
#include <string>
#include <vector>

// One owned Linux tool process group. Never invokes a shell and never
// adopts/terminates another editor, compiler or preview server.
class ToolJob {
public:
    ~ToolJob();
    ToolJob() = default;
    ToolJob(const ToolJob&) = delete;
    ToolJob& operator=(const ToolJob&) = delete;
    bool Start(const std::string& executable, const std::vector<std::string>& arguments,
               const std::filesystem::path& log,
               std::chrono::seconds limit = std::chrono::hours(2));
    void Poll();
    void Stop();
    bool Running() const { return m_pid > 0; }
    bool Succeeded() const { return m_success; }
    const std::string& Output() const { return m_output; }
    const std::string& Status() const { return m_status; }
    const std::filesystem::path& Log() const { return m_log; }
private:
    void ReadLog();
    int m_pid = -1;
    bool m_success = false;
    std::filesystem::path m_log;
    std::string m_output, m_status;
    std::chrono::steady_clock::time_point m_started{}, m_readAt{};
    std::chrono::seconds m_limit{7200};
};
