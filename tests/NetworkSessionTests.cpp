#include "scripting/compiled/ModuleHost.h"
#include <iostream>
#include "AssetDatabase.h"
#include "BuildIdentity.h"
#include "InputSystem.h"
#include "JobSystem.h"
#include "LocalMultiplayer.h"
#include "NetworkSession.h"
#include "Project.h"
#include "ResourceManager.h"
#include "RuntimeWorld.h"
#include "SaveService.h"
#include "Scene.h"
#include "SceneSerialization.h"
#include "SceneSession.h"
#include "Simulation.h"
#include "../third_party/nlohmann/json.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {
namespace fs = std::filesystem;
using Json = nlohmann::json;
unsigned checks = 0;
void Check(bool ok, const std::string& message) {
    ++checks;
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", message.c_str());
    std::fflush(stdout);
    if (!ok) throw std::runtime_error(message);
}

struct Content {
    Project project;
    Scene scene;
    AssetDatabase assets;
    JobSystem jobs{2};
    ResourceManager resources{nullptr, &assets, &jobs};
    explicit Content(const fs::path& root, bool changed = false, bool reuse = false, unsigned moving = 0) {
        if (reuse) {
            std::string error;
            Check(project.Load((root / "session.judasproj").string(), error), "child loads unchanged authored project: " + error);
            Check(LoadSceneFromFile(project.StartupScenePath(), scene, error), "child loads unchanged authored scene: " + error);
            assets.Scan(project.RootDir(), project.AssetsDir());
            return;
        }
        fs::create_directories(root / "Assets");
        fs::create_directories(root / "Scenes");
        fs::create_directories(root / "Saves");
        ProjectSettings settings;
        settings.name = "M99 native session fixture";

        settings.startupScene = "Scenes/session.judas";
        settings.saveIdentity = std::string(64, '9');
        settings.input.Add("network_custom", true);
        { std::ofstream file(root / "session.judasproj"); file << Project::SerializeToString(settings); }
        SceneObject floor;
        floor.id = 1;
        floor.name = "Support";
        floor.transform.position = {0, -.5f, 0};
        floor.body = SceneBodyComponent{};
        floor.body->halfExtents = {100, .5f, 100};
        scene.Objects().push_back(floor);
        SceneObject box;
        box.id = 2;
        box.name = "Ordinary physical body";
        box.transform.position = {0, 1, 0};
        box.body = SceneBodyComponent{};
        box.body->motion = SceneBodyMotion::Dynamic;
        box.body->mass = 2;
        box.render = SceneRenderComponent{};
        box.render->color = changed ? glm::vec3(.9f, .1f, .1f) : glm::vec3(.2f, .6f, .9f);
        scene.Objects().push_back(box);
        for (unsigned i = 0; i < moving; ++i) {
            SceneObject actor = box;
            actor.id = 10 + i;
            actor.name = "Moving replicated root " + std::to_string(i);
            actor.transform.position = {float(i % 8) * 3.f, 2.f, float(i / 8) * 3.f};
            scene.Objects().push_back(std::move(actor));
        }
        SceneObject motor;
        motor.id = 3;
        motor.name = "Ordinary CharacterMotor";
        motor.transform.position = {-3, .92f, 0};
        motor.characterMotor = CharacterMotorSettings{};
        scene.Objects().push_back(motor);
        SceneObject nested;
        nested.id = 4;
        nested.name = "Unsupported nested replication";
        nested.parent = 2;
        nested.transform.position = {0, 2, 0};
        nested.render = SceneRenderComponent{};
        scene.Objects().push_back(nested);
        SceneObject gravity;
        gravity.id = 5;
        gravity.name = "Authored uniform gravity region";
        gravity.gravity = SceneGravityComponent{};
        gravity.gravity->kind = SceneGravityKind::Uniform;
        gravity.gravity->regionShape = SceneRegionShape::Box;
        gravity.gravity->regionHalfExtents = {200, 200, 200};
        scene.Objects().push_back(gravity);
        scene.SetNextId(10 + moving);
        std::string error;
        Check(SaveSceneToFile(scene, (root / "Scenes/session.judas").string(), error),
              "fixture scene writes: " + error);
        const bool loaded = project.Load((root / "session.judasproj").string(), error);
        Check(loaded, "fixture project loads: " + error);
        assets.Scan(project.RootDir(), project.AssetsDir());
    }
};

struct Instance {
    RuntimeWorld world;

    InputSystem input;
    std::shared_ptr<SceneSession> control;
    explicit Instance(Content& content) {
        std::string error;
        control = std::make_shared<SceneSession>(content.project, content.project.StartupScenePath());

        world.SetSceneControl(control);
        Check(world.Build(content.scene, &content.resources, error,
                          &content.project.Settings().classification, &content.project.Settings().navigation),
              "independent native world builds: " + error);
        Check(world.IsBuilt() && input.SetMap(content.project.Settings().input, error),
              "ordinary script-owned session begins: " + error);
        Check(glm::distance(world.SampleEntityGravity(2, {0, 1, 0}), glm::vec3(0, -9.81f, 0)) < 1e-5f,
              "fixture supplies authored gravity instead of assuming a universal default");
    }
    ~Instance() { world.EndScripts();  world.Destroy(); }
    NetworkSession& Net() { return world.Network(); }
    void Fixed() {
        input.BeginFixedStep();
        StepAuthoritativeWorld(world, input, 1.f / 60);
    }
};

struct Driver {
    Content& content;
    Instance& host;
    std::vector<Instance*> clients;
    double now = 100;
    void Pump(unsigned count = 1, bool physical = true) {
        for (unsigned tick = 0; tick < count; ++tick) {
            now += 1. / 60;
            content.resources.Pump();
            for (auto* client : clients) client->world.PumpNetwork(now);
            host.world.PumpNetwork(now);
            if (physical) {
                host.Fixed();
                for (auto* client : clients) client->Fixed();
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }
    template<class Condition> bool Until(Condition condition, unsigned limit = 600) {
        for (unsigned i = 0; i < limit; ++i) {
            if (condition()) return true;
            Pump();
        }
        return condition();
    }
};

const NetworkSession::Entry* FindEntry(const std::vector<NetworkSession::Entry>& entries,
                                     const std::string& id) {
    for (const auto& entry : entries) if (entry.id == id) return &entry;
    return nullptr;
}

Json Vector(glm::vec3 value) { return Json::array({value.x, value.y, value.z}); }
double SteadySeconds() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
void WriteJson(const fs::path& path, const Json& value) {
    const auto temporary = path.string() + ".tmp";
    { std::ofstream file(temporary);file << value.dump(2) << '\n';if (!file) throw std::runtime_error("result write failed"); }
    fs::rename(temporary, path);
}

int ProcessHost(const fs::path& output, double seconds) {
    fs::create_directories(output);
    Content content(output / "project");
    Instance host(content);
    NetworkSession::Options options;
    options.address = "127.0.0.1";options.port = 0;options.maxPeers = 4;
    options.controls = {"move_x", "jump", "network_custom"};
    std::string error, boxId, motorId;
    Check(host.Net().Host(options, error), "independent-process host starts: " + error);
    using Clock = std::chrono::steady_clock;
    const auto start = Clock::now();auto previous = start;
    bool ready = false;
    std::map<std::string, bool> held, connected;
    unsigned hits = 0, joins = 0, leaves = 0;
    std::vector<double> stepMicros;
    Json trace = Json::array();
    double accumulator = 0;
    std::string motorOwner;
    while (std::chrono::duration<double>(Clock::now() - start).count() < seconds) {
        const auto current = Clock::now();
        const double now = std::chrono::duration<double>(current - start).count();
        accumulator += std::min(.25, std::chrono::duration<double>(current - previous).count());previous = current;
        content.resources.Pump();host.world.PumpNetwork(now);
        if (!ready && host.Net().Status() == "listening") {
            Check(host.Net().Replicate(2, "host", "{\"fixture\":true}", boxId, error) &&
                  host.Net().Replicate(3, "", "{\"fixture\":true}", motorId, error), "host registers real shared body and motor");
            WriteJson(output / "ready.json", {{"port", host.Net().Port()}, {"project", (output / "project").string()}});
            ready = true;
        }
        for (const auto& peer : host.Net().Peers()) if (peer.id != "host") {
            if (peer.connected && !connected[peer.id]) ++joins;
            if (!peer.connected && connected[peer.id]) ++leaves;
            connected[peer.id] = peer.connected;
            if (peer.connected && motorOwner.empty()) {
                motorOwner = peer.id;Check(host.Net().SetOwner(motorId, peer.id, error), "ordinary host assigns physical motor identity");
            }
        }
        unsigned fixed = 0;
        while (accumulator >= 1. / 60 && fixed++ < 8) {
            if (auto* motor = host.world.RuntimeCharacter(3)) {
                auto intent = host.Net().Input(motorOwner);
                motor->velocity = {intent.count("move_x") ? intent.at("move_x") * 2.f : 0, motor->velocity.y, 0};
            }
            for (const auto& peer : host.Net().Peers()) if (peer.connected && peer.id != "host") {
                const auto intent = host.Net().Input(peer.id);
                const bool action = intent.count("jump") && intent.at("jump") == 1;
                if (action && !held[peer.id]) {
                    const auto body = host.world.RuntimeBody(2);
                    host.world.Physics().ApplyImpulseAtPoint(body, {8, 0, 0}, host.world.Physics().GetTransform(body).position);
                    ++hits;
                }
                held[peer.id] = action;
            }
            const auto stepStart = Clock::now();host.Fixed();
            stepMicros.push_back(std::chrono::duration<double, std::micro>(Clock::now() - stepStart).count());
            const auto body = host.world.RuntimeBody(2);
            trace.push_back({{"time", SteadySeconds()},
                {"position", Vector(host.world.Physics().GetTransform(body).position)},
                {"velocity", Vector(host.world.Physics().GetLinearVelocity(body))},
                {"motor", Vector(host.world.RuntimeCharacter(3)->position)},
                {"motorVelocity", Vector(host.world.RuntimeCharacter(3)->result.velocity)}});
            accumulator -= 1. / 60;
        }
        if (fixed >= 8) accumulator = 0;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    const auto stats = host.Net().Stats();
    std::sort(stepMicros.begin(), stepMicros.end());
    const auto quantile = [&](double p) { return stepMicros.empty() ? 0 : stepMicros[size_t((stepMicros.size() - 1) * p)]; };
    WriteJson(output / "trace.json", trace);
    WriteJson(output / "result.json", {{"clock", "std::chrono::steady_clock seconds"},
        {"ready", ready}, {"hits", hits}, {"joins", joins}, {"leaves", leaves},
        {"box", Vector(host.world.Physics().GetTransform(host.world.RuntimeBody(2)).position)},
        {"motor", Vector(host.world.RuntimeCharacter(3)->position)}, {"steps", stepMicros.size()},
        {"fixedMedianUs", quantile(.5)}, {"fixedP95Us", quantile(.95)}, {"fixedWorstUs", quantile(1)},
        {"sentBytes", stats.transport.bytesSent}, {"receivedBytes", stats.transport.bytesReceived},
        {"snapshots", stats.snapshots}, {"rejected", stats.rejected}});
    Check(ready && hits >= 2 && joins >= 2, "independent clients exercised actual host gameplay and physics");
    return 0;
}

int ProcessClient(const fs::path& project, unsigned port, const fs::path& output, double seconds,
                  bool requireReconnect) {
    fs::create_directories(output);
    Content content(project, false, true);
    Instance client(content);
    NetworkSession::Options options;
    options.address = "127.0.0.1";options.port = port;options.name = requireReconnect ? "Impaired process" : "Direct process";
    std::string error;
    Check(client.Net().Join(options, error), "independent-process client starts: " + error);
    using Clock = std::chrono::steady_clock;
    const auto start = Clock::now();auto previous = start;
    double accumulator = 0, firstConnected = -1, retryAt = 0;
    bool connected = false;
    std::vector<std::string> identities;
    unsigned reconnects = 0, inputPublications = 0;
    Json trace = Json::array();
    Json gaps = Json::array();
    double gapStart = -1;
    while (std::chrono::duration<double>(Clock::now() - start).count() < seconds) {
        const auto current = Clock::now();
        const double now = std::chrono::duration<double>(current - start).count();
        accumulator += std::min(.25, std::chrono::duration<double>(current - previous).count());previous = current;
        content.resources.Pump();client.world.PumpNetwork(now);
        const bool live = client.Net().Status() == "connected";
        if (live && !connected) {
            if (firstConnected < 0) firstConnected = now;else ++reconnects;
            identities.push_back(client.Net().PeerId());
            if (gapStart >= 0) {
                const auto end = SteadySeconds();
                gaps.push_back({{"start", gapStart}, {"end", end}, {"seconds", end - gapStart}});
                gapStart = -1;
            }
        }
        if (!live && connected) gapStart = SteadySeconds();
        connected = live;
        if (live) {
            const auto age = now - firstConnected;
            if (!client.Net().SendInput({{"move_x", age > .25 && age < 1.25 ? .5f : 0.f},
                                          {"jump", age > .6 && age < .85 ? 1.f : 0.f},
                                          {"network_custom", .25f}}, error))
                throw std::runtime_error("child input publication: " + error);
            ++inputPublications;
        } else if (firstConnected >= 0 && client.Net().Status() == "disconnected" && now >= retryAt) {
            client.Net().Join(options, error);retryAt = now + .2;
        }
        unsigned fixed = 0;
        while (accumulator >= 1. / 60 && fixed++ < 8) {
            client.Fixed();accumulator -= 1. / 60;
            if (live) {
                SceneTransform pose;
                if (client.Net().Presentation(2, pose)) {
                    SceneTransform motorPose;
                    const bool hasMotor = client.Net().Presentation(3, motorPose);
                    trace.push_back({{"time", SteadySeconds()}, {"position", Vector(pose.position)},
                                     {"motor", hasMotor ? Vector(motorPose.position) : Json()},
                                     {"snapshotAge", client.Net().Stats().snapshotAge}});
                }
            }
        }
        if (fixed >= 8) accumulator = 0;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    const auto stats = client.Net().Stats();SceneTransform body, motor;
    const bool bodyReady = client.Net().Presentation(2, body), motorReady = client.Net().Presentation(3, motor);
    WriteJson(output / "result.json", {{"clock", "std::chrono::steady_clock seconds"},
        {"connectionGaps", gaps}, {"status", client.Net().Status()}, {"error", client.Net().Error()},
        {"identities", identities}, {"reconnects", reconnects}, {"boxReady", bodyReady}, {"motorReady", motorReady},
        {"box", Vector(body.position)}, {"motor", Vector(motor.position)}, {"sentBytes", stats.transport.bytesSent},
        {"receivedBytes", stats.transport.bytesReceived}, {"snapshots", stats.snapshots}, {"snapshotAge", stats.snapshotAge}});
    WriteJson(output / "trace.json", trace);
    Check(firstConnected >= 0 && bodyReady && motorReady && !identities.empty() && inputPublications > 0,
          "actual child sent independent controls and received physical endpoints");
    Check(!requireReconnect || (reconnects >= 1 && std::all_of(identities.begin(), identities.end(),
          [&](const std::string& id) { return id == identities.front(); })),
          "implicit reconnect retains reserved identity after a real connection failure");
    client.Net().Close();
    return 0;
}

// Drive the real client's presentation clock independently of socket scheduling.
// Only omit self-contained publications. Protocol 2 deltas require ordered TCP.
void PresentationHistoryTests(Instance& client, NetworkTransport& service, uint32_t peer, double& now) {
    auto& net = client.Net();
    std::string error;
    auto root = [](float x) {
        return Json{{"id", "box"}, {"entity", "2"}, {"owner", "host"}, {"state", nullptr},
                    {"p", {x, 1, 0}}, {"q", {0, 0, 0, 1}}, {"v", {0, 0, 0}}, {"w", {0, 0, 0}}};
    };
    auto send = [&](unsigned tick, Json row) {
        Json entries = Json::array();
        if (!row.is_null()) entries.push_back(std::move(row));
        Json frame = {{"t", "snapshot"}, {"tick", tick}, {"entries", entries}, {"peers", Json::array()}};
        Check(service.Send(peer, frame.dump(), false, error), "queue presentation tick " + std::to_string(tick));
    };
    auto advance = [&](double elapsed, unsigned accepted) {
        now += elapsed;
        // Retrying at the same timestamp makes a burst deterministic even if
        // the OS splits it across reads. Bound the wait for a missing frame.
        for (unsigned attempt = 0; attempt < 100; ++attempt) {
            service.Poll(now);
            client.world.PumpNetwork(now);
            if (net.Stats().snapshots >= accepted || net.Status() != "connected") break;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        Check(net.Status() == "connected" && net.Stats().snapshots == accepted && !net.Stats().rejected,
              "accepted publication count " + std::to_string(accepted) + ": " + net.Error());
    };
    SceneTransform pose;
    auto at = [&](float x) {
        return net.Presentation(2, pose) && std::abs(pose.position.x - x) < .001f;
    };

    send(1, root(0));
    advance(0, 1);
    send(2, root(10));
    advance(.2, 2);
    Check(at(5), "ordinary 100 ms presentation delay interpolates between fresh samples");
    advance(.5, 2);
    Check(at(10) && net.Stats().snapshotAge >= .5, "silence holds the last endpoint without extrapolation");

    // Omit tick 3. Deliver a late full tick and duplicate before a delta
    // that must still inherit tick 4's position, all in one receive burst.
    send(4, root(40));
    send(2, root(-20));
    send(4, root(-40));
    send(5, Json{{"id", "box"}});
    advance(0, 4);
    Check(at(40), "stalled presentation restarts at fresh state despite late and duplicate publications");
    send(6, root(50));
    send(7, root(60));
    advance(.2, 6);
    Check(at(50), "equal-time burst interpolates to the newest endpoint only");

    send(8, nullptr);
    advance(.01, 7);
    Check(!net.Presentation(2, pose), "absent authored root exposes no stale presentation");
    send(9, root(90));
    advance(.01, 8);
    Check(at(90), "rapid interest re-entry presents the current root immediately");
    send(10, root(100));
    advance(.25, 9);
    Check(at(96), "interpolation remains active at the inclusive 250 ms gap limit");
    send(11, root(110));
    advance(.251, 10);
    Check(at(110), "gap beyond the limit starts a new history");
}

void HandshakeDeadlineTests(Content& content) {
    // Independent framed TCP endpoint: it speaks valid pings but deliberately
    // withholds the session welcome. Socket activity must not renew the session
    // deadline. Synthetic monotonic time avoids a five-second test sleep.
    auto run = [&](bool delayedWelcome) {
        NetworkTransport service;
        NetworkTransport::Settings transportOptions;
        std::string error;
        Check(service.Listen("127.0.0.1", 0, transportOptions, error),
              "independent handshake-deadline TCP service listens: " + error);
        Instance client(content);
        NetworkSession::Options options;
        options.address = "127.0.0.1";
        options.port = service.BoundPort();
        Check(client.Net().Join(options, error), "deadline client begins a genuine connection: " + error);
        double now = 1000;
        uint32_t peer = 0;
        bool hello = false, controlsReceived = false;
        auto pump = [&](double step) {
            now += step;
            content.resources.Pump();
            service.Poll(now);
            for (const auto& event : service.Events()) {
                if (event.type == NetworkTransport::Event::Connected) peer = event.peer;
                if (event.type == NetworkTransport::Event::Message) {
                    const auto message = Json::parse(event.data);
                    if (message.value("t", "") == "hello") hello = true;
                    if (message.value("t", "") == "input" && message.contains("values")) {
                        const auto& values = message.at("values");
                        controlsReceived |= values.contains("network_custom") &&
                            values.at("network_custom").get<double>() == .5;
                    }
                }
            }
            if (peer) service.Send(peer, Json{{"t", "ping"}}.dump(), false, error);
            client.world.PumpNetwork(now);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        };
        for (unsigned i = 0; i < 600 && !hello; ++i) pump(.005);
        Check(hello && peer && client.Net().Status() == "connecting",
              "actual hello reaches independent service while client waits for welcome");
        const double observedHello = now;
        while (now - observedHello < 4.4) pump(.05);
        Check(client.Net().Status() == "connecting" && client.Net().Stats().transport.framesReceived >= 20,
              "repeated valid pings demonstrably arrive before the unchanged five-second handshake deadline");
        if (delayedWelcome) {
            Check(service.Send(peer, Json{{"t", "welcome"}, {"version", 2}, {"session", "deadline-positive"},
                    {"peer", "7"}, {"token", "deadline-token"},
                    {"controls", Json::array({"network_custom"})}}.dump(), false, error),
                  "independent service queues a genuine delayed but timely welcome");
            for (unsigned i = 0; i < 8 && client.Net().Status() != "connected"; ++i) pump(.01);
            Check(client.Net().Status() == "connected" && client.Net().PeerId() == "7",
                  "valid welcome before deadline completes the ordinary session contract");
            Check(client.Net().SendInput({{"network_custom", .5f}}, error),
                  "timely delayed handshake enables validated ordinary gameplay input: " + error);
            for (unsigned i = 0; i < 45; ++i) pump(.05);
            Check(client.Net().Status() == "connected" && controlsReceived,
                  "completed handshake survives its old deadline and delivers actual controls");
            PresentationHistoryTests(client, service, peer, now);
        } else {
            for (unsigned i = 0; i < 40 && client.Net().Status() != "disconnected"; ++i) pump(.05);
            Check(client.Net().Status() == "disconnected" &&
                  client.Net().Error().find("handshake") != std::string::npos && now - observedHello < 7,
                  "valid ping traffic cannot hold connecting open beyond the independent handshake deadline");
            Check(client.Net().PeerId().empty() && client.Net().Entries().empty(),
                  "expired handshake publishes no peer identity or partial authoritative state");
        }
        client.Net().Close();
        service.Stop();
    };
    run(false);
    run(true);
}
} // namespace

void RagdollSession(const fs::path& root) {
    Content content(root);
    const auto fixtures = fs::path(__FILE__).parent_path() / "fixtures/animation";
    for (const auto* file : {"bend_bar.glb", "bend_bar.glb.judasmeta"})
        fs::copy_file(fixtures / "Assets" / file, root / "Assets" / file);
    Scene authored;
    std::string error, id;
    Check(LoadSceneFromFile((fixtures / "ragdoll.judas").string(), authored, error), "load mapped rig");
    auto avatar = *authored.Find(10);
    avatar.scripts.clear();
    avatar.render->visible=false;
    content.scene.Objects().push_back(avatar);
    content.scene.SetNextId(11);
    Check(SaveSceneToFile(content.scene, content.project.StartupScenePath(), error), "write shared rig baseline");
    content.assets.Scan(content.project.RootDir(), content.project.AssetsDir());
    Instance host(content), first(content), second(content);
    content.resources.WaitForAll();
    NetworkSession::Options options;
    options.address = "127.0.0.1";
    options.port = 0;
    options.controls={"network_custom"};
    Driver driver{content, host, {&first, &second}};
    Check(host.Net().Host(options, error) &&
          driver.Until([&] { return host.Net().Status()=="listening"; }), "rig host listens");
    options.port = host.Net().Port();
    Check(host.Net().Replicate(10,"host",R"({"gear":"jacket"})",id,error) &&
          first.Net().Join(options,error) && second.Net().Join(options,error) &&
          driver.Until([&]{return first.Net().Entries().size()==1 && second.Net().Entries().size()==1;}),
          "both peers receive the living avatar");
    Check(first.world.SetRenderVisible(10,false,true) && first.world.RenderVisible(10),
          "an initially hidden mesh can be shown independently of entity relevance");
    Check(!first.world.EnterRagdoll(10,error), "replica cannot start local simulation");
    auto moved=avatar.transform;
    moved.position={6,3,2};
    Check(host.world.SetRuntimeTransform(10,moved), "move existing avatar away from spawn");
    driver.Pump(10);
    error.clear();
    const bool entered=host.world.EnterRagdoll(10,error);
    Check(entered, "host enters articulation: "+error);
    auto received=[&](Instance& client){
        const auto entries=client.Net().Entries();
        const auto* entry=FindEntry(entries,id);
        SceneTransform pose;
        return entry && entry->entity==10 && entry->state==R"({"gear":"jacket"})" &&
               client.Net().Presentation(10,pose) && pose.position.x>4 &&
               client.world.RagdollActive(10) && !client.world.RagdollBody(10,"Root");
    };
    Check(driver.Until([&]{return received(first)&&received(second);}), "same identity, gear and remote articulation");
    Check(!first.world.LeaveRagdoll(10,0,error) && !second.world.SetRagdollEnabled(10,false,error),
          "clients cannot clear or disable an authoritative articulation");
    driver.Pump(120);
    Instance late(content);
    driver.clients.push_back(&late);
    Check(late.Net().Join(options,error) && driver.Until([&]{return received(late);}),
          "late join reconstructs the current body without an activation event");
    // Freeze simulation and drain the last sent frame for a same-tick comparison.
    host.Net().AfterFixed(.1f);
    driver.Pump(60,false);
    const auto& expected=host.world.RuntimeAnimation(10)->finalPose.local;
    for(auto* client : driver.clients){
        const auto& actual=client->world.RuntimeAnimation(10)->finalPose.local;
        Check(!expected.empty() && actual.size()==expected.size(), "matching rig dimensions");
        for(size_t i=0;i<expected.size();++i)
            Check(glm::distance(actual[i].translation,expected[i].translation)<.0001f &&
                  glm::distance(actual[i].scale,expected[i].scale)<.0001f &&
                  std::abs(glm::dot(actual[i].rotation,expected[i].rotation))>.99999f,
                  "replica matches server joint");
    }
    Check(first.Net().SetInterest({100,100,100},2,error) &&
          driver.Until([&]{return !first.world.RagdollActive(10) && !first.world.RenderVisible(10);}),
          "interest exit clears the remote pose");
    Check(first.Net().SetInterest({0,0,0},1000,error) &&
          driver.Until([&]{return received(first) && first.world.RenderVisible(10);}),
          "interest reentry restores articulated visibility");
    // The fixture owns the inventory rule. Both requests arrive before arbitration.
    Check(first.Net().SendInput({{"network_custom",1}},error) &&
          second.Net().SendInput({{"network_custom",1}},error) &&
          driver.Until([&]{
              for(auto* client:{&first,&second}){
                  auto controls=host.Net().Input(client->Net().PeerId());
                  if(controls["network_custom"]!=1)return false;
              }
              return true;
          }),"host receives both jacket claims");
    std::string winner;
    unsigned transfers=0;
    for(auto* client:{&first,&second}){
        const auto entries=host.Net().Entries();
        const auto* entry=FindEntry(entries,id);
        if(!entry || entry->state!=R"({"gear":"jacket"})")continue;
        winner=client->Net().PeerId();
        if(host.Net().SetState(id,Json{{"jacketOwner",winner}}.dump(),error))++transfers;
    }
    Check(transfers==1&&driver.Until([&]{
        for(auto* client:driver.clients){
            const auto entries=client->Net().Entries();
            const auto* entry=FindEntry(entries,id);
            if(!entry||entry->state!=Json{{"jacketOwner",winner}}.dump())return false;
        }
        return true;
    }),"one jacket transfer and all three observers agree");
    late.Net().Close();
    driver.clients.pop_back();
    Check(!late.world.RagdollActive(10), "closing clears remote pose");
    Check(host.world.LeaveRagdoll(10,0,error) &&
          driver.Until([&]{return !first.world.RagdollActive(10)&&!second.world.RagdollActive(10);}),
          "return to animation clears articulation for both observers");
}

void RuntimeSpawnSession(const fs::path& root) {
    Content content(root);
    Scene prefab;
    SceneObject npc;
    npc.id=1;
    npc.name="Infected";
    npc.render=SceneRenderComponent{};
    npc.body=SceneBodyComponent{};
    npc.body->motion=SceneBodyMotion::Kinematic;
    prefab.Objects().push_back(npc);
    prefab.SetNextId(2);
    std::string error,id;
    AssetRecord asset;
    const auto path=(root/"Assets/infected.judasprefab").string();
    Check(SaveSceneToFile(prefab,path,error) && content.assets.Track(path,asset,error),"save infected prefab");
    content.assets.Scan(content.project.RootDir(),content.project.AssetsDir());
    Instance host(content), first(content), second(content), late(content), fresh(content);
    Driver driver{content,host,{&first,&second}};
    NetworkSession::Options options;
    options.address="127.0.0.1";
    options.port=0;
    options.maxPeers=5;
    Check(host.Net().Host(options,error)&&driver.Until([&]{return host.Net().Status()=="listening";}),"runtime listen");
    options.port=host.Net().Port();
    Check(first.Net().Join(options,error)&&second.Net().Join(options,error)&&
          driver.Until([&]{return first.Net().Stats().snapshots && second.Net().Stats().snapshots;}),"join empty world");
    SceneObject local;
    local.name="Client decoration";
    const auto decoration=first.world.CreateEntity(local,nullptr,&error);
    SceneTransform placement;
    placement.position={10,1,6};
    placement.scale={1,1.5f,1};
    auto rootId=host.world.SpawnPrefab(asset.id,placement,error);
    Check(rootId && rootId==decoration,"deliberately overlap host and client handles");
    Check(host.Net().Replicate(rootId,"host",R"({"kind":"infected"})",id,error),"publish infected");
    auto observed=[&](Instance& client)->EntityId{
        auto entries=client.Net().Entries();
        auto* entry=FindEntry(entries,id);
        if(!entry||entries.size()!=1||entry->state!=R"({"kind":"infected"})")return 0;
        auto handle=entry->entity;
        auto* def=client.world.RuntimeDefinition(handle);
        EntityPhysicalState pose;
        return def && def->transform.scale==placement.scale && client.world.RenderVisible(handle) &&
            client.world.RuntimeBody(handle).IsValid() && client.world.GetEntityState(handle,pose) &&
            glm::distance(pose.position,placement.position)<.001f ? handle : 0;
    };
    Check(driver.Until([&]{return observed(first)&&observed(second);}),"both see runtime infected");
    auto original=observed(first);
    Check(original!=decoration&&!first.Net().Forget(id,error),"client cannot unpublish");
    driver.clients.push_back(&late);
    Check(late.Net().Join(options,error)&&driver.Until([&]{return observed(late);}),"late infected");
    auto gone=[](Instance& client,EntityId handle){
        EntityPhysicalState pose;
        return client.Net().Entries().empty() && !client.world.RuntimeDefinition(handle) &&
               !client.world.RuntimeBody(handle).IsValid() && !client.world.GetEntityState(handle,pose);
    };
    auto leave=[&](EntityId handle){
        Check(first.Net().SetInterest({500,0,0},1,error)&&driver.Until([&]{return gone(first,handle);}),
              "interest exit removes body and handle");
    };
    leave(original);
    EntityPhysicalState moved;
    Check(host.world.GetEntityState(rootId,moved),"read infected");
    placement.position.x+=3;
    moved.position=placement.position;
    Check(host.world.SetEntityState(rootId,moved)&&first.Net().SetInterest({10,1,6},20,error)&&
          driver.Until([&]{return observed(first)&&observed(second)&&observed(late);}),"return at current pose");
    auto returned=observed(first), other=observed(second), observer=observed(late);
    Check(returned!=original&&!first.world.RuntimeDefinition(original),"stale handle stays dead");
    leave(returned);
    Check(host.world.DestroyEntity(rootId,&error)&&driver.Until([&]{return gone(second,other)&&gone(late,observer);}),
          "host destruction retires observers");
    Check(!host.Net().SetState(id,"{}",error)&&!host.Net().SetOwner(id,"host",error),"dead network id rejects updates");
    driver.clients.push_back(&fresh);
    auto before=first.Net().Stats().snapshots;
    Check(first.Net().SetInterest({10,1,6},20,error)&&fresh.Net().Join(options,error)&&
          driver.Until([&]{return fresh.Net().Stats().snapshots>=3&&first.Net().Stats().snapshots>=before+3;}),
          "fresh snapshots after destruction");
    Check(gone(first,returned)&&gone(second,other)&&gone(late,observer)&&fresh.Net().Entries().empty()&&
          first.world.RuntimeDefinition(decoration),"no resurrection or damage to local object");
    const auto retired=id;
    rootId=host.world.SpawnPrefab(asset.id,placement,error);
    Check(rootId&&host.Net().Replicate(rootId,"host",R"({"kind":"infected"})",id,error)&&
          retired!=id&&driver.Until([&]{return observed(first)&&observed(second);}),"replacement has fresh identity");
    auto replacement=observed(first);
    other=observed(second);
    first.Net().Close();
    Check(gone(first,replacement)&&host.Net().Forget(id,error)&&driver.Until([&]{return gone(second,other);})&&
          host.world.RuntimeDefinition(rootId),"close and forget release replicas without killing host object");
}

// Independent receiving process for test_dedicated_runtime_rig.py. Host-only
// gameplay stays gated by the dedicated launch flag in the shared script.
// A fully admitted wire peer still has no operator privileges.
int AttemptResume(unsigned port, const fs::path& trigger, const std::string& fingerprint) {
    NetworkTransport wire;
    std::string error;
    Check(wire.Connect("127.0.0.1", port, {}, error), "connect operator negative fixture");
    const auto start = std::chrono::steady_clock::now();
    bool welcomed = false, sent = false;
    for (;;) {
        const double now = std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count();
        if (now > 30) throw std::runtime_error("resume attempt timed out");
        wire.Poll(now);
        for (const auto& event : wire.Events()) {
            if (event.type == NetworkTransport::Event::Connected)
                Check(wire.Send(1, Json{{"t","hello"},{"version",2},{"content",fingerprint},
                                        {"name","Fixture"},{"token",""}}.dump(), false, error), "send valid hello");
            if (event.type == NetworkTransport::Event::Message &&
                Json::parse(event.data).value("t","") == "welcome") {
                welcomed = true;
                std::cout << "WIRE READY" << std::endl;
            }
            if (event.type == NetworkTransport::Event::Disconnected) {
                Check(sent, "host closed wire peer after resume attempt");
                return 0;
            }
        }
        if (welcomed && !sent && fs::exists(trigger)) {
            sent = wire.Send(1, Json{{"t","resume"}}.dump(), false, error);
            Check(sent, "attempt remote resume");
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(8));
    }
}

int RigObserver(const fs::path& file,unsigned port,const fs::path& signal,const std::string& mode) {
    const bool empty = mode == "empty";
    Project project;
    Scene scene;
    std::string error;
    Check(project.Load(file.string(),error)&&LoadSceneFromFile(project.StartupScenePath(),scene,error),"observer project");
    AssetDatabase assets;
    assets.Scan(project.RootDir(),project.AssetsDir());
    JobSystem jobs(2);
    ResourceManager resources(nullptr,&assets,&jobs);
    JudasCompiled::ModuleHost::Lease modules;
    if(!JudasCompiled::ModuleHost::Acquire(assets,modules,error))throw std::runtime_error(error);
    RuntimeWorld world;
    world.SetSceneControl(std::make_shared<SceneSession>(project,project.StartupScenePath()));
    world.ConfigureProject(project.Settings());
    InputSystem input;
    const bool built=world.Build(scene,&resources,error,&project.Settings().classification,&project.Settings().navigation);
    Check(built&&
          input.SetMap(project.Settings().input,error),"observer world "+error);
    if (mode == "resume") {
        std::string fingerprint;
        Check(ComputeSaveContentFingerprint(project, assets, world.SceneControl()->Scenes(), fingerprint, error),
              "compute fixture content identity");
        return AttemptResume(port, signal, fingerprint);
    }
    auto& net=world.Network();
    NetworkSession::Options options;
    options.address="127.0.0.1";
    options.port=port;
    options.controls={"interact"};
    Check(net.Join(options,error),"observer joins");
    std::string identity;
    EntityId handle=0;
    std::string firstPose;
    bool ready=false,requested=false;
    const auto start=std::chrono::steady_clock::now();
    for(;;){
        double now=std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count();
        if (mode == "retry" && !requested && net.Status() == "disconnected") {
            Check(net.PeerId().empty() && net.Stats().snapshots == 0, "disconnected before welcome");
            while (!fs::exists(signal)) {
                if (std::chrono::steady_clock::now()-start > std::chrono::seconds(60))
                    throw std::runtime_error("resume confirmation timed out");
                std::this_thread::sleep_for(std::chrono::milliseconds(8));
            }
            requested = true; // In retry mode this file triggers rejoin, never gameplay input.
            Check(net.Join(options,error), "same observer retries after resume");
        }
        if(now>60||net.Status()=="error"||net.Status()=="disconnected")
            throw std::runtime_error("rig observer "+net.Status()+" "+net.Error());
        resources.Pump();
        world.PumpNetwork(now);
        input.BeginFixedStep();
        StepAuthoritativeWorld(world,input,1.f/60);
        const auto entries=net.Entries();
        size_t count=0;
        for(const auto& d:world.ScriptObjects())if(d.id>=kRuntimeEntityIdBase&&d.animation)++count;
        if(entries.empty()){
            if(count)throw std::runtime_error("orphan rig");
            if((empty&&net.Stats().snapshots>=6)||handle){
                if(handle&&world.RuntimeDefinition(handle))throw std::runtime_error("stale actor");
                Check(net.Stats().rejected==0,"clean empty session");
                net.Close();
                return 0;
            }
        }else{
            const auto& e=entries.front();
            if(empty||entries.size()!=1||count!=1||(handle&&(identity!=e.id||handle!=e.entity)))
                throw std::runtime_error("unexpected or duplicate rig");
            identity=e.id;
            handle=e.entity;
            auto* a=world.RuntimeAnimation(handle);
            EntityPhysicalState state;
            if(!a||!a->asset||!a->external.empty()||a->playback.speed!=.625f||world.RagdollActive(handle)||
               !world.RenderVisible(handle)||!world.GetEntityState(handle,state)||
               glm::distance(state.position,glm::vec3(7,3,2))>.001f)
                throw std::runtime_error("missing living pose or incorrect transform");
            const auto& pose=a->finalPose.local;
            std::string sample;
            for(const auto& joint:pose)
                sample.append(reinterpret_cast<const char*>(&joint.rotation),sizeof(joint.rotation));
            if(firstPose.empty())firstPose=sample;
            if(!ready&&sample!=firstPose){
                std::cout<<"OBSERVED "<<identity<<" "<<e.state<<std::endl;
                ready=true;
            }
            if(ready&&!requested&&fs::exists(signal)){
                Check(net.SendInput({{"interact",1}},error),"request despawn");
                requested=true;
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(8));
    }
}

void AnimatedCrowd(const fs::path& root) {
    Content content(root);
    const auto fixtures=fs::path(__FILE__).parent_path()/"fixtures/animation";
    for(auto file:{"bend_bar.glb","bend_bar.glb.judasmeta"})
        fs::copy_file(fixtures/"Assets"/file,root/"Assets"/file);
    Scene source,prefab;
    std::string error,control;
    Check(LoadSceneFromFile((fixtures/"ragdoll.judas").string(),source,error),"crowd rig");
    auto actor=*source.Find(10);
    actor.scripts.clear();
    prefab.Objects().push_back(actor);
    prefab.SetNextId(11);
    AssetRecord asset;
    auto path=(root/"Assets/infected.judasprefab").string();
    Check(SaveSceneToFile(prefab,path,error)&&content.assets.Track(path,asset,error),"crowd prefab");
    content.assets.Scan(content.project.RootDir(),content.project.AssetsDir());
    Instance host(content),first(content),second(content),late(content);
    Driver driver{content,host,{&first,&second}};
    NetworkSession::Options options;
    options.port=0;
    options.address="127.0.0.1";
    Check(host.Net().Host(options,error)&&driver.Until([&]{return host.Net().Status()=="listening";}),"crowd host");
    options.port=host.Net().Port();
    Check(host.Net().Replicate(2,"host","0",control,error)&&first.Net().Join(options,error)&&
          second.Net().Join(options,error),"crowd clients");
    std::map<std::string,EntityId> actors;
    auto visible=[&](Instance& client){
        auto entries=client.Net().Entries();
        if(entries.size()!=actors.size()+1)return false;
        for(auto& [id,rootId]:actors){
            auto* e=FindEntry(entries,id);
            if(!e||!client.world.RenderVisible(e->entity))return false;
            auto* a=client.world.RuntimeAnimation(e->entity);
            if(!a||!a->asset||a->finalPose.local.empty()||!a->external.empty()||
               a->playback.clip!="Wave"||a->playback.speed!=.625f)return false;
        }
        return true;
    };
    for(unsigned target:{5,10,20}){
        while(actors.size()<target){
            SceneTransform t;
            t.position={float(actors.size()*2),3,0};
            auto handle=host.world.SpawnPrefab(asset.id,t,error);
            std::string key;
            Check(handle&&host.Net().Replicate(handle,"host",Json(std::string(800,'x')).dump(),key,error),"crowd spawn");
            actors[key]=handle;
        }
        content.resources.WaitForAll();
        for(auto& [key,h]:actors)host.world.RuntimeAnimation(h)->playback.speed=.625f;
        Check(driver.Until([&]{return visible(first)&&visible(second);}),"both reconstruct all living rigs");
        driver.Pump(30);
        auto rotations=[&](Instance& client){
            std::map<std::string,glm::quat> values;
            for(auto& e:client.Net().Entries())if(actors.count(e.id))
                values[e.id]=client.world.RuntimeAnimation(e.entity)->finalPose.local.at(1).rotation;
            return values;
        };
        std::map<Instance*,NetworkSession::Statistics> before;
        std::map<Instance*,std::map<std::string,glm::quat>> initial;
        std::map<Instance*,std::set<std::string>> moving;
        for(auto* client:driver.clients){
            before[client]=client->Net().Stats();
            initial[client]=rotations(*client);
        }
        auto sent=host.Net().Stats();
        auto begin=std::chrono::steady_clock::now();
        for(unsigned tick=1;tick<=180;++tick){
            for(auto& [id,h]:actors){
                EntityPhysicalState pose;
                if(!host.world.GetEntityState(h,pose))throw std::runtime_error("crowd pose");
                pose.position.z=.01f*tick;
                if(!host.world.SetEntityState(h,pose))throw std::runtime_error("crowd movement");
            }
            host.Net().SetState(control,std::to_string(tick),error);
            driver.Pump();
            for(auto* client:driver.clients)for(auto& [id,q]:rotations(*client))
                if(std::abs(glm::dot(q,initial[client].at(id)))<.99999f)moving[client].insert(id);
            std::this_thread::sleep_until(begin+std::chrono::microseconds(tick*1000000ull/60));
        }
        double seconds=std::chrono::duration<double>(std::chrono::steady_clock::now()-begin).count();
        auto attempts=host.Net().Stats().snapshots-sent.snapshots;
        for(auto* client:driver.clients){
            auto stats=client->Net().Stats();
            auto accepted=stats.snapshots-before[client].snapshots;
            auto bytes=stats.transport.bytesReceived-before[client].transport.bytesReceived;
            auto entries=client->Net().Entries();
            auto* other=FindEntry(entries,control);
            std::cout<<"CROWD actors="<<target<<" peer="<<client->Net().PeerId()<<" animated="<<moving[client].size()
                     <<" ticksPerSec="<<180/seconds<<" attempted="<<attempts<<" accepted="<<accepted
                     <<" Hz="<<accepted/seconds<<" bytes="<<bytes<<" rejected="<<stats.rejected
                     <<" dropped="<<host.Net().Stats().transport.dropped<<std::endl;
            Check(visible(*client)&&moving[client].size()==target&&accepted>=58&&accepted+1>=attempts&&
                  !stats.rejected&&!host.Net().Stats().rejected&&other&&std::stoi(other->state)>=174,
                  "crowd pose changes and independent gameplay delivery");
        }
    }
    driver.clients.push_back(&late);
    Check(late.Net().Join(options,error)&&driver.Until([&]{return visible(late);}),"late crowd baseline");
    // Force every actor onto the non-reconstructible path. The pose
    // allowance must rotate while unrelated authoritative state progresses.
    const auto start=first.Net().Stats().snapshots;
    for(int tick=1;tick<=240;++tick){
        for(auto& [id,h]:actors){
            auto pose=host.world.RuntimeAnimation(h)->asset->skeleton.rest;
            pose.local[1].rotation=glm::angleAxis(.01f*tick,glm::vec3(0,1,0));
            if(!host.world.SetFinalPose(h,pose,error))throw std::runtime_error(error);
        }
        host.Net().SetState(control,std::to_string(tick),error);
        driver.Pump();
    }
    for(auto* client:driver.clients){
        auto entries=client->Net().Entries();
        auto* other=FindEntry(entries,control);
        size_t recent=0;
        for(auto& entry:entries)if(actors.count(entry.id)){
            auto* a=client->world.RuntimeAnimation(entry.entity);
            if(a&&a->external.count("networkAnimation")&&a->finalPose.local[1].rotation.y>.8f)++recent;
        }
        Check(other&&std::stoi(other->state)>=234&&recent==actors.size(),"pose rotation preserves gameplay delivery");
    }
    Check(first.Net().Stats().snapshots-start>=78,"full pose load retains root cadence");
    for(auto& [id,h]:actors)host.world.DestroyEntity(h,&error);
    actors.clear();
    Check(driver.Until([&]{return visible(first)&&visible(second)&&visible(late);}),"crowd despawn leaves control");
}

Json Latencies(std::vector<double> values) {
    std::sort(values.begin(), values.end());
    auto at = [&](double fraction) { return values.empty() ? 0. : values[size_t((values.size() - 1) * fraction)]; };
    return {{"count", values.size()}, {"p50Us", at(.50)}, {"p95Us", at(.95)},
            {"p99Us", at(.99)}, {"maxUs", at(1)}};
}

void ScaleProfile(const fs::path& root, unsigned count) {
    Check(count == 4 || count == 8 || count == 16 || count == 20 || count == 24,
          "profile uses a declared client count");
    Content content(root / "project", false, false, 24);
    Instance host(content);
    Driver driver{content, host, {}};
    NetworkSession::Options options;
    options.address = "127.0.0.1";
    options.port = 0;
    options.maxPeers = count;
    options.snapshotHz = 20;
    options.controls = {"move_x"};
    std::string error;
    const bool started = host.Net().Host(options, error);
    Check(started && driver.Until([&] { return host.Net().Status() == "listening"; }),
          "profile host listens with content identity: " + error);
    std::vector<std::string> ids;
    for (unsigned i = 0; i < 24; ++i) {
        std::string id;
        Check(host.Net().Replicate(10 + i, "host", "{\"kind\":\"moving\"}", id, error),
              "profile registers authored moving root");
        ids.push_back(id);
    }
    options.port = host.Net().Port();
    std::vector<std::unique_ptr<Instance>> clients;
    for (unsigned i = 0; i < count; ++i) {
        clients.push_back(std::make_unique<Instance>(content));
        driver.clients.push_back(clients.back().get());
        options.name = "profile client " + std::to_string(i);
        Check(clients.back()->Net().Join(options, error), "profile client begins content-checked join");
    }
    auto allVisible = [&] {
        return std::all_of(clients.begin(), clients.end(), [&](const auto& client) {
            return client->Net().Status() == "connected" && client->Net().Entries().size() == ids.size();
        });
    };
    Check(driver.Until(allVisible, 1200), "profile clients join and receive all moving roots");

    using Clock = std::chrono::steady_clock;
    auto next = Clock::now();
    unsigned tick = 0;
    auto step = [&](int paused, std::vector<double>* update, std::vector<double>* snapshots) {
        driver.now += 1. / 60;
        content.resources.Pump();
        for (unsigned i = 0; i < count; ++i)
            if (int(i) != paused) clients[i]->world.PumpNetwork(driver.now);
        auto begun = Clock::now();
        host.world.PumpNetwork(driver.now);
        if (update) update->push_back(std::chrono::duration<double, std::micro>(Clock::now() - begun).count());
        ++tick;
        for (unsigned i = 0; i < 24; ++i) {
            EntityPhysicalState pose;
            if (!host.world.GetEntityState(10 + i, pose)) throw std::runtime_error("missing profile body");
            pose.position.x += .002f;
            if (!host.world.SetEntityState(10 + i, pose)) throw std::runtime_error("profile pose update failed");
        }
        if (!host.Net().SetState(ids.front(), std::to_string(tick), error)) throw std::runtime_error(error);
        const auto before = host.Net().Stats().snapshots;
        begun = Clock::now();
        host.Net().AfterFixed(1.f / 60);
        if (snapshots && host.Net().Stats().snapshots != before)
            snapshots->push_back(std::chrono::duration<double, std::micro>(Clock::now() - begun).count());
        next += std::chrono::microseconds(16667);
        std::this_thread::sleep_until(next);
    };
    Json phases = Json::object();
    auto current = [&](Instance& client) {
        const auto entries = client.Net().Entries();
        const auto* entry = FindEntry(entries, ids.front());
        EntityPhysicalState authoritative;
        SceneTransform presented;
        return entries.size() == 24 && entry && std::stoi(entry->state) >= int(tick) - 8 &&
               host.world.GetEntityState(10, authoritative) &&
               client.Net().Presentation(10, presented) &&
               glm::distance(authoritative.position, presented.position) < .1f;
    };
    auto phase = [&](const std::string& label, unsigned ticks, int paused = -1) {
        std::vector<double> update, snapshots;
        std::vector<NetworkSession::Statistics> before;
        for (const auto& client : clients) before.push_back(client->Net().Stats());
        const auto hostBefore = host.Net().Stats();
        const auto started = Clock::now();
        for (unsigned i = 0; i < ticks; ++i) step(paused, &update, &snapshots);
        const auto seconds = std::chrono::duration<double>(Clock::now() - started).count();
        const auto hostAfter = host.Net().Stats();
        Json rows = Json::array();
        for (unsigned i = 0; i < count; ++i) {
            const auto after = clients[i]->Net().Stats();
            rows.push_back({{"index", i}, {"status", clients[i]->Net().Status()},
                            {"snapshots", after.snapshots - before[i].snapshots},
                            {"bytesReceived", after.transport.bytesReceived - before[i].transport.bytesReceived},
                            {"entries", clients[i]->Net().Entries().size()}});
        }
        Json result = {{"simulatedSeconds", double(ticks) / 60}, {"wallSeconds", seconds},
                       {"hostNetworkPump", Latencies(update)},
                       {"hostSnapshot", Latencies(snapshots)},
                       {"hostSnapshots", hostAfter.snapshots - hostBefore.snapshots},
                       {"hostBytesSent", hostAfter.transport.bytesSent - hostBefore.transport.bytesSent},
                       {"hostBackpressure", hostAfter.transport.backpressure - hostBefore.transport.backpressure},
                       {"hostDropped", hostAfter.transport.dropped - hostBefore.transport.dropped},
                       {"hostRejected", hostAfter.rejected - hostBefore.rejected}, {"clients", rows}};
        phases[label] = result;
        // Retain sample order for hitch analysis without flooding the console.
        phases[label]["hostNetworkPump"]["samplesUs"] = std::move(update);
        phases[label]["hostSnapshot"]["samplesUs"] = std::move(snapshots);
        std::printf("PROFILE clients=%u phase=%s %s\n", count, label.c_str(), result.dump().c_str());
        return result;
    };
    phase("warmup", 60);
    const auto steady = phase("steady", 180);
    Check(std::all_of(clients.begin(), clients.end(), [&](const auto& client) { return current(*client); }),
          "all clients present fresh moving pose and game state at steady cadence");
    Check(clients.front()->Net().SetInterest({10000, 0, 0}, 1, error), "profile peer exits interest");
    phase("interestOut", 30);
    Check(clients.front()->Net().Entries().empty(), "interest exit removes all moving roots");
    Check(clients.front()->Net().SetInterest({0, 0, 0}, 1000, error), "profile peer restores interest");
    phase("interestReturn", 30);
    Check(current(*clients.front()), "interest re-entry restores fresh moving baseline");
    const auto slow = phase("slowPeer", 300, int(count - 1));
    Check(host.Net().Peers().size() == count + 1 && clients.back()->Net().Status() == "connected",
          "slow peer remains reserved during five-second receive pause");
    for (unsigned i = 0; i + 1 < count; ++i) {
        const double fastRate = double(slow["clients"][i]["snapshots"].get<uint64_t>()) / 5.;
        const double steadyRate = double(steady["clients"][i]["snapshots"].get<uint64_t>()) / 3.;
        Check(fastRate >= .9 * steadyRate && current(*clients[i]),
              "slow peer does not starve another client's snapshots or moving state");
    }
    phase("slowRecovery", 360);
    Check(current(*clients.back()), "slow peer catches up to fresh moving pose and state");
    const auto oldId = clients.back()->Net().PeerId();
    phase("idleTimeout", 660, int(count - 1));
    step(-1, nullptr, nullptr);
    bool absent = false;
    for (const auto& peer : host.Net().Peers()) if (peer.id == oldId) absent = !peer.connected;
    Check(absent && clients.back()->Net().Status() == "disconnected",
          "receive-idle timeout disconnects only stalled peer");
    Check(clients.back()->Net().Join(options, error), "stalled peer begins token reconnect");
    for (unsigned i = 0; i < 600 && (clients.back()->Net().Status() != "connected" ||
                                      clients.back()->Net().Entries().size() != 24); ++i)
        step(-1, nullptr, nullptr);
    Check(clients.back()->Net().Status() == "connected" &&
          clients.back()->Net().PeerId() == oldId && current(*clients.back()),
          "stalled peer reconnects at reserved capacity with fresh baseline");
    if (count == 24) {
        Instance excess(content);
        driver.clients.push_back(&excess);
        options.name = "excess client";
        Check(excess.Net().Join(options, error) &&
              driver.Until([&] { return excess.Net().Status() == "disconnected"; }),
              "twenty-fifth remote is refused at configured capacity");
        Check(host.Net().Peers().size() == 25 && allVisible(),
              "capacity refusal leaves all twenty-four established peers intact");
        driver.clients.pop_back();
    }
    WriteJson(root / "profile.json", {{"clients", count}, {"actors", 24},
                                     {"build", Json::parse(BuildIdentityJson())},
                                     {"phases", phases}});
}

void SixteenPeerSession(const fs::path& root) {
    Content content(root / "project");
    Instance host(content);
    std::string error, boxId;
    for (int i = 0; i < 8; ++i) {
        auto* local = host.world.Players().Create("host local " + std::to_string(i), content.project.Settings().input, error);
        Check(local != nullptr, "host retains an ordinary local input player: " + error);
    }
    NetworkSession::Options options;
    options.address = "127.0.0.1";
    options.port = 0;
    options.maxPeers = 16;
    options.controls = {"move_x"};
    Check(host.Net().Host(options, error), "opt-in sixteen-peer host starts: " + error);
    Driver driver{content, host, {}};
    Check(driver.Until([&] { return host.Net().Status() == "listening"; }), "sixteen-peer listener passes content identity");
    Check(host.Net().Replicate(2, "host", "{\"scale\":16}", boxId, error), "host registers physical baseline");
    options.port = host.Net().Port();
    std::vector<std::unique_ptr<Instance>> clients;
    for (int i = 0; i < 16; ++i) {
        clients.push_back(std::make_unique<Instance>(content));
        driver.clients.push_back(clients.back().get());
        options.name = "client " + std::to_string(i);
        Check(clients.back()->Net().Join(options, error), "client starts content-checked join: " + error);
    }
    auto allConnected = [&] {
        return std::all_of(clients.begin(), clients.end(), [](const auto& client) {
            return client->Net().Status() == "connected";
        });
    };
    Check(driver.Until(allConnected, 1200), "sixteen TCP clients finish content-checked session joins");
    Check(driver.Until([&] {
        return std::all_of(clients.begin(), clients.end(), [&](const auto& client) {
            const auto entries = client->Net().Entries();
            const auto* entry = FindEntry(entries, boxId);
            SceneTransform presentation;
            return client->Net().Peers().size() == 17 && entry &&
                   entry->state == "{\"scale\":16}" && client->Net().Presentation(2, presentation);
        });
    }, 1200), "all sixteen clients receive complete roster and physical baseline");
    std::set<std::string> ids;
    for (const auto& client : clients) ids.insert(client->Net().PeerId());
    Check(ids.size() == 16 && host.Net().Peers().size() == 17 && host.world.Players().All().size() == 24,
          "sixteen distinct remote identities coexist with eight ordinary local players");
    auto& last = *clients.back();
    Check(last.Net().SendInput({{"move_x", .75f}}, error) &&
          driver.Until([&] { auto values = host.Net().Input(last.Net().PeerId());
              return values.count("move_x") && values.at("move_x") == .75f; }),
          "late peer reaches its own authoritative input route");
    Check(host.Net().Input(clients.front()->Net().PeerId()).empty(), "late peer input cannot leak to early peer");
    Check(last.Net().SetInterest({1000, 0, 0}, 1, error) &&
          driver.Until([&] { return !FindEntry(last.Net().Entries(), boxId); }),
          "late peer exits interest while fifteen other clients remain connected");
    Check(last.Net().SetInterest({0, 0, 0}, 100, error) &&
          driver.Until([&] { return FindEntry(last.Net().Entries(), boxId); }),
          "late peer re-enters with a complete physical baseline");
    const auto priorId = last.Net().PeerId();
    // Pause only this client's network pump. The server's receive-idle deadline
    // closes the socket while the other fifteen clients continue to exchange data.
    driver.clients.pop_back();
    driver.Pump(660);
    driver.clients.push_back(&last);
    Check(driver.Until([&] {
        for (const auto& peer : host.Net().Peers()) if (peer.id == priorId) return !peer.connected;
        return false;
    }) && driver.Until([&] { return last.Net().Status() == "disconnected"; }),
          "host idles out one peer while retaining its reconnect reservation");
    Check(host.Net().Input(priorId).empty(), "leave neutralizes held authoritative input");
    options.name = "reconnecting client";
    Check(last.Net().Join(options, error) &&
          driver.Until([&] { return last.Net().Status() == "connected"; }, 1200),
          "late peer reconnects at full reserved capacity");
    Check(last.Net().PeerId() == priorId &&
          driver.Until([&] {
              const auto entries = last.Net().Entries();
              const auto* entry = FindEntry(entries, boxId);
              SceneTransform presentation;
              return entry && entry->state == "{\"scale\":16}" &&
                     last.Net().Presentation(2, presentation) && last.Net().Peers().size() == 17;
          }),
          "reconnect retains identity and receives a fresh baseline and full roster");
    Check(host.Net().Stats().transport.backpressure == 0 && host.Net().Stats().transport.rejected == 0,
          "sixteen-client fixture stays within transport queues and admission bounds");
    Instance excess(content);
    driver.clients.push_back(&excess);
    options.name = "excess client";
    Check(excess.Net().Join(options, error) &&
          driver.Until([&] { return excess.Net().Status() == "disconnected"; }),
          "seventeenth remote identity is refused at the configured transport capacity");
    Check(host.Net().Peers().size() == 17 && allConnected(),
          "capacity refusal leaves sixteen established session peers unchanged");
    for (auto& client : clients) client->Net().Close();
    excess.Net().Close();
    host.Net().Close();
    Check(host.world.Players().All().size() == 8, "closing session releases sixteen remotes and retains eight local players");
}

int main(int argc, char** argv) {
    if(argc==6&&std::string(argv[1])=="--rig-observer")return RigObserver(argv[2],std::stoul(argv[3]),argv[4],argv[5]);
    try {
        if (argc == 4 && std::string(argv[1]) == "--profile-scale") {
            const fs::path root = fs::absolute(argv[3]);
            Check(!fs::exists(root), "fresh scale profile directory");
            const std::string peers = argv[2];
            ScaleProfile(root, peers == "4" ? 4 : peers == "8" ? 8 : peers == "16" ? 16 :
                               peers == "20" ? 20 : peers == "24" ? 24 : 0);
            std::printf("CHECKS %u failures 0\n", checks);
            return 0;
        }
        if (argc == 3 && std::string(argv[1]) == "--scale16") {
            const fs::path root = fs::absolute(argv[2]);
            Check(!fs::exists(root), "fresh sixteen-peer evidence directory");
            SixteenPeerSession(root);
            std::printf("CHECKS %u failures 0\n", checks);
            return 0;
        }
        if (argc == 4 && std::string(argv[1]) == "--process-host")
            return ProcessHost(fs::absolute(argv[2]), std::stod(argv[3]));
        if (argc == 7 && std::string(argv[1]) == "--process-client")
            return ProcessClient(fs::absolute(argv[2]), unsigned(std::stoul(argv[3])),
                                 fs::absolute(argv[4]), std::stod(argv[5]), std::string(argv[6]) == "reconnect");
        const fs::path root = fs::absolute(argc > 1 ? argv[1] : ".cache/m99/session-native");
        Check(!fs::exists(root), "fresh evidence directory preserves previous failures");
        RagdollSession(root / "rig");
        RuntimeSpawnSession(root / "runtime");
        AnimatedCrowd(root / "crowd");
        Content content(root / "current");
        HandshakeDeadlineTests(content);
        Instance host(content), client(content), other(content);
        std::string error, boxId, motorId;
        auto& server = host.Net();
        auto& remote = client.Net();
        Check(!server.Active() && !server.Client() && !host.control->networkActive,
              "optional networking starts inactive with no scene gate");
        NetworkSession::Options options;
        options.address = "127.0.0.1";
        options.port = 0;
        options.controls = {"move_x", "jump", "network_custom"};
        Check(options.maxPeers == 4, "remote sessions remain four peers unless explicitly configured");
        auto excessive = options;
        excessive.maxPeers = 25;
        Check(!server.Host(excessive, error) && !server.Active() && !host.control->networkActive,
              "over-capacity host request leaves the game offline");
        Check(server.Host(options, error), "host begins asynchronous content validation: " + error);
        Driver driver{content, host, {&client, &other}};
        Check(driver.Until([&] { return server.Status() == "listening"; }),
              "actual listening socket appears after content validation: " + server.Error());
        Check(server.Port() != 0 && server.Active() && !server.Client(),
              "host publishes actual bound port and authoritative role");
        options.port = server.Port();
        options.name = "Independent client";
        EntityPhysicalState originalClientBody;
        Check(client.world.GetEntityState(2, originalClientBody), "capture real offline endpoint before joining");
        const auto originalClientAbsolute = client.world.Settings().worldOrigin + glm::dvec3(originalClientBody.position);
        Check(remote.Join(options, error) && other.Net().Join(options, error),
              "two separate client worlds begin real TCP joins: " + error);
        const double replicaTime=client.world.SimulationTimeSeconds();
        const auto replicaPosition=client.world.Physics().GetTransform(client.world.RuntimeBody(2)).position;
        client.Fixed();
        Check(client.world.SimulationTimeSeconds()>replicaTime&&
              client.world.Physics().GetTransform(client.world.RuntimeBody(2)).position==replicaPosition,
              "replica fixed callbacks advance local script time without duplicating physical integration");
        Check(driver.Until([&] { return remote.Status() == "connected" && other.Net().Status() == "connected"; }),
              "content-matched clients complete protocol handshake");
        Check(!remote.PeerId().empty() && remote.PeerId() != other.Net().PeerId() &&
              remote.PeerId() != server.PeerId(), "peer identities are distinct from host and each other");
        Check(server.Replicate(2, server.PeerId(), "{\"charge\":7}", boxId, error),
              "host opts ordinary body into replication: " + error);
        Check(server.Replicate(3, remote.PeerId(), "{\"ready\":true}", motorId, error),
              "host explicitly assigns motor ownership to one connection: " + error);
        std::string rejectedId;
        Check(!remote.Replicate(2, remote.PeerId(), "{}", rejectedId, error) &&
              !remote.SetOwner(boxId, remote.PeerId(), error) &&
              !remote.SetState(boxId, "{\"charge\":999}", error),
              "client cannot publish authoritative registration, ownership or replicated game state");
        Check(!server.Replicate(4, server.PeerId(), "{}", rejectedId, error) &&
              error.find("entity 4") != std::string::npos && error.find("parented") != std::string::npos,
              "unsupported hierarchy replication is rejected explicitly");
        Check(driver.Until([&] { return remote.Entries().size() == 2 && other.Net().Entries().size() == 2; }),
              "both independent clients receive server registrations");
        const auto before = host.world.Physics().GetTransform(host.world.RuntimeBody(2)).position;
        host.world.Physics().ApplyImpulseAtPoint(host.world.RuntimeBody(2), {8, 0, 0}, before);
        driver.Pump(240);
        const auto actual = host.world.Physics().GetTransform(host.world.RuntimeBody(2)).position;
        std::printf("PHYSICAL_ENDPOINT before=%.9g,%.9g,%.9g after=%.9g,%.9g,%.9g\n",
                    before.x, before.y, before.z, actual.x, actual.y, actual.z);
        SceneTransform presented;
        Check(actual.x > before.x + .5f && actual.y > .4f && actual.y < .7f,
              "real host rigid-body impulse/contact advances physical endpoint without client simulation");
        Check(remote.Presentation(2, presented) && glm::distance(presented.position, actual) < .1f,
              "client buffered presentation converges to actual resolved host physical endpoint");
        const auto definitions = remote.Entries();
        const auto* replicated = FindEntry(definitions, boxId);
        Check(replicated && replicated->state == "{\"charge\":7}",
              "client receives independently authored game state unchanged");
        Check(remote.SendInput({{"move_x", 1}, {"jump", 0}, {"network_custom", .25f}}, error),
              "client submits whitelisted bounded intent: " + error);
        Check(driver.Until([&] { auto values = server.Input(remote.PeerId());
              return values.count("move_x") && values.at("move_x") == 1; }),
              "server attributes validated intent to actual sender identity");
        std::uint64_t remotePlayer = 0;
        for (const auto& peer : server.Peers()) if (peer.id == remote.PeerId()) remotePlayer = peer.player;
        auto* mappedPlayer = host.world.PlayersIfLoaded() ? host.world.PlayersIfLoaded()->Find(remotePlayer) : nullptr;
        Check(mappedPlayer && mappedPlayer->input.Map().Find("network_custom") &&
              std::abs(mappedPlayer->input.Axis("network_custom") - .25f) < 1e-6f,
              "actual project input map and custom axis reach distinct authoritative player routing");
        Check(server.Input(other.Net().PeerId()).empty(), "other peer cannot inherit a different player's held input");
        const auto unchanged = server.Input(remote.PeerId());
        Check(!remote.SendInput({{"unregistered", 1}}, error) &&
              !remote.SendInput({{"move_x", 2}}, error) &&
              !remote.SendInput({{"move_x", std::numeric_limits<float>::quiet_NaN()}}, error),
              "unknown, out-of-range and nonfinite local input rejected before wire submission");
        driver.Pump(2);
        Check(server.Input(remote.PeerId()) == unchanged, "invalid input cannot partially replace held authoritative state");
        mappedPlayer->input.BeginFixedStep();
        Check(remote.SendInput({{"move_x", 1}, {"jump", 1}, {"network_custom", .25f}}, error) &&
              remote.SendInput({{"move_x", 1}, {"jump", 0}, {"network_custom", .25f}}, error),
              "short press and release queue before any transport pump");
        driver.Pump(6, false);
        mappedPlayer->input.BeginFixedStep();
        auto pulse = mappedPlayer->input.FixedAction("jump");
        Check(pulse.pressed && pulse.released && !pulse.held,
              "real wire delivery preserves both action edges within one authoritative observation");
        mappedPlayer->input.BeginFixedStep();
        pulse = mappedPlayer->input.FixedAction("jump");
        Check(!pulse.pressed && !pulse.released && !pulse.held, "short remote action is not replayed next fixed observation");
        auto* motor = host.world.RuntimeCharacter(3);
        const auto motorStart = motor->position;
        for (unsigned i = 0; i < 60; ++i) {
            const auto values = server.Input(remote.PeerId());
            motor->velocity = {values.count("move_x") ? values.at("move_x") * 2.f : 0, motor->velocity.y, 0};
            driver.Pump();
        }
        Check(motor->position.x > motorStart.x + 1.5f && motor->result.supported,
              "ordinary CharacterMotor resolves actual server motion from delivered control intent");
        Check(!host.control->Reload(error) && !host.control->Pending(),
              "online scene replacement rejected before queue mutation");
        auto* saves = host.control->Saves(content.resources);
        Check(!saves->Request("save", "online", "Online", "{}", error) &&
              !saves->Request("load", "online", "Online", "{}", error) && !saves->Busy(),
              "online cold save/load rejected without a partial service transaction");
        Check(server.SetOwner(motorId, other.Net().PeerId(), error), "host can deliberately transfer control ownership");
        Check(driver.Until([&] { auto entries = remote.Entries();auto* entry = FindEntry(entries, motorId);
              return entry && entry->owner == other.Net().PeerId(); }),
              "authority change reaches peers without replacing the physical entity");
        Check(!server.SetOwner(motorId, "retired-or-forged-peer", error),
              "unrecognized authority identity cannot be assigned");
        SceneTransform beforeOrigin;
        Check(remote.Presentation(2, beforeOrigin) && client.world.RequestOrigin({512, 0, 0}, error),
              "network client can request an ordinary local precision-chart transition");
        const auto absoluteBeforeOrigin = client.world.Settings().worldOrigin + glm::dvec3(beforeOrigin.position);
        client.Fixed();
        SceneTransform afterOrigin;
        Check(remote.Presentation(2, afterOrigin) &&
              glm::distance(client.world.Settings().worldOrigin + glm::dvec3(afterOrigin.position), absoluteBeforeOrigin) < .001,
              "buffered presentation preserves absolute placement through origin publication");
        const auto oldPeer = remote.PeerId();
        const auto departures = server.HostDisconnectCount();
        remote.Close();
        EntityPhysicalState restoredOffline;
        Check(client.world.GetEntityState(2, restoredOffline) &&
              glm::distance(client.world.Settings().worldOrigin + glm::dvec3(restoredOffline.position), originalClientAbsolute) < .001,
              "closing after rebase restores original offline absolute pose rather than stale chart coordinates");
        Check(driver.Until([&] {
              for (const auto& peer : server.Peers()) {
                  if (peer.id == oldPeer && peer.connected) return false;
              }
              return true;
              }),
              "server observes actual client disconnect");
        Check(server.HostDisconnectCount() == departures + 1, "host observes exactly one checkpoint trigger for a departed peer");
        Check(server.Input(oldPeer).empty(), "disconnect neutralizes held remote controls");
        Check(remote.Join(options, error), "same client process can reconnect deliberately");
        Check(driver.Until([&] { return remote.Status() == "connected"; }), "reconnect completes a fresh handshake");
        Check(remote.PeerId() != oldPeer && server.Input(remote.PeerId()).empty(),
              "reconnect receives a new safe peer identity and no stale input");
        Check(driver.Until([&] { return remote.Entries().size() == 2; }), "reconnected client receives fresh baseline");
        Check(remote.SetInterest({1000, 0, 0}, 1, error), "client sets explicit bounded absolute interest");
        Check(driver.Until([&] { return remote.Entries().empty(); }), "out-of-interest replicas leave client relevance set");
        Check(!remote.Presentation(2, presented), "interest exit retires authored presentation history");
        Check(remote.SetInterest({0, 0, 0}, 100, error), "client returns interest to physical scene");
        Check(driver.Until([&] { return remote.Entries().size() == 2; }), "relevance return reconstructs authoritative baseline");
        Check(server.Forget(boxId, error), "host retires a network identity explicitly");
        Check(driver.Until([&] { auto entries = remote.Entries();return !FindEntry(entries, boxId); }),
              "retired network identity is removed from client state");
        Check(!server.SetState(boxId, "{}", error), "retired identity cannot mutate a later registration");
        // A raw transport endpoint is deliberately independent of the trusted
        // session client. Public-API refusal alone cannot prove wire ownership.
        std::string fingerprint;
        Check(ComputeSaveContentFingerprint(content.project, content.assets, host.control->Scenes(),
                                            fingerprint, error), "independent adversarial client computes honest content identity");
        NetworkTransport adversary;
        NetworkTransport::Settings transportOptions;
        Check(adversary.Connect("127.0.0.1", server.Port(), transportOptions, error),
              "raw socket adversary connects without the public session wrapper");
        std::string adversaryPeer;
        auto pumpAdversary = [&] {
            adversary.Poll(driver.now);
            for (const auto& event : adversary.Events()) {
                if (event.type == NetworkTransport::Event::Connected)
                    adversary.Send(1, Json{{"t", "hello"}, {"version", 2}, {"content", fingerprint},
                                          {"name", "Wire adversary"}, {"token", ""}}.dump(), false, error);
                if (event.type == NetworkTransport::Event::Message) {
                    auto value = Json::parse(event.data);
                    if (value.value("t", "") == "welcome") adversaryPeer = value.at("peer").get<std::string>();
                }
            }
            driver.Pump();
        };
        for (unsigned tick = 0; tick < 180 && adversaryPeer.empty(); ++tick) pumpAdversary();
        Check(!adversaryPeer.empty() && adversaryPeer != remote.PeerId(),
              "raw endpoint receives its own actual connection identity");
        const auto victimInput = server.Input(remote.PeerId());
        Check(adversary.Send(1, Json{{"t", "input"}, {"sequence", 1u}, {"peer", remote.PeerId()},
                    {"values", {{"move_x", -.75f}}}}.dump(), false, error), "wire-level claimed-peer spoof is transmitted");
        for (unsigned tick = 0; tick < 30 && server.Input(adversaryPeer).empty(); ++tick) pumpAdversary();
        auto attributed = server.Input(adversaryPeer);
        Check(attributed.count("move_x") && attributed.at("move_x") == -.75f &&
              server.Input(remote.PeerId()) == victimInput,
              "wire input cannot impersonate claimed peer; actual socket owns attribution");
        const auto physicalBeforeAttack = host.world.Physics().GetTransform(host.world.RuntimeBody(2)).position;
        const auto rejectedBefore = server.Stats().rejected;
        Check(adversary.Send(1, Json{{"t", "snapshot"}, {"tick", 900000u},
                    {"entries", Json::array()}, {"peers", Json::array()}}.dump(), false, error) &&
              adversary.Send(1, Json{{"t", "input"}, {"sequence", 2u},
                    {"values", {{"move_x", 1.f}, {"jump", 1.f}}}}.dump(), false, error),
              "forged authoritative publication and valid-looking input queue in one hostile wire burst");
        for (unsigned tick = 0; tick < 30 && server.Stats().rejected == rejectedBefore; ++tick) pumpAdversary();
        Check(server.Stats().rejected > rejectedBefore && server.Status() == "listening" &&
              glm::distance(host.world.Physics().GetTransform(host.world.RuntimeBody(2)).position,
                            physicalBeforeAttack) < .02f,
              "host rejects forged state publication without corrupting actual physical endpoint");
        Check(server.Input(adversaryPeer).empty() && server.Input(remote.PeerId()) == victimInput,
              "rejected socket cannot publish later same-batch input or retain held controls");
        adversary.Stop();
        Content changed(root / "changed-content", true);
        Instance mismatch(changed);
        driver.clients.push_back(&mismatch);
        Check(mismatch.Net().Join(options, error), "changed-content client may request a diagnostic handshake");
        Check(driver.Until([&] { return mismatch.Net().Status() == "disconnected"; }),
              "real content mismatch is refused before client can enter authoritative world");
        Check(!mismatch.Net().Error().empty() && mismatch.Net().PeerId().empty() && mismatch.Net().Entries().empty(),
              "mismatch refusal retains useful diagnostic and publishes no partial replica state");
        mismatch.Net().Close();
        driver.clients.pop_back();
        const auto stats = server.Stats();
        Check(stats.snapshots > 0 && stats.transport.bytesSent > 0 && stats.transport.bytesReceived > 0,
              "measured session counters cover genuine socket traffic");
        std::printf("METRIC snapshots=%llu sent=%llu received=%llu peers=%zu entities=%zu\n",
                    static_cast<unsigned long long>(stats.snapshots),
                    static_cast<unsigned long long>(stats.transport.bytesSent),
                    static_cast<unsigned long long>(stats.transport.bytesReceived), stats.peers, stats.entities);
        remote.Close();other.Net().Close();server.Close();
        Check(!host.control->networkActive && !server.Active(), "close releases native lifecycle gate and sockets");
        auto offlineSave = saves->Request("save", "offline", "Offline", "{}", error);
        Check(offlineSave != 0 && saves->Cancel(offlineSave),
              "offline save request remains valid and cancellable after network closure");
        Check(host.control->Reload(error) && host.control->Pending(), "offline scene request remains available after close");
        Check(!server.Host(options, error) && !server.Active() && host.control->Pending(),
              "pending scene transaction prevents opening a competing network session");
        std::printf("SUMMARY %u checks 0 failures\n", checks);
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "FAIL %s after %u checks\n", error.what(), checks);
        return 1;
    }
}
