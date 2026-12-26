// Exercise the authored rider through normal project loading and the fixed simulation loop.
#include "AssetDatabase.h"
#include "InputSystem.h"
#include "Project.h"
#include "ResourceManager.h"
#include "RuntimeWorld.h"
#include "SceneSerialization.h"
#include "Simulation.h"
#include "../third_party/nlohmann/json.hpp"
#include <algorithm>
#include <cmath>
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

void CheckLayout(const Scene& scene) {
    int bodies = 0, wheels = 0;
    for (const auto& object : scene.Objects()) {
        bodies += object.body.has_value();
        wheels += object.wheel.has_value();
        Require(!object.joint, "scene must have no stabilising joint");
    }
    Require(bodies == 2 && wheels == 2, "expected just a road, chassis and two tyre contacts");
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

    Ride(const Project& project, const Scene& scene, ResourceManager& resources) {
        std::string error;
        world.ConfigureProject(project.Settings());
        if (!world.Build(scene, &resources, error)) throw std::runtime_error(error);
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
        if (!supported) Require(steer == 0 && torque == 0, "held command after loss of support");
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
} // namespace

int main(int argc, char** argv) {
    try {
        Require(argc == 2, "supply the path to the single-track Bike.judasproj");
        std::string error;
        Project project;
        Scene scene;
        if (!project.Load(argv[1], error) || !LoadSceneFromFile(project.StartupScenePath(), scene, error))
            throw std::runtime_error(error);
        CheckLayout(scene);
        AssetDatabase assets;
        assets.Scan(project.RootDir(), project.AssetsDir());
        JobSystem jobs(2);
        ResourceManager resources(nullptr, &assets, &jobs);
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
