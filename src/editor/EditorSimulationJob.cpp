#include "EditorSimulationJob.h"
#include "EditorContext.h"
#include "EditorPluginHost.h"
#include "EngineHost.h"
#include "PhysicsWorld.h"
#include "Project.h"
#include <algorithm>
#include <cmath>

using Clock = std::chrono::steady_clock;
namespace {
constexpr float step = 1.f / 120.f;
constexpr unsigned batch = 16;
}

struct EditorSimulationJob::Drop {
    PhysicsWorld world;
    BodyHandle ball;
    float y, speed = 0;
    unsigned done = 0;
    const unsigned limit;
    const Clock::time_point deadline = Clock::now() + std::chrono::seconds(10);

    explicit Drop(const JudasDropRequest &request) : y(request.height), limit(request.steps) {}

    void Advance(JobContext &job) {
        if (!done) {
            if (!world.Init() || !world.CreateStaticBox({0, -.5f, 0}, {4, .5f, 4}, .6f, 0).IsValid()) {
                job.SetError("Could not create the drop floor.");
                return;
            }
            ball = world.CreateDynamicSphere({0, y, 0}, .25f, 1, .6f, 0);
            if (!ball.IsValid()) {
                job.SetError("Could not create the drop sphere.");
                return;
            }
        }
        const auto end = std::min(limit, done + batch);
        for (; done < end; ++done) {
            if (job.CancelRequested()) {
                job.ReportCancelled();
                return;
            }
            if (Clock::now() >= deadline) {
                job.SetError("Drop exceeded ten seconds.");
                return;
            }
            world.ApplyLinearAcceleration(ball, {0, -9.81f, 0}, step);
            world.Step(step);
            y = world.GetTransform(ball).position.y;
            const float downward = -world.GetLinearVelocity(ball).y;
            if (!std::isfinite(y) || !std::isfinite(downward)) {
                job.SetError("Invalid physics result.");
                return;
            }
            speed = std::max(speed, downward);
        }
    }
};

void EditorSimulationJob::Stop(uint32_t terminal, std::string message) {
    if (handle.IsValid()) {
        jobs->Cancel(handle);
        // Running batches retain just their private world, observe cancellation
        // before the next step and retire through JobSystem's bounded history.
        jobs->Forget(handle);
    }
    drop.reset();
    jobs = nullptr;
    handle = {};
    state = terminal;
    error = std::move(message);
}

void EditorSimulationJob::Reset() {
    Stop(JUDAS_DROP_IDLE);
    completed = total = 0;
    height = peak = 0;
}

void EditorSimulationJob::Submit() {
    handle = jobs->Submit([data = drop](JobContext &job) { data->Advance(job); },
                          JobPriority::Low, "Editor sphere drop");
    if (!handle.IsValid())
        Stop(JUDAS_DROP_FAILED, "Worker pool unavailable.");
}

void EditorSimulationJob::Poll() {
    if (!handle.IsValid())
        return;
    if (Clock::now() >= drop->deadline) {
        Stop(JUDAS_DROP_FAILED, "Drop exceeded ten seconds.");
        return;
    }
    const auto status = jobs->StateOf(handle);
    if (status == JobState::Queued || status == JobState::Running)
        return;
    if (status != JobState::Completed) {
        auto message = jobs->ErrorOf(handle);
        Stop(JUDAS_DROP_FAILED, message.empty() ? "Worker stopped before completion." : message);
        return;
    }
    jobs->Forget(handle);
    handle = {};
    completed = drop->done;
    if (completed == total) {
        height = drop->y;
        peak = drop->speed;
        Stop(JUDAS_DROP_COMPLETE);
    }
}

void EditorSimulationJob::Draw(EditorPluginHost &plugin, EditorContext &context) {
    const bool available = context.project.IsLoaded() && context.phase == EditorPanelPhase::Edit;
    if (!available)
        Reset();
    Poll();
    JudasDropRequest request{};
    JudasSimulationUI view{{}, available, state, completed, total, height, peak, error.c_str(), &request};
    if (!plugin.DrawPanel(&view.panel))
        request = {}; // A hidden panel submits nothing but an existing job keeps advancing.
    if (!available)
        return;
    if (request.action == JUDAS_DROP_CANCEL && state == JUDAS_DROP_RUNNING) {
        Stop(JUDAS_DROP_CANCELLED);
        return;
    }
    if (request.action != JUDAS_DROP_NONE) {
        if (state == JUDAS_DROP_RUNNING) {
            error = "A drop is already running.";
        } else {
            Reset();
            if (request.action != JUDAS_DROP_START || !request.steps || request.steps > 1200 ||
                !std::isfinite(request.height) || request.height < .25f || request.height > 20) {
                Stop(JUDAS_DROP_FAILED, "Expected a drop of 1-1200 steps from 0.25-20 metres.");
                return;
            }
            jobs = &context.host.Jobs();
            drop = std::make_shared<Drop>(request);
            total = request.steps;
            state = JUDAS_DROP_RUNNING;
        }
    }
    // At most one small worker batch per editor frame. Hidden panels still poll.
    if (state == JUDAS_DROP_RUNNING && !handle.IsValid())
        Submit();
}
