#include "BuildIdentity.h"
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
#include "Simulation.h"
#include "SimulationTiming.h"

#include <algorithm>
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

volatile std::sig_atomic_t checkpointRequested = 0;
#ifdef SIGUSR1
void RequestCheckpoint(int) { checkpointRequested = 1; }
#endif

void RequestStop(int) {
    stopRequested = 1;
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
    std::string checkpoint, restore;
    unsigned interval = 300;
};

int RunDedicated(const std::string& projectPath, unsigned port, double duration, const Slots& slots) {
    using Clock = std::chrono::steady_clock;
    ProfileRun profile("dedicated");
    Project project;
    std::string error;
    if (!project.Load(projectPath, error)) throw std::runtime_error("Project: " + error);
    if (!project.Settings().worldManifest.empty())
        throw std::runtime_error("dedicated hosting of composed/streamed worlds is not supported yet");
    if (!project.Settings().modContract.empty() || project.ModSession())
        throw std::runtime_error("dedicated hosting of mod-enabled projects is not supported yet");
    if (project.StartupScenePath().empty())
        throw std::runtime_error("dedicated hosting requires an authored startup scene");

    Scene scene;
    if (!LoadSceneFromFile(project.StartupScenePath(), scene, error))
        throw std::runtime_error("Scene: " + error);
    AssetDatabase assets;
    assets.Scan(project.RootDir(), project.AssetsDir());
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
    auto advance = [&](uint64_t id) {
        service->AdvanceDedicated(owner, error);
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
    world.Network().SetLaunch("host", "0.0.0.0", port, true);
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
    enum Trigger : unsigned { Manual = 1, Timer = 2, Disconnect = 4 };
    unsigned queued = 0, writing = 0;
    uint64_t disconnects = 0;
    double nextSave = slots.interval;
    auto checkpoint = [&] {
        try {
            if (checkpointRequested) {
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
            if (pending && advance(pending)) {
                std::printf("Dedicated checkpoint committed slot=%s bytes=%zu timer=%d disconnect=%d manual=%d\n",
                            slots.checkpoint.c_str(), service->Status(pending)->bytes,
                            int(bool(writing & Timer)), int(bool(writing & Disconnect)), int(bool(writing & Manual)));
                std::fflush(stdout);
                pending = 0;
            }
        } catch (const std::runtime_error& failure) {
            // A failed operator write must not take connected players offline.
            std::fprintf(stderr, "Dedicated checkpoint refused slot=%s: %s\n",
                         slots.checkpoint.c_str(), failure.what());
            pending = 0;
        }
    };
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
        // Wall-time pacing matches the ordinary 60 Hz simulation. Never run a
        // busy synthetic-time server or accumulate an unbounded catch-up queue.
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    while (pending || queued || checkpointRequested) {
        resources.Pump();
        checkpoint();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    world.EndScripts();
    world.Destroy();
    resources.Shutdown();
    jobs.Shutdown();
    std::printf("Judas dedicated stopped: fixedSteps=%llu discardedCatchupSeconds=%.6f\n",
                static_cast<unsigned long long>(steps), discardedSeconds);
    return 0;
}
} // namespace

int main(int argc, char** argv) {
    if (HandleBuildIdentityArguments(argc, argv, "server")) return 0;
    if (argc < 2) {
        std::fprintf(stderr, "Usage: judas_server project.judasproj [port=27999] [seconds=0] [--checkpoint SLOT] [--autosave-seconds N] [--restore SLOT]\n");
        return 1;
    }
    try {
        int i = 2;
        auto positional = [&]{ return i < argc && std::string(argv[i]).rfind("--",0) != 0; };
        unsigned port = positional() ? ParsePort(argv[i++]) : 27999;
        double duration = positional() ? ParseDuration(argv[i++]) : 0;
        Slots slots;
        bool configured = false;
        while (i < argc) {
            std::string option = argv[i++];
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
        if (configured && slots.checkpoint.empty())
            throw std::invalid_argument("--autosave-seconds requires --checkpoint SLOT");
        return RunDedicated(argv[1], port, duration, slots);
    } catch (const std::exception& error) {
        std::fprintf(stderr, "Judas dedicated: %s\n", error.what());
        return 1;
    }
}
