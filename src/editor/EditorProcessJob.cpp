#include "EditorProcessJob.h"
#include "EditorContext.h"
#include "EditorPluginHost.h"
#include "Project.h"
#include <charconv>
#include <cmath>
#include <cstring>
#include <stdexcept>
#include <string_view>
#include <utility>
#if defined(__linux__) && !defined(__ANDROID__)
#include <cerrno>
#include <fcntl.h>
#include <signal.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

using namespace std::chrono_literals;

EditorProcessJob::~EditorProcessJob() { Reset(); }

void EditorProcessJob::Configure(std::vector<std::string> args) {
    if (args.empty() || args.size() > 16 || args.front().empty() || args.front()[0] != '/')
        throw std::invalid_argument("Expected an absolute worker executable and at most 15 arguments.");
    for (const auto &word : args)
        if (word.size() > 2048 || word.find('\0') != std::string::npos)
            throw std::invalid_argument("Invalid worker argument.");
    command = std::move(args);
}

void EditorProcessJob::Stop(uint32_t result, const char *message) {
#if defined(__linux__) && !defined(__ANDROID__)
    if (channel >= 0)
        close(std::exchange(channel, -1));
    if (pid > 0) {
        // Keep the leader unreaped until the last group signal (as in ToolJob).
        kill(-pid, SIGKILL);
        kill(pid, SIGKILL);
        while (waitpid(pid, nullptr, 0) < 0 && errno == EINTR) {}
        pid = -1;
    }
#endif
    state = result;
    error = message;
    finalPacket = false;
}

void EditorProcessJob::Reset() {
    Stop(JUDAS_JOB_IDLE, "");
    completed = total = sequence = 0;
    metric = 0;
}

void EditorProcessJob::StartNavigation(int snapshot) {
    Configure({"/proc/self/exe","--internal-navigation-worker"});
    Start(snapshot);
}

void EditorProcessJob::Start(int snapshot) {
    Reset();
#if defined(__linux__) && !defined(__ANDROID__)
    std::vector<char *> args;
    for (auto &word : command)
        args.push_back(word.data());
    args.push_back(nullptr);
    auto argv = args.data();
    char path[] = "PATH=/usr/bin:/bin", locale[] = "LC_ALL=C.UTF-8";
    char *environment[] = {path, locale, nullptr};
    int ends[2];
    if (socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, ends) < 0) {
        Stop(JUDAS_JOB_FAILED, "Cannot allocate private worker channel.");
        return;
    }
    const unsigned long fileLimit=(snapshot>=0 ? 8ul : 64ul)<<20;
    const rlimit memory{1536ull << 20, 1536ull << 20}, file{fileLimit, fileLimit}, cpu{900, 900}, core{0, 0};
    // Only async-signal-safe operations between fork and exec. No project
    // cwd, inherited library search environment or editor descriptors.
    pid = fork();
    if (!pid) {
        int fd = fcntl(ends[1], F_DUPFD_CLOEXEC, 3);
        int nullfd = open("/dev/null", O_WRONLY);
        if (fd < 0 || nullfd < 0 || setpgid(0, 0) || chdir("/") ||
            dup2(nullfd, STDERR_FILENO) < 0 || dup2(fd, STDIN_FILENO) < 0 || dup2(fd, STDOUT_FILENO) < 0 ||
            (snapshot>=0 && dup2(snapshot,3)<0) ||
            syscall(SYS_close_range, snapshot>=0 ? 4u : 3u, ~0u, 0u) || setrlimit(RLIMIT_AS, &memory) ||
            setrlimit(RLIMIT_FSIZE, &file) || setrlimit(RLIMIT_CPU, &cpu) || setrlimit(RLIMIT_CORE, &core))
            _exit(126);
        execve(argv[0], argv, environment);
        _exit(127);
    }
    close(ends[1]);
    channel = ends[0];
    if (pid < 0) {
        Stop(JUDAS_JOB_FAILED, "Cannot fork worker.");
        return;
    }
    state = JUDAS_JOB_RUNNING;
    deadline = Clock::now() + (snapshot>=0 ? 15s : 900s);
    heartbeat = Clock::now() + 5s;
#else
    Stop(JUDAS_JOB_FAILED, "Local workers require Linux.");
#endif
}

void EditorProcessJob::Request(uint32_t action) {
    if (command.empty() || finalPacket)
        return;
    const char *packet = nullptr;
    if ((action == JUDAS_JOB_START || action == JUDAS_JOB_RESTORE) && pid < 0) {
        Start();
        packet = action == JUDAS_JOB_START ? "v1 start" : "v1 restore";
    } else if (action == JUDAS_JOB_PAUSE && state == JUDAS_JOB_RUNNING) {
        state = JUDAS_JOB_PAUSING;
        transition = Clock::now() + 5s;
        packet = "v1 pause";
    } else if (action == JUDAS_JOB_RESUME && state == JUDAS_JOB_PAUSED) {
        state = JUDAS_JOB_RUNNING;
        packet = "v1 resume";
    } else if (action == JUDAS_JOB_CANCEL && pid > 0 && state != JUDAS_JOB_CANCELLING) {
        state = JUDAS_JOB_CANCELLING;
        transition = Clock::now() + 2s;
        packet = "v1 cancel";
    }
#if defined(__linux__) && !defined(__ANDROID__)
    if (pid > 0 && packet && send(channel, packet, std::strlen(packet), MSG_DONTWAIT | MSG_NOSIGNAL) < 0)
        Stop(JUDAS_JOB_FAILED, "Cannot send worker request.");
#else
    (void)packet;
#endif
}

namespace {
template <class T> bool Field(std::string_view &line, T &value) {
    const auto space = line.find(' ');
    if (space == std::string_view::npos)
        return false;
    const auto end = line.data() + space;
    auto result = std::from_chars(line.data(), end, value);
    line.remove_prefix(space + 1);
    return result.ec == std::errc{} && result.ptr == end;
}
}

bool EditorProcessJob::Receive(const char *data, size_t length) {
    std::string_view line(data, length);
    if (finalPacket || line.substr(0, 3) != "v1 ")
        return false;
    line.remove_prefix(3);
    uint32_t seq, count, limit;
    double value;
    if (!Field(line, seq) || seq != sequence + 1 || seq > 100000 ||
        !Field(line, count) || count < completed || !Field(line, limit) || !limit ||
        limit > 10000000 || count > limit || (total && limit != total) ||
        !Field(line, value) || !std::isfinite(value) || std::abs(value) > 1e12)
        return false;
    if (line == "paused" && state == JUDAS_JOB_PAUSING)
        state = JUDAS_JOB_PAUSED;
    else if (line == "done" && count == limit && state != JUDAS_JOB_PAUSED)
        finalPacket = true;
    else if (line == "cancelled" && state == JUDAS_JOB_CANCELLING)
        finalPacket = true;
    else if (line == "failed" || line == "storage" || line == "checkpoint") {
        Stop(JUDAS_JOB_FAILED, line == "storage" ? "Worker storage limit." :
             line == "checkpoint" ? "Incompatible or invalid checkpoint." : "Worker reported failure.");
        return true;
    } else if (line != "progress" || (state == JUDAS_JOB_PAUSED && count != completed))
        return false;
    if (finalPacket && line == "done")
        state = JUDAS_JOB_RUNNING;
    completed = count;
    total = limit;
    metric = value;
    sequence = seq;
    heartbeat = Clock::now() + 5s;
    return true;
}

void EditorProcessJob::Poll() {
#if defined(__linux__) && !defined(__ANDROID__)
    if (pid <= 0)
        return;
    auto now = Clock::now();
    if (now >= deadline || now >= heartbeat ||
        ((state == JUDAS_JOB_CANCELLING || state == JUDAS_JOB_PAUSING) && now >= transition)) {
        Stop(JUDAS_JOB_FAILED, "Worker timed out.");
        return;
    }
    for (int i = 0; i < 16; ++i) {
        char packet[128];
        ssize_t n = recv(channel, packet, sizeof packet, MSG_DONTWAIT | MSG_TRUNC);
        if (n < 0 && (errno == EAGAIN || errno == EINTR))
            return;
        if (!n) {
            siginfo_t status{};
            if (waitid(P_PID, pid, &status, WEXITED | WNOHANG | WNOWAIT) < 0) {
                if (errno != EINTR)
                    Stop(JUDAS_JOB_FAILED, "Worker wait failed.");
                return;
            }
            if (!status.si_pid)
                return;
            if (!finalPacket || status.si_code != CLD_EXITED || status.si_status != 0)
                Stop(JUDAS_JOB_FAILED, "Worker exited without a clean result.");
            else
                Stop(state == JUDAS_JOB_CANCELLING ? JUDAS_JOB_CANCELLED : JUDAS_JOB_DONE, "");
            return;
        }
        if (n < 0 || n > 128 || !Receive(packet, static_cast<size_t>(n))) {
            Stop(JUDAS_JOB_FAILED, "Invalid worker message.");
            return;
        }
        if (pid < 0)
            return;
    }
#endif
}

void EditorProcessJob::Draw(EditorPluginHost &host, EditorContext &context) {
    const bool edit = context.project.IsLoaded() && context.phase == EditorPanelPhase::Edit;
    if (!edit)
        Reset();
    Poll();
    uint32_t action = JUDAS_JOB_NONE;
    JudasProcessUI ui{{}, edit && !command.empty(), state, completed, total, metric, error.c_str(), &action};
    if (host.DrawPanel(&ui.panel) && ui.available && edit)
        Request(action);
}
