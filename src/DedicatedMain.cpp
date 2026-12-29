#include "BuildIdentity.h"
#include "../third_party/nlohmann/json.hpp"
#include "SaveService.h"
#include "ScriptSystem.h"
#include "AssetDatabase.h"
#include "InputSystem.h"
#include "JobSystem.h"
#include "LocalMultiplayer.h"
#include "NetworkSession.h"
#include "PerformanceProfiler.h"
#include "Project.h"
#include "ResourceManager.h"
#include "RuntimeWorld.h"
#include "scripting/compiled/ModuleHost.h"
#include "Scene.h"
#include "SceneSerialization.h"
#include "SceneSession.h"
#include "WorldStreaming.h"
#include "modding/ModRuntime.h"
#include "Simulation.h"
#include "SimulationTiming.h"

#include <algorithm>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>

namespace {
volatile std::sig_atomic_t stopRequested = 0;

#ifdef __linux__
// A process signal may run on a worker. Only publish the desired state here.
static_assert(std::atomic<bool>::is_always_lock_free);
std::atomic<bool> holdRequested{false};
void RequestHold(int) { holdRequested.store(true, std::memory_order_relaxed); }
void RequestResume(int) { holdRequested.store(false, std::memory_order_relaxed); }
#endif

#ifdef SIGUSR2
volatile std::sig_atomic_t statusRequested = 0;
void RequestStatus(int) { statusRequested = 1; }
#endif

volatile std::sig_atomic_t checkpointRequested = 0;
#ifdef SIGUSR1
void RequestCheckpoint(int) { checkpointRequested = 1; }
#endif

void RequestStop(int reason) {
    if (!stopRequested) stopRequested = reason;
}

unsigned ParsePort(const char* text) {
    const std::string value(text);
    unsigned port = 0;
    const auto result = std::from_chars(value.data(), value.data() + value.size(), port);
    if (result.ec != std::errc{} || result.ptr != value.data() + value.size() || !port || port > 65535)
        throw std::invalid_argument("port must be an integer in 1..65535");
    return port;
}

double ParseDuration(const char* text) {
    char* end = nullptr;
    const double seconds = std::strtod(text, &end);
    if (end == text || *end || !std::isfinite(seconds) || seconds < 0)
        throw std::invalid_argument("duration must be finite nonnegative seconds (0 runs until interrupted)");
    return seconds;
}

struct Slots {
    std::string checkpoint, restore, regionLoadout;
    unsigned interval = 300;
    bool saveOnStop = false;
    unsigned statusSeconds = 0;
    bool admissionControl = false;
};

int RunDedicated(const std::string& projectPath, unsigned port, double duration, const Slots& slots) {
    using Clock = std::chrono::steady_clock;
    ProfileRun profile("dedicated");
    Project project;
    std::string error;
    if (!project.Load(projectPath, error)) throw std::runtime_error("Project: " + error);
    const bool streamed = !project.Settings().worldManifest.empty();
    if (streamed != !slots.regionLoadout.empty())
        throw std::runtime_error("world manifest and --stream-regions base|SIGNATURE must be supplied together");
    if (streamed) {
        if (!JudasMods::PrepareSession(project, false, error)) throw std::runtime_error(error);
        const auto mods = project.ModSession();
        const std::string actual = mods ? mods->snapshot.resolution.signature : "base";
        if (actual != slots.regionLoadout)
            throw std::runtime_error("dedicated region loadout mismatch, resolved " + actual);
        if (mods) for (const auto& selection : mods->snapshot.resolution.ordered)
            if (selection.package->manifest.executable)
                throw std::runtime_error("dedicated regions require data-only mods");
    } else if (!project.Settings().modContract.empty() || project.ModSession()) {
        throw std::runtime_error("dedicated hosting of mod-enabled projects requires a streamed world");
    }
    if (project.StartupScenePath().empty())
        throw std::runtime_error("dedicated hosting requires an authored startup scene");

    Scene scene;
    if (!LoadSceneFromFile(project.StartupScenePath(), scene, error))
        throw std::runtime_error("Scene: " + error);
    AssetDatabase assets;
    if (project.ModSession()) assets = project.ModSession()->assets;
    else assets.Scan(project.RootDir(), project.AssetsDir());
    for (const auto& problem : assets.Problems())
        std::fprintf(stderr, "Asset problem: %s: %s\n", problem.path.c_str(), problem.message.c_str());

    // Deliberately no EngineHost, Window, SDL initialization, renderer, graphics
    // context or audio device. Required collision/script resources still use
    // the normal asset database and owner-thread worker publication service.
    // Declaration order keeps worlds and script teardown ahead of resources,
    // and resources ahead of the worker pool even if startup throws.
    JobSystem jobs(2);
    ResourceManager resources(nullptr, &assets, &jobs);
    JudasCompiled::ModuleHost::Lease scripts;
    if (!JudasCompiled::ModuleHost::Acquire(assets, scripts, error))
        throw std::runtime_error("Cannot compile server scripts: " + error);
    auto control = std::make_shared<SceneSession>(project, project.StartupScenePath());
    auto owner = std::make_unique<RuntimeWorld>();
    owner->audioGroups = project.Settings().audio;
    owner->SetSceneControl(control);
    owner->ConfigureProject(project.Settings());
    if (!owner->Build(scene, &resources, error, &project.Settings().classification,
                     &project.Settings().navigation))
        throw std::runtime_error("World: " + error);
    // This service is private to the operator. Script requests still use
    // SceneSession's ordinary guarded service and cannot select server slots.
    std::unique_ptr<SaveService> service;
    if (!slots.checkpoint.empty() || !slots.restore.empty()) {
        if (project.Settings().saveMode != "world")
            throw std::runtime_error("dedicated checkpoints require full-world saves");
        service = std::make_unique<SaveService>(*control, resources, false, SaveService::Scope::Dedicated);
    }
    auto request = [&](const char* operation, const std::string& slot) {
        error.clear();
        auto id = service->Request(operation, slot, slot, "{}", error);
        if (!id) throw std::runtime_error(std::string(operation) + " " + slot + ": " + error);
        return id;
    };
    auto advance = [&](uint64_t id, bool verifyWrite = false) {
        service->AdvanceDedicated(owner, error, verifyWrite);
        const auto* status = service->Status(id);
        if (!status || status->state == "failed" || status->state == "cancelled")
            throw std::runtime_error("dedicated checkpoint failed: " + (status ? status->error : error));
        return status->state == "completed";
    };
    bool recovered = false;
    if (!slots.restore.empty()) {
        auto id = request("load", slots.restore);
        while (!advance(id)) {
            resources.Pump();
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        recovered = service->Status(id)->recovered;
    }
    auto& world = *owner;
    // Restore publishes its own coordinator. Never start one on the discarded world.
    if (streamed && !control->Streaming(world, error))
        throw std::runtime_error("Dedicated world manifest: " + error);
    world.Network().SetLaunch("host", streamed ? "127.0.0.1" : "0.0.0.0", port, true);
    InputSystem input;
    if (!input.SetMap(project.Settings().input, error))
        throw std::runtime_error("Input: " + error);
    if (!slots.restore.empty()) {
        // Host() only queues the handshake. Run every restore callback and
        // reject faults before the first network pump can bind a socket.
        world.StartScripts(&input);
        if (auto* scripts = world.Scripts()) {
            for (const auto& diagnostic : scripts->Diagnostics())
                throw std::runtime_error("dedicated restore callback: " + diagnostic.message);
        }
        std::printf("Dedicated restored slot=%s recovered=%d before network startup\n",
                    slots.restore.c_str(), int(recovered));
    }
#ifdef SIGUSR1
    if (!slots.checkpoint.empty()) std::signal(SIGUSR1, RequestCheckpoint);
#endif
    uint64_t pending = 0;
    enum Trigger : unsigned { Manual = 1, Timer = 2, Disconnect = 4, Final = 8 };
    unsigned queued = 0, writing = 0;
    uint64_t disconnects = 0;
    double nextSave = slots.interval;
    bool stopping = false;
    size_t finalBytes = 0;
    std::string finalError;
    uint64_t commits = 0, failures = 0;
    size_t lastBytes = 0;
    Clock::time_point lastCommit;
    const char* lastResult = "none";
    auto checkpoint = [&] {
        try {
            if (!stopping && checkpointRequested) {
                checkpointRequested = 0;
                queued |= Manual;
            }
            // An in-flight image may predate the departure. Keep one trailing
            // capture for all events arriving while the worker is busy.
            if (!pending && queued) {
                writing = queued;
                queued = 0;
                pending = request("save", slots.checkpoint);
            }
            // The frozen simulation cannot complete a partial install/unload.
            // Drain any immutable image already in flight, refuse new capture.
            if (stopping && pending && service->Status(pending)->state == "queued" &&
                streamed && !control->StreamingIfLoaded()->SaveReady())
                throw std::runtime_error("streaming transaction pending at shutdown");
            if (pending && advance(pending, (writing & Final) != 0)) {
                ++commits;
                lastCommit = Clock::now();
                lastResult = "committed";
                lastBytes = service->Status(pending)->bytes;
                if (writing & Final) finalBytes = lastBytes;
                std::printf("Dedicated checkpoint committed slot=%s bytes=%zu timer=%d disconnect=%d manual=%d\n",
                            slots.checkpoint.c_str(), service->Status(pending)->bytes,
                            int(bool(writing & Timer)), int(bool(writing & Disconnect)), int(bool(writing & Manual)));
                std::fflush(stdout);
                pending = 0;
            }
        } catch (const std::runtime_error& failure) {
            ++failures;
            lastResult = "refused";
            if (writing & Final) finalError = failure.what();
            // A failed operator write must not take connected players offline.
            std::fprintf(stderr, "Dedicated checkpoint refused slot=%s: %s\n",
                         slots.checkpoint.c_str(), failure.what());
            pending = 0;
        }
    };
#ifdef SIGUSR2
    // A mistaken status request must not terminate an initialized quiet host.
    std::signal(SIGUSR2, slots.statusSeconds ? RequestStatus : SIG_IGN);
#endif
    bool admissionHeld = false;
#ifdef __linux__
    if (slots.admissionControl) {
        if (std::signal(SIGRTMIN, RequestHold) == SIG_ERR ||
            std::signal(SIGRTMIN + 1, RequestResume) == SIG_ERR)
            throw std::runtime_error("cannot register admission signals");
        std::printf("Dedicated admission enabled holdSignal=%d resumeSignal=%d\n", SIGRTMIN, SIGRTMIN + 1);
    }
#endif
    std::signal(SIGINT, RequestStop);
    std::signal(SIGTERM, RequestStop);
    std::printf("Judas dedicated initialized: project=%s port=%u fixedHz=60 duration=%.3f\n",
                project.ProjectFile().c_str(), port, duration);
    std::printf("No display, renderer or audio device; project scripts own host startup and gameplay.\n");
    std::fflush(stdout);

    const auto started = Clock::now();
    auto previous = started;
    double accumulator = 0;
    std::uint64_t steps = 0;
    double discardedSeconds = 0;
    auto lastReport = started;
    uint64_t reportedSteps = 0;
    double nextReport = slots.statusSeconds;
#ifdef SIGUSR2
    double nextRequest = 0;
#endif
    auto reportStatus = [&](Clock::time_point sample, bool requested) {
        using Json = nlohmann::json;
        const auto* net = world.NetworkIfLoaded();
        const auto stats = net ? net->Stats() : NetworkSession::Statistics{};
        const auto& transport = stats.transport;
        size_t connected = 0;
        Json roster = Json::array();
        if (net && net->Mode() == "host") {
            // Host options cap peers (including reservations) at 24.
            for (const auto& peer : net->Peers()) {
                if (peer.id == "host") continue;
                if (peer.connected) ++connected;
                if (slots.admissionControl)
                    roster.push_back({{"id", peer.id}, {"connected", peer.connected}});
            }
        }
        const double window = std::chrono::duration<double>(sample - lastReport).count();
        const auto* active = pending ? service->Status(pending) : nullptr;
        Json status = {
            {"schema", 1}, {"requested", requested},
            {"uptimeSeconds", std::chrono::duration<double>(sample - started).count()},
            {"fixedSteps", steps}, {"windowSeconds", window},
            {"fixedHz", window > 0 ? (steps - reportedSteps) / window : 0.0},
            {"discardedCatchupSeconds", discardedSeconds},
            {"network", {
                {"status", net ? net->Status() : "offline"}, {"port", net ? net->Port() : 0},
                {"connectedClients", connected}, {"disconnects", net ? net->HostDisconnectCount() : 0},
                {"replicatedEntities", stats.entities}, {"snapshotCycles", stats.snapshots},
                {"rejected", stats.rejected}, {"bytesSent", transport.bytesSent},
                {"bytesReceived", transport.bytesReceived}, {"transportRejected", transport.rejected},
                {"dropped", transport.dropped}, {"backpressure", transport.backpressure}
            }},
            {"checkpoint", {
                {"slot", slots.checkpoint.empty() ? Json(nullptr) : Json(slots.checkpoint)},
                {"state", active ? active->state : slots.checkpoint.empty() ? "disabled" : "idle"},
                {"waitingFor", active ? active->waitingFor : ""}, {"queued", queued != 0},
                {"saveOnStop", slots.saveOnStop}, {"timerSeconds", slots.checkpoint.empty() ? 0u : slots.interval},
                {"lastResult", lastResult}, {"commits", commits}, {"failures", failures},
                {"lastCommitBytes", lastBytes},
                {"lastCommitAgeSeconds", commits ? Json(std::chrono::duration<double>(sample-lastCommit).count()) : Json(nullptr)},
                {"restore", slots.restore.empty() ? "none" : recovered ? "previous" : "primary"}
            }}
        };
        if (slots.admissionControl) {
            status["admission"] = {
                {"held", admissionHeld}, {"reason", admissionHeld ? Json("maintenance") : Json(nullptr)},
                {"refusals", net ? net->AdmissionRefusals() : 0}, {"roster", std::move(roster)}
            };
        }
        std::printf("Dedicated status %s\n", status.dump().c_str());
        std::fflush(stdout);
        lastReport = sample;
        reportedSteps = steps;
    };
    while (!stopRequested) {
        const auto now = Clock::now();
        const double elapsed = std::chrono::duration<double>(now - started).count();
        if (duration > 0 && elapsed >= duration) break;
        ProfileFrame frame("dedicated");
        const auto delta = std::chrono::duration<double>(now - previous).count();
        previous = now;
        const auto frameSeconds = std::min(delta, double(SimulationTiming::kMaxFrameDeltaTime));
        input.BeginFrame();
        resources.Pump();
#ifdef __linux__
        if (slots.admissionControl) {
            admissionHeld = holdRequested.load(std::memory_order_relaxed);
            world.Network().SetAdmissionHold(admissionHeld);
        }
#endif
        world.PumpNetwork(elapsed);
        world.UpdateScripts(&input, static_cast<float>(frameSeconds));
        accumulator += frameSeconds;
        int stepsThisFrame = 0;
        while (accumulator >= SimulationTiming::kFixedTimestep &&
               stepsThisFrame < SimulationTiming::kMaxPhysicsStepsPerFrame) {
            input.BeginFixedStep();
            if (auto* players = world.PlayersIfLoaded()) players->BeginFixedStep();
            StepAuthoritativeWorld(world, input, SimulationTiming::kFixedTimestep);
            accumulator -= SimulationTiming::kFixedTimestep;
            ++stepsThisFrame;
            ++steps;
        }
        // Owner-thread boundary after completed fixed updates. Only immutable
        // chunks cross to the storage worker. No socket state is serialized.
        if (streamed) control->AdvanceStreaming(world, false);
        if (!slots.checkpoint.empty()) {
            if (auto* net = world.NetworkIfLoaded()) {
                const auto count = net->HostDisconnectCount();
                if (count != disconnects) queued |= Disconnect;
                disconnects = count;
            }
            if (slots.interval && elapsed >= nextSave) {
                queued |= Timer;
                nextSave = elapsed + slots.interval;
            }
            if (stepsThisFrame) checkpoint();
        }
        const bool capped = stepsThisFrame == SimulationTiming::kMaxPhysicsStepsPerFrame;
        const auto discarded = capped ? accumulator : 0;
        PerformanceProfiler::Get().FixedState(accumulator, capped, discarded, false);
        if (capped) {
            discardedSeconds += accumulator;
            accumulator = 0;
        }
        if (slots.statusSeconds) {
            bool requested = false;
#ifdef SIGUSR2
            if (statusRequested && elapsed >= nextRequest) {
                statusRequested = 0;
                nextRequest = elapsed + 0.25;
                requested = true;
            }
#endif
            if (requested || elapsed >= nextReport) {
                reportStatus(Clock::now(), requested);
                if (elapsed >= nextReport) nextReport = elapsed + slots.statusSeconds;
            }
        }
        // Wall-time pacing matches the ordinary 60 Hz simulation. Never run a
        // busy synthetic-time server or accumulate an unbounded catch-up queue.
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    // No more network pumps, script updates or simulation steps. Keep the
    // listening session alive until CaptureDedicated has taken its snapshot.
    stopping = true;
    const auto reason = stopRequested;
    const char* cause = reason == SIGTERM ? "SIGTERM" : reason == SIGINT ? "SIGINT" : "duration";
    if (checkpointRequested) queued |= Manual;
    if (slots.saveOnStop) {
        if (!steps) {
            finalError = "no completed authoritative step";
            queued = 0;
        } else if (pending && service->Status(pending)->state == "queued") {
            // Identity/resources are still preparing. This request has no
            // immutable image yet, so its capture will see the frozen world.
            writing |= queued | Final;
            queued = 0;
        } else {
            queued |= Final;
        }
        std::printf("Dedicated stopping reason=%s slot=%s fixedSteps=%llu pending=%s\n",
                    cause, slots.checkpoint.c_str(), static_cast<unsigned long long>(steps),
                    pending ? service->Status(pending)->state.c_str() : "none");
        std::fflush(stdout);
    }
    const auto deadline = Clock::now() + std::chrono::seconds(65);
    while (pending || queued) {
        if (slots.saveOnStop && Clock::now() >= deadline) {
            // A stuck storage worker cannot safely be detached or joined.
            // Never acknowledge an indeterminate commit. Atomic storage keeps
            // the previous generation recoverable even on an abrupt exit.
            std::fprintf(stderr, "Dedicated final checkpoint failed reason=%s slot=%s fixedSteps=%llu "
                         "error=shutdown timeout, commit unknown\n", cause, slots.checkpoint.c_str(),
                         static_cast<unsigned long long>(steps));
            std::fflush(stderr);
            std::_Exit(2);
        }
        resources.Pump();
        checkpoint();
        if (pending) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    if (slots.saveOnStop) {
        if (!finalBytes && finalError.empty()) finalError = "missing verified checkpoint";
        const bool ok = finalError.empty();
        auto* stream = ok ? stdout : stderr;
        std::fprintf(stream, "Dedicated final checkpoint %s reason=%s slot=%s fixedSteps=%llu bytes=%zu%s%s\n",
                     ok ? "verified" : "failed", cause, slots.checkpoint.c_str(),
                     static_cast<unsigned long long>(steps), finalBytes, ok ? "" : " error=", finalError.c_str());
        std::fflush(stream);
    }
    world.EndScripts();
    world.Destroy();
    service.reset();
    owner.reset();
    control.reset(); // release region jobs and resource leases before shutdown
    resources.Shutdown();
    jobs.Shutdown();
    std::printf("Judas dedicated stopped: fixedSteps=%llu discardedCatchupSeconds=%.6f\n",
                static_cast<unsigned long long>(steps), discardedSeconds);
    return finalError.empty() ? 0 : 2;
}
} // namespace

int main(int argc, char** argv) {
    if (HandleBuildIdentityArguments(argc, argv, "server")) return 0;
    if (argc < 2) {
        std::fprintf(stderr, "Usage: judas_server project.judasproj [port=27999] [seconds=0] [--checkpoint SLOT [--save-on-stop]] [--autosave-seconds N] [--restore SLOT] [--status-seconds N [--admission-control]] [--stream-regions base|SIGNATURE]\n");
        return 1;
    }
    try {
        int i = 2;
        auto positional = [&]{ return i < argc && std::string(argv[i]).rfind("--",0) != 0; };
        unsigned port = positional() ? ParsePort(argv[i++]) : 27999;
        double duration = positional() ? ParseDuration(argv[i++]) : 0;
        Slots slots;
        bool configured = false, statusConfigured = false;
        while (i < argc) {
            std::string option = argv[i++];
            if (option == "--stream-regions") {
                if (!slots.regionLoadout.empty() || i == argc || !*argv[i])
                    throw std::invalid_argument("provide --stream-regions base|SIGNATURE once");
                slots.regionLoadout = argv[i++];
                continue;
            }
#ifdef __linux__
            if (option == "--admission-control") {
                if (slots.admissionControl) throw std::invalid_argument("repeated --admission-control");
                slots.admissionControl = true;
                continue;
            }
#endif
            if (option == "--status-seconds") {
                if (statusConfigured || i == argc)
                    throw std::invalid_argument("provide --status-seconds N once");
                statusConfigured = true;
                const std::string value(argv[i++]);
                const auto end = value.data() + value.size();
                const auto parsed = std::from_chars(value.data(), end, slots.statusSeconds);
                if (parsed.ec != std::errc{} || parsed.ptr != end)
                    throw std::invalid_argument("status interval must be whole nonnegative seconds");
                continue;
            }
            if (option == "--save-on-stop") {
                if (slots.saveOnStop) throw std::invalid_argument("repeated --save-on-stop");
                slots.saveOnStop = true;
                continue;
            }
            if (option == "--autosave-seconds" && !configured && i < argc) {
                configured = true;
                const std::string value(argv[i++]);
                const auto end = value.data() + value.size();
                const auto parsed = std::from_chars(value.data(), end, slots.interval);
                if (parsed.ec != std::errc{} || parsed.ptr != end)
                    throw std::invalid_argument("autosave interval must be whole nonnegative seconds");
                continue;
            }
            if (i == argc || !SaveStorage::ValidSlot(argv[i]))
                throw std::invalid_argument("missing or invalid dedicated slot");
            if (option == "--restore" && slots.restore.empty()) slots.restore = argv[i++];
#ifdef SIGUSR1
            else if (option == "--checkpoint" && slots.checkpoint.empty()) slots.checkpoint = argv[i++];
#endif
            else throw std::invalid_argument("unknown or repeated dedicated option: " + option);
        }
        if (slots.admissionControl && !slots.statusSeconds)
            throw std::invalid_argument("--admission-control requires positive --status-seconds");
        if (slots.saveOnStop && slots.checkpoint.empty())
            throw std::invalid_argument("--save-on-stop requires --checkpoint SLOT");
        if (configured && slots.checkpoint.empty())
            throw std::invalid_argument("--autosave-seconds requires --checkpoint SLOT");
        return RunDedicated(argv[1], port, duration, slots);
    } catch (const std::exception& error) {
        std::fprintf(stderr, "Judas dedicated: %s\n", error.what());
        return 1;
    }
}
