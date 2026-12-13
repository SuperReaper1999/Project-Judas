#include "ToolJob.h"
#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <thread>
#if defined(__linux__) && !defined(__ANDROID__)
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
#endif

namespace fs = std::filesystem;
namespace {
constexpr std::uintmax_t MaxLogBytes = 16 * 1024 * 1024;
constexpr std::size_t DisplayBytes = 64 * 1024;
}

ToolJob::~ToolJob() { Stop(); }

bool ToolJob::Start(const std::string& executable,
                    const std::vector<std::string>& arguments, const fs::path& log, std::chrono::seconds limit) {
    if (Running()) return false;
    m_success = false;
    m_limit = limit;
    m_output.clear();
    m_log = log;
#if defined(__linux__) && !defined(__ANDROID__)
    const int file = open(log.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (file < 0) { m_status = "Cannot create a fresh build log"; return false; }
    posix_spawn_file_actions_t actions;
    posix_spawnattr_t attributes;
    posix_spawn_file_actions_init(&actions);
    posix_spawnattr_init(&attributes);
    posix_spawn_file_actions_adddup2(&actions, file, STDOUT_FILENO);
    posix_spawn_file_actions_adddup2(&actions, file, STDERR_FILENO);
    posix_spawn_file_actions_addclose(&actions, file);
    posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
    // All descendants inherit this private group. Cancel must also stop emcc,
    // wasm-opt and make, rather than leaving them compiling behind the editor.
    int result = posix_spawnattr_setpgroup(&attributes, 0);
    if (!result) result = posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETPGROUP);
    std::vector<std::string> storage{executable};
    storage.insert(storage.end(), arguments.begin(), arguments.end());
    std::vector<char*> argv;
    for (auto& word : storage) argv.push_back(word.data());
    argv.push_back(nullptr);
    pid_t child = -1;
    if (!result) result = posix_spawnp(&child, executable.c_str(), &actions, &attributes, argv.data(), environ);
    posix_spawnattr_destroy(&attributes);
    posix_spawn_file_actions_destroy(&actions);
    close(file);
    if (result) { m_status = "Cannot start tool (error " + std::to_string(result) + ")"; return false; }
    m_pid = child;
    m_started = std::chrono::steady_clock::now();
    m_readAt = {};
    m_status = "Running";
    return true;
#else
    (void)executable; (void)arguments;
    m_status = "Tool jobs currently require Linux";
    return false;
#endif
}

void ToolJob::ReadLog() {
    std::ifstream stream(m_log, std::ios::binary | std::ios::ate);
    if (!stream) return;
    const auto size = stream.tellg();
    if (size < 0) return;
    const auto count = std::min<std::streamoff>(size, DisplayBytes);
    stream.seekg(size - count);
    m_output.resize(static_cast<std::size_t>(count));
    stream.read(m_output.data(), count);
}

void ToolJob::Poll() {
#if defined(__linux__) && !defined(__ANDROID__)
    if (!Running()) return;
    const auto now = std::chrono::steady_clock::now();
    if (now - m_readAt >= std::chrono::milliseconds(200)) {
        m_readAt = now;
        ReadLog();
        std::error_code error;
        const auto size = fs::file_size(m_log, error);
        if ((!error && size > MaxLogBytes) || (m_limit.count() > 0 && now - m_started > m_limit)) {
            Stop(); m_status = "Stopped: tool exceeded its time/log bound; inspect the retained log"; return;
        }
    }
    int status = 0;
    const auto result = waitpid(m_pid, &status, WNOHANG);
    if (result == 0) return;
    if (result < 0 && errno == EINTR) return;
    if (result < 0) { m_pid = -1; m_status = "Cannot reap owned tool process"; return; }
    m_pid = -1;
    m_success = WIFEXITED(status) && WEXITSTATUS(status) == 0;
    m_status = m_success ? "Completed" : "Failed (" + std::to_string(WIFEXITED(status) ? WEXITSTATUS(status) : -1) + ")";
    ReadLog();
#endif
}

void ToolJob::Stop() {
#if defined(__linux__) && !defined(__ANDROID__)
    if (!Running()) return;
    const int child = m_pid;
    kill(-child, SIGTERM);
    // Observe exit without reaping: the leader reserves its PID/group until
    // descendants receive the final signal. Give Python time to remove its lock.
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(1);
    while (std::chrono::steady_clock::now() < end) {
        siginfo_t info{};
        if (waitid(P_PID, child, &info, WEXITED | WNOHANG | WNOWAIT) == 0 && info.si_pid == child) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    kill(-child, SIGKILL);
    int status = 0;
    while (waitpid(child, &status, 0) < 0 && errno == EINTR) {}
    m_pid = -1;
    m_success = false;
    m_status = "Stopped; logs and incomplete staging files retained";
    ReadLog();
#endif
}
