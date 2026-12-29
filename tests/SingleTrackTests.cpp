// Exercise the authored rider through normal project loading and the fixed simulation loop.
#include "AssetDatabase.h"
#include "InputSystem.h"
#include "Project.h"
#include "ResourceManager.h"
#include "RuntimeWorld.h"
#include "SceneSerialization.h"
#include "SceneSession.h"
#include "Simulation.h"
#include "SceneFingerprint.h"
#include "ToolProcess.h"
#include "WorldPersistence.h"
#include "../third_party/nlohmann/json.hpp"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {
constexpr float Dt = 1.f / 60.f;
constexpr int KickFrame = 300;
constexpr SceneObjectId Road = 1, Frame = 3, Front = 4, Rear = 5;

void Require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

void CheckLayout(const Scene& scene, int expectedBodies = 2) {
    int bodies = 0, wheels = 0;
    for (const auto& object : scene.Objects()) {
        bodies += object.body.has_value();
        wheels += object.wheel.has_value();
        Require(!object.joint, "scene must have no stabilising joint");
    }
    Require(bodies == expectedBodies && wheels == 2, "expected only road bodies, chassis and two tyre contacts");
    for (const auto id : {Front, Rear}) {
        const auto* wheel = scene.Find(id);
        Require(wheel && wheel->wheel && !wheel->body && wheel->wheel->chassis == Frame &&
                wheel->wheel->mount.x == 0 && wheel->wheel->width < .04f,
                "expected narrow in-line tyre on the rider chassis");
    }
    Require(scene.Find(Front)->wheel->mount.z < 0 && scene.Find(Rear)->wheel->mount.z > 0,
            "front and rear tyres must be distinct along the wheelbase");
    const auto* road = scene.Find(Road);
    const auto* chassis = scene.Find(Frame);
    Require(road && road->body && road->body->motion == SceneBodyMotion::Static &&
            chassis && chassis->body && chassis->body->motion == SceneBodyMotion::Dynamic &&
            chassis->scripts.size() == 1, "expected dynamic scripted chassis and static road");
}

bool Loaded(const WheelInstance& wheel) {
    return wheel.state.contact && wheel.state.normalForce > 0;
}

struct Ride {
    RuntimeWorld world;
    InputSystem input;
    BodyHandle body;
    WheelInstance* front;
    WheelInstance* rear;

    Ride(const Project& project, const Scene& scene, ResourceManager& resources,
         const GameSnapshot* saved = nullptr, std::shared_ptr<SceneSession> session = nullptr) {
        std::string error;
        world.ConfigureProject(project.Settings());
        if (!world.Build(scene, &resources, error, nullptr, nullptr, saved != nullptr))
            throw std::runtime_error(error);
        if (session) world.SetSceneControl(std::move(session));
        if (saved) {
            if (!WorldPersistence::Prepare(world, error) || !WorldPersistence::Restore(world, saved->participants, error))
                throw std::runtime_error(error);
            WorldPersistence::Published(world);
        }
        world.UpdateScripts(&input, Dt);
        body = world.RuntimeBody(Frame);
        front = world.RuntimeWheel(Front);
        rear = world.RuntimeWheel(Rear);
        Require(body.IsValid() && front && rear, "bike missing at runtime");
    }

    void Step() {
        const bool supported = Loaded(*front) && Loaded(*rear);
        StepAuthoritativeWorld(world, input, Dt);
        const auto steer = front->command.steeringAngle;
        const auto torque = rear->command.driveTorque;
        Require(std::abs(steer) <= .55f && torque >= -20 && torque <= 28,
                "rider command out of bounds");
        const float brake = rear->command.brakeTorque;
        Require(brake >= 0 && brake <= 32 && (!brake || torque == 0), "brake out of range or driving against brake");
        if (!supported) Require(steer == 0 && torque == 0 && brake == 0, "held command after loss of support");
    }

    void Kick(float impulse) {
        const glm::vec3 forward = world.Physics().GetTransform(body).rotation * glm::vec3(0, 0, -1);
        world.Physics().ApplyAngularImpulse(body, forward * impulse);
    }
};

void CheckBalance(const Project& project, Scene scene, ResourceManager& resources, float impulse, bool assist) {
    if (!assist) {
        auto& properties = scene.Find(Frame)->scripts.front().properties;
        auto values = nlohmann::json::parse(properties);
        values["assist"] = false;
        properties = values.dump();
    }
    Ride ride(project, scene, resources);
    auto& physics = ride.world.Physics();
    const auto road = ride.world.RuntimeBody(Road);
    float peakLean = 0, settledLean = 0, peakSteer = 0, peakTyreImpulse = 0;
    float loadSum = 0, startZ = 0;
    int supportedSteps = 0;
    bool frameTouched = false;
    std::vector<PhysicsWorld::BodyContactSample> contacts;
    for (int i = 0; i < KickFrame + 240; ++i) {
        if (i == KickFrame) {
            Require(-physics.GetLinearVelocity(ride.body).z > 2.8f, "rider failed to reach low cruise speed");
            startZ = physics.GetTransform(ride.body).position.z;
            ride.Kick(impulse);
        }
        ride.Step();
        if (i < KickFrame) continue;
        const auto pose = physics.GetTransform(ride.body);
        const auto right = pose.rotation * glm::vec3(1, 0, 0);
        const auto up = pose.rotation * glm::vec3(0, 1, 0);
        const float lean = std::abs(glm::degrees(std::atan2(-right.y, up.y)));
        Require(std::isfinite(lean), "non-finite lean");
        peakLean = std::max(peakLean, lean);
        if (i >= KickFrame + 120) settledLean = std::max(settledLean, lean);
        peakSteer = std::max(peakSteer, std::abs(ride.front->command.steeringAngle));
        peakTyreImpulse = std::max(peakTyreImpulse, std::abs(ride.front->state.lateralImpulse));
        if (Loaded(*ride.front) && Loaded(*ride.rear)) {
            Require(ride.front->state.body.id == road.id && ride.rear->state.body.id == road.id,
                    "expected both contacts on the road");
            ++supportedSteps;
            loadSum += ride.front->state.normalForce + ride.rear->state.normalForce;
        }
        Require(physics.ReadBodyContactSample(ride.body, contacts), "unavailable frame contact sample");
        frameTouched |= !contacts.empty();
    }
    const float travel = startZ - physics.GetTransform(ride.body).position.z;
    const float meanLoad = loadSum / std::max(1, supportedSteps);
    std::cout << "assist=" << assist << " impulse_Nms=" << impulse << " peak_roll_deg=" << peakLean
              << " final_2s_max_roll_deg=" << settledLean << " two_loaded_ticks=" << supportedSteps
              << "/240 mean_loaded_N=" << meanLoad << " forward_travel_m=" << travel
              << " peak_steer_rad=" << peakSteer << " peak_front_lateral_Ns=" << peakTyreImpulse
              << " frame_touched=" << frameTouched << '\n';
    if (assist) {
        Require(peakLean > 1 && peakLean < 8 && settledLean < .25f, "roll disturbance did not settle");
        Require(peakSteer > .1f && peakTyreImpulse > .01f, "missing steering or physical tyre response");
        Require(supportedSteps == 240 && !frameTouched && meanLoad > 690 && meanLoad < 790,
                "bike must carry its weight on its two tyres throughout recovery");
        Require(travel > 11 && travel < 14, "bike did not continue along the road");
    } else {
        Require(peakSteer == 0 && peakLean > 75 && frameTouched && supportedSteps < 120,
                "unassisted bike should fall onto the frame after the same impulse");
    }
}

void CheckRoadEnd(const Project& project, Scene scene, ResourceManager& resources) {
    scene.Find(Road)->body->halfExtents.z = 12;
    Ride ride(project, scene, resources);
    int rearOnly = 0, airTicks = 0;
    bool activeAtEdge = false;
    for (int i = 0; i < KickFrame + 180; ++i) {
        if (i == KickFrame) ride.Kick(9);
        const bool frontWasLoaded = Loaded(*ride.front);
        ride.Step();
        if (i < KickFrame) continue;
        if (frontWasLoaded && !Loaded(*ride.front) && Loaded(*ride.rear))
            activeAtEdge |= std::abs(ride.front->command.steeringAngle) > .001f &&
                            ride.rear->command.driveTorque > .1f;
        if (!Loaded(*ride.front) && Loaded(*ride.rear)) ++rearOnly;
        if (rearOnly && !Loaded(*ride.front) && !Loaded(*ride.rear)) ++airTicks;
    }
    const auto height = ride.world.Physics().GetTransform(ride.body).position.y;
    const auto verticalSpeed = ride.world.Physics().GetLinearVelocity(ride.body).y;
    std::cout << "road_end rear_only_ticks=" << rearOnly << " airborne_ticks=" << airTicks
              << " final_height_m=" << height << " vertical_mps=" << verticalSpeed << '\n';
    Require(activeAtEdge && rearOnly > 2 && airTicks > 30 && height < -2 && verticalSpeed < -4,
            "expected steering, front-then-rear support loss and gravitational fall");
}
using Json = nlohmann::json;

struct RoadSample {
    glm::vec3 position;
    float heading, lean, speed;
};

RoadSample Sample(Ride& ride) {
    const auto pose = ride.world.Physics().GetTransform(ride.body);
    const auto f = pose.rotation * glm::vec3(0, 0, -1);
    const auto up = pose.rotation * glm::vec3(0, 1, 0);
    const auto right = pose.rotation * glm::vec3(1, 0, 0);
    return {pose.position, glm::degrees(std::atan2(f.x, -f.z)),
            glm::degrees(std::atan2(-right.y, up.y)), glm::length(ride.world.Physics().GetLinearVelocity(ride.body))};
}

// Store reference samples from the uninterrupted writer, alongside the original checkpoint.
Json Reference(const RoadSample& s, Ride& ride) {
    return {{"position", {s.position.x, s.position.y, s.position.z}}, {"heading", s.heading},
            {"lean", s.lean}, {"speed", s.speed}, {"frontSpin", ride.front->state.angularVelocity},
            {"rearSpin", ride.rear->state.angularVelocity}, {"steer", ride.front->command.steeringAngle},
            {"drive", ride.rear->command.driveTorque}, {"brake", ride.rear->command.brakeTorque}};
}

void AddCourse(Scene& scene, int sign, int delayTicks = 0) {
    auto& route = scene.CreateObject("Course requests");
    const Json config = {{"rider", {{"entity", std::to_string(Frame)}}},
                         {"heading", 15 * sign}, {"delayTicks", delayTicks}};
    route.scripts.push_back({1, "603f85b897ec41d8b8be46f67a2bee2f", true, config.dump()});
}

void SpeedRun(const Project& project, Scene scene, ResourceManager& resources, float cruise, int sign) {
    constexpr int kick = 840, turn = kick + 300, straighten = kick + 600, brake = kick + 960;
    AddCourse(scene, sign, kick);
    scene.Find(Road)->body->halfExtents.z = 300;
    auto& props = scene.Find(Frame)->scripts.front().properties;
    auto config = Json::parse(props);
    config["cruiseMps"] = cruise;
    props = config.dump();

    Ride ride(project, scene, resources);
    const auto road = ride.world.RuntimeBody(Road);
    std::vector<PhysicsWorld::BodyContactSample> contacts;
    float entry = 0, peakKick = 0, recoveredRoll = 0, recoveredHeading = 0, reached = 0;
    float turnBank = 0, turnX = 0, minLoad = 10000, lane = 0;
    RoadSample brakeStart{};
    for (int i = 1; i <= brake + 650; ++i) {
        if (i == kick) ride.Kick(sign * 9);
        ride.Step();
        const auto s = Sample(ride);
        Require(Loaded(*ride.front) && Loaded(*ride.rear) && ride.front->state.body.id == road.id &&
                ride.rear->state.body.id == road.id, "tyre lost road load");
        Require(ride.world.Physics().ReadBodyContactSample(ride.body, contacts) && contacts.empty(),
                "frame contact or unavailable contact sample");
        minLoad = std::min({minLoad, ride.front->state.normalForce, ride.rear->state.normalForce});
        if (i >= kick - 120 && i < kick) {
            Require(std::abs(s.speed - cruise) < .22f && std::abs(s.position.x) < .05f &&
                    std::abs(s.heading) < .25f && std::abs(s.lean) < .25f, "failed straight cruise");
            entry = s.speed;
        }
        if (i >= kick && i < turn) peakKick = std::max(peakKick, std::abs(s.lean));
        if (i >= turn - 60 && i < turn) {
            recoveredRoll = std::max(recoveredRoll, std::abs(s.lean));
            recoveredHeading = std::max(recoveredHeading, std::abs(s.heading));
        }
        if (i >= kick && i <= brake)
            Require(std::abs(s.speed - cruise) < .4f && std::abs(s.heading) < 17 &&
                    std::abs(s.lean) < 10, "departed from moving speed or attitude envelope");
        if (i == turn) turnX = s.position.x;
        if (i >= turn && i < straighten) turnBank = std::max(turnBank, s.lean * sign);
        if (i == straighten) reached = s.heading * sign;
        if (i == brake) {
            brakeStart = s;
            lane = (s.position.x - turnX) * sign;
        }
        if (i <= brake) continue;
        Require(ride.rear->command.brakeTorque == 24 && ride.rear->command.driveTorque == 0,
                "expected only service brake torque");
        const float drift = std::abs(s.position.x - brakeStart.position.x);
        Require(drift < .75f, "left destination lane under braking");
        if (s.speed >= .06f) continue;
        const float distance = brakeStart.position.z - s.position.z;
        std::cout << "target=" << cruise << " sign=" << sign << " entry=" << entry << " kickRoll=" << peakKick
                  << " settledRoll=" << recoveredRoll << " settledHeading=" << recoveredHeading
                  << " turnBank=" << turnBank << " reached=" << reached << " endHeading=" << brakeStart.heading
                  << " lane=" << lane << " brakeEntry=" << brakeStart.speed << " stopDist=" << distance
                  << " brakeDrift=" << drift << " endSpeed=" << s.speed << " brakeTicks=" << i - brake
                  << " minLoad=" << minLoad << " twoLoadedTicks=" << i << " frameContacts=0" << std::endl;
        Require(peakKick > 1 && peakKick < 5 && recoveredRoll < .5f && recoveredHeading < 1,
                "bike did not recover from roll impulse on its original heading");
        Require(std::abs(reached - 15) < 1.5f && turnBank > 1 && turnBank < 10 &&
                std::abs(brakeStart.heading) < .8f && lane > .95f * cruise && lane < 1.6f * cruise,
                "bike failed to bank, change lane and recover to a parallel course");
        Require(std::abs(brakeStart.speed - cruise) < .22f &&
                distance > .40f * cruise * cruise && distance < .62f * cruise * cruise,
                "service braking departed from expected lane, entry speed or distance");
        return;
    }
    throw std::runtime_error("bike exceeded braking time budget");
}

void CheckBrakingAtEdge(const Project& project, Scene scene, ResourceManager& resources) {
    AddCourse(scene, 1);
    scene.Find(Road)->body->halfExtents.z = 46.8f;
    Ride ride(project, scene, resources);
    bool brakedAtEdge = false;
    int airTicks = 0;
    for (int i = 1; i <= 1146; ++i) {
        const bool hadBoth = Loaded(*ride.front) && Loaded(*ride.rear);
        ride.Step();  // Checks all three held commands against the previous published contacts.
        if (hadBoth && !Loaded(*ride.front) && Loaded(*ride.rear) && ride.rear->command.brakeTorque == 24)
            brakedAtEdge = true;
        if (brakedAtEdge && !Loaded(*ride.front) && !Loaded(*ride.rear)) ++airTicks;
    }
    const float height = Sample(ride).position.y;
    std::cout << "braking_edge brake_active_at_front_loss=" << brakedAtEdge
              << " airborne_ticks=" << airTicks << " height_m=" << height << '\n';
    Require(brakedAtEdge && airTicks > 30 && height < -2, "expected physical fall after front loss under braking");
}

struct ContinuationError {
    float maxPositionError = 0, maxHeadingError = 0, maxSpeedError = 0, maxRollError = 0;

    void Compare(const RoadSample& s, const Ride& ride, const Json& ref, bool atRestore) {
        const auto& p = ref.at("position");
        const float distance = glm::distance(s.position, glm::vec3(p.at(0), p.at(1), p.at(2)));
        maxPositionError = std::max(maxPositionError, distance);
        maxHeadingError = std::max(maxHeadingError, std::abs(s.heading - ref.at("heading").get<float>()));
        maxSpeedError = std::max(maxSpeedError, std::abs(s.speed - ref.at("speed").get<float>()));
        maxRollError = std::max(maxRollError, std::abs(s.lean - ref.at("lean").get<float>()));
        Require(ride.rear->command.brakeTorque == ref.at("brake").get<float>(), "cold brake request diverged");
        if (atRestore) {
            Require(!ride.front->state.contact && !ride.rear->state.contact,
                    "saved wheel contacts must rebuild on the resumed physics step");
            Require(distance < .0001f && maxHeadingError < .001f && maxSpeedError < .0001f &&
                    std::abs(ride.front->state.angularVelocity - ref.at("frontSpin").get<float>()) < .0001f &&
                    std::abs(ride.rear->state.angularVelocity - ref.at("rearSpin").get<float>()) < .0001f &&
                    std::abs(ride.front->command.steeringAngle - ref.at("steer").get<float>()) < .0001f &&
                    std::abs(ride.rear->command.driveTorque - ref.at("drive").get<float>()) < .0001f,
                    "cold load changed captured pose, velocity, wheel spin or commands");
        }
    }

    void CheckLimits() const {
        std::cout << "cold max_position_error_m=" << maxPositionError << " max_heading_error_deg="
                  << maxHeadingError << " max_roll_error_deg=" << maxRollError << " max_speed_error_mps=" << maxSpeedError << '\n';
        Require(maxPositionError < .05f && maxHeadingError < .3f && maxRollError < .4f && maxSpeedError < .02f,
                "resumed trajectory departed from uninterrupted checkpoints");
    }
};

void Course(const Project& project, Scene scene, ResourceManager& resources, int sign,
            const std::filesystem::path& dir, const std::string& mode) {
    constexpr int checkpoint = 390, stop = 1146;
    AddCourse(scene, sign);
    const bool reading = mode == "read", writing = mode == "write";
    SaveStorage storage(dir.string());
    GameSnapshot saved;
    Json reference;
    std::string error, fingerprint;
    if (!ComputeSceneFingerprint(scene, fingerprint, error)) throw std::runtime_error(error);
    if (reading) {
        bool recovered = false;
        if (!storage.Read("course", saved, recovered, error) ||
            !WorldPersistence::SceneFrom(saved.participants, scene, error)) throw std::runtime_error(error);
        Require(!recovered && saved.content == fingerprint, "expected current mid-turn snapshot for this course");
        reference = Json::parse(saved.metadata);
    }
    Ride ride(project, scene, resources, reading ? &saved : nullptr);
    const auto road = ride.world.RuntimeBody(Road);
    std::vector<PhysicsWorld::BodyContactSample> contacts;
    ContinuationError difference;
    float peakLean = 0, minLoad = 10000, brakeStartZ = 0, approachX = 0;
    std::ofstream trace(dir / (mode + "-trajectory.csv"));
    trace << "tick,x_m,y_m,z_m,heading_deg,roll_deg,speed_mps,front_contact,rear_contact,front_N,rear_N,steer_rad,drive_Nm,brake_Nm\n";
    int loadedTicks = 0;
    for (int i = reading ? checkpoint : 1; i <= stop; ++i) {
        const bool atRestore = reading && i == checkpoint;
        if (!atRestore) ride.Step();
        const auto s = Sample(ride);
        const bool sampleTick = i % 30 == 0 || i == checkpoint + 1 || i == stop;
        if (sampleTick) {
            trace << i << ',' << s.position.x << ',' << s.position.y << ',' << s.position.z << ','
                  << s.heading << ',' << s.lean << ',' << s.speed << ',' << ride.front->state.contact
                  << ',' << ride.rear->state.contact << ',' << ride.front->state.normalForce
                  << ',' << ride.rear->state.normalForce << ',' << ride.front->command.steeringAngle
                  << ',' << ride.rear->command.driveTorque << ',' << ride.rear->command.brakeTorque << '\n';
        }
        if (i == checkpoint && writing) {
            saved.project = "Single-track steering";
            saved.scene = "Scenes/straight.judas";
            saved.content = fingerprint;
            if (!WorldPersistence::Capture(ride.world, saved.participants, error)) throw std::runtime_error(error);
        }
        if (i >= checkpoint && sampleTick) {
            const auto key = std::to_string(i);
            if (writing) reference[key] = Reference(s, ride);
            if (reading) difference.Compare(s, ride, reference.at(key), atRestore);
        }
        if (i < 300 || atRestore) continue;
        Require(Loaded(*ride.front) && Loaded(*ride.rear) && ride.front->state.body.id == road.id &&
                ride.rear->state.body.id == road.id, "course lost one of its two road contacts");
        Require(ride.world.Physics().ReadBodyContactSample(ride.body, contacts) && contacts.empty(),
                "frame used ground support");
        ++loadedTicks;
        minLoad = std::min({minLoad, ride.front->state.normalForce, ride.rear->state.normalForce});
        const float lateral = s.position.x * sign;
        Require(lateral > -.12f && lateral < 4.6f && std::abs(s.heading) < 17 && std::abs(s.lean) < 4,
                "outside intended lane or gentle turning envelope");
        peakLean = std::max(peakLean, std::abs(s.lean));
        if (i <= 960) Require(s.speed > 2.85f && s.speed < 3.35f, "turning speed outside low cruise band");
        if (i == checkpoint) Require(s.heading * sign > 3 && s.heading * sign < 8 && s.lean * sign > 1,
                                    "save must be during a banked, active turn");
        if (i == 600) {
            std::cout << mode << " request_deg=" << 15 * sign << " reached_deg=" << s.heading
                      << " x_m=" << s.position.x << " z_m=" << s.position.z << '\n';
            Require(std::abs(s.heading - 15 * sign) < 1 && lateral > 2 && lateral < 3 &&
                    s.position.z < -24 && s.position.z > -27, "missed first heading or lateral checkpoint");
        }
        if (i == 900) approachX = s.position.x;
        if (i == 960) {
            brakeStartZ = s.position.z;
            std::cout << mode << " recovered_heading_deg=" << s.heading << " lane_x_m=" << s.position.x << '\n';
            Require(std::abs(s.heading) < .35f && std::abs(s.lean) < .15f && lateral > 3.5f &&
                    std::abs(s.position.x - approachX) < .05f, "did not straighten in the destination lane");
        }
        if (i > 960) Require(ride.rear->command.brakeTorque == 24 && std::abs(s.position.x - approachX) < .08f,
                             "failed to brake inside the destination lane");
        if (i == stop) {
            const float distance = brakeStartZ - s.position.z;
            std::cout << mode << " brake_distance_m=" << distance << " speed_mps=" << s.speed
                      << " loaded_ticks=" << loadedTicks << " min_tyre_N=" << minLoad
                      << " peak_roll_deg=" << peakLean << '\n';
            Require(s.speed < .06f && distance > 4 && distance < 5.5f && peakLean > 1,
                    "expected a physical stop after a banked turn");
        }
    }
    trace.close();
    Require(bool(trace), "could not write trajectory samples");
    if (writing) {
        saved.metadata = reference.dump();
        if (!storage.Write("course", saved, error)) throw std::runtime_error(error);
    }
    if (reading) {
        difference.CheckLimits();
    }
}

// Use the playable flat-road project and its real key map. The course fixture
// normally waits five seconds to turn, missing steering at the assist threshold.
void CheckSteering(const Project& project, const Scene& scene, ResourceManager& resources,
                   int sign, int turnTick, int releaseTick) {
    Ride ride(project, scene, resources, nullptr, std::make_shared<SceneSession>(project, project.Settings().startupScene));
    std::string error;
    if (!ride.input.SetMap(project.Settings().input, error)) throw std::runtime_error(error);
    const auto road = ride.world.RuntimeBody(Road);
    std::vector<PhysicsWorld::BodyContactSample> contacts;
    float previous = 0, peak = 0, maxStep = 0, peakLean = 0, peakHeading = 0;
    int reversals = 0, slowTicks = 0;
    RoadSample end{};
    for (int i = 1; i <= 420; ++i) {
        ride.input.BeginFrame();
        ride.input.SetPhysical("key:W", i < releaseTick);
        ride.input.SetPhysical(sign > 0 ? "key:D" : "key:A", i >= turnTick);
        ride.input.BeginFixedStep();
        ride.Step();
        end = Sample(ride);
        Require(Loaded(*ride.front) && Loaded(*ride.rear) && ride.front->state.body.id == road.id &&
                ride.rear->state.body.id == road.id, "turn lost tyre support");
        Require(ride.world.Physics().ReadBodyContactSample(ride.body, contacts) && contacts.empty(),
                "frame contacted road during turn");
        peakLean = std::max(peakLean, std::abs(end.lean));
        peakHeading = std::max(peakHeading, std::abs(end.heading));
        if (i >= releaseTick) Require(ride.rear->command.driveTorque == 0, "coasting still drove the rear wheel");
        if (i >= turnTick && end.speed > 1.2f && end.speed < 2) ++slowTicks;
        // Front axle in chassis space removes travel, chassis lean and wheel spin.
        const auto frame = ride.world.Physics().GetTransform(ride.body);
        const auto axle = glm::inverse(frame.rotation) * (ride.front->state.rotation * glm::vec3(1, 0, 0));
        const float angle = std::atan2(-axle.z, axle.x);
        Require(std::abs(angle - ride.front->command.steeringAngle) < .001f, "displayed axle disagrees with steering");
        const float step = std::abs(angle - previous);
        if (angle * previous < 0 && step > .035f) ++reversals;
        peak = std::max(peak, std::abs(angle));
        maxStep = std::max(maxStep, step);
        previous = angle;
    }
    std::cout << "direction=" << sign << " turn_tick=" << turnTick << " coast_tick=" << releaseTick
              << " two_loaded_ticks=420 slow_turn_ticks=" << slowTicks << " peak_rad=" << peak
              << " max_step_rad=" << maxStep << " reversals_over_2deg=" << reversals
              << " end_heading_deg=" << end.heading << " end_speed_mps=" << end.speed << '\n';
    Require(peak < .1f && maxStep < .06f && reversals == 0, "front wheel oscillated or snapped during steady input");
    Require(peakLean < 4 && peakHeading < 17, "turn left the balance envelope");
    Require(end.heading * sign > 5 && end.position.x * sign > .2f, "missing steering response");
    if (turnTick == 1) Require(slowTicks >= 40, "missed low-speed steering interval");
    if (releaseTick <= 420)
        Require(slowTicks > 300 && end.speed > 1.2f && end.speed < 1.5f, "failed sustained slow coast");
    else
        Require(end.speed > 3 && end.speed < 3.25f, "steering stalled acceleration");
}

// Change the actual road material under a braking bike, then restore dry grip.
// Keep W held to exercise brake priority through both transitions.
void CheckSlickBrake(const Project& project, Scene scene, ResourceManager& resources, int sign, bool assist) {
    auto& properties = scene.Find(Frame)->scripts.front().properties;
    auto values = Json::parse(properties);
    values["assist"] = assist;
    properties = values.dump();
    Ride ride(project, scene, resources, nullptr, std::make_shared<SceneSession>(project, project.Settings().startupScene));
    std::string error;
    if (!ride.input.SetMap(project.Settings().input, error)) throw std::runtime_error(error);
    auto& physics = ride.world.Physics();
    const auto road = ride.world.RuntimeBody(Road);
    std::vector<PhysicsWorld::BodyContactSample> contacts;
    constexpr int brake = 350, slick = 365, dry = 435, release = 455;
    int locked = 0, saturated = 0;
    float peakSlip = 0, entry = 0, exitSpeed = 0, heading = 0, peakLean = 0;
    for (int i = 1; i <= release; ++i) {
        if (i == slick || i == dry)
            Require(physics.SetPhysicalMaterial(road, "", i == slick ? .02f : .9f, .1f), "road change failed");
        ride.input.BeginFrame();
        ride.input.SetPhysical("key:W", true);
        ride.input.SetPhysical(sign > 0 ? "key:D" : "key:A", i >= 300);
        ride.input.SetPhysical("key:Space", i >= brake && i < release);
        ride.input.BeginFixedStep();
        ride.Step();
        const auto s = Sample(ride);
        const auto& rear = ride.rear->state;
        const auto& command = ride.rear->command;
        Require(Loaded(*ride.front) && Loaded(*ride.rear) && rear.body.id == road.id &&
                ride.front->state.body.id == road.id, "lost road contact during braking");
        Require(physics.ReadBodyContactSample(ride.body, contacts) && contacts.empty(), "frame supported brake test");
        if (i < brake) continue;
        if (i == release) {
            Require(command.brakeTorque == 0 && command.driveTorque > 0, "brake failed to release");
            break;
        }
        Require(command.driveTorque == 0, "throttle overrode brake");
        if (!assist || i < slick || i == release - 1)
            Require(command.brakeTorque == 24, "lost full unassisted or dry braking");
        if (!assist) Require(ride.front->command.steeringAngle == 0, "unassisted steering");
        if (i == slick) entry = s.speed;
        if (i == dry) {
            exitSpeed = s.speed;
            heading = s.heading;
        }
        if (i >= slick && i < dry) {
            peakLean = std::max(peakLean, std::abs(s.lean));
            peakSlip = std::max(peakSlip, std::abs(rear.slipRatio));
            if (std::abs(rear.slipRatio) > .9f) ++locked;
            if (rear.gripUtilization > .99f) ++saturated;
        }
    }
    std::cout << "direction=" << sign << " assist=" << assist << " locked_ticks=" << locked
              << " saturated_ticks=" << saturated << " peak_slip=" << peakSlip << " entry_mps=" << entry
              << " exit_mps=" << exitSpeed << " heading_deg=" << heading << " peak_lean_deg=" << peakLean << '\n';
    Require(entry > 2.6f && saturated > 0, "missed running low-grip brake event");
    if (!assist) Require(locked > 30, "full brake no longer locks on slick road");
    else {
        Require(!locked && peakSlip < .4f && saturated < 15, "assisted rear tyre skidded");
        Require(exitSpeed < entry - .5f && exitSpeed > 1.5f, "insufficient controlled deceleration");
        Require(heading * sign > 6 && peakLean < 4, "lost turn under braking");
    }
}

constexpr SceneObjectId Descent = 30;
constexpr int SteerStart = 600, Straighten = 900, BrakeStart = 1260, CrestSave = 700;

void StepCrest(Ride& ride, int tick, int sign) {
    ride.input.BeginFrame();
    ride.input.SetPhysical("key:W", tick < BrakeStart);
    ride.input.SetPhysical(sign > 0 ? "key:D" : "key:A", tick >= SteerStart && tick < Straighten);
    ride.input.SetPhysical("key:Space", tick >= BrakeStart);
    ride.input.BeginFixedStep();
    ride.Step();
}

void CheckCrest(const Project& project, const Scene& scene, ResourceManager& resources,
                int sign, const std::filesystem::path& slots) {
    const auto* downhill = scene.Find(Descent);
    Require(downhill && downhill->body && downhill->body->motion == SceneBodyMotion::Static,
            "missing static descent");
    auto createRide = [&](const Scene& source, const GameSnapshot* snapshot = nullptr) {
        auto session = std::make_shared<SceneSession>(project, project.Settings().startupScene);
        auto ride = std::make_unique<Ride>(project, source, resources, snapshot, std::move(session));
        std::string error;
        if (!ride->input.SetMap(project.Settings().input, error)) throw std::runtime_error(error);
        return ride;
    };
    auto live = createRide(scene);
    Ride& ride = *live;
    std::unique_ptr<Ride> restored;
    ContinuationError delta;
    const auto approach = ride.world.RuntimeBody(Road), descent = ride.world.RuntimeBody(Descent);
    const auto approachN = glm::normalize(glm::vec3(0, 1, .03f));
    const auto descentN = glm::normalize(glm::vec3(-.015f, 1, -.03f));
    std::vector<PhysicsWorld::BodyContactSample> contacts;
    // The upper end of the finite approach box is a convex ridge. At the
    // ridge a circular tyre rests on the edge, not on either extended plane.
    const auto ridge = glm::normalize(glm::vec3(0, .03f, -1)) * 12.f;
    int frontEdges = 0, rearEdges = 0;
    int splitTicks = 0;
    float minLoad = 10000, bank = 0, turnHeading = 0;
    RoadSample brakeEntry{};
    for (int i = 1; i <= BrakeStart + 400; ++i) {
        const auto frontStart = ride.front->state.center, rearStart = ride.rear->state.center;
        StepCrest(ride, i, sign);
        const auto s = Sample(ride);
        if (restored) StepCrest(*restored, i, sign);
        const auto& front = ride.front->state;
        const auto& rear = ride.rear->state;
        for (const auto* wheel : {ride.front, ride.rear}) {
            const auto& state = wheel->state;
            Require(Loaded(*wheel) && (state.body.id == approach.id || state.body.id == descent.id),
                    "lost tyre load on graded road");
            const auto& n = state.normal;
            const bool atRidge = std::abs(state.point.z - ridge.z) < .0001f &&
                                 std::abs(state.point.y - ridge.y) < .0001f;
            if (atRidge) {
                const bool isFront = wheel == ride.front;
                ++(isFront ? frontEdges : rearEdges);
                // The last substep contact precedes visual publication. The
                // radius along its normal must reach the swept wheel axis.
                const auto start = isFront ? frontStart : rearStart;
                const auto axle = state.rotation * glm::vec3(1, 0, 0);
                const auto axis = state.point + wheel->settings.radius * n;
                const auto delta = state.center - start;
                const float t = glm::dot(axis - start, delta) / glm::dot(delta, delta);
                const auto offset = axis - (start + t * delta);
                const float lateral = glm::dot(offset, axle);
                Require(t >= 0 && t <= 1 && std::abs(lateral) <= wheel->settings.width * .5f &&
                        glm::length(offset - axle * lateral) < .001f &&
                        std::abs(glm::length(n) - 1.f) < .0001f && std::abs(glm::dot(n, axle)) < .002f &&
                        n.y > 0 && n.z >= descentN.z && n.z <= approachN.z,
                        "invalid finite ridge contact");
            } else {
                Require(glm::distance(n, state.body.id == approach.id ? approachN : descentN) < .002f,
                        "measured tyre normal disagrees with the road grade or crossfall");
            }
            minLoad = std::min(minLoad, state.normalForce);
        }
        Require(ride.world.Physics().ReadBodyContactSample(ride.body, contacts) && contacts.empty(),
                "frame contact on graded run");
        if (front.body.id == descent.id && rear.body.id == approach.id) ++splitTicks;
        if (i == 300)
            Require(front.body.id == approach.id && rear.body.id == approach.id &&
                    s.position.z < -7 && s.position.y > .98f && s.speed > 2.45f, "uphill launch failed");
        if (i >= SteerStart)
            Require(front.body.id == descent.id && rear.body.id == descent.id && std::abs(s.lean) < 6,
                    "lost supported descent or exceeded lean envelope");
        if (i >= SteerStart && i < Straighten) bank = std::max(bank, s.lean * sign);
        if (i == Straighten) {
            turnHeading = s.heading;
            Require(s.heading * sign > 13 && s.heading * sign < 16 && bank > 1 &&
                    s.position.x * sign > 2 && s.position.x * sign < 3.5f, "missed banked descent turn");
        }
        if (i == CrestSave && sign == 1) {
            Require(s.lean > 1 && s.heading > 3 && s.heading < 9, "expected an active turn at save");
            GameSnapshot saved;
            std::string error;
            saved.project = project.Settings().name;
            saved.scene = project.Settings().startupScene;
            if (!ComputeSceneFingerprint(scene, saved.content, error) ||
                !WorldPersistence::Capture(ride.world, saved.participants, error)) throw std::runtime_error(error);
            SaveStorage storage(slots.string());
            GameSnapshot loaded;
            bool recovered = false;
            Scene rebuilt;
            if (!storage.Write("crest", saved, error) || !storage.Read("crest", loaded, recovered, error) ||
                !WorldPersistence::SceneFrom(loaded.participants, rebuilt, error)) throw std::runtime_error(error);
            Require(!recovered && loaded.content == saved.content, "unexpected grade slot or fallback");
            restored = createRide(rebuilt, &loaded);
        }
        if (restored && (i == CrestSave || i == CrestSave + 1 || i % 15 == 0)) {
            delta.Compare(Sample(*restored), *restored, Reference(s, ride), i == CrestSave);
            if (i > CrestSave)
                for (const auto* wheel : {restored->front, restored->rear})
                    Require(Loaded(*wheel) && wheel->state.body.id == restored->world.RuntimeBody(Descent).id &&
                            glm::distance(wheel->state.normal, descentN) < .002f, "restored tyre missed descent");
        }
        if (i == BrakeStart - 1) {
            brakeEntry = s;
            Require(std::abs(s.heading) < 1 && s.position.x * sign > 3.8f && s.position.x * sign < 5.1f &&
                    s.speed > 3.4f && s.speed < 3.65f && s.position.y < 0, "missed parallel downhill exit");
        }
        if (i < BrakeStart) continue;
        Require(ride.rear->command.brakeTorque == 32 && ride.rear->command.driveTorque == 0 &&
                std::abs(s.position.x - brakeEntry.position.x) < .25f, "left braking lane or lost rear brake");
        if (s.speed >= .15f) continue;
        const float distance = brakeEntry.position.z - s.position.z;
        Require(frontEdges == 1 && rearEdges == 1, "expected one ridge sample per tyre");
        Require(splitTicks > 15 && minLoad > 150 && distance > 5.3f && distance < 6.4f,
                "missed crest transition, tyre load or braking distance");
        std::cout << "direction=" << sign << " split_contact_ticks=" << splitTicks << " two_loaded_ticks=" << i
                  << " min_tyre_N=" << minLoad << " turn_bank_deg=" << bank << " turn_heading_deg=" << turnHeading
                  << " exit_heading_deg=" << brakeEntry.heading << " lane_x_m=" << brakeEntry.position.x
                  << " brake_entry_mps=" << brakeEntry.speed << " brake_distance_m=" << distance
                  << " end_speed_mps=" << s.speed << " end_roll_deg=" << s.lean << '\n';
        if (restored) {
            delta.Compare(Sample(*restored), *restored, Reference(s, ride), false);
            delta.CheckLimits();
        }
        return;
    }
    throw std::runtime_error("downhill brake exceeded time budget");
}
} // namespace

int main(int argc, char** argv) {
    try {
        Require(argc >= 2 && argc <= 4, "supply project file [--crest save-dir | --speeds | --steering | course-output [write|read]]");
        std::string error;
        Project project;
        Scene scene;
        if (!project.Load(argv[1], error) || !LoadSceneFromFile(project.StartupScenePath(), scene, error))
            throw std::runtime_error(error);
        const bool crest = argc >= 3 && std::string(argv[2]) == "--crest";
        const bool steering = argc == 3 && std::string(argv[2]) == "--steering";
        // The flat playable project also has a catch basin below its practice road.
        CheckLayout(scene, (crest || steering) ? 3 : 2);
        AssetDatabase assets;
        assets.Scan(project.RootDir(), project.AssetsDir());
        JobSystem jobs(2);
        ResourceManager resources(nullptr, &assets, &jobs);
        if (crest) {
            Require(argc == 4, "supply crest checkpoint directory");
            std::filesystem::create_directories(argv[3]);
            for (int sign : {-1, 1}) CheckCrest(project, scene, resources, sign, argv[3]);
            return 0;
        }
        if (steering) {
            for (int sign : {-1, 1}) {
                CheckSlickBrake(project, scene, resources, sign, false);
                CheckSlickBrake(project, scene, resources, sign, true);
                CheckSteering(project, scene, resources, sign, 1, 421);    // steer from rest
                CheckSteering(project, scene, resources, sign, 1, 90);     // release W, keep steering
                CheckSteering(project, scene, resources, sign, 300, 421);  // turn at cruise
            }
            return 0;
        }
        if (argc == 3 && std::string(argv[2]) == "--speeds") {
            for (float target : {4.5f, 6.f, 7.5f, 9.f})
                for (int sign : {-1, 1}) SpeedRun(project, scene, resources, target, sign);
            return 0;
        }
        if (argc >= 3) {
            const auto dir = std::filesystem::absolute(argv[2]);
            std::filesystem::create_directories(dir);
            if (argc == 4) {
                const std::string mode = argv[3];
                Require(mode == "write" || mode == "read", "unknown cold course mode");
                Course(project, scene, resources, 1, dir, mode);
            } else {
                Course(project, scene, resources, -1, dir, "drive");
                CheckBrakingAtEdge(project, scene, resources);
                for (const char* mode : {"write", "read"}) {
                    std::string output;
                    const bool ok = CaptureToolOutput(std::filesystem::absolute(argv[0]),
                        {std::filesystem::absolute(argv[1]).string(), dir.string(), mode},
                        output, error, std::chrono::seconds(60), 65536, true);
                    std::cout << output;
                    if (!ok) throw std::runtime_error(error);
                }
            }
            return 0;
        }
        for (float impulse : {9.f, -9.f}) {
            CheckBalance(project, scene, resources, impulse, true);
            CheckBalance(project, scene, resources, impulse, false);
        }
        CheckRoadEnd(project, scene, resources);
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
