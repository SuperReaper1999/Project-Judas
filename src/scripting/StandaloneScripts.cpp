// Backend for closed fixed programs. This translation unit
// implements the player-facing ScriptSystem contract without VM headers.
#include "../ScriptSystem.h"
#include "../InputSystem.h"
#include "../AssetDatabase.h"
#include "../RuntimeWorld.h"
#include "../PlanarGeometry.h"
#include "../PerformanceProfiler.h"
#include "../SceneFingerprint.h"
#include "../../third_party/nlohmann/json.hpp"
#include "NativeEntities.h"
#include "ScriptCast.h"
#include "../SceneSession.h"
#include "../SaveService.h"
#include "../ResourceManager.h"
#include "UILabel.h"
#include <utility>
#include <fstream>
#include <filesystem>
#include <set>
#include <deque>
#include <sstream>
#include <thread>

namespace {
bool readProperties(const JudasFixed::Program &program, const std::string &values,
                    JudasFixed::State &out) {
    out = program.defaults();
    if (values == "{}") return true;
    const auto obj = nlohmann::json::parse(values, nullptr, false);
    if (!obj.is_object()) return false;
    for (auto it = obj.begin(); it != obj.end(); ++it) {
        size_t i = 0;
        while (i < program.propertyCount && program.properties[i].name != it.key()) ++i;
        if (i == program.propertyCount) return false;
        if (program.properties[i].boolean) {
            if (!it->is_boolean()) return false;
            out.values[i] = it->get<bool>() ? 1.0 : 0.0;
            continue;
        }
        if (!it->is_number()) return false;
        const auto value = it->get<double>();
        if (!std::isfinite(value)) return false;
        out.values[i] = value;
    }
    return true;
}

bool validProperties(const std::string &values) {
    JudasFixed::State scratch;
    // Prefab discovery has no slot ID. Exact schema validation follows
    // at scene load and when binding the live slot.
    if (JudasFixed::project) {
        for (size_t i = 0; i < JudasFixed::projectSize; ++i) {
            const auto *entry = JudasFixed::project[i].entry;
            if (entry && readProperties(*entry, values, scratch)) return true;
        }
        return false;
    }
    return values == "{}" || (JudasFixed::compiled &&
        readProperties(*JudasFixed::compiled, values, scratch));
}

std::string programDigest(const JudasFixed::Program &p) {
    if (p.moduleCount <= 1) return SceneFingerprintSha256(p.source);
    std::string combined;
    for (size_t i = 0; i < p.moduleCount; ++i) {
        combined += p.modules[i].name;
        combined += SceneFingerprintSha256(p.modules[i].source);
    }
    return SceneFingerprintSha256(combined);
}

// Keep counters in the project session so scene replacement and save
// restoration use the same data as the ordinary script backend.
int64_t safeInteger(double value) {
    if (!std::isfinite(value) || std::trunc(value) != value || std::abs(value) > 9007199254740991.)
        throw std::runtime_error("native-only: expected a safe integer session value");
    return static_cast<int64_t>(value);
}
int64_t readCounter(RuntimeWorld &world, std::string_view key, int64_t fallback) {
    auto session = world.SceneControl();
    if (!session) throw std::runtime_error("No project scene session is active");
    const auto value = nlohmann::json::parse(session->Get(std::string(key)));
    if (value.is_null()) return fallback;
    if (!value.is_number()) throw std::runtime_error("native-only: non-numeric session counter " + std::string(key));
    return safeInteger(value.get<double>());
}

using JudasFixed::UIPhase;
struct PlayerUI final : JudasFixed::UIContext {
    RuntimeWorld &world;
    const InputSystem *input;
    using Slots = std::map<std::pair<SceneObjectId,uint64_t>, JudasFixed::Instance>;
    const Slots *slots = nullptr;
    std::optional<JudasFixed::ScriptSnapshot> scriptState(uint64_t entity, uint64_t slot) const override {
        if (!slots) throw std::runtime_error("native-only: scriptState outside update");
        auto it = slots->find({entity,slot});
        if (it == slots->end() || it->second.faulted()) return {};
        return JudasFixed::ScriptSnapshot{it->second.definition().stateNames,it->second.snapshot()};
    }
    PlayerUI(RuntimeWorld &w, const InputSystem *in, float delta = 0) : world(w), input(in) {
        dt = delta;
    }
    int64_t counter(std::string_view key, int64_t fallback) const override {
        return readCounter(world,key,fallback);
    }
    uint32_t find(std::string_view name) override { return world.UI().Find(std::string(name)); }
    using Flag = JudasFixed::DocumentFlag;
    static auto member(Flag key) {
        return key == Flag::Visible ? &UIDocument::visible :
               key == Flag::Enabled ? &UIDocument::enabled : &UIDocument::modal;
    }
    bool flag(uint32_t h, Flag key) override {
        const auto *doc = std::as_const(world.UI()).Document(h);
        if (!doc) throw std::runtime_error("native-only: stale UI document");
        return doc->*member(key);
    }
    void set(uint32_t h, Flag key, bool value) override {
        if (flag(h, key) != value) world.UI().Document(h)->*member(key) = value;
    }
    void clearView() override { world.view.reset(); world.ResetAudioMotion(); }
    void renderVisible(bool visible) override { world.SetRenderVisible(owner,true,visible); }
    bool entityValid(uint64_t id) const override { return id && world.RuntimeDefinition(id); }
    static auto elementMember(Flag key) {
        if (key == Flag::Modal) throw std::runtime_error("native-only: modal requires a document");
        return key == Flag::Visible ? &UIElement::visible : &UIElement::enabled;
    }
    bool elementFlag(uint32_t h, std::string_view id, Flag key) override {
        const auto *item = std::as_const(world.UI()).Element(h, std::string(id));
        if (!item) throw std::runtime_error("native-only: unknown UI element " + std::string(id));
        return item->*elementMember(key);
    }
    void setElement(uint32_t h, std::string_view id, Flag key, bool value) override {
        if (elementFlag(h,id,key) != value)
            world.UI().Element(h,std::string(id))->*elementMember(key) = value;
    }
    void focus(uint32_t h, std::string_view id) override {
        if (!world.UI().Focus(h, std::string(id)))
            throw std::runtime_error("native-only: invalid/hidden/disabled focus target");
    }
    void label(uint32_t h, std::string_view id, std::string_view value) override {
        auto &ui = world.UI();
        const std::string name(id);
        const auto *item = std::as_const(ui).Element(h, name);
        if (!item || !SetScriptLabel(ui,h,name,*item,std::string(value)))
            throw std::runtime_error("native-only: invalid UI element or text");
    }
    bool pressed(std::string_view name) override {
        return input && input->Action(std::string(name)).pressed;
    }
    void capture(bool value) override { world.pointerCapture = value; }
    bool busy() const override {
        const auto session = world.SceneControl();
        return session && session->OperationInProgress();
    }
    SaveService &saves() {
        const auto session = world.SceneControl();
        auto *resources = world.Resources();
        if (!session || !resources || !resources->Jobs())
            throw std::runtime_error("native-only: save project service unavailable");
        return *session->Saves(*resources);
    }
    double request(std::string_view op, std::string_view slot, std::string_view name,
                   std::string_view metadata, bool migrate) override {
        std::string error;
        const auto token = saves().Request(std::string(op), std::string(slot), std::string(name),
                                           std::string(metadata), error, migrate);
        if (!token) throw std::runtime_error("native-only: " + error);
        return double(token);
    }
    std::optional<JudasFixed::SaveResult> status(double token) override {
        if (!std::isfinite(token) || token < 0 || token > 9007199254740991. || std::floor(token) != token)
            throw std::runtime_error("native-only: save request token required");
        const auto *s = saves().Status(uint64_t(token));
        if (!s) return std::nullopt;
        if (std::getenv("JUDAS_TRACE_FIXED"))
            std::fprintf(stderr, "NativeSave token=%llu op=%s state=%s busy=%d\n",
                         (unsigned long long)s->id, s->operation.c_str(), s->state.c_str(), int(busy()));
        return JudasFixed::SaveResult{s->operation,s->slot,s->state,s->error,s->waitingFor};
    }
    void scene(std::string_view path) override {
        const auto session = world.SceneControl();
        std::string error;
        if (!session || !session->Request(std::string(path), error))
            throw std::runtime_error("native-only: scene load failed " + error);
    }
    void reload() override {
        const auto scenes = world.SceneControl();
        std::string error;
        if (!scenes || !scenes->Reload(error))
            throw std::runtime_error("native-only: scene reload failed " + error);
    }
    void quit() override { world.UI().RequestQuit(); }
};

struct BoundBody final : JudasFixed::Body {
    RuntimeWorld &world;
    SceneObjectId id;
    BoundBody(RuntimeWorld &w, SceneObjectId target) : world(w), id(target) {}
    void setVelocity(float x, float y, float z) override {
        const auto body = world.RuntimeBody(id);
        if (world.NetworkClient() || !body.IsValid() || !world.Physics().IsDynamicBody(body))
            throw std::runtime_error("native-only: velocity requires a local dynamic body");
        world.Physics().SetLinearVelocity(body, {x, y, z});
    }
};
}

struct ScriptSystem::Impl {
    JudasFixed::ModuleState shared;
    RuntimeWorld *world;
    const AssetDatabase *assets;
    const std::thread::id owner = std::this_thread::get_id();
    using FixedKey = std::pair<SceneObjectId, uint64_t>;
    PlayerUI::Slots standalone;
    std::vector<ScriptDiagnostic> diagnostics;
    struct Message {
        SceneObjectId sender;
        JudasFixed::Signal signal;
        std::deque<FixedKey> targets;
    };
    std::deque<Message> pending;
    size_t recipients = 0;
    void retire(FixedKey key) {
        auto it = standalone.find(key);
        if (it == standalone.end()) return;
        if (it->second.definition().clearViewOnDestroy) {
            world->view.reset();
            world->ResetAudioMotion();
        }
        PlayerUI ui(*world, nullptr);
        // Cleanup must continue for other slots even if a document was
        // already unloaded when its owner left the scene.
        try {
            it->second.dispatch(ui, UIPhase::Destroy);
        } catch (const std::exception &e) {
            std::fprintf(stderr, "Native UI destroy failed for %llu/%llu: %s\n",
                         (unsigned long long)key.first, (unsigned long long)key.second, e.what());
        } catch (const JudasFixed::Retry &) {
            std::fprintf(stderr, "Native UI destroy failed for %llu/%llu: invalid state\n",
                         (unsigned long long)key.first, (unsigned long long)key.second);
        }
    }
    void cancel(FixedKey key) {
        for (auto &message : pending) {
            auto &targets = message.targets;
            auto it = std::find(targets.begin(), targets.end(), key);
            if (it != targets.end()) {
                targets.erase(it);
                --recipients;
            }
        }
    }
    std::vector<FixedKey> order, frameOrder, presentationOrder;
    void runFrame(const InputSystem *input, float dt, float alpha, bool presentation);
    bool dirty = true;
    Impl(RuntimeWorld *w, const AssetDatabase *a) : world(w), assets(a) {}
    void CheckThread() const {
        if (owner != std::this_thread::get_id())
            throw std::logic_error("ScriptSystem is main/runtime-thread only");
    }
};

ScriptSystem::ScriptSystem(RuntimeWorld *world, const AssetDatabase *assets)
    : m(std::make_unique<Impl>(world, assets)) {}
// RuntimeWorld also replaces the script system directly on reset.
ScriptSystem::~ScriptSystem() { Stop(); }
void ScriptSystem::Stop() {
    for (auto key : m->order) m->retire(key);
    m->standalone.clear();
    m->frameOrder.clear();
    m->presentationOrder.clear();
    m->shared.clear();
    m->pending.clear();
    m->recipients = 0;
    InvalidateRuntimeSchedule();
}
void ScriptSystem::InvalidateRuntimeSchedule() {
    m->dirty = true;
}
void ScriptSystem::SynchronizeRuntime() {
    m->CheckThread();
    if (m->dirty)
        Synchronize(m->world->ScriptSlots());
    JUDAS_PROFILE_COUNTER("Script instances", double(m->standalone.size()), ProfileCounterMode::Latest);
}
void ScriptSystem::Synchronize(const std::vector<SceneObject> &objects) {
    m->CheckThread();
    if (m->world->NetworkClient())
        throw std::runtime_error("native-only: standalone local script required");
    std::set<Impl::FixedKey> live;
    for (const auto &object : objects)
        for (const auto &slot : object.scripts) {
            if (!slot.enabled) continue;
            const auto *asset = m->assets ? m->assets->Find(slot.asset) : nullptr;
            const auto *program = JudasFixed::entryFor(slot.asset);
            JudasFixed::State properties;
            if (!program || !program->standalone || !asset || asset->missing || asset->type != AssetType::Script ||
                !readProperties(*program, slot.properties, properties) ||
                (program->needsBody() && !m->world->RuntimeBody(program->target(object.id)).IsValid()))
                throw std::runtime_error("native-only: unsupported slot or missing body");
            std::ifstream file(asset->path, std::ios::binary);
            std::ostringstream bytes;
            bytes << file.rdbuf();
            if (!file || bytes.str() != program->source)
                throw std::runtime_error("native-only: script source differs from manifest");
            Impl::FixedKey key{object.id, slot.id};
            live.insert(key);
            auto prior = m->standalone.find(key);
            if (prior != m->standalone.end() && &prior->second.definition() != program) {
                m->retire(key);
                m->cancel(key);
                m->standalone.erase(prior);
            }
            m->standalone.try_emplace(key, *program, object.id).first->second.configure(properties);
        }
    for (auto it = m->standalone.begin(); it != m->standalone.end();)
        if (!live.count(it->first)) { m->retire(it->first); m->cancel(it->first); it = m->standalone.erase(it); }
        else ++it;
    m->order = m->world->ScriptKeys();
    m->frameOrder.clear();
    m->presentationOrder.clear();
    for (auto key : m->order) {
        const auto it = m->standalone.find(key);
        if (it == m->standalone.end()) continue;
        const auto &program = it->second.definition();
        if (program.frame || program.frameUI) m->frameOrder.push_back(key);
        if (program.present) m->presentationOrder.push_back(key);
    }
    m->dirty = false;
}

void ScriptSystem::RemoveEntities(const std::vector<SceneObjectId> &ids) {
    m->CheckThread();
    InvalidateRuntimeSchedule();
    std::set<SceneObjectId> gone(ids.begin(), ids.end());
    for (auto it = m->standalone.begin(); it != m->standalone.end();)
        if (gone.count(it->first.first)) { m->retire(it->first); m->cancel(it->first); it = m->standalone.erase(it); }
        else ++it;
}

template<bool fixed>
static double readAction(const void *context, JudasFixed::InputRead op, std::string_view key) {
    const auto *input = static_cast<const InputSystem *>(context);
    if (!input) return 0;
    const std::string name(key);
    using JudasFixed::InputRead;
    if (op == InputRead::axis) return input->Axis(name);
    const auto action = fixed ? input->FixedAction(name) : input->Action(name);
    return op == InputRead::held ? action.held :
           op == InputRead::pressed ? action.pressed : action.released;
}

namespace {
class WorldQueries final : public JudasFixed::EntityQueries {
    RuntimeWorld &world;
    float alpha;
  public:
    explicit WorldQueries(RuntimeWorld &w, float interpolation = 1) : world(w), alpha(interpolation) {}
    using Vector = JudasFixed::Vector;
    using PlanarSnapshot = JudasFixed::PlanarSnapshot;
    static glm::vec3 narrow(Vector v) {
        using JudasFixed::component;
        return {component(v.x),component(v.y),component(v.z)};
    }
    static Vector widen(glm::vec3 v) { return {v.x,v.y,v.z}; }
    bool characterExists(uint64_t id) const override { return world.RuntimeCharacter(id) != nullptr; }
    CharacterMotor &character(uint64_t id) const {
        auto *motor = world.RuntimeCharacter(id);
        if (!motor) throw JudasFixed::Retry{};
        return *motor;
    }
    JudasFixed::CharacterState characterState(uint64_t id) const override {
        const auto &motor = character(id);
        const auto &result = motor.result;
        return {widen(motor.velocity),widen(result.displacement),widen(result.supportNormal),
                widen(result.supportVelocity),widen(world.SampleEntityGravity(id,motor.position)),
                widen(motor.orientation * glm::vec3(0,1,0)),result.supported,result.collided};
    }
    static glm::vec3 scriptVector(Vector value) {
        if (std::abs(value.x)>1e20 || std::abs(value.y)>1e20 || std::abs(value.z)>1e20)
            throw JudasFixed::Retry{};
        return narrow(value);
    }
    void characterVelocity(uint64_t id, Vector value) const override {
        character(id).velocity = scriptVector(value);
    }
    void characterAccelerate(uint64_t id, Vector value) const override {
        character(id).acceleration += scriptVector(value);
    }
    JudasFixed::FluidSample fluidSample(Vector point, Vector up, double halfHeight,
                                       double radius, Vector tangent) const override {
        const auto axis = scriptVector(up);
        if (!(halfHeight >= 0 && radius > 0) || glm::length(axis) < 1e-6f ||
            glm::length(glm::cross(axis,scriptVector(tangent))) < 1e-6f) throw JudasFixed::Retry{};
        const auto sample = world.SampleWater(scriptVector(point),glm::normalize(axis),
            JudasFixed::component(halfHeight),JudasFixed::component(radius));
        return {sample.immersion,sample.density,widen(sample.velocity),{}};
    }
    enum class Access { live, moving, dynamic };
    BodyHandle checkedBody(uint64_t id, Access access) const {
        if (!exists(id)) throw JudasFixed::Retry{};
        const auto body = world.RuntimeBody(id);
        auto &physics = world.Physics();
        if (access != Access::live && (!body.IsValid() ||
            !(physics.IsDynamicBody(body) || (access == Access::moving && physics.IsKinematicBody(body)))))
            throw JudasFixed::Retry{};
        return body;
    }
    static std::string_view planarKindName(PlanarKind kind) {
        switch (kind) {
        case PlanarKind::Circle: return "circle";
        case PlanarKind::Box: return "box";
        case PlanarKind::Capsule: return "capsule";
        case PlanarKind::Convex: return "convex";
        case PlanarKind::Chain: return "chain";
        }
        throw JudasFixed::Retry{};
    }
#define JUDAS_BODY_IMPLEMENTATION
#include "NativeBodyAccess.inc"
#undef JUDAS_BODY_IMPLEMENTATION
    Vector gravity(Vector point) const override {
        return widen(world.Gravity().Sample(narrow(point)));
    }
    void kinematic(uint64_t id, Vector linear, Vector angular) const override {
        const auto body = world.RuntimeBody(id);
        if (world.NetworkClient() || !body.IsValid() || !world.Physics().IsKinematicBody(body) ||
            !world.Physics().SetKinematicVelocity(body,narrow(linear),narrow(angular)))
            throw std::runtime_error("native-only: unsupported or unusable kinematic command");
    }
    JudasFixed::QueryHit cast(bool sphere, Vector origin, double radius, Vector direction,
                              double maximum, JudasFixed::QueryFilter options) const override {
        ScriptQueries::PreparedCast request;
        request.kind = sphere ? "sphere" : "ray";
        request.pose.position = narrow(origin);
        request.radius = JudasFixed::component(radius);
        request.direction = narrow(direction);
        request.maximum = JudasFixed::component(maximum);
        std::string error;
        if (!ScriptQueries::Validate(request,error)) throw std::runtime_error("native-only: " + error);
        return castResult(ScriptQueries::Execute(world,request,queryFilter(options)));
    }
    JudasFixed::QueryHit castCapsule2D(double radius, double halfHeight, JudasFixed::RigidTransform transform,
                                       Vector direction, double maximum, JudasFixed::QueryFilter options) const override {
        return planarCast(PlanarCapsule(radius,halfHeight),transform,direction,maximum,options);
    }
    JudasFixed::QueryHit castCircle2D(double radius, JudasFixed::RigidTransform transform,
                                      Vector direction, double maximum, JudasFixed::QueryFilter options) const override {
        PlanarCollider shape{PlanarKind::Circle, {{0,0}}, radius, false};
        std::string error;
        if (!ValidatePlanar(shape,error,true)) throw std::runtime_error("native-only: cast2D: " + error);
        return planarCast(std::make_shared<const PlanarCollider>(shape),transform,direction,maximum,options);
    }
    JudasFixed::QueryHit planarCast(std::shared_ptr<const PlanarCollider> collider, JudasFixed::RigidTransform transform,
                                     Vector direction, double maximum, JudasFixed::QueryFilter options) const {
        if (!transform.unitScale || !std::isfinite(maximum) || maximum < 0 || maximum > 1e6)
            throw std::runtime_error("native-only: cast2D requires unit scale and distance in [0, 1000000]");
        const auto t = pose(transform);
        const auto shape = Shape::Planar(collider);
        return castResult(world.Physics().CastPlanar(shape,{t.position,t.rotation},narrow(direction),
                                                    float(maximum),queryFilter(options)));
    }
    Vector pointVelocity(uint64_t id, Vector point) const override {
        const auto body = checkedBody(id,Access::live);
        if (!body.IsValid()) throw JudasFixed::Retry{};
        return widen(world.Physics().GetPointVelocity(body,narrow(point)));
    }
    int64_t counter(std::string_view key, int64_t fallback) const override {
        return readCounter(world,key,fallback);
    }
    void setCounter(std::string_view key, double value) const override {
        auto session = world.SceneControl();
        if (!session) throw std::runtime_error("No project scene session is active");
        std::string error;
        const auto json = std::to_string(safeInteger(value));
        if (!session->Set(std::string(key),json,error)) throw std::runtime_error(error);
        if (std::getenv("JUDAS_TRACE_FIXED"))
            std::fprintf(stderr,"NativeSession set %s=%s\n",std::string(key).c_str(),json.c_str());
    }
    void setVisible(uint64_t owner, bool visible) const override {
        world.SetRenderVisible(owner,true,visible);
    }
    JudasFixed::AnimationSnapshot animation(uint64_t owner) const override {
        JudasFixed::AnimationSnapshot result;
        const auto *def = world.RuntimeDefinition(owner);
        if (!def || !def->render || def->render->shape != SceneShape::Sprite || !def->render->spritePlayback)
            return result;
        const auto &playback = *def->render->spritePlayback;
        result.present = true;
        result.clip = playback.clip;
        result.playing = playback.playing;
        auto *resources = world.Resources();
        auto sheet = resources ? resources->GetSpriteSheet(playback.sheet,result.error) : nullptr;
        auto sample = def->render->sprite;
        result.ready = sheet && SampleSpriteFrame(*sheet,playback,sample,result.error);
        if (const auto *step = world.SpriteAnimationObservation(owner)) {
            result.finished = step->finished;
            if (!step->error.empty()) result.error = step->error;
            for (const auto &hit : step->events) result.events.push_back(hit.event.name);
        }
        if (result.error == "loading") result.error.clear();
        return result;
    }
    bool flippedX(uint64_t owner) const override {
        const auto *def = world.RuntimeDefinition(owner);
        if (!def || !def->render || def->render->shape != SceneShape::Sprite) throw JudasFixed::Retry{};
        return def->render->sprite.flipX;
    }
    void play(uint64_t owner, std::string_view clip, double time, bool playing, bool loop) const override {
        const auto *def = world.RuntimeDefinition(owner);
        if (!def || !def->render || def->render->shape != SceneShape::Sprite) return;
        auto playback = def->render->spritePlayback.value_or(SpritePlayback{});
        playback.clip = std::string(clip);
        playback.time = time;
        playback.playing = playing;
        playback.loop = loop;
        std::string error;
        if (!ValidSpritePlayback(playback) || !world.SetSpritePlayback(owner,playback,error))
            throw std::runtime_error("native-only: invalid sprite playback " + error);
        if (std::getenv("JUDAS_TRACE_FIXED"))
            std::fprintf(stderr,"NativeSprite owner=%llu clip=%s\n",(unsigned long long)owner,playback.clip.c_str());
    }
    void flipSpriteX(uint64_t id, bool flip) const override {
        const auto *def = world.RuntimeDefinition(id);
        if (!def || !def->render || def->render->shape != SceneShape::Sprite) return;
        auto sprite = def->render->sprite;
        sprite.flipX = flip;
        world.SetSprite(id,sprite);
    }
    PhysicsQueryFilter queryFilter(JudasFixed::QueryFilter options) const {
        auto mask = [](const CategoryRegistry &registry, std::initializer_list<std::string_view> names) {
            CategoryMask result = 0;
            for (auto name : names) {
                const int index = registry.Find(std::string(name));
                if (index < 0) throw std::runtime_error("native-only: unknown collision layer/tag " + std::string(name));
                result |= CategoryBit(index);
            }
            return result;
        };
        PhysicsQueryFilter filter;
        const auto &categories = world.Categories();
        filter.includeSensors = options.sensors;
        if (options.explicitLayers) filter.includeLayers = mask(categories.collision,options.include);
        filter.excludeLayers = mask(categories.collision,options.exclude);
        filter.requiredTags = mask(categories.tags,options.requiredTags);
        filter.excludedTags = mask(categories.tags,options.excludedTags);
        for (auto owner : options.ignored) {
            const auto bodies = world.OwnedCollisionBodies(owner);
            filter.ignoredBodies.insert(filter.ignoredBodies.end(),bodies.begin(),bodies.end());
        }
        return filter;
    }
    JudasFixed::QueryHit castResult(const PhysicsCastHit &hit) const {
        if (!hit.hit) return {};
        return {true,hit.initialOverlap,world.EntityIdOfBody(hit.body),widen(hit.point),widen(hit.normal),
                hit.distance,hit.fraction};
    }
    bool exists(uint64_t id) const override { return world.RuntimeDefinition(id) != nullptr; }
    std::vector<uint64_t> children(uint64_t id) const override { return world.ScriptChildren(id); }
    bool has(uint64_t id, JudasFixed::Component c) const override {
        if (!exists(id)) return false;
        return c == JudasFixed::Component::wheel ? world.RuntimeWheel(id) != nullptr
                                               : world.RuntimePowertrain(id) != nullptr;
    }
    JudasFixed::Vector mount(uint64_t id) const override {
        const auto *wheel = world.RuntimeWheel(id);
        if (!wheel) throw JudasFixed::Retry{};
        const auto &v = wheel->settings.mount;
        return {v.x, v.y, v.z};
    }
    JudasFixed::Vector velocity(uint64_t id) const override {
        const auto handle = world.RuntimeBody(id);
        auto &physics = world.Physics();
        if (!handle.IsValid() || !(physics.IsDynamicBody(handle) || physics.IsKinematicBody(handle)))
            throw JudasFixed::Retry{};
        const auto v = physics.GetLinearVelocity(handle);
        return {v.x, v.y, v.z};
    }
    Vector planarNormal(uint64_t id) const override {
        const auto body = world.RuntimeBody(id);
        Shape shape;
        BodyTransform pose;
        if (!world.Physics().GetBodyShape(body, shape, pose) || shape.type != ShapeType::Planar)
            throw std::runtime_error("native-only: body2D.normal requires a planar body");
        return widen(world.Physics().GetPlanarNormal(body));
    }
    JudasFixed::RigidTransform transform(uint64_t id, bool presented) const override {
        const auto *def = world.RuntimeDefinition(id);
        if (!def) throw JudasFixed::Retry{};
        const auto pose = world.PresentedTransform(*def, presented ? alpha : 1);
        const auto &v = pose.position;
        const auto &q = pose.rotation;
        return {{v.x, v.y, v.z}, {q.w, q.x, q.y, q.z}, pose.scale == glm::vec3(1)};
    }
    static SceneTransform pose(JudasFixed::RigidTransform value) {
        using JudasFixed::component;
        SceneTransform result;
        result.position = narrow(value.position);
        const auto q = value.rotation;
        result.rotation = {component(q.w), component(q.x), component(q.y), component(q.z)};
        const float norm = glm::dot(result.rotation, result.rotation);
        if (!std::isfinite(norm) || norm <= 1e-12f) throw JudasFixed::Retry{};
        return result;
    }
    void setTransform(uint64_t id, JudasFixed::RigidTransform value) const override {
        const auto *def = world.RuntimeDefinition(id);
        if (!def || world.NetworkClient()) throw JudasFixed::Retry{};
        auto target = pose(value);
        target.scale = world.PresentedTransform(*def, 1).scale;
        if (!world.SetRuntimeTransform(id, target)) throw JudasFixed::Retry{};
    }
    void setView(JudasFixed::RigidTransform value, double fov, double nearPlane,
                 double farPlane, bool orthographic, double height) const override {
        using JudasFixed::component;
        CameraLens lens;
        if (orthographic) lens.projection = CameraProjectionKind::Orthographic;
        lens.height = component(height);
        const bool initial = !world.view;
        if (!world.SetRuntimeView(pose(value), component(fov), component(nearPlane), component(farPlane), lens))
            throw JudasFixed::Retry{};
        if (initial) world.ResetAudioMotion();
    }
};
}

void ScriptSystem::Fixed(const InputSystem *input, float dt) {
    JUDAS_PROFILE_SCOPE("Native standalone fixedUpdate");
    m->CheckThread();
    const WorldQueries queries(*m->world);
    PlayerUI ui(*m->world, input, dt);
    ui.entities = &queries;
    for (auto key : m->order) {
        auto found = m->standalone.find(key);
        if (found == m->standalone.end()) continue;
        auto &machine = found->second;
        machine.dispatch(ui, UIPhase::Start);
        if (machine.faulted() || machine.definition().collision || machine.definition().uiOnly) continue;
        const auto id = machine.body();
        auto &physics = m->world->Physics();
        const auto body = m->world->RuntimeBody(id);
        const auto *def = m->world->RuntimeDefinition(id);
        const bool needsBody = machine.definition().needsBody();
        if (!def || m->world->NetworkClient() ||
            (needsBody && (!body.IsValid() || !(physics.IsDynamicBody(body) || physics.IsKinematicBody(body)))))
            throw std::runtime_error("native-only: body unavailable");
        // Scene reload can enter fixed update without the startup screen.
        BoundBody target(*m->world, id);
        machine.start(target);
        const auto p = m->world->PresentedTransform(*def, 1).position;
        const auto v = needsBody ? physics.GetLinearVelocity(body) : glm::vec3(0);
        const double speed = std::hypot(std::hypot(double(v.x), double(v.y)), double(v.z));
        // Publish shared writes only after the complete callback succeeds.
        auto staged = m->shared;
        const JudasFixed::Motion motion{{p.x, p.y, p.z}, {v.x, v.y, v.z},
                                       input, readAction<true>, &staged, &queries, id, 0, &ui, &machine.uiFields()};
        if (!machine.tick(dt, p.x, p.z, speed, &target, &motion))
            throw std::runtime_error("native-only: fixed step requested fallback");
        m->shared.swap(staged);
    }
}

std::vector<ScriptStateRecord> ScriptSystem::Capture(bool required, const std::vector<SceneObjectId> *only) const {
    m->CheckThread();
    std::vector<ScriptStateRecord> result;
    std::set<SceneObjectId> selected;
    if (only) selected.insert(only->begin(), only->end());
    for (const auto &[key, machine] : m->standalone) {
        if (only && !selected.count(key.first)) continue;
        if (machine.faulted()) {
            if (required) result.push_back({key.first,key.second,""});
            continue;
        }
        nlohmann::json record = {{"version", 1}, {"body", machine.body()},
            {"source", programDigest(machine.definition())},
            {"ticks", machine.count()}, {"row", std::vector<double>(
                machine.snapshot().begin(), machine.snapshot().begin() + machine.definition().width)}};
        result.push_back({key.first, key.second, record.dump()});
    }
    return result;
}

bool ScriptSystem::Restore(const std::vector<ScriptStateRecord> &records, std::string &error, bool) {
    SynchronizeRuntime();
    std::map<Impl::FixedKey, std::pair<JudasFixed::State, uint64_t>> staged;
    for (const auto &r : records) {
        const Impl::FixedKey key{r.entity, r.slot};
        auto it = m->standalone.find(key);
        if (it == m->standalone.end() || it->second.faulted() || staged.count(key) || r.json.size() > 2048) {
            error = "native-only: invalid saved slot";
            return false;
        }
        const auto j = nlohmann::json::parse(r.json, nullptr, false);
        if (!j.is_object() || j.size() != 5 || !j.contains("version") ||
            !j.at("version").is_number_unsigned() || j.at("version") != 1 ||
            !j.contains("body") || !j.at("body").is_number_unsigned() || j.at("body") != it->second.body() ||
            !j.contains("source") || j.at("source") != programDigest(it->second.definition()) ||
            !j.contains("ticks") || !j.at("ticks").is_number_unsigned() || j.at("ticks") == UINT64_MAX ||
            !j.contains("row") || !j.at("row").is_array() || j.at("row").size() != it->second.definition().width) {
            error = "native-only: incompatible fixed state";
            return false;
        }
        JudasFixed::State row;
        for (size_t i = 0; i < it->second.definition().width; ++i) {
            const auto &v = j.at("row").at(i);
            if (!v.is_number() || !std::isfinite(v.get<double>())) {
                error = "native-only: non-finite state";
                return false;
            }
            row.values[i] = v.get<double>();
        }
        staged.emplace(key, std::make_pair(row, j.at("ticks").get<uint64_t>()));
    }
    for (const auto &[key, saved] : staged) {
        m->cancel(key);
        m->standalone.at(key).restore(saved.first, saved.second);
    }
    return true;
}

ScriptInstancePhase ScriptSystem::InspectPhase(SceneObjectId entity, uint64_t slot) const {
    auto it = m->standalone.find({entity,slot});
    if (it == m->standalone.end()) return ScriptInstancePhase::Absent;
    return it->second.faulted() ? ScriptInstancePhase::Faulted : ScriptInstancePhase::Running;
}

void ScriptSystem::Start(const InputSystem *input) {
    m->CheckThread();
    const WorldQueries queries(*m->world);
    PlayerUI ui(*m->world, input);
    ui.entities = &queries;
    for (auto key : m->order) {
        auto it = m->standalone.find(key);
        if (it == m->standalone.end() || !m->world->RuntimeDefinition(key.first)) continue;
        BoundBody target(*m->world, it->second.body());
        it->second.start(target);
        it->second.dispatch(ui, UIPhase::Start);
    }
}
void ScriptSystem::Impl::runFrame(const InputSystem *input, float dt, float alpha, bool presentation) {
    CheckThread();
    const WorldQueries queries(*world, std::clamp(alpha, 0.f, 1.f));
    PlayerUI ui(*world,input,dt);
    ui.entities = &queries;
    ui.slots = &standalone;
    for (auto key : presentation ? presentationOrder : frameOrder) {
        auto it = standalone.find(key);
        if (it == standalone.end()) continue;
        auto &machine = it->second;
        const auto &program = machine.definition();
        if (machine.faulted()) continue;
        const auto callback = presentation ? program.present : program.frame;
        if (!presentation && program.frameUI) {
            machine.dispatch(ui, UIPhase::Start);
            machine.dispatch(ui, UIPhase::Frame);
        }
        if (!callback) continue;
        const auto *def = world->RuntimeDefinition(key.first);
        if (!def) continue;
        BoundBody target(*world, machine.body());
        machine.start(target);
        const auto position = world->PresentedTransform(*def, 1).position;
        auto staged = shared;
        try {
            const JudasFixed::Motion motion{WorldQueries::widen(position),
                program.readsVelocity ? queries.velocity(key.first) : JudasFixed::Vector{},
                input, readAction<false>, &staged, &queries, key.first, 0, &ui, &machine.uiFields()};
            machine.runFrame(callback, motion, dt);
        } catch (const JudasFixed::ScriptError &error) {
            // Only an explicit authored throw isolates a slot. Engine and
            // compiler contract failures still abort the strict run.
            machine.fault();
            std::string asset;
            for (const auto &slot : def->scripts) if (slot.id == key.second) asset = slot.asset;
            const char *phase = presentation ? "presentationUpdate" : "update";
            diagnostics.push_back({key.first,key.second,asset,phase,error.what()});
            std::fprintf(stderr,"Native script fault %llu/%llu %s: %s\n",
                         (unsigned long long)key.first,(unsigned long long)key.second,phase,error.what());
            continue;
        } catch (const JudasFixed::Retry &) {
            throw std::runtime_error(std::string("native-only: ") +
                (presentation ? "presentationUpdate" : "update") + " failed on entity " + std::to_string(key.first));
        }
        shared.swap(staged);
    }
}
void ScriptSystem::Frame(const InputSystem *input, float dt) {
    JUDAS_PROFILE_SCOPE("Native standalone update");
    m->runFrame(input, dt, 1, false);
}
void ScriptSystem::UIFrame(const InputSystem *input, float dt) {
    m->CheckThread();
    const WorldQueries queries(*m->world);
    PlayerUI ui(*m->world, input, dt);
    ui.entities = &queries;
    for (auto key : m->order) {
        auto it = m->standalone.find(key);
        if (it == m->standalone.end() || !m->world->RuntimeDefinition(key.first)) continue;
        auto &machine = it->second;
        BoundBody target(*m->world, machine.body());
        machine.start(target);
        machine.dispatch(ui, UIPhase::Start);
        machine.dispatch(ui, UIPhase::Update);
    }
}
void ScriptSystem::Presentation(const InputSystem *input, float dt, float alpha) {
    JUDAS_PROFILE_SCOPE("Native standalone presentationUpdate");
    m->runFrame(input, dt, alpha, true);
}
void ScriptSystem::UIEvents(const InputSystem *input, float dt) {
    m->CheckThread();
    if (!m->world->UIIfLoaded()) return;
    PlayerUI ui(*m->world, input, dt);
    for (const auto &event : m->world->UI().TakeEvents()) {
        ui.document = event.document;
        ui.element = event.element;
        ui.type = event.type;
        for (auto key : m->order) {
            auto it = m->standalone.find(key);
            if (it != m->standalone.end() && m->world->RuntimeDefinition(key.first))
                it->second.dispatch(ui, UIPhase::Event);
        }
    }
}
void ScriptSystem::DrainSignals(const InputSystem *, float, bool ui) {
    if (ui) return;
    m->CheckThread();
    unsigned budget = 256;
    while (!m->pending.empty() && budget) {
        auto &message = m->pending.front();
        while (!message.targets.empty() && budget) {
            const auto key = message.targets.front();
            message.targets.pop_front();
            --m->recipients;
            --budget;
            auto slot = m->standalone.find(key);
            if (slot == m->standalone.end() || slot->second.faulted()) continue;
            try {
                slot->second.deliver(message.sender, message.signal);
            } catch (const JudasFixed::Retry &) {
                throw std::runtime_error("native-only: incompatible signal payload for " +
                                         std::string(message.signal.name));
            }
        }
        if (message.targets.empty()) m->pending.pop_front();
    }
}
void ScriptSystem::SetView(const glm::mat4 &) {}
void ScriptSystem::ShiftOrigin(glm::dvec3) {}
void ScriptSystem::FractureEvent(SceneObjectId, uint64_t, const std::vector<std::string> &,
                                 const std::vector<unsigned> &) {}
void ScriptSystem::AttachmentEvent(SceneObjectId, const std::map<std::string, std::string> &) {}
void ScriptSystem::PhysicsEvent(SceneObjectId self, SceneObjectId other, const PhysicsWorld::TouchEvent &event,
                                bool reverse, SceneObjectId, const std::string &, SceneObjectId,
                                const std::string &) {
    m->CheckThread();
    if (event.phase != PhysicsWorld::TouchPhase::Enter ||
        !m->world->Physics().IsBodyEnabled(reverse ? event.b : event.a)) return;
    const auto *def = m->world->RuntimeDefinition(self);
    if (!def) return;
    const auto vec = [](glm::vec3 v) { return JudasFixed::Vector{v.x, v.y, v.z}; };
    for (const auto &slot : def->scripts) {
        auto found = m->standalone.find({self, slot.id});
        if (!slot.enabled || found == m->standalone.end() || found->second.faulted()) continue;
        if (event.sensor) {
            auto &machine = found->second;
            const auto &program = machine.definition();
            if (!program.triggerEnter) continue;
            const WorldQueries queries(*m->world);
            auto staged = m->shared;
            try {
                BoundBody target(*m->world, self);
                machine.start(target);
                const JudasFixed::Motion motion{WorldQueries::widen(m->world->PresentedTransform(*def,1).position),
                    program.readsVelocity ? queries.velocity(self) : JudasFixed::Vector{},
                    nullptr, nullptr, &staged, &queries, self, other};
                machine.runFrame(program.triggerEnter,motion,0);
            } catch (const JudasFixed::Retry &) {
                throw std::runtime_error("native-only: onTriggerEnter failed on entity " + std::to_string(self));
            }
            m->shared.swap(staged);
            continue;
        }
        auto callback = found->second.definition().collision;
        if (!callback) continue;
        Impl::Message message{self, {}, {}};
        callback({vec(reverse ? -event.normal : event.normal),
                  vec(reverse ? -event.relativeVelocity : event.relativeVelocity),
                  vec(event.point), event.impulseAvailable, event.normalImpulse}, message.signal);
        if (std::getenv("JUDAS_TRACE_FIXED"))
            std::fprintf(stderr, "NativeContact body=%llu impulse=%g available=%d speed=%g emitted=%d\n",
                         (unsigned long long)self, event.normalImpulse, int(event.impulseAvailable),
                         -glm::dot(event.normal, event.relativeVelocity), int(!message.signal.name.empty()));
        if (message.signal.name.empty()) continue;
        for (const auto &key : m->order) {
            auto target = m->standalone.find(key);
            if (target != m->standalone.end() &&
                target->second.subscription() == message.signal.name)
                message.targets.push_back(key);
        }
        if (message.targets.empty()) continue;
        if (message.targets.size() > 256 || m->pending.size() >= 256 ||
            m->recipients + message.targets.size() > 4096)
            throw std::runtime_error("native-only: signal queue capacity exceeded");
        m->recipients += message.targets.size();
        m->pending.push_back(std::move(message));
    }
}
const std::vector<ScriptDiagnostic> &ScriptSystem::Diagnostics() const {
    return m->diagnostics;
}
std::vector<ScriptAIInspection> ScriptSystem::AIInspections() const { return {}; }
bool ScriptSystem::HasReloaded() const { return false; }
ScriptMetadataStats ScriptSystem::MetadataStats() { return {}; }

std::optional<std::vector<SceneObjectId>>
ScriptSystem::DeclaredReferences(SceneObjectId id, const SceneScriptSlot &slot) const {
    auto it = m->standalone.find({id, slot.id});
    if (it == m->standalone.end()) return {};
    return std::vector<SceneObjectId>{it->second.body()};
}

bool ScriptSystem::ValidateJson(const std::string &text, std::string &error, bool requireObject) {
    error.clear();
    if (text.size() > 65536) {
        error = "JSON exceeds 64KiB";
        return false;
    }
    const auto parsed = nlohmann::json::parse(text, nullptr, false);
    if (parsed.is_discarded() || (requireObject && !parsed.is_object())) {
        error = "invalid native JSON";
        return false;
    }
    return true;
}

bool ScriptSystem::SourceFingerprint(const AssetDatabase &assets, const Scene &scene,
                                     std::string &digest, std::string &error, bool) {
    const auto *program = JudasFixed::compiled;
    if ((!JudasFixed::project && (!program || !program->standalone)) || std::getenv("JUDAS_DISABLE_FIXED") ||
        std::getenv("JUDAS_DISABLE_NATIVE_JS")) {
        error = "native-only: missing or disabled standalone program";
        return false;
    }
    std::filesystem::path base;
    for (const auto &object : scene.Objects())
        for (const auto &slot : object.scripts) {
            const auto *record = assets.Find(slot.asset);
            const auto *entry = JudasFixed::entryFor(slot.asset);
            JudasFixed::State properties;
            if (!entry || !slot.id || !record || record->missing || record->type != AssetType::Script ||
                (!JudasFixed::project && entry->moduleCount &&
                    std::filesystem::path(record->path).filename().string() != entry->modules[0].name) ||
                !readProperties(*entry, slot.properties, properties)) {
                error = "native-only: invalid script slot or properties for asset " + slot.asset;
                return false;
            }
        }
    for (const auto &[id, record] : assets.Records()) {
        if (record.type == AssetType::Script && program && program->moduleCount &&
            std::filesystem::path(record.path).filename().string() == program->modules[0].name)
            base = std::filesystem::path(record.path).parent_path();
    }
    // Keep the same sorted ID + source digest as the authoring tools.
    std::map<std::string, std::string> hashes;
    std::set<std::string_view> found;
    for (const auto &[id, record] : assets.Records()) {
        if (record.type != AssetType::Script) continue;
        std::ifstream file(record.path, std::ios::binary);
        std::ostringstream data;
        data << file.rdbuf();
        std::string_view expected;
        if (JudasFixed::project) {
            const auto *asset = JudasFixed::assetFor(id);
            if (asset && asset->path == record.relativePath && found.insert(asset->id).second)
                expected = asset->source;
        } else if (program->moduleCount) {
            for (size_t i = 0; i < program->moduleCount; ++i) {
                const auto &module = program->modules[i];
                if (std::filesystem::path(record.path) == base / module.name && found.insert(module.name).second) {
                    expected = module.source;
                    break;
                }
            }
        } else expected = program->source;
        if (record.missing || !file || expected.empty() || data.str() != expected) {
            error = "native-only: source outside compiled manifest: " + record.relativePath;
            return false;
        }
        hashes[record.id] = SceneFingerprintSha256(expected);
    }
    if (found.size() != (JudasFixed::project ? JudasFixed::projectSize : program->moduleCount)) {
        error = "native-only: missing script module from compiled manifest";
        return false;
    }
    std::string bytes = "Judas.ScriptSources.1";
    for (const auto &[id, hash] : hashes) bytes += id + hash;
    digest = SceneFingerprintSha256(bytes);
    error.clear();
    return true;
}

// Shared prefab and streaming code can inspect numeric and boolean property records.
// Reject richer authoring data rather than silently losing references.
std::vector<SceneObjectId> ScriptSystem::PropertyEntities(const std::string &values) {
    if (!validProperties(values)) throw std::runtime_error("native-only: unsupported properties");
    return {};
}
std::string ScriptSystem::RemapPropertyEntities(const std::string &values,
                                                const std::map<SceneObjectId, SceneObjectId> &) {
    if (!validProperties(values)) throw std::runtime_error("native-only: unsupported remapping");
    return values;
}
bool ScriptSystem::SetPropertyEntity(std::string &, const std::string &, SceneObjectId) {
    return false;
}
bool ScriptSystem::Inspect(const AssetDatabase &, const std::string &, std::string &,
                           std::string &error) {
    error = "native-only: no dynamic script inspection";
    return false;
}
bool ScriptSystem::ReadProperties(const std::string &, const std::string &,
                                  std::vector<ScriptProperty> &, std::string &error) {
    error = "native-only: no dynamic script properties";
    return false;
}
std::string ScriptSystem::WriteProperties(const std::vector<ScriptProperty> &fields) {
    if (!fields.empty()) throw std::runtime_error("native-only: unsupported properties");
    return "{}";
}
