// Qualify the keyboard project with its real wheel and shaft graph at the native fixed boundary.
#include "AssetDatabase.h"
#include "InputSystem.h"
#include "Project.h"
#include "ResourceManager.h"
#include "RuntimeWorld.h"
#include "SceneSerialization.h"
#include "SceneFingerprint.h"
#include "Simulation.h"
#include "WorldPersistence.h"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <stdexcept>

namespace {
constexpr SceneObjectId Floor = 1, Chassis = 3;
constexpr float Dt = 1.f / 60.f;
void Check(bool value, const char* msg) {
    if (!value) throw std::runtime_error(msg);
}

struct Yard {
    RuntimeWorld world;
    InputSystem input;
    BodyHandle body, ground;
    PowertrainInstance* drive;
    std::vector<PhysicsWorld::BodyContactSample> contacts;

    Yard(const Project& project, ResourceManager& resources, const Scene& scene,
         const GameSnapshot* slot = nullptr) {
        std::string error;
        world.ConfigureProject(project.Settings());
        if (!input.SetMap(project.Settings().input, error) ||
            !world.Build(scene, &resources, error, nullptr, nullptr, slot != nullptr))
            throw std::runtime_error(error);
        if (slot) {
            if (!WorldPersistence::Prepare(world, error) ||
                !WorldPersistence::Restore(world, slot->participants, error)) throw std::runtime_error(error);
            WorldPersistence::Published(world);
        }
        world.UpdateScripts(&input, Dt);
        body = world.RuntimeBody(Chassis);
        ground = world.RuntimeBody(Floor);
        drive = world.RuntimePowertrain(Chassis);
        Check(body.IsValid() && ground.IsValid() && drive && drive->settings.sources.size() == 2 &&
              drive->settings.shafts.size() == 6 && drive->settings.links.size() == 4, "missing twin-drive crawler");
    }

    void Step(int tick, int sign) {
        int left = 0, right = 0;
        if (tick >= 61 && tick <= 315) left = right = 1;
        if (tick >= 391 && tick <= 530) { left = sign; right = -sign; }
        if (tick >= 621 && tick <= 740) {
            left = sign > 0;
            right = sign < 0;
        }
        input.BeginFrame();
        input.SetPhysical("key:W", left > 0);
        input.SetPhysical("key:S", left < 0);
        input.SetPhysical("key:Up", right > 0);
        input.SetPhysical("key:Down", right < 0);
        input.SetPhysical("key:Space", (tick > 300 && tick <= 390) ||
                          (tick > 530 && tick <= 620) || tick > 740);
        input.BeginFixedStep();
        StepAuthoritativeWorld(world, input, Dt);
    }
};

struct Sample {
    glm::vec3 pos;
    float heading, speed;
};
Sample Read(Yard& y) {
    const auto pose = y.world.Physics().GetTransform(y.body);
    const auto f = pose.rotation * glm::vec3(0, 0, -1);
    return {pose.position, glm::degrees(std::atan2(f.x, -f.z)), glm::length(y.world.Physics().GetLinearVelocity(y.body))};
}

std::unique_ptr<Yard> LoadPivot(Yard& writer, const Project& project, const Scene& scene,
                                ResourceManager& resources, const std::filesystem::path& dir) {
    GameSnapshot snapshot, loaded;
    std::string error;
    snapshot.project = project.Settings().name;
    snapshot.scene = project.Settings().startupScene;
    if (!ComputeSceneFingerprint(scene, snapshot.content, error) ||
        !WorldPersistence::Capture(writer.world, snapshot.participants, error)) throw std::runtime_error(error);
    SaveStorage storage(dir.string());
    bool recovered = false;
    Scene rebuilt;
    if (!storage.Write("pivot", snapshot, error) || !storage.Read("pivot", loaded, recovered, error) ||
        !WorldPersistence::SceneFrom(loaded.participants, rebuilt, error)) throw std::runtime_error(error);
    Check(!recovered && loaded.content == snapshot.content, "unexpected pivot save or backup");
    auto reader = std::make_unique<Yard>(project, resources, rebuilt, &loaded);
    for (int id = 10; id < 16; ++id) {
        const auto& before = writer.world.RuntimeWheel(id)->state;
        const auto& after = reader->world.RuntimeWheel(id)->state;
        Check(!after.contact && std::abs(before.angle - after.angle) < .0001f &&
              std::abs(before.angularVelocity - after.angularVelocity) < .0001f, "saved wheel phase or spin changed");
    }
    return reader;
}

void Run(const Project& project, const Scene& scene, ResourceManager& resources, int sign,
         const std::filesystem::path& slots) {
    Yard live(project, resources, scene);
    std::unique_ptr<Yard> cold;
    float minLoad = 100000, peakScrub = 0, pivotDrift = 0;
    float coldPosition = 0, coldHeading = 0, coldSpin = 0, coldSpeed = 0;
    Sample travel{}, rest{}, pivot{}, held{}, turn{}, end{};
    for (int tick = 1; tick <= 830; ++tick) {
        live.Step(tick, sign);
        const auto s = Read(live);
        if (cold) cold->Step(tick, sign);
        if (sign == 1 && tick == 460) cold = LoadPivot(live, project, scene, resources, slots);
        const auto& power = *live.drive;
        Check(power.state.available && power.state.converged, "shaft graph disconnected or failed to converge");
        float totalLoad = 0;
        for (int i = 0; i < 6; ++i) {
            auto* wheel = live.world.RuntimeWheel(10 + i);
            Check(wheel && wheel->state.contact && wheel->state.body.id == live.ground.id && wheel->state.normalForce > 0,
                  "road wheel lost ground support");
            Check(wheel->command.steeringAngle == 0 && wheel->command.driveTorque == 0,
                  "unexpected direct wheel drive or steering");
            minLoad = std::min(minLoad, wheel->state.normalForce);
            totalLoad += wheel->state.normalForce;
            if (tick > 415 && tick <= 530) {
                const float direction = i < 3 ? sign : -sign;
                Check(wheel->state.angularVelocity * direction > 1, "pivot wheel spun in wrong direction");
                peakScrub = std::max(peakScrub, std::abs(wheel->state.lateralSlip));
            }
            if (cold && tick > 460) {
                auto& resumed = cold->world.RuntimeWheel(10 + i)->state;
                Check(resumed.contact && resumed.body.id == cold->ground.id && resumed.normalForce > 0,
                      "restored roller failed to rebuild load");
                coldSpin = std::max(coldSpin, std::abs(resumed.angularVelocity - wheel->state.angularVelocity));
            }
        }
        Check(totalLoad > 7500 && totalLoad < 9300 && live.world.Physics().ReadBodyContactSample(live.body, live.contacts) &&
              live.contacts.empty(), "roller loads or chassis contact inconsistent with fully supported vehicle");
        if (cold) {
            const auto resumed = Read(*cold);
            coldPosition = std::max(coldPosition, glm::distance(resumed.pos, s.pos));
            coldHeading = std::max(coldHeading, std::abs(resumed.heading - s.heading));
            coldSpeed = std::max(coldSpeed, std::abs(resumed.speed - s.speed));
        }
        if (tick == 300) travel = s;
        if (tick == 390) rest = s;
        if (tick > 390 && tick <= 530) pivotDrift = std::max(pivotDrift, glm::distance(s.pos, rest.pos));
        if (tick > 415 && tick <= 530)
            Check(power.state.sourceTorque[0] * sign > 100 && power.state.sourceTorque[1] * sign < -100,
                  "opposed levers failed to transmit opposing torques");
        if (tick > 300 && tick <= 390)
            Check(power.state.sourceTorque[0] == 0 && power.state.sourceTorque[1] == 0 &&
                  power.command.brakes[0].engagement == 1 && power.command.brakes[1].engagement == 1,
                  "service brake did not override the levers");
        if (tick == 530) pivot = s;
        if (tick == 620) held = s;
        if (tick == 740) {
            turn = s;
            const int powered = sign > 0 ? 0 : 1;
            Check(power.state.sourceTorque[powered] > 100 && power.state.sourceTorque[1-powered] == 0 &&
                  power.command.brakes[1-powered].engagement > .6, "neutral side was driven during single-lever turn");
        }
        if (tick == 830) end = s;
    }
    const float brakeDistance = glm::distance(rest.pos, travel.pos);
    const float arc = (turn.heading - held.heading) * sign;
    std::cout << "pivot_sign=" << sign << " forward_m=" << -travel.pos.z << " cruise_mps=" << travel.speed
              << " stop_m=" << brakeDistance << " stopped_mps=" << rest.speed << " pivot_deg=" << pivot.heading
              << " max_pivot_drift_m=" << pivotDrift << " one_lever_turn_deg=" << arc
              << " one_lever_travel_m=" << glm::distance(turn.pos, held.pos) << " final_mps=" << end.speed
              << " min_wheel_N=" << minLoad << " max_scrub_mps=" << peakScrub << " six_loaded_ticks=830" << std::endl;
    Check(travel.speed > 2.1f && travel.speed < 2.4f && -travel.pos.z > 8 && -travel.pos.z < 9 &&
          std::abs(travel.pos.x) < .03f && std::abs(travel.heading) < .2f, "straight run missed lane or cruise");
    Check(brakeDistance > .55f && brakeDistance < 1 && rest.speed < .025f && end.speed < .025f,
          "service brake failed to stop the carrier");
    Check(pivot.heading * sign > 45 && pivot.heading * sign < 62 && pivotDrift < .06f && peakScrub > .15f &&
          std::abs(held.heading - pivot.heading) < 2, "missed physical skid pivot or pivot brake");
    Check(arc > 15 && arc < 28 && glm::distance(turn.pos, held.pos) > 1.8f, "missed single-lever turn");
    if (cold) {
        std::cout << "cold_position_m=" << coldPosition << " cold_yaw_deg=" << coldHeading
                  << " cold_speed_mps=" << coldSpeed << " cold_roller_rad_per_s=" << coldSpin << std::endl;
        Check(coldPosition < .08f && coldHeading < 1 && coldSpeed < .1f && coldSpin < .5f,
              "cold trajectory departed from uninterrupted travel");
    }
}
void EnableBelt(Scene& scene) {
    for (auto& object : scene.Objects())
        if (object.wheel) object.wheel->beltSampleOffset = object.wheel->mount.z * .5f;
}

struct BeamLoads {
    int count = 0;
    float normal = 0, traction = 0;
};

BeamLoads ReadBeams(Yard& yard, BodyHandle rear, bool checkStations) {
    BeamLoads loads;
    for (int id = 10; id < 16; ++id) {
        const auto& wheel = *yard.world.RuntimeWheel(id);
        const auto& state = wheel.state;
        if (!state.contact || state.normalForce <= 0) continue;
        ++loads.count;
        loads.normal += state.normalForce;
        loads.traction += std::abs(state.longitudinalImpulse);
        if (checkStations) {
            const auto z = wheel.settings.mount.z;
            const auto ground = z < 0 ? yard.ground : rear;
            Check(z != 0 && ground.IsValid() && state.body.id == ground.id &&
                  std::abs(state.point.z - z * .5f) < .026f &&
                  std::abs(state.point.z - state.center.z) > wheel.settings.radius &&
                  std::abs(state.point.y) < .002f, "load must act on the beam beyond the roller");
        }
    }
    return loads;
}

void BeamRun(const Project& project, Scene scene, ResourceManager& resources,
             bool enabled, bool paired, bool pivot, const std::filesystem::path& slots) {
    if (enabled) EnableBelt(scene);
    auto& deck = *scene.Find(Floor);
    deck.transform.position = {0,-.35f,-.37f};
    deck.body->halfExtents = {5,.35f,.025f};
    SceneObjectId rearId = 0;
    if (paired) {
        const auto body = deck.body;
        auto& second = scene.CreateObject("Rear beam");
        rearId = second.id;
        second.body = body;
        second.transform.position = {0,-.35f,.37f};
    }

    Yard ride(project, resources, scene);
    const auto rear = paired ? ride.world.RuntimeBody(rearId) : BodyHandle{};
    std::unique_ptr<Yard> restored;
    float coldPosition = 0, coldYaw = 0, coldSpin = 0;
    for (int tick = 1; tick <= (paired ? 200 : 12); ++tick) {
        const int inputTick = tick <= 180 ? 1 : (pivot ? 420 : 75);
        ride.Step(inputTick, 1);
        const auto s = Read(ride);
        // After drive-off the finite samples may reach beam edges or lose contact.
        const bool onStations = tick <= (pivot ? 190 : 185);
        const auto loads = ReadBeams(ride, rear, onStations);
        if (onStations) {
            Check(loads.count == (paired ? 4 : enabled ? 2 : 0), "unexpected loaded span station count");
            Check(ride.world.Physics().ReadBodyContactSample(ride.body, ride.contacts) && ride.contacts.empty(),
                  "chassis collision contributed to the span support");
        }
        if (!paired && tick == 12) {
            std::cout << "single_beam enabled=" << enabled << " y_m=" << s.pos.y << " loaded=" << loads.count
                      << " support_N=" << loads.normal << std::endl;
            if (enabled) Check(s.pos.y > .50f && loads.normal > 6500 &&
                               std::abs(ride.world.Physics().GetAngularVelocity(ride.body).x) > .5f,
                               "single off-centre beam must carry load and allow pitch");
            else Check(s.pos.y < .46f && loads.normal == 0, "ordinary rollers unexpectedly spanned the gap");
        }
        if (tick == 180) {
            Check(s.pos.y > .57f && s.pos.y < .60f && s.speed < .01f && std::abs(loads.normal - 850*9.81f) < 80,
                  "four belt stations failed to hold the carrier weight at rest");
            std::cout << "two_beams rest_y_m=" << s.pos.y << " loaded=" << loads.count
                      << " support_N=" << loads.normal << std::endl;
        }
        if (paired && tick == (pivot ? 190 : 185)) {
            Check(loads.traction > 5 && ride.drive->state.converged && ride.drive->state.sourceTorque[0] > 100 &&
                  (pivot ? -1 : 1) * ride.drive->state.sourceTorque[1] > 100,
                  "side motors failed to transmit tyre force at belt witnesses");
            if (pivot) Check(s.heading > 1 && std::abs(s.pos.z) < .01f, "opposed span drive failed to yaw in place");
            else Check(s.pos.z < -.01f && s.speed > .30f && std::abs(s.heading) < .1f,
                       "equal span drive failed to launch straight");
            std::cout << "span_drive pivot=" << pivot << " heading_deg=" << s.heading << " speed_mps=" << s.speed
                      << " z_m=" << s.pos.z << " sum_abs_longitudinal_Ns=" << loads.traction << std::endl;
        }
        if (paired && !pivot && tick == 200)
            Check(loads.count == 0 && s.pos.y < .47f, "discrete stations supported an unsampled gap");
        if (restored) {
            restored->Step(inputTick, 1);
            const auto other = Read(*restored);
            coldPosition = std::max(coldPosition, glm::distance(other.pos, s.pos));
            coldYaw = std::max(coldYaw, std::abs(other.heading - s.heading));
            const auto rebuilt = ReadBeams(*restored, restored->world.RuntimeBody(rearId), onStations);
            Check(rebuilt.count == loads.count, "cold beam witnesses diverged");
            for (int id = 10; id < 16; ++id) {
                const auto& a = *ride.world.RuntimeWheel(id);
                const auto& b = *restored->world.RuntimeWheel(id);
                Check(a.settings.beltSampleOffset == b.settings.beltSampleOffset, "cold span offset changed");
                coldSpin = std::max(coldSpin, std::abs(a.state.angularVelocity - b.state.angularVelocity));
            }
        }
        if (pivot && tick == 183) restored = LoadPivot(ride, project, scene, resources, slots);
    }
    if (restored) {
        std::cout << "cold_span_position_m=" << coldPosition << " yaw_deg=" << coldYaw
                  << " spin_rad_per_s=" << coldSpin << std::endl;
        Check(coldPosition < .005f && coldYaw < .1f && coldSpin < .1f, "cold sampled-belt pivot diverged");
    }
}

void DriveHaul(Yard& y, int tick, bool rough = false) {
    y.input.BeginFrame();
    y.input.SetPhysical("key:W", tick >= 61 && tick <= 450);
    y.input.SetPhysical("key:S", (tick >= 531 && tick <= 630) || (tick >= 956 && tick <= 1095));
    y.input.SetPhysical("key:D", tick >= 721 && tick <= 860);
    y.input.SetPhysical("key:Up", tick >= 956 && tick <= 1095);
    // Reverse the loaded vehicle using both independent levers. Return to
    // mixed controls before probing the two unsupported stationary pivots.
    y.input.SetPhysical("key:Down", rough && tick >= 531 && tick <= 630);
    y.input.SetPhysical("key:M", tick == 950 || (rough && (tick == 531 || tick == 640)));
    y.input.SetPhysical("key:Space", (tick > 450 && tick < 531) || (tick > 630 && tick < 721) ||
                         (tick > 860 && tick < 956) || tick > 1095);
    y.input.BeginFixedStep();
    StepAuthoritativeWorld(y.world, y.input, Dt);
    y.world.PresentationScripts(&y.input, Dt, 1);
}

// Compare the actual render override with the independently measured physical angle.
// At alpha=1 the presentation sample is exactly the current fixed boundary.
float BeltPhase(Yard& y, int bank) {
    const auto& material = y.world.RuntimeDefinition(30 + bank)->render->runtimeMaterials.at("*");
    Check(material.overrides.uvOffset.has_value(), "missing animated belt material");
    const auto u = material.overrides.uvOffset->x;
    const auto angle = y.world.RuntimeWheel(11 + bank*3)->state.angle;
    const auto error = std::remainder(u + 8 * angle / (2 * std::acos(-1.0)), 1.0);
    Check(u >= 0 && u <= 1 && std::abs(error) < 1e-5, "belt UV phase departed from its own driver");
    return u;
}

// Move every supporting body out of reach, retaining the six rollers, belt
// stations and full payload. Unsupported rows must not transmit any impulse.
void UnsupportedYard(const Project& project, Scene scene, ResourceManager& resources) {
    for (auto& o : scene.Objects())
        if (o.body && o.id != Chassis) o.transform.position.y -= 3;
    Yard drop(project, resources, scene);
    const float start = Read(drop).pos.y;
    for (int tick = 61; tick <= 72; ++tick) {
        DriveHaul(drop, tick);
        for (int id = 10; id < 16; ++id) {
            const auto& w = drop.world.RuntimeWheel(id)->state;
            Check(!w.contact && w.normalForce == 0 && w.longitudinalImpulse == 0 &&
                  w.lateralImpulse == 0, "unsupported crawler generated ground reaction");
        }
    }
    const auto end = Read(drop);
    std::cout << "unsupported_drop_m=" << start-end.pos.y << " unsupported_z_m=" << end.pos.z << std::endl;
    Check(start-end.pos.y > .17f && std::abs(end.pos.z) < .001f, "suspended crawler held or propelled");
}

void HaulCourse(const Project& project, const Scene& scene, ResourceManager& resources,
                const std::filesystem::path& slots, bool rough) {
    if (rough) {
        const auto* cargo = scene.Find(99);
        const auto* truck = scene.Find(Chassis);
        Check(cargo && cargo->parent == Chassis && cargo->render && !cargo->body &&
              truck && truck->body && truck->body->mass == 1050, "expected 200 kg secured load");
        UnsupportedYard(project, scene, resources);
    }
    int hits[6]{};
    float restLoad = 0, maxRoll = 0, maxSpeed = 0, maxDrift = 0;
    int roughSaveTick = 0;
    Yard live(project, resources, scene);
    std::unique_ptr<Yard> cold;
    Sample forward{}, stopped{}, reverse{}, beforeTurn{}, mixed{}, levers{};
    float beamLoad = 0, maxHeight = 0, maxColdDistance = 0, maxColdPhase = 0;
    int rampTicks[3]{}, minLoaded = 6, minBank = 3, partialSupportTicks = 0;
    // Keep the first brake at the end of the rough section. Pull onto
    // the level apron before the reverse and skid turns. A loaded pivot
    // straddling the last step is outside this route's operating envelope.
    for (int tick = 1; tick <= 1190; ++tick) {
        if (rough && tick == 531) {
            for (int extra = 0; extra < 260; ++extra) {
                DriveHaul(live, extra < 180 ? 100 : 500);
                Check(live.world.Physics().ReadBodyContactSample(live.body, live.contacts) && live.contacts.empty(),
                      "chassis struck the runout");
            }
            stopped = Read(live);
            Check(stopped.pos.z < -19 && stopped.speed < .03f, "failed to stop on level apron");
            std::cout << "apron_stop_z_m=" << stopped.pos.z << std::endl;
        }
        DriveHaul(live, tick, rough);
        if (rough && (tick == 860 || tick == 1095)) {
            const int sign = tick == 860 ? 1 : -1;
            const auto& torque = live.drive->state.sourceTorque;
            Check(torque[0]*sign > 100 && torque[1]*sign < -100, "missing opposed motor torque");
            std::cout << "pivot_request_tick=" << tick << " motor_Nm=" << torque[0] << ',' << torque[1] << std::endl;
        }
        const auto current = Read(live);
        float phases[2] = {BeltPhase(live, 0), BeltPhase(live, 1)};
        bool supportedOn[3]{};
        bool onBlock[6]{};
        if (rough && tick <= 450) {
            const auto up = live.world.Physics().GetTransform(live.body).rotation * glm::vec3(0,1,0);
            maxRoll = std::max(maxRoll, glm::degrees(std::abs(std::atan2(up.x, up.y))));
            maxSpeed = std::max(maxSpeed, current.speed);
            maxDrift = std::max(maxDrift, std::abs(current.pos.x));
        }
        int loaded[2]{};
        for (int id = 10; id < 16; ++id) {
            const auto& wheel = *live.world.RuntimeWheel(id);
            const auto& w = wheel.state;
            Check(wheel.command.steeringAngle == 0, "crawler roller steered unexpectedly");
            if (tick == 450 || tick == 630 || (!rough && (tick == 860 || tick == 1095))) {
                const int bankSign = id < 13 ? 1 : -1;
                const int sign = tick == 450 ? 1 : tick == 630 ? -1 : tick == 860 ? bankSign : -bankSign;
                Check(sign * w.angularVelocity > 1, "roller spin failed to follow its own drive bank");
            }
            if (tick == 60) Check(w.contact && w.normalForce > 0, "unloaded row at the starting bars");
            if (!w.contact || w.normalForce <= 0) continue;
            if (tick == 60) restLoad += w.normalForce;
            if (rough && tick <= 450) {
                for (int n = 0; n < 6; ++n) {
                    if (w.body.id != live.world.RuntimeBody(93+n).id) continue;
                    const auto& slab = *scene.Find(93+n);
                    const auto d = glm::abs(w.point - slab.transform.position);
                    Check(glm::all(glm::lessThanEqual(d, slab.body->halfExtents + glm::vec3(.003f))),
                          "witness outside rough slab");
                    onBlock[n] = true;
                }
            }
            ++loaded[(id - 10) / 3];
            if (tick == 60 && wheel.settings.beltSampleOffset != 0) {
                Check(w.body.id == live.world.RuntimeBody(wheel.settings.mount.z < 0 ? 88 : 89).id &&
                      std::abs(w.point.z-w.center.z) > .34f, "missing off-roller crossbar support");
                beamLoad += w.normalForce;
            }
            for (int section = 0; section < 3; ++section)
                supportedOn[section] |= w.body.id == live.world.RuntimeBody(90 + section).id;
        }
        for (int n = 0; n < 6; ++n) hits[n] += onBlock[n];
        minBank = std::min({minBank, loaded[0], loaded[1]});
        minLoaded = std::min(minLoaded, loaded[0]+loaded[1]);
        partialSupportTicks += (loaded[0]+loaded[1] < 6);
        Check(live.world.Physics().ReadBodyContactSample(live.body, live.contacts) && live.contacts.empty(),
              "chassis struck the haul course");
        for (int section = 0; section < 3; ++section) rampTicks[section] += supportedOn[section];
        maxHeight = std::max(maxHeight, current.pos.y);
        if (tick == 450) forward = current;
        if (tick == 530) {
            stopped = current;
            if (rough) {
                std::cout << "first_stop_mps=" << stopped.speed << std::endl;
                Check(stopped.speed < .03f, "failed to brake after crossbar");
            }
        }
        if (tick == 630) reverse = current;
        if (tick == 720) beforeTurn = current;
        if (tick == 860) mixed = current;
        if (tick == 1095) levers = current;
        if (cold) {
            DriveHaul(*cold, tick, rough);
            maxColdDistance = std::max(maxColdDistance, glm::distance(current.pos, Read(*cold).pos));
            for (int bank = 0; bank < 2; ++bank)
                maxColdPhase = std::max(maxColdPhase, std::abs(std::remainder(BeltPhase(*cold,bank)-phases[bank],1.f)));
        }
        if (rough && !roughSaveTick && onBlock[1]) {
            roughSaveTick = tick;
            cold = LoadPivot(live, project, scene, resources, slots);
        }
        if (roughSaveTick && tick == roughSaveTick + 90) cold.reset();
        if (tick == 1015) cold = LoadPivot(live, project, scene, resources, slots);
    }
    const auto yaw = mixed.heading - beforeTurn.heading, recovery = levers.heading - mixed.heading;
    std::cout << "beam_N=" << beamLoad << " ramp_pad_descent_ticks=" << rampTicks[0] << ',' << rampTicks[1]
              << ',' << rampTicks[2] << " max_y_m=" << maxHeight << " forward_m=" << -forward.pos.z
              << " reverse_m=" << reverse.pos.z-stopped.pos.z << " reverse_mps=" << reverse.speed
              << " drive_turn_deg=" << yaw << " lever_turn_deg=" << recovery << " final_mps=" << Read(live).speed
              << " min_loaded_rows=" << minLoaded << " min_loaded_per_bank=" << minBank
              << " partial_support_ticks=" << partialSupportTicks << " cold_max_position_m=" << maxColdDistance << " cold_max_phase_cycles=" << maxColdPhase << std::endl;
    if (rough) {
        std::cout << "rest_N=" << restLoad << " peak_roll_deg=" << maxRoll << " peak_mps=" << maxSpeed
                  << " lane_drift_m=" << maxDrift << " rough_save_tick=" << roughSaveTick << " loaded_ticks_by_block=";
        for (int count : hits) std::cout << count << ' ';
        std::cout << std::endl;
        Check(std::abs(restLoad-1050*9.81f) < 100 && maxRoll > .5f && maxRoll < 8 && maxSpeed < 2.6f &&
              maxDrift < .6f && roughSaveTick && *std::min_element(hits,hits+6) >= 5,
              "loaded rough route missed weight, uneven ground, speed or lane bounds");
    }
    Check(minBank >= 1 && minLoaded >= 4 && beamLoad > 6000 && rampTicks[0] > 60 && rampTicks[1] > 40 && rampTicks[2] > 60 &&
          maxHeight > .66f && forward.pos.z < -13 && stopped.speed < .03f, "missed course or first brake");
    Check(reverse.pos.z-stopped.pos.z > 3 && reverse.speed > 2.1f && Read(live).speed < .03f,
          "reverse or final brake failed");
    if (rough) {
        Check(std::abs(yaw) < 5 && std::abs(recovery) < 5,
              "loaded pivot response changed, review unsupported case");
        std::cout << "loaded_stationary_pivot=UNSUPPORTED" << std::endl;
    } else {
        Check(yaw > 44 && yaw < 65 && recovery < -44 && recovery > -65, "drive or independent pivot failed");
    }
    Check(maxColdDistance < .06f && maxColdPhase < .06f, "cold pose or belt phase diverged");
}

} // namespace

int main(int argc, char** argv) {
    try {
        const bool rough = argc == 4 && std::string(argv[3]) == "--rough";
        const bool haul = argc == 4 && std::string(argv[3]) == "--haul";
        Check(argc == 3 || rough || haul || (argc == 4 && std::string(argv[3]) == "--belts"),
              "supply a crawler project, a checkpoint directory and optionally --belts, --haul or --rough");
        Project project;
        Scene scene;
        std::string error;
        if (!project.Load(argv[1], error) || !LoadSceneFromFile(project.StartupScenePath(), scene, error))
            throw std::runtime_error(error);
        int bodies = 0, wheels = 0;
        for (const auto& o : scene.Objects()) {
            bodies += o.body.has_value();
            wheels += o.wheel.has_value();
            Check(!o.joint, "unexpected chassis support joint");
        }
        Check(bodies == (rough ? 13 : haul ? 7 : 2) && wheels == 6, "unexpected crawler body or wheel count");
        AssetDatabase assets;
        assets.Scan(project.RootDir(), project.AssetsDir());
        JobSystem jobs(2);
        ResourceManager resources(nullptr, &assets, &jobs);
        std::filesystem::create_directories(argv[2]);
        if (haul || rough) {
            HaulCourse(project, scene, resources, argv[2], rough);
            return 0;
        }
        if (argc == 4) {
            BeamRun(project, scene, resources, false, false, false, argv[2]);
            BeamRun(project, scene, resources, true, false, false, argv[2]);
            BeamRun(project, scene, resources, true, true, false, argv[2]);
            BeamRun(project, scene, resources, true, true, true, argv[2]);
            EnableBelt(scene);
        }
        for (int sign : {-1, 1}) Run(project, scene, resources, sign, argv[2]);
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
