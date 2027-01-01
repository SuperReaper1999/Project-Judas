// Judas Physics MK2 prototype acceptance (docs/MK2_PHYSICS_ARCHITECTURE.md).
// Physical invariants of the substepped simultaneous solve (the default),
// measured in the real PhysicsWorld. MK1 is not exercised here.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#define GLM_ENABLE_EXPERIMENTAL
#include <glm/gtx/quaternion.hpp>

#include "CollisionShapes.h"
#include "PhysicsWorld.h"
#include "Contacts.h"
#include "PerformanceProfiler.h"
#include "SaveArchive.h"

namespace {
int g_failures = 0;
void Check(bool condition, const std::string& label) {
    std::printf("  %s %s\n", condition ? "OK  " : "FAIL", label.c_str());
    if (!condition) ++g_failures;
}
constexpr float kDt = 1.0f / 60.0f;

void TestInitializationLifecycle() {
    std::printf("Lifecycle: repeated Init preserves the live world\n");
    PhysicsWorld world, control;
    Check(world.Init() && control.Init(), "fresh worlds initialize");
    world.CreateStaticBox({0, -0.5f, 0}, {5, 0.5f, 5}, 0.5f, 0);
    control.CreateStaticBox({0, -0.5f, 0}, {5, 0.5f, 5}, 0.5f, 0);
    const auto body = world.CreateDynamicBox({0, 0.5f, 0}, {0.5f, 0.5f, 0.5f}, 2, 0.5f, 0);
    const auto reference = control.CreateDynamicBox({0, 0.5f, 0}, {0.5f, 0.5f, 0.5f}, 2, 0.5f, 0);
    world.SetLinearVelocity(body, {1, 0, 0});
    control.SetLinearVelocity(reference, {1, 0, 0});
    world.ApplyLinearAcceleration(body, {0, -9.81f, 0}, kDt);
    control.ApplyLinearAcceleration(reference, {0, -9.81f, 0}, kDt);
    world.Step(kDt);
    control.Step(kDt);
    const auto position = world.GetTransform(body).position;
    const auto velocity = world.GetLinearVelocity(body);
    bool initialized = true;
    for (int i = 0; i < 64; ++i) initialized &= world.Init();
    Check(initialized, "repeated Init succeeds");
    const bool retained = world.AliveBodyCount() == 2;
    Check(retained, "repeated Init retains existing bodies");
    if (retained) {
        Check(world.GetTransform(body).position == position && world.GetLinearVelocity(body) == velocity,
              "repeated Init retains transform and velocity");
        bool identical = true;
        for (int i = 0; i < 60; ++i) {
            world.ApplyLinearAcceleration(body, {0, -9.81f, 0}, kDt);
            control.ApplyLinearAcceleration(reference, {0, -9.81f, 0}, kDt);
            world.Step(kDt);
            control.Step(kDt);
            identical &= world.GetTransform(body).position == control.GetTransform(reference).position &&
                         world.GetLinearVelocity(body) == control.GetLinearVelocity(reference);
        }
        Check(identical, "contact trajectory matches uninterrupted control exactly");
    }
    world.Shutdown();
    world.Shutdown();
    Check(world.Init() && world.AliveBodyCount() == 0, "explicit repeated Shutdown and reinitialization produce an empty world");
    const auto fresh = world.CreateDynamicSphere({0, 1, 0}, 0.25f, 1, 0.5f, 0);
    world.SetLinearVelocity(fresh, {1, 0, 0});
    world.Step(kDt);
    Check(world.GetTransform(fresh).position.x > 0, "reinitialized world still simulates");
}

void StepWithGravity(PhysicsWorld& world, const std::vector<BodyHandle>& bodies,
                     const glm::vec3& gravity) {
    for (const auto h : bodies) world.ApplyLinearAcceleration(h, gravity, kDt);
    world.Step(kDt);
}

// room1024's four-body columns, including a box balanced on a sphere (an
// unstable equilibrium that only a symmetric response keeps upright), dropped
// from the authored 4 cm gaps at the authored off-origin column position.
void TestColumns() {
    std::printf("A: authored columns land symmetrically and sleep\n");
    for (const char* pattern : {"SBBS", "BBSB", "BSBB"}) {
        PhysicsWorld w;
        w.Init();
        w.CreateStaticBox({0, -0.25f, 0}, {42, 0.25f, 42}, 0.65f, 0.025f);
        const float ys[] = {0.34f, 1.02f, 1.7f, 2.38f};
        const glm::vec2 column(0.37f, 10.74f);
        std::vector<BodyHandle> b;
        for (int i = 0; i < 4; ++i) {
            const glm::vec3 p(column.x, ys[i], column.y);
            b.push_back(pattern[i] == 'S' ? w.CreateDynamicSphere(p, 0.3f, 8, 0.65f, 0.025f)
                                          : w.CreateDynamicBox(p, glm::vec3(0.3f), 8, 0.65f, 0.025f));
        }
        for (int s = 0; s < 900; ++s) StepWithGravity(w, b, {0, -9.81f, 0});
        float lateral = 0;
        int asleep = 0;
        for (auto h : b) {
            const auto p = w.GetTransform(h).position;
            lateral = std::max(lateral, glm::length(glm::vec2(p.x, p.z) - column));
            asleep += w.IsSleeping(h);
        }
        std::printf("    %s lateral %.6f m, asleep %d/4\n", pattern, lateral, asleep);
        Check(lateral < 1e-4f && asleep == 4, std::string(pattern) + " column stays upright and sleeps");
    }
}

// A five-box stack in a rotated, offset universe: physically identical to the
// axis-aligned one, so it must stay aligned and sleep.
void TestRotatedStack() {
    std::printf("B: rotated stacks stay aligned; tall stacks do not sink\n");
    const glm::quat R = glm::angleAxis(glm::radians(53.0f), glm::normalize(glm::vec3(0.4f, 0.8f, -0.3f)));
    for (int n : {5, 20}) {
        const bool rotated = n == 5;
        const glm::quat q = rotated ? R : glm::quat(1, 0, 0, 0);
        const glm::vec3 T = rotated ? glm::vec3(137, -42, 88) : glm::vec3(0);
        PhysicsWorld w;
        w.Init();
        const glm::vec3 ground(10, 0.5f, 10), half(0.5f, 0.35f, 0.5f);
        w.CreateStaticBox(T, q, ground, 0.7f, 0);
        std::vector<BodyHandle> b;
        for (int i = 0; i < n; ++i) {
            const glm::vec3 local(0, ground.y + half.y + i * (2 * half.y + 0.01f) + 0.005f, 0);
            auto h = w.CreateDynamicBox(T + q * local, half, 4, 0.7f, 0);
            w.ResetBody(h, T + q * local, q);
            b.push_back(h);
        }
        for (int s = 0; s < 1320; ++s) StepWithGravity(w, b, q * glm::vec3(0, -9.81f, 0));
        float lateral = 0, height = 0;
        int asleep = 0;
        for (int i = 0; i < n; ++i) {
            const glm::vec3 l = glm::conjugate(q) * (w.GetTransform(b[i]).position - T);
            lateral = std::max(lateral, glm::length(glm::vec2(l.x, l.z)));
            height = std::max(height, std::abs(l.y - (ground.y + half.y + i * 2 * half.y)));
            asleep += w.IsSleeping(b[i]);
        }
        std::printf("    %d boxes%s: lateral %.6f m, height error %.5f m, asleep %d\n", n,
                    rotated ? " (rotated universe)" : "", lateral, height, asleep);
        if (rotated)
            Check(lateral < 1e-3f && asleep == n, "rotated five-box stack stays aligned and sleeps");
        else
            Check(height < 0.02f && asleep == n, "twenty-box stack sinks under 1 mm per contact and sleeps");
    }
}

// Linear and angular momentum about the world origin through a fast,
// spinning impact (both bodies free, no gravity).
void TestMomentum() {
    std::printf("C: impacts conserve linear and angular momentum\n");
    for (auto rotation : {glm::quat(1, 0, 0, 0), glm::angleAxis(.8f, glm::normalize(glm::vec3(1, 2, -3)))}) {
        PhysicsWorld world;
        world.Init();
        BodyTransform pose;
        pose.position = rotation * glm::vec3(-.5f, .1f, 0);
        pose.rotation = rotation;
        const auto a = world.CreateShape(Shape::Box({.2f, .5f, .9f}), pose, true, 3, 0, 0);
        const auto c = world.CreateDynamicSphere(rotation * glm::vec3(.2f, 0, 0), .2f, 5, 0, 0);
        world.SetLinearVelocity(a, rotation * glm::vec3(30, 0, 0));
        world.SetAngularVelocity(a, rotation * glm::vec3(1, 2, 3));
        const auto linear = [&] {
            return 3.0 * glm::dvec3(world.GetLinearVelocity(a)) + 5.0 * glm::dvec3(world.GetLinearVelocity(c));
        };
        const auto angular = [&] {
            glm::dvec3 total(0);
            for (auto [h, m] : {std::pair<BodyHandle, double>{a, 3}, {c, 5}}) {
                const auto p = world.GetTransform(h);
                total += glm::cross(glm::dvec3(p.position), m * glm::dvec3(world.GetLinearVelocity(h))) +
                         glm::dmat3(world.GetInertiaWorld(h)) * glm::dvec3(world.GetAngularVelocity(h));
            }
            return total;
        };
        const auto l0 = linear(), h0 = angular();
        world.Step(kDt);
        const double dl = glm::length(linear() - l0), dh = glm::length(angular() - h0);
        const auto angularChange=angular()-h0;
        const auto boxPose=world.GetTransform(a),spherePose=world.GetTransform(c);
        const auto endpointContact=SphereVsBox(spherePose.position,.2f,boxPose.position,
                                              boxPose.rotation,{.2f,.5f,.9f});
        const bool touched = glm::length(world.GetLinearVelocity(c)) > 1.0f;
        std::printf("    linear error %.3g, angular error %.3g, struck sphere moving %d\n", dl, dh, int(touched));
        std::printf("    angular delta (%.9g,%.9g,%.9g)\n", angularChange.x, angularChange.y, angularChange.z);
        std::printf("    endpoint geometric penetration %.9g m\n",
                    endpointContact.hit?std::max(0.f,endpointContact.penetration):0.f);
        Check(touched && dl < 1e-4 && dh < 1e-4, "fast spinning impact conserves momentum");
    }
}

// Head-on simultaneous arrivals at a resting sphere: symmetric response,
// conserved momentum, no energy gain.
void TestSimultaneous() {
    std::printf("D: simultaneous collisions\n");
    for (float e : {0.0f, 1.0f}) {
        PhysicsWorld w;
        w.Init();
        const auto left = w.CreateDynamicSphere({-1.0f, 0, 0}, 0.25f, 1, 0, e);
        const auto mid = w.CreateDynamicSphere({0, 0, 0}, 0.25f, 1, 0, e);
        const auto right = w.CreateDynamicSphere({1.0f, 0, 0}, 0.25f, 1, 0, e);
        w.SetLinearVelocity(left, {3, 0, 0});
        w.SetLinearVelocity(right, {-3, 0, 0});
        const auto energy = [&] {
            double k = 0;
            for (auto h : {left, mid, right}) k += 0.5 * glm::dot(glm::dvec3(w.GetLinearVelocity(h)), glm::dvec3(w.GetLinearVelocity(h)));
            return k;
        };
        const double k0 = energy();
        double peak = k0;
        for (int s = 0; s < 40; ++s) {
            w.Step(kDt);
            peak = std::max(peak, energy());
        }
        const glm::vec3 vl = w.GetLinearVelocity(left), vm = w.GetLinearVelocity(mid), vr = w.GetLinearVelocity(right);
        const float momentum = glm::length(vl + vm + vr);
        std::printf("    e %.0f: left %.3f mid %.3f right %.3f, momentum %.2g, energy %.3f -> %.3f (peak %.3f)\n", e,
                    vl.x, vm.x, vr.x, momentum, k0, energy(), peak);
        Check(momentum < 1e-4f, "simultaneous impacts conserve momentum");
        Check(std::abs(vl.x + vr.x) < 1e-4f && std::abs(vm.x) < 1e-4f, "symmetric arrivals give a symmetric response");
        Check(peak <= k0 * (1 + 1e-5) + 1e-9, "no kinetic energy is created");
        if (e == 0) Check(std::abs(vl.x) < 0.05f, "inelastic arrivals come to rest together");
        else Check(vl.x < -2.5f && vr.x > 2.5f, "elastic arrivals rebound with their approach speed");
    }
}

// Thin static wall, fast and spinning primitives, every orientation of a
// small family. A crossing is the centre ending beyond the wall's far face
// within the wall's extent.
void TestFastObjects() {
    std::printf("E: fast and spinning primitives do not tunnel through a 2 cm wall\n");
    int crossings = 0, cases = 0;
    for (int shape = 0; shape < 3; ++shape)
        for (float speed : {5.f, 20.f, 60.f, 150.f, 400.f})
            for (float spin : {0.f, 30.f, 200.f})
                for (int orient = 0; orient < 3; ++orient) {
                    PhysicsWorld w;
                    w.Init();
                    w.CreateStaticBox({0, 0, 0}, {0.01f, 5, 5}, 0.5f, 0);
                    const glm::quat q = glm::angleAxis(0.37f * orient, glm::normalize(glm::vec3(0.3f, 1, 0.2f)));
                    const glm::vec3 start(-3.f, 0.1f * orient, 0.05f * orient);
                    BodyHandle b = shape == 0   ? w.CreateDynamicSphere(start, 0.05f, 1, 0.5f, 0)
                                   : shape == 1 ? w.CreateDynamicBox(start, {0.04f, 0.04f, 0.04f}, 1, 0.5f, 0)
                                                : w.CreateDynamicBox(start, {0.2f, 0.01f, 0.1f}, 1, 0.5f, 0);
                    w.ResetBody(b, start, q);
                    w.SetLinearVelocity(b, {speed, 0, 0});
                    w.SetAngularVelocity(b, {0, spin, spin * 0.3f});
                    bool crossed = false;
                    for (int s = 0; s < 120 && !crossed; ++s) {
                        w.Step(kDt);
                        // Through the wall, not around its 10 m edge: a spinning
                        // body can be thrown sideways along the face and leave it.
                        const glm::vec3 p = w.GetTransform(b).position;
                        crossed = p.x > 0.01f && std::abs(p.y) < 5 && std::abs(p.z) < 5;
                    }
                    ++cases;
                    crossings += crossed;
                    if (crossed)
                        std::printf("    crossed: shape %d speed %.0f spin %.0f orientation %d\n", shape, speed, spin, orient);
                }
    std::printf("    %d cases, %d crossings\n", cases, crossings);
    Check(crossings == 0, "no fast or spinning primitive crosses the wall");
}

// The same scene stepped twice from the same inputs is bitwise identical.
void TestDeterminism() {
    std::printf("F: deterministic replay\n");
    const auto run = [] {
        PhysicsWorld w;
        w.Init();
        w.CreateStaticBox({0, -0.5f, 0}, {5, 0.5f, 5}, 0.6f, 0.2f);
        std::vector<BodyHandle> b;
        for (int i = 0; i < 30; ++i) {
            const glm::vec3 p(0.31f * (i % 5) - 0.6f, 0.4f + 0.45f * (i / 5), 0.17f * (i % 3));
            b.push_back(i % 2 ? w.CreateDynamicSphere(p, 0.2f, 1 + 0.1f * i, 0.6f, 0.2f)
                              : w.CreateDynamicBox(p, {0.2f, 0.15f, 0.18f}, 1 + 0.1f * i, 0.6f, 0.2f));
            w.SetAngularVelocity(b.back(), {0.3f * i, -0.2f, 0.1f});
        }
        for (int s = 0; s < 240; ++s) StepWithGravity(w, b, {0, -9.81f, 0});
        std::vector<float> out;
        for (auto h : b) {
            const auto t = w.GetTransform(h);
            out.insert(out.end(), {t.position.x, t.position.y, t.position.z, t.rotation.w, t.rotation.x, t.rotation.y, t.rotation.z});
        }
        return out;
    };
    const auto first = run(), second = run();
    Check(first.size() == second.size() &&
              std::memcmp(first.data(), second.data(), first.size() * sizeof(float)) == 0,
          "two runs of a 30-body pile are bitwise identical");
}

// Impacts against exact solutions at the engine's own 60 Hz step: each is
// resolved at its arrival instant (sequential propagation, Poisson
// restitution), so positions and velocities match the analytic trajectory.
void TestImpactAccuracy() {
    std::printf("G: impacts at their arrival instant match exact trajectories\n");
    {
        PhysicsWorld w;
        w.Init();
        w.CreateStaticBox({0, -0.5f, 0}, {10, 0.5f, 10}, 0, 0);
        const auto ball = w.CreateDynamicSphere({0, 0.501f, 0}, 0.5f, 1, 0, 0.5f);
        w.SetLinearVelocity(ball, {0, -1, 0});
        double worst = 0;
        for (int step = 1; step <= 12; ++step) {
            w.Step(kDt);
            const double gap = double(w.GetTransform(ball).position.y) - 0.5;
            worst = std::max(worst, std::abs(gap - 0.5 * (step * double(kDt) - 0.001)));
        }
        std::printf("    bounce: worst endpoint error %.3g m, outgoing %.6f m/s\n", worst,
                    w.GetLinearVelocity(ball).y);
        Check(worst < 1e-5 && std::abs(w.GetLinearVelocity(ball).y - 0.5f) < 1e-5f,
              "a bounce leaves the floor at its arrival instant with e|v|");
    }
    // Spheres in a row: separated (binary impacts at 0.08 s and 0.16 s), and a
    // cradle (a ball striking two touching ones).
    for (const bool cradle : {false, true}) {
        PhysicsWorld w;
        w.Init();
        std::vector<BodyHandle> b;
        const float speed = cradle ? 6.f : 10.f;
        for (const float x : cradle ? std::vector<float>{0.f, 1.5f, 2.5f} : std::vector<float>{0.f, 1.8f, 3.6f})
            b.push_back(w.CreateDynamicSphere({x, 0, 0}, 0.5f, 1, 0, 1));
        w.SetLinearVelocity(b[0], {speed, 0, 0});
        for (int step = 0; step < 12; ++step) w.Step(kDt);
        const double t = 0.2, hit = 0.5 / speed;
        const std::vector<double> ex = cradle ? std::vector<double>{0.5, 1.5, 2.5 + speed * (t - hit)}
                                              : std::vector<double>{0.8, 2.6, 4.0},
                                  ev{0, 0, speed};
        double dx = 0, dv = 0;
        for (int i = 0; i < 3; ++i) {
            dx = std::max(dx, std::abs(double(w.GetTransform(b[i]).position.x) - ex[i]));
            dv = std::max(dv, std::abs(double(w.GetLinearVelocity(b[i]).x) - ev[i]));
        }
        std::printf("    %s: worst position error %.3g m, velocity error %.3g m/s\n",
                    cradle ? "cradle" : "separated chain", dx, dv);
        Check(dx < 1e-4 && dv < 1e-4, cradle ? "a struck cradle passes the speed to its far ball"
                                             : "a separated chain resolves its binary impacts in sequence");
    }
    {
        // A ball rattling between walls 1 m apart at 100 m/s: one or two
        // elastic bounces per step, for one second.
        PhysicsWorld w;
        w.Init();
        w.CreateStaticBox({0.6f, 0, 0}, {0.05f, 4, 4}, 0, 1);
        w.CreateStaticBox({-0.6f, 0, 0}, {0.05f, 4, 4}, 0, 1);
        const auto ball = w.CreateDynamicSphere({0, 0, 0}, 0.05f, 1, 0, 1);
        w.SetLinearVelocity(ball, {100, 0, 0});
        double worst = 0, speedError = 0;
        for (int step = 1; step <= 60; ++step) {
            w.Step(kDt);
            double u = std::fmod(100.0 * step * double(kDt) + 0.5, 2.0); // unfolded, period 2 m
            const double exact = u < 1 ? u - 0.5 : 1.5 - u;
            worst = std::max(worst, std::abs(double(w.GetTransform(ball).position.x) - exact));
            speedError = std::max(speedError, std::abs(double(glm::length(w.GetLinearVelocity(ball))) - 100));
        }
        std::printf("    rattle: worst position error %.3g m, speed error %.3g m/s\n", worst, speedError);
        Check(worst < 1e-3 && speedError < 1e-3, "a rattling elastic ball keeps its speed and exact path");
    }
    {
        // Free spin at 100 rad/s: the first-order quaternion update would turn
        // 2 atan(theta/2) per step, 17% short.
        PhysicsWorld w;
        w.Init();
        const glm::quat q0 = glm::normalize(glm::quat(0.7f, 0.2f, -0.3f, 0.4f));
        const auto body = w.CreateDynamicSphere({0, 0, 0}, 0.5f, 1, 0, 0);
        w.ResetBody(body, {0, 0, 0}, q0);
        w.SetAngularVelocity(body, {0, 0, 100});
        w.Step(kDt);
        const glm::quat exact = glm::angleAxis(100.f * kDt, glm::vec3(0, 0, 1)) * q0;
        const float error = glm::angle(w.GetTransform(body).rotation * glm::conjugate(exact));
        std::printf("    free spin: rotation error %.3g rad\n", error);
        Check(error < 1e-5f, "a free spin turns by its exact rotation");
    }
}

} // namespace

// Gap 8: an undamped pendulum of 1-3 jointed links conserves its swing energy.
// Joint position correction must not pump energy into chains (a velocity bias
// at any fixed rate did), nor drain a real swing (a soft step did).
void TestJointChainEnergy() {
    std::printf("H: undamped jointed chains neither gain nor lose swing energy\n");
    const glm::vec3 half(0.015f, 0.05f, 0.015f);
    const float mass = 1.0f, g = 9.81f;
    const glm::vec3 inertia = mass / 3.0f * glm::vec3(half.y * half.y + half.z * half.z,
                                                      half.x * half.x + half.z * half.z,
                                                      half.x * half.x + half.y * half.y);
    for (const JointType type : {JointType::Ball, JointType::Hinge})
        for (int links = 1; links <= 3; ++links) {
            PhysicsWorld w;
            w.Init();
            const glm::vec3 pivot(0, 1, 0);
            const glm::quat tilt = glm::angleAxis(0.06f, glm::vec3(0, 0, 1));
            const glm::quat frame = glm::angleAxis(-1.5707963f, glm::vec3(0, 1, 0));
            std::vector<BodyHandle> b;
            for (int i = 0; i < links; ++i)
                b.push_back(w.CreateShape(Shape::Box(half),
                                          {pivot + tilt * glm::vec3(0, -half.y * (1 + 2 * i), 0), tilt},
                                          true, mass, 0, 0));
            for (int i = 0; i < links; ++i) {
                JointSettings j;
                j.type = type;
                j.bodyA = b[i];
                j.anchorA = {0, half.y, 0};
                j.frameA = j.frameB = frame;
                if (i == 0) {
                    j.anchorB = pivot;
                } else {
                    j.bodyB = b[i - 1];
                    j.anchorB = {0, -half.y, 0};
                    w.SetPairCollisionEnabled(b[i], b[i - 1], false);
                }
                w.CreateJoint(j);
            }
            const auto energy = [&] {
                double e = 0;
                for (auto h : b) {
                    const auto pose = w.GetTransform(h);
                    const glm::vec3 v = w.GetLinearVelocity(h);
                    const glm::vec3 wl = glm::conjugate(pose.rotation) * w.GetAngularVelocity(h);
                    e += 0.5 * mass * glm::dot(v, v) + 0.5 * glm::dot(wl * wl, inertia) +
                         mass * g * pose.position.y;
                }
                return e;
            };
            // Mean energy over one-second windows, so the swing phase averages out.
            double early = 0, late = 0, swing = 0;
            double bottom = 0;
            for (int i = 0; i < links; ++i) bottom += mass * g * (pivot.y - half.y * (1 + 2 * i));
            swing = energy() - bottom; // the authored pose, at rest
            int asleep = 0;
            for (int s = 0; s < 3600; ++s) {
                StepWithGravity(w, b, {0, -g, 0});
                const double e = energy();
                if (s >= 540 && s < 600) early += e / 60;
                if (s >= 3540) late += e / 60;
            }
            for (auto h : b) asleep += w.IsSleeping(h);
            const double drift = late - early;
            std::printf("    %s x%d: swing %.3e J, drift 10->60 s %+.3e J (%+.2f%%), asleep %d\n",
                        type == JointType::Ball ? "ball" : "hinge", links, swing, drift,
                        100 * drift / swing, asleep);
            const std::string name = std::string(type == JointType::Ball ? "ball" : "hinge") + " x" +
                                     std::to_string(links);
            Check(asleep == 0, name + " keeps swinging (not put to sleep)");
            Check(drift <= 1e-3 * swing, name + " gains no energy");
            Check(drift >= -0.05 * swing, name + " loses under 5% in 50 s");
        }
}

// Gap 8, as the imported rig met it: an undamped hinged pendulum hanging from
// a body that rests, by friction, on a static ledge. The resting support must
// not feed the swing.
void TestSupportedPendulumEnergy() {
    std::printf("I: a pendulum on a contact-supported body gains no energy\n");
    const glm::vec3 half(0.015f, 0.05f, 0.015f), legHalf(0.1f);
    const float mass = 1.0f, legMass = 5.0f, g = 9.81f;
    for (int variant = 0; variant < 3; ++variant) {
        const bool limits = variant >= 1, floorBelow = variant == 2;
        PhysicsWorld w;
        w.Init();
        w.CreateStaticBox({0, 0.5f, 0}, glm::vec3(0.5f), 0.65f, 0.0f);
        // A floor 2.5 mm under the hanging foot's lowest point (the rig's case).
        if (floorBelow)
            w.CreateStaticBox({1.0f, 0.95f - 0.0025f - 0.25f, 0}, glm::vec3(0.45f, 0.25f, 0.5f), 0.65f, 0.0f);
        const auto leg = w.CreateDynamicBox({0.4f, 1.0f + legHalf.y, 0}, legHalf, legMass, 0.65f, 0.0f);
        const glm::vec3 pivot(0.53f, 1.05f, 0);
        const glm::quat tilt = glm::angleAxis(0.06f, glm::vec3(0, 0, 1));
        const auto foot = w.CreateShape(Shape::Box(half), {pivot + tilt * glm::vec3(0, -half.y, 0), tilt},
                                        true, mass, 0, 0);
        w.SetPairCollisionEnabled(leg, foot, false);
        JointSettings j;
        j.type = JointType::Hinge;
        j.bodyA = foot;
        j.bodyB = leg;
        j.anchorA = {0, half.y, 0};
        j.anchorB = pivot - glm::vec3(0.4f, 1.0f + legHalf.y, 0);
        j.frameA = j.frameB = glm::angleAxis(-1.5707963f, glm::vec3(0, 1, 0));
        j.limits = limits;
        j.lower = -0.6f;
        j.upper = 0.6f;
        w.CreateJoint(j);
        const std::vector<BodyHandle> b{leg, foot};
        const auto footEnergy = [&] {
            const auto pose = w.GetTransform(foot);
            const glm::vec3 v = w.GetLinearVelocity(foot);
            const glm::vec3 inertia = mass / 3.0f * glm::vec3(half.y * half.y + half.z * half.z,
                                                              half.x * half.x + half.z * half.z,
                                                              half.x * half.x + half.y * half.y);
            // Swing energy about the (slowly settling) pivot, relative to the leg.
            const auto legPose = w.GetTransform(leg);
            const glm::vec3 pivotNow = legPose.position + legPose.rotation * j.anchorB;
            const glm::vec3 vr = v - w.GetLinearVelocity(leg);
            const glm::vec3 wr = glm::conjugate(pose.rotation) * (w.GetAngularVelocity(foot) - w.GetAngularVelocity(leg));
            return 0.5 * mass * glm::dot(vr, vr) + 0.5 * glm::dot(wr * wr, inertia) +
                   mass * g * (pose.position.y - (pivotNow.y - half.y));
        };
        const double swing = footEnergy();
        double early = 0, late = 0;
        for (int s = 0; s < 3600; ++s) {
            StepWithGravity(w, b, {0, -g, 0});
            const double e = footEnergy();
            if (s >= 540 && s < 600) early += e / 60;
            if (s >= 3540) late += e / 60;
        }
        const double drift = late - early;
        std::printf("    limits %d floor %d: swing %.3e J, foot drift 10->60 s %+.3e J (%+.2f%%), leg asleep %d\n",
                    limits, floorBelow, swing, drift, 100 * drift / swing, w.IsSleeping(leg));
        Check(drift <= 1e-3 * swing, std::string("supported pendulum gains no energy, limits ") +
                                         (limits ? "on" : "off") + (floorBelow ? ", floor below" : ""));
    }
}

// The imported rig's foot regime: a horizontal arm on a hinge whose axis is
// 2.4 degrees off vertical (a weakly restored swing, so a small energy error
// is a large fraction of it), from a box resting by friction or a static one.
void TestWeakSwingEnergy() {
    std::printf("J: a weakly restored swing gains no energy\n");
    // Variant 2 rolls the arm about its long axis, so the hinge is not one of
    // its principal axes (as the rig's foot): the real angular velocity must
    // be transported to the pose the projection actually reached.
    for (int variant = 0; variant < 3; ++variant) {
        const bool staticLeg = variant == 1, rolled = variant == 2;
        PhysicsWorld w;
        w.Init();
        w.CreateStaticBox({0, 0.5f, 0}, glm::vec3(0.5f), 0.65f, 0.0f);
        const glm::vec3 legC(0.4f, 1.1f, 0), legHalf(0.1f);
        const auto leg = staticLeg ? w.CreateStaticBox(legC, legHalf, 0.65f, 0.0f)
                                   : w.CreateDynamicBox(legC, legHalf, 4, 0.65f, 0.0f);
        // The arm points along +z: the lowest point of its tilted circle.
        const glm::vec3 half(0.04f, 0.015f, 0.05f);
        const glm::vec3 pivot(0.4f, 1.1f, 0.13f);
        const glm::quat roll = rolled ? glm::angleAxis(0.5f, glm::vec3(0, 0, 1)) : glm::quat(1, 0, 0, 0);
        const auto foot = w.CreateShape(Shape::Box(half), {pivot + glm::vec3(0, 0, half.z), roll}, true, 1.2f, 0, 0);
        w.SetPairCollisionEnabled(leg, foot, false);
        const float tilt = 0.042f; // radians off vertical
        const glm::vec3 axis(0, std::cos(tilt), std::sin(tilt));
        JointSettings j;
        j.type = JointType::Hinge;
        j.bodyA = foot;
        j.bodyB = leg;
        j.anchorA = {0, 0, -half.z};
        j.anchorB = pivot - legC;
        j.frameB = glm::rotation(glm::vec3(1, 0, 0), axis);
        j.frameA = glm::conjugate(roll) * j.frameB;
        j.limits = true;
        j.lower = -0.6f;
        j.upper = 0.6f;
        const auto jh = w.CreateJoint(j);
        w.SetAngularVelocity(foot, axis * 0.33f);
        std::vector<BodyHandle> b{foot};
        if (!staticLeg) b.push_back(leg);
        // Peak relative swing rate over the second and the last ten seconds.
        float peak = 0, early = 0, late = 0;
        for (int s = 0; s < 3600; ++s) {
            StepWithGravity(w, b, {0, -9.81f, 0});
            peak = std::max(peak, glm::length(w.GetAngularVelocity(foot) - w.GetAngularVelocity(leg)));
            if (s == 1199) early = peak, peak = 0;
            if (s == 2999) peak = 0;
        }
        late = peak;
        JointState js;
        w.GetJoint(jh, js);
        const char *name = rolled ? "rolled arm" : staticLeg ? "static parent" : "resting parent";
        std::printf("    %s: peak rate 10-20 s %.4f, 50-60 s %.4f rad/s, at %.4f rad\n",
                    name, early, late, js.coordinate);
        Check(early > 0.1f && late <= early * 1.001f,
              std::string("weak swing keeps swinging and gains no energy, ") + name);
    }
}

// MK1's white-box support/impact ownership tests, restated as physical
// outcomes through the public API: a sleeping body loses its support, a fast
// shot strikes a resting box, and an elastic shot departs.
void TestSupportAndImpactOwnership() {
    std::printf("K: removed support, fast impact into a resting box, elastic departure\n");
    const glm::vec3 g(0, -9.81f, 0);
    {
        PhysicsWorld w;
        w.Init();
        w.SetSleepingEnabled(true);
        w.CreateStaticBox({0, -0.5f, 0}, {100, 0.5f, 100}, 0.5f, 0);
        auto support = w.CreateDynamicBox({0, 0.5f, 0}, {0.5f, 0.5f, 0.5f}, 8, 0.5f, 0);
        auto top = w.CreateDynamicBox({0, 1.5f, 0}, {0.3f, 0.5f, 0.3f}, 4, 0.5f, 0);
        for (int s = 0; s < 300; ++s) StepWithGravity(w, {support, top}, g);
        const bool settled = w.IsSleeping(top) && w.IsSleeping(support);
        w.DestroyBody(support);
        const float before = w.GetTransform(top).position.y;
        bool awake = true, staleOther = false;
        std::vector<PhysicsWorld::BodyContactSample> contacts;
        for (int s = 0; s < 20; ++s) {
            StepWithGravity(w, {top}, g);
            awake &= !w.IsSleeping(top);
            if (w.ReadBodyContactSample(top, contacts))
                for (const auto& c : contacts) staleOther |= c.other.id == support.id;
        }
        const float travel = before - w.GetTransform(top).position.y;
        for (int s = 0; s < 300; ++s) StepWithGravity(w, {top}, g);
        const float rest = w.GetTransform(top).position.y;
        std::printf("    settled %d, fell %.3f m in 20 steps, rests at %.4f m\n", settled, travel, rest);
        Check(settled, "support and top body settle asleep before removal");
        Check(awake && travel > 0.5f, "removed support: the top body wakes and falls under gravity");
        Check(!staleOther, "no contact observation resolves to the destroyed support");
        Check(std::abs(rest - 0.5f) < 0.01f, "the fallen body comes to rest on the floor");
    }
    for (const float restitution : {0.f, 1.f}) {
        PhysicsWorld w;
        w.Init();
        w.SetSleepingEnabled(true);
        w.CreateStaticBox({0, -0.5f, 0}, {100, 0.5f, 100}, 0.5f, restitution);
        auto box = w.CreateDynamicBox({0, 0.5f, 0}, {0.5f, 0.5f, 0.5f}, 8, 0.5f, restitution);
        for (int s = 0; s < 300; ++s) StepWithGravity(w, {box}, g);
        const bool asleep = w.IsSleeping(box);
        auto shot = w.CreateDynamicSphere({-2, 0.55f, 0}, 0.2f, 2, 0.2f, restitution);
        w.SetLinearVelocity(shot, {80, 0, 0});
        bool crossed = false, observed = false;
        float hitStep = -1;
        std::vector<PhysicsWorld::BodyContactSample> contacts;
        for (int s = 0; s < 30; ++s) {
            StepWithGravity(w, {box, shot}, g);
            const auto p = w.GetTransform(shot).position, q = w.GetTransform(box).position;
            crossed |= p.x > q.x;
            if (w.ReadBodyContactSample(box, contacts))
                for (const auto& c : contacts)
                    if (c.other.id == shot.id && c.normalImpulse > 0) {
                        observed = true;
                        if (hitStep < 0) hitStep = float(s);
                    }
        }
        const float boxSpeed = glm::length(w.GetLinearVelocity(box));
        const float shotVx = w.GetLinearVelocity(shot).x;
        std::printf("    e=%.0f: target asleep %d, hit observed %d at step %.0f, box %.3f m/s, shot vx %.3f\n",
                    restitution, asleep, observed, hitStep, boxSpeed, shotVx);
        const std::string tag = restitution > 0 ? " (elastic)" : " (inelastic)";
        Check(asleep, "target box sleeps before the shot" + tag);
        Check(!crossed, "the 80 m/s shot never passes the target's centre" + tag);
        Check(observed, "the target's contact observation carries the shot's reaction" + tag);
        if (restitution > 0)
            Check(shotVx < -1.f, "elastic shot departs backward with real restitution");
        else
            Check(shotVx > -1.f && shotVx < 40.f, "inelastic shot gives up its approach speed");
    }
}

// Waking one contact island must not wake another through their shared
// static floor; explicitly waking that floor must reach both islands.
static void TestWakeIsolation() {
    PhysicsWorld w;w.Init();
    const auto floor=w.CreateStaticBox({0,-.5f,0},{30,.5f,30},.5f,0);
    std::vector<BodyHandle> boxes;
    for(float x:{0.f,10.f})for(float y:{.5f,1.5f})
        boxes.push_back(w.CreateDynamicBox({x,y,0},{.5f,.5f,.5f},2,.5f,0));
    for(unsigned step=0;step<360;++step)StepWithGravity(w,boxes,{0,-9.81f,0});
    bool settled=true;for(auto body:boxes)settled &= w.IsSleeping(body);
    Check(settled,"both independent contact stacks are asleep before wake control");
    w.Wake(boxes[0]);
    Check(!w.IsSleeping(boxes[0])&&!w.IsSleeping(boxes[1]),
          "wake traverses the complete dynamic contact island");
    Check(w.IsSleeping(boxes[2])&&w.IsSleeping(boxes[3]),
          "shared static ground does not transmit a dynamic-island wake");
    w.Wake(floor);
    bool awake=true;for(auto body:boxes)awake &= !w.IsSleeping(body);
    Check(awake,"explicit static-ground wake reaches both supported islands");
}

// Original procedural OBB fixture: widening a manifold by 1 mm changes its
// contact points despite retaining the same normal. Responding only at those
// proximity points left the actual surface approaching, replaying hundreds of
// zero-time arrivals without moving the body.
void TestActualContactResponse() {
    PhysicsWorld world;world.Init();
    world.CreateStaticBox({0,0,0},{.5f,.3f,.6f},0,0);
    const auto body=world.CreateShape(Shape::Box({.4f,.2f,.7f}),
        {{.864261746f,-.133106038f,-.188278347f},
         {.984378338f,-.158642858f,-.0310237557f,.0697801411f}},true,1,0,0);
    world.SetLinearVelocity(body,{3.50530632f,0,0});
    world.SetAngularVelocity(body,{-49.474781f,-4.30499315f,-14.1868706f});
    const auto before=world.GetTransform(body);
    bool completed=true;
    for(unsigned step=0;step<10;++step){
        world.Step(kDt);
        const auto& stats=world.LastStepStats();
        completed &= stats.impactStepCapHolds==0 && stats.impactBodyCapHolds==0 &&
                     stats.impactResponseHolds==0 && stats.impactEvents<16;
    }
    Check(completed,"actual contact features resolve without a zero-time arrival cycle");
    Check(glm::length(world.GetTransform(body).position-before.position)>.05f,
          "a resolved rotating contact continues its physical trajectory");
}

void TestRedirectedFutures() {
    // Two independent elastic impacts launch previously stationary recipients
    // into crossing paths. Neither recipient's old proxy covers the crossing.
    // Checking only the world index misses their collision entirely.
    for(float separation:{.2f,.4f,1.f})for(float speed:{200.f,300.f,1000.f})
        for(bool reverse:{false,true})for(float angle:{0.f,.37f}){
            PhysicsWorld world;world.Init();
            const auto rotation=glm::angleAxis(angle,glm::normalize(glm::vec3(1,2,3)));
            const std::vector<glm::vec3> positions{{-2*separation,0,-separation},
                {-separation,0,-separation},{0,0,0},{0,0,separation}};
            std::vector<BodyHandle> bodies(4);
            for(unsigned n=0;n<4;++n){const unsigned i=reverse?3-n:n;
                bodies[i]=world.CreateDynamicSphere(rotation*positions[i],.025f,1,0,1);
            }
            world.SetLinearVelocity(bodies[0],rotation*glm::vec3(speed,0,0));
            world.SetLinearVelocity(bodies[3],rotation*glm::vec3(0,0,-speed));
            world.Step(kDt);
            bool crossing=false;
            for(const auto& event:world.LastStepTouchEvents())
                crossing |= (event.a.id==bodies[1].id&&event.b.id==bodies[2].id)||
                            (event.a.id==bodies[2].id&&event.b.id==bodies[1].id);
            Check(crossing,"newly accelerated recipients collide beyond their old proxies");
            const auto b=glm::conjugate(rotation)*world.GetLinearVelocity(bodies[1]);
            const auto c=glm::conjugate(rotation)*world.GetLinearVelocity(bodies[2]);
            Check(glm::length(b-glm::vec3(0,0,-speed))<speed*1e-4f &&
                  glm::length(c-glm::vec3(speed,0,0))<speed*1e-4f,
                  "redirected elastic collision matches the independent scattering solution");
            glm::dvec3 momentum(0);double energy=0;
            for(auto body:bodies){const glm::dvec3 v(world.GetLinearVelocity(body));
                momentum+=v;energy+=.5*glm::dot(v,v);
            }
            Check(glm::length(momentum-glm::dvec3(rotation*glm::vec3(speed,0,-speed)))<speed*1e-4 &&
                  std::abs(energy/(double(speed)*speed)-1)<1e-4,
                  "redirected arrivals preserve total momentum and elastic energy");
        }
}

void TestSweptSensors() {
    std::printf("Swept sensors: completed paths and transient overlap lifecycle\n");
    for (bool reverseOrder : {false, true}) {
        for (float offset : {0.f, 5000.f}) {
            PhysicsWorld world;
            world.Init();
            BodyHandle gate, ball;
            const auto makeGate = [&] {
                gate = world.CreateStaticBox({offset, 0, 0}, {.01f, 1, 1}, 0, 0);
                world.SetBodySensor(gate, true);
            };
            const auto makeBall = [&] {
                ball = world.CreateDynamicSphere({offset-.8f, 0, 0}, .05f, 1, 0, 0);
                world.SetLinearVelocity(ball, {120, 0, 0});
            };
            if (reverseOrder) { makeBall(); makeGate(); }
            else { makeGate(); makeBall(); }
            world.Step(kDt);
            const auto events = world.LastStepTouchEvents();
            Check(events.size() == 2 && events[0].sensor && events[1].sensor &&
                      events[0].phase == PhysicsWorld::TouchPhase::Enter &&
                      events[1].phase == PhysicsWorld::TouchPhase::Exit,
                  "fast thin-sensor crossing emits enter/exit in the same step");
            Check(events.size() == 2 && std::abs(events[0].point.x-offset) < .02f &&
                      !events[0].impulseAvailable && events[0].normalImpulse == 0,
                  "sensor event has the verified crossing point and no physical impulse");
            Check(std::abs(world.GetTransform(ball).position.x-(offset+1.2f)) < .001f &&
                      world.GetLinearVelocity(ball).x == 120,
                  "sensor detection does not truncate or accelerate the body");
            world.Step(kDt);
            Check(world.LastStepTouchEvents().empty(), "transient sensor overlap leaves no stale stay/exit");
        }
    }
    {
        PhysicsWorld world;
        world.Init();
        const auto gate = world.CreateStaticBox({0,0,0}, {.01f,1,1}, 0, 0);
        world.SetBodySensor(gate, true);
        world.CreateStaticBox({-.4f,0,0}, {.02f,1,1}, 0, 1);
        const auto ball = world.CreateDynamicSphere({-.8f,0,0}, .05f,1,0,1);
        world.SetLinearVelocity(ball, {120,0,0});
        world.Step(kDt);
        Check(std::none_of(world.LastStepTouchEvents().begin(),world.LastStepTouchEvents().end(),
                           [](const auto& event) { return event.sensor; }),
              "an impact that redirects a predicted crossing does not fire the sensor");
    }
    {
        PhysicsWorld world;
        world.Init();
        const auto gate = world.CreateStaticBox({-.6f,0,0}, {.01f,1,1}, 0, 0);
        world.SetBodySensor(gate, true);
        world.CreateStaticBox({-.4f,0,0}, {.02f,1,1}, 0, 1);
        const auto ball = world.CreateDynamicSphere({-.8f,0,0}, .05f,1,0,1);
        world.SetLinearVelocity(ball, {120,0,0});
        world.StepCoupled(kDt, 3, {}, {});
        unsigned sensorEvents = 0;
        for (const auto &event : world.LastStepTouchEvents()) sensorEvents += event.sensor;
        Check(sensorEvents == 2 && world.GetTransform(ball).position.x < -.8f,
              "sensor crossed before a rebound is detected even with endpoints on the same side");
    }
    {
        PhysicsWorld world;
        world.Init();
        const auto gate = world.CreateStaticBox({-.8f,0,0}, {.01f,1,1}, 0, 0);
        world.SetBodySensor(gate, true);
        world.SetMotionType(gate, BodyMotionType::Kinematic);
        world.SetKinematicVelocity(gate, {120,0,0}, {0,0,0});
        world.CreateDynamicSphere({0,0,0}, .05f,1,0,0);
        world.Step(kDt);
        Check(world.LastStepTouchEvents().size()==2,
              "a moving kinematic sensor detects a stationary body along its actual path");
    }
    for (bool filtered : {false,true}) {
        PhysicsWorld world;
        world.Init();
        const auto gate = world.CreateStaticBox({0,0,0}, {.01f,.1f,1}, 0, 0);
        world.SetBodySensor(gate, true);
        if (filtered) world.SetCollisionFilter(gate,0,0);
        const auto ball = world.CreateDynamicSphere({-.8f,filtered?0.f:.2f,0}, .05f,1,0,0);
        world.SetLinearVelocity(ball,{120,0,0});
        world.Step(kDt);
        Check(world.LastStepTouchEvents().empty(),
              filtered ? "swept sensor detection respects bilateral collision filtering"
                       : "a swept-bound near miss is not promoted into a sensor event");
    }
    {
        PhysicsWorld world;
        world.Init();
        const auto gate = world.CreateStaticBox({0,0,0}, {.1f,1,1}, 0, 0);
        world.SetBodySensor(gate, true);
        const auto ball = world.CreateDynamicSphere({0,0,0}, .05f,1,0,0);
        world.SetLinearVelocity(ball,{120,0,0});
        world.Step(kDt);
        Check(world.LastStepTouchEvents().size()==2,
              "a newly published body that starts inside and exits gets enter/exit");
        SaveArchive saved;
        world.PersistTouches(saved,[](BodyHandle body){return uint64_t(body.id);},
                             [](uint64_t){return BodyHandle{};});
        SaveArchive restored(saved.bytes);
        uint32_t savedPairs = 1;
        restored(savedPairs);restored.Finish();
        Check(savedPairs==0,"a transient crossing is not serialized as a persistent overlap");
    }
    for (bool delayed : {false,true}) {
        PhysicsWorld world;
        world.Init();
        const auto gate = world.CreateStaticBox({0,0,0}, {.01f,1,1}, 0, 0);
        world.SetBodySensor(gate, true);
        const auto ball = world.CreateDynamicSphere({-.8f,0,0}, .05f,1,0,0);
        world.SetLinearVelocity(ball,{120,0,0});
        if (delayed) world.CreateQueryCapsule(.1f,.2f,{{20,0,0},{1,0,0,0}});
        auto& profiler=PerformanceProfiler::Get();
        profiler.Enable(true);profiler.Clear();profiler.BeginFrame("swept sensor publication");
        world.StepCoupled(kDt,3,{},{});
        const auto queriesBefore=world.LastStepStats().impactQueries;
        if (delayed) {
            Check(world.LastStepTouchEvents().empty(),"query-only observers defer publication until its completed boundary");
            world.FinishQueryTouches();
        }
        Check(world.LastStepTouchEvents().size()==2,"coupled steps publish one coalesced transient sensor crossing");
        Check(queriesBefore==0 && world.LastStepStats().impactQueries==queriesBefore,
              "sensor searches do not alter the rigid solver's completed CCD diagnostics");
        if (delayed) {
            world.FinishQueryTouches();
            Check(world.LastStepTouchEvents().size()==2,"repeated query publication does not duplicate events");
        }
        profiler.EndFrame();
        bool sensorQueries=false,sensorCrossings=false;
        const auto history=profiler.History();
        for (const auto& counter:history.back().counters) {
            const auto name=std::string(counter.name.c_str());
            sensorQueries|=name=="Physics swept sensor queries"&&counter.value>0;
            sensorCrossings|=name=="Physics swept sensor crossings"&&counter.value==1;
        }
        Check(sensorQueries&&sensorCrossings,"sensor work has distinct query and crossing telemetry");
        profiler.Enable(false);profiler.Clear();
        world.Step(kDt);world.FinishQueryTouches();
        Check(world.LastStepTouchEvents().empty(),"subsequent publication has no stale coupled crossing");
    }
    {
        PhysicsWorld world;
        world.Init();
        const auto gate=world.CreateStaticBox({0,0,0},{.01f,1,1},0,0);
        world.SetBodySensor(gate,true);
        const auto body=world.CreateDynamicSphere({-.8f,0,0},.05f,1,0,0);
        world.ResetBody(body,{.8f,0,0},{1,0,0,0});
        world.Step(kDt);
        Check(world.LastStepTouchEvents().empty(),"an authored teleport is not interpreted as a swept path");
    }
    {
        PhysicsWorld world;
        world.Init();
        const auto gate = world.CreateStaticBox({0,0,0}, {1,1,1}, 0, 0);
        world.SetBodySensor(gate, true);
        const auto ball = world.CreateDynamicSphere({-.8f,0,0}, .05f,1,0,0);
        world.Step(kDt);
        Check(world.LastStepTouchEvents().size()==1 &&
                  world.LastStepTouchEvents()[0].phase==PhysicsWorld::TouchPhase::Enter,
              "persistent sensor overlap enters once");
        world.Step(kDt);
        Check(world.LastStepTouchEvents().size()==1 &&
                  world.LastStepTouchEvents()[0].phase==PhysicsWorld::TouchPhase::Stay,
              "persistent sensor overlap retains stay semantics");
        world.SetLinearVelocity(ball,{120,0,0});
        world.Step(kDt);
        Check(world.LastStepTouchEvents().size()==1 &&
                  world.LastStepTouchEvents()[0].phase==PhysicsWorld::TouchPhase::Exit,
              "leaving a persistent overlap emits only its exit");
    }
}

void TestRotatingContactSupport() {
    std::printf("Rotating support: a frictionless sphere's normal reaction exerts no torque\n");
    PhysicsWorld world;
    world.Init();
    world.CreateStaticBox({0,-.5f,0},{10,.5f,10},0,0);
    const auto sphere=world.CreateDynamicSphere({0,.5f,0},.5f,1,0,0);
    const glm::vec3 initialSpin(0,0,50);
    world.SetAngularVelocity(sphere,initialSpin);
    const auto angularMomentum=[&] {
        return glm::dmat3(world.GetInertiaWorld(sphere))*glm::dvec3(world.GetAngularVelocity(sphere));
    };
    const auto energy=[&] {
        const glm::dvec3 v(world.GetLinearVelocity(sphere)),w(world.GetAngularVelocity(sphere));
        return .5*glm::dot(v,v)+.5*glm::dot(w,angularMomentum())+
               9.81*world.GetTransform(sphere).position.y;
    };
    const auto initialMomentum=angularMomentum();
    const double initialEnergy=energy();
    double peakEnergy=initialEnergy,maxSpinError=0,maxMomentumError=0;
    float minimumHeight=.5f,maximumHeight=.5f;
    for (unsigned step=0;step<120;++step) {
        world.ApplyLinearAcceleration(sphere,{0,-9.81f,0},kDt);
        world.Step(kDt);
        const auto spin=world.GetAngularVelocity(sphere);
        maxSpinError=std::max(maxSpinError,glm::length(glm::dvec3(spin-initialSpin))/50.);
        maxMomentumError=std::max(maxMomentumError,
            glm::length(angularMomentum()-initialMomentum)/glm::length(initialMomentum));
        peakEnergy=std::max(peakEnergy,energy());
        const auto height=world.GetTransform(sphere).position.y;
        minimumHeight=std::min(minimumHeight,height);
        maximumHeight=std::max(maximumHeight,height);
    }
    const auto spin=world.GetAngularVelocity(sphere);
    const auto finalMomentum=angularMomentum();
    std::printf("    spin (0,0,50) -> (%.9g,%.9g,%.9g), peak relative spin error %.9g\n",
                spin.x,spin.y,spin.z,maxSpinError);
    std::printf("    angular momentum (%.9g,%.9g,%.9g) -> (%.9g,%.9g,%.9g), peak relative error %.9g\n",
                initialMomentum.x,initialMomentum.y,initialMomentum.z,
                finalMomentum.x,finalMomentum.y,finalMomentum.z,maxMomentumError);
    std::printf("    total energy %.12g -> %.12g (peak %.12g), height range %.9g..%.9g\n",
                initialEnergy,energy(),peakEnergy,minimumHeight,maximumHeight);
    Check(maxSpinError<=1e-3 && maxMomentumError<=1e-3,
          "frictionless support preserves the sphere's spin axis and angular momentum");
    Check(minimumHeight>=.495f && maximumHeight<=.505f,
          "the spinning sphere remains supported at its geometric radius");
    Check(peakEnergy<=initialEnergy*(1+1e-3),
          "stationary frictionless support does not create mechanical energy");
}

// Repeated arrivals in a touching chain. Inspection takes the full-sweep
// path and provides an independent reference for exact no-op elimination.
void TestCompressionPropagation() {
    for (bool boxes : {false, true}) {
        PhysicsWorld inspected, normal;
        inspected.Init();
        normal.Init();
        std::size_t largest = 0;
        inspected.SetDebugObserver([&](const PhysicsWorld::DebugBoundary& boundary) {
            if (boundary.phase == PhysicsWorld::DebugPhase::ResponsePrepared && boundary.coupled)
                largest = std::max(largest, boundary.participants);
        });
        const auto populate = [&](PhysicsWorld& w) {
            std::vector<BodyHandle> bodies;
            for (int i = 0; i < 20; ++i) {
                const glm::vec3 p(i == 0 ? -.03125f : float(i), 0, 0);
                const float mass = float(1 + i % 3);
                bodies.push_back(boxes ? w.CreateDynamicBox(p, glm::vec3(.5f), mass, .4f, .2f)
                                       : w.CreateDynamicSphere(p, .5f, mass, .4f, .2f));
            }
            w.SetLinearVelocity(bodies.front(), {12, 1, 0});
            w.SetLinearVelocity(bodies.back(), {-1, 0, 0});
            return bodies;
        };
        const auto a = populate(inspected), b = populate(normal);
        bool same = true;
        const auto equal = [](float x, float y) { return std::memcmp(&x, &y, sizeof(float)) == 0; };
        const auto vectorEqual = [&](glm::vec3 x, glm::vec3 y) {
            return equal(x.x, y.x) && equal(x.y, y.y) && equal(x.z, y.z);
        };
        for (int step = 0; step < 3; ++step) {
            inspected.Step(kDt);
            normal.Step(kDt);
            for (std::size_t i = 0; i < a.size(); ++i) {
                const auto x = inspected.GetTransform(a[i]), y = normal.GetTransform(b[i]);
                same &= vectorEqual(x.position, y.position) && equal(x.rotation.w, y.rotation.w) &&
                        equal(x.rotation.x, y.rotation.x) && equal(x.rotation.y, y.rotation.y) &&
                        equal(x.rotation.z, y.rotation.z) &&
                        vectorEqual(inspected.GetLinearVelocity(a[i]), normal.GetLinearVelocity(b[i])) &&
                        vectorEqual(inspected.GetAngularVelocity(a[i]), normal.GetAngularVelocity(b[i]));
            }
            const auto& lhs = inspected.LastStepTouchEvents();
            const auto& rhs = normal.LastStepTouchEvents();
            same &= lhs.size() == rhs.size();
            for (std::size_t i = 0; i < std::min(lhs.size(), rhs.size()); ++i) {
                const auto& x = lhs[i];
                const auto& y = rhs[i];
                same &= x.a.id == y.a.id && x.b.id == y.b.id && x.phase == y.phase &&
                        x.impulseAvailable == y.impulseAvailable && equal(x.normalImpulse, y.normalImpulse) &&
                        vectorEqual(x.relativeVelocity, y.relativeVelocity) && vectorEqual(x.normal, y.normal) &&
                        vectorEqual(x.point, y.point);
            }
        }
        Check(largest >= 13 && same, boxes ? "coupled boxes match ordered full sweeps"
                                           : "coupled spheres match ordered full sweeps");
    }
}

int main() {
    TestCompressionPropagation();
    TestInitializationLifecycle();
    TestColumns();
    TestRotatedStack();
    TestMomentum();
    TestSimultaneous();
    TestFastObjects();
    TestDeterminism();
    TestImpactAccuracy();
    TestJointChainEnergy();
    TestSupportedPendulumEnergy();
    TestWeakSwingEnergy();
    TestSupportAndImpactOwnership();
    TestWakeIsolation();
    TestActualContactResponse();
    TestRedirectedFutures();
    TestSweptSensors();
    TestRotatingContactSupport();
    std::printf("MK2 physics tests: %s (%d failures)\n", g_failures ? "FAIL" : "PASS", g_failures);
    return g_failures ? 1 : 0;
}
