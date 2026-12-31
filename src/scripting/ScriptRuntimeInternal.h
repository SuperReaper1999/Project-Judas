#pragma once

// Private shared VM/session representation for lifecycle, metadata, events
// and the editor's typed instance bridge. Bindings use BindingContext.
#include "../../third_party/nlohmann/json.hpp"
#include "../AssetDatabase.h"
#include "../NetworkSession.h"
#include "../PerformanceProfiler.h"
#include "../RuntimeWorld.h"
#include "../ScriptSystem.h"
#include "../TextLayout.h"
#include "BindingContext.h"
#include "BindingRegistry.h"
#include "BindingValues.h"
#include "ScriptLibrary.h"
#include "BindingTypes.h"
#include "compiled/ModuleHost.h"
#if !defined(__ANDROID__) && !defined(__EMSCRIPTEN__)
#include "compiled/ModImage.h"
#endif
#include "compiled/NativeDebugger.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <thread>
#include <tuple>

using ScriptBindingValues::Number;
using ScriptBindingValues::ReadVec;
using ScriptBindingValues::String;
using ScriptBindingValues::Vec;

namespace ScriptRuntimeInternal {
extern std::atomic<uint64_t> metadataParserConstructions;
extern std::atomic<uint64_t> metadataReferenceInspections;
std::string Exception(JSContext *context);
} // namespace ScriptRuntimeInternal

using ScriptRuntimeInternal::Exception;
using ScriptRuntimeInternal::metadataParserConstructions;
using ScriptRuntimeInternal::metadataReferenceInspections;

struct ScriptSystem::Impl : ScriptBindings::RuntimeServices {
    std::thread::id thread = std::this_thread::get_id();
    void CheckThread() const {
        if (thread != std::this_thread::get_id())
            throw std::logic_error("ScriptSystem is main/runtime-thread only");
    }
    RuntimeWorld *world;
    const AssetDatabase *assets;
    // Destroy every closure and value before unloading its shared object.
    JudasCompiled::ModuleHost::Pinned code;
    JudasCompiled::ModuleHost::Lease pendingCode;
    bool pendingPreserve = false;
    JudasCompiled::WeakObject entityTransformGetter, characterVelocitySetter;
    JSContext storage;
    JSContext *ctx = &storage;
    // Populated only in Editor Play. Weak observations must not extend the
    // lifetime of constructor arguments, replaced state or retired modules.
    struct PlayFields {
        uint64_t token = 0;
        JudasCompiled::WeakObject properties, entityPrototype;
        std::vector<ScriptProperty> schema;
        std::map<std::string, JudasCompiled::WeakObject> locks;

        ~PlayFields() {
            for (auto &[key, owner] : locks)
                if (auto object = owner.lock())
                    if (auto *cell = object->own(key))
                        cell->playLocked = false;
        }
    };
    struct Instance {
        SceneObjectId entity;
        SceneScriptSlot slot;
        std::vector<SceneObjectId> entityReferences;
        JSValue value = JS_UNDEFINED;
        std::unique_ptr<PlayFields> play;
        bool started = false, fault = false, loaded = false, missingRestore = false;
        size_t order = 0;
        uint64_t generation = 0;
        std::uint32_t profileLabel = 0;
        bool profileRegistered = false;
    };
    std::map<std::pair<SceneObjectId, std::uint64_t>, Instance> instances;
    using RuntimeOrder = std::vector<std::pair<SceneObjectId, std::uint64_t>>;
    std::shared_ptr<const RuntimeOrder> runtimeOrder;
    std::uint64_t runtimeScheduleRevision = 0;
    std::optional<std::uint64_t> reconciledRuntimeRevision;

    std::shared_ptr<const RuntimeOrder> RuntimeKeys() {
        if (!runtimeOrder)
            runtimeOrder = std::make_shared<const RuntimeOrder>(world->ScriptKeys());
        return runtimeOrder;
    }
    std::vector<ScriptDiagnostic> diagnostics;
    ScriptBindings::BindingStates bindingStates;
    bool retiringAI = false;
    void RetireAI(SceneObjectId owner, uint64_t slot) {
        if (bindingStates.Empty())
            return;
        const auto previousOwner = currentOwner;
        const auto previousSlot = currentSlot;
        currentOwner = owner;
        currentSlot = slot;
        polls = 0;
        const bool wasRetiring = retiringAI;
        retiringAI = true;
        bindingStates.ReleaseClaims(owner, slot);
        const auto error = bindingStates.Retire(owner, slot);
        retiringAI = wasRetiring;
        currentOwner = previousOwner;
        currentSlot = previousSlot;
        if (!error.empty())
            diagnostics.push_back({owner, slot, "", "AI cleanup", error});
    }
    bool reloaded = false;
    unsigned invocationDepth = 0;
    std::vector<std::string> consoleMessages;
    using DebugState = JudasCompiled::NativeDebugger;
    std::unique_ptr<DebugState> debug;
    const InputSystem *input = nullptr;
    bool fixed = false;
    float delta = 0;
    bool inUI = false;
    bool inPresentation = false;
    float presentationAlpha = 1;
    bool hasView = false;
    glm::vec3 viewOrigin{0}, viewDirection{0};
    unsigned budget = 10000, polls = 0;
    // Export parity harness only. Never inspect properties, coerce arguments
    // or consume the pending exception while observing calls.
    const bool traceBindings = std::getenv("JUDAS_TRACE_BINDINGS") != nullptr;
    void TraceBinding(const char *kind, const char *name, const JSValue &result) const {
        if (!traceBindings || !world) return;
        const auto runtime = JudasCompiled::ModuleHost::load ? "source" : "native";
        const char *type = JS_IsException(result) ? "throw" : JS_IsUndefined(result) ? "undefined"
                         : JS_IsNull(result) ? "null" : JS_IsBool(result) ? (JS_ToBool(ctx,result) ? "true" : "false")
                         : JS_IsNumber(result) ? "number" : JS_IsString(result) ? "string"
                         : JS_IsObject(result) ? "object" : "other";
        std::fprintf(stderr, "JudasJSParity %s %s %s %s\n", runtime, kind, name, type);
    }
    const bool traceLifecycle = std::getenv("JUDAS_TRACE_FIXED") != nullptr;
    // Only the opt-in replay harness samples state. Ordinary lifecycle and
    // registration traces must never expose project data.
    const bool traceSamples = std::getenv("JUDAS_TEST_SCRIPT") && std::getenv("JUDAS_TRACE_SCRIPT_STATE");
    void TraceState(const Instance &, const char *phase) const;
    bool stopping = false;
    SceneObjectId currentOwner = 0;
    std::uint64_t currentSlot = 0;
    std::map<std::pair<SceneObjectId, std::uint64_t>, std::string> restored;
    std::set<std::pair<SceneObjectId, std::uint64_t>> resumed;
#include "../ScriptSignals.inc"
    Impl(RuntimeWorld *w, const AssetDatabase *a, bool jsonOnly = false) : world(w), assets(a) {
        ctx->host = this;
        ctx->native = Native;
        ctx->hostRoots = [](void *host, JSContext::StrongRoots &roots) {
            for (const auto &item : static_cast<Impl *>(host)->instances)
                roots.mark(item.second.value);
        };
        plainObjectPrototype = ctx->objectProto;
        plainArrayPrototype = ctx->arrayProto;
        if (!jsonOnly) {
            // PropertyVM lives for the thread and only handles plain JSON.
            // It must never pin whichever game happened to validate first.
            if (assets && JudasCompiled::ModuleHost::active)
                code=JudasCompiled::ModuleHost::active->image;
#if !defined(__ANDROID__) && !defined(__EMSCRIPTEN__)
            else if (assets && !JudasCompiled::ModuleHost::load)
                code=JudasCompiled::LoadModImages(*assets);
#endif
            auto library=JS_Call(ctx,ctx->function(JudasCompiled::buildLibrary,{}),{},0,nullptr);
            if (JS_IsException(library)) throw std::runtime_error("compiled library: "+Exception(ctx));
            auto entity=ctx->get({library,JSValue("Entity")});
            auto proto=ctx->get({entity,JSValue("prototype")});
            if (auto *field=proto.ptr->own("transform");field&&field->accessor)
                entityTransformGetter=JudasCompiled::WeakObject(field->getter.ptr);
            auto character=ctx->get({library,JSValue("Character")});
            auto motor=ctx->get({character,JSValue("prototype")});
            if (auto *field=motor.ptr->own("velocity");field&&field->accessor)
                characterVelocitySetter=JudasCompiled::WeakObject(field->setter.ptr);
            ctx->modules.emplace("judas",library);
        }
    }
    struct CachedLabel {
        JSAtom atom = JS_ATOM_NULL;
        std::uint32_t id = 0;
    };
    std::array<CachedLabel, 128> profileLabels{};
    unsigned profileLabelCount = 0;
    std::uint32_t CustomLabel(JSValueConst value) {
        auto &p = PerformanceProfiler::Get();
        if (!p.Active())
            return 0;
        JSAtom atom = JS_ValueToAtom(ctx, value);
        if (atom == JS_ATOM_NULL)
            return 0;
        for (unsigned i = 0; i < profileLabelCount; ++i)
            if (profileLabels[i].atom == atom) {
                JS_FreeAtom(ctx, atom);
                return profileLabels[i].id;
            }
        if (profileLabelCount == profileLabels.size()) {
            JS_FreeAtom(ctx, atom);
            return p.Intern("");
        }
        auto id = p.Intern(String(ctx, value));
        profileLabels[profileLabelCount++] = {atom, id};
        return id;
    }
    std::uint32_t AssetLabel(Instance &i) {
        auto &p = PerformanceProfiler::Get();
        if (!p.Active() || !p.ScriptAttribution())
            return 0;
        if (!i.profileRegistered) {
            i.profileRegistered = true;
            auto *record = assets ? assets->Find(i.slot.asset) : nullptr;
            if (record)
                i.profileLabel = p.Intern("Script asset: " + record->relativePath);
        }
        return i.profileLabel;
    }
    ~Impl() {
        ctx->debugger = nullptr;
        Stop();
        bindingStates.Clear();
        JS_FreeValue(ctx, plainObjectPrototype);
        JS_FreeValue(ctx, plainArrayPrototype);
        for (unsigned i = 0; i < profileLabelCount; ++i)
            JS_FreeAtom(ctx, profileLabels[i].atom);
    }
#include "compiled/Modules.inc"
    // One checkpoint per outer script entry. Nested binding calls do not
    // drain the queue or grant a fresh instruction budget to each job.
    void FinishJobs(Instance &i) {
        if (ctx->jobs.empty()) return;
        if (i.fault || std::uncaught_exceptions()) ctx->jobs.clear();
        else if (JS_IsException(DrainNativeJobs(ctx))) Error(i, "microtask");
    }
    void Error(Instance &i, const char *callback) {
        i.fault = true;
        i.play.reset();
        SignalRetire({i.entity, i.slot.id});
        auto message = Exception(ctx);
        if (i.missingRestore)
            message += "\nThis instance loaded saved state without a callable restore(). "
                       "Loading skips start(). Rebuild any required temporary fields and handles in restore().";
        RetireAI(i.entity, i.slot.id);
        diagnostics.push_back({i.entity, i.slot.id, i.slot.asset, callback, message});
        std::fprintf(stderr, "script asset=%s entity=%llu slot=%llu %s: %s\n", i.slot.asset.c_str(),
                     (unsigned long long)i.entity, (unsigned long long)i.slot.id, callback,
                     message.c_str());
    }
    bool Json(JSValueConst value, std::string &text, std::string &error) const override {
        // No coercion/toJSON: plain own data only, bounded and cycle-free.
        size_t nodes = 0;
        std::set<void *> ancestors;
        std::function<bool(JSValueConst, unsigned)> check = [&](JSValueConst v, unsigned depth) {
            if (depth > 16 || ++nodes > 4096)
                return false;
            if (JS_IsNull(v) || JS_IsBool(v) || JS_IsString(v))
                return true;
            if (JS_IsNumber(v)) {
                double d;
                return JS_ToFloat64(ctx, &d, v) == 0 && std::isfinite(d);
            }
            // Check the actual class before any potentially observable
            // property access. A null prototype alone can also be a raw
            // JSON fragment or a wrapper with its prototype changed.
            if (!JS_IsObject(v) || JS_IsFunction(ctx, v) || JS_IsProxy(v))
                return false;
            const bool array = JS_IsArray(v);
            const auto &expected = array ? plainArrayPrototype : plainObjectPrototype;
            if (JS_GetClassID(v) != JS_GetClassID(expected))
                return false;
            if (array) {
                auto length = JS_GetPropertyStr(ctx, v, "length");
                uint32_t n = 0;
                JS_ToUint32(ctx, &n, length);
                JS_FreeValue(ctx, length);
                if (n > 4096)
                    return false;
            }
            void *ptr = JS_VALUE_GET_PTR(v);
            if (!ancestors.insert(ptr).second)
                return false;
            auto proto = JS_GetPrototype(ctx, v);
            bool plain = JS_IsNull(proto) || JS_VALUE_GET_PTR(proto) == JS_VALUE_GET_PTR(expected);
            JS_FreeValue(ctx, proto);
            JSPropertyEnum *props = nullptr;
            uint32_t count = 0;
            bool ok = plain && JS_GetOwnPropertyNames(ctx, &props, &count, v,
                                                      JS_GPN_STRING_MASK | JS_GPN_SYMBOL_MASK) == 0;
            for (uint32_t i = 0; ok && i < count; ++i) {
                auto key = JS_AtomToValue(ctx, props[i].atom);
                // Symbols are omitted from JSON. Reject before checking the
                // value so a valid value cannot mask an invalid key.
                ok = !JS_IsSymbol(key);
                JS_FreeValue(ctx, key);
                if (!ok)
                    break;
                JSPropertyDescriptor desc{};
                int result = JS_GetOwnProperty(ctx, &desc, v, props[i].atom);
                ok = result == 1 && JS_IsUndefined(desc.getter) && JS_IsUndefined(desc.setter) &&
                     check(desc.value, depth + 1);
                JS_FreeValue(ctx, desc.value);
                JS_FreeValue(ctx, desc.getter);
                JS_FreeValue(ctx, desc.setter);
            }
            JS_FreePropertyEnum(ctx, props, count);
            ancestors.erase(ptr);
            return ok;
        };
        if (!check(value, 0)) {
            error = "state must be bounded plain JSON data (no accessors/cycles/nonfinite values)";
            return false;
        }
        auto json = JS_JSONStringify(ctx, value, JS_UNDEFINED, JS_UNDEFINED);
        if (JS_IsException(json)) {
            error = Exception(ctx);
            return false;
        }
        text = String(ctx, json);
        JS_FreeValue(ctx, json);
        if (text.size() > 65536) {
            error = "state exceeds 64KiB";
            return false;
        }
        return true;
    }
    bool animationControl = false; // only authoritative fixedUpdate, not
                                   // post-step contact/UI callbacks
    // Resolve authored keys once per schedule. Map nodes survive insertions,
    // but the membership snapshot must be retired before any structural edit.
    // Never hold a method or an absence result across callbacks.
    using SlotKey = RuntimeOrder::value_type;
    struct FrameSlot {
        SlotKey key;
        Instance *instance;
    };
    using FrameOrder = std::vector<FrameSlot>;
    std::shared_ptr<const FrameOrder> frameOrder;

    void AddSlot(SlotKey key, Instance &&instance) {
        frameOrder.reset();
        instances.emplace(key, std::move(instance));
    }
    auto EraseSlot(decltype(instances)::iterator it) {
        frameOrder.reset();
        return instances.erase(it);
    }
    Instance *FindSlot(SlotKey key) {
        auto it = instances.find(key);
        return it == instances.end() ? nullptr : &it->second;
    }
    std::shared_ptr<const FrameOrder> FrameSlots() {
        if (!frameOrder) {
            auto slots = std::make_shared<FrameOrder>();
            if (world) {
                const auto keys = RuntimeKeys();
                slots->reserve(keys->size());
                for (auto key : *keys)
                    slots->push_back({key, FindSlot(key)});
            } else {
                slots->reserve(instances.size());
                for (auto &entry : instances)
                    slots->push_back({entry.first, &entry.second});
            }
            frameOrder = std::move(slots);
        }
        return frameOrder;
    }
    // Only inspect plain data here. A getter, proxy or exotic prototype
    // must go through normal dispatch after checking owner liveness.
    static bool MissingMethod(const Instance &i, std::string_view name) {
        auto *p = i.value.ptr.get();
        while (p && p->kind == JudasCompiled::Kind::Plain) {
            if (p->own(name))
                return false;
            p = p->prototype.ptr.get();
        }
        return !p;
    }
    template<class F> void VisitFrameSlots(const char *name, F visit, bool snapshotMembers = false) {
        const auto order = FrameSlots();
        // Reusing the same entity/slot key does not grant a new instance the
        // previous instance's place in this phase.
        const auto firstNewGeneration = nextGeneration;
        const auto resolve = [&](const FrameSlot &slot) -> Instance * {
            if (order == frameOrder)
                return slot.instance;
            auto *live = FindSlot(slot.key);
            return live && live->generation < firstNewGeneration ? live : nullptr;
        };
        for (const auto &slot : *order) {
            // Keep phase order when an earlier callback changes the world.
            // Once invalidated, resolve by key for the rest of this snapshot.
            if (snapshotMembers && !slot.instance)
                continue;
            auto *i = resolve(slot);
            if (!i)
                continue;
            // A started event-only slot needs no world lookup on a miss.
            // Recheck the live chain each time, even within the same phase.
            if (i->started && (i->fault || MissingMethod(*i, name)))
                continue;
            if (world && !world->RuntimeDefinition(slot.key.first))
                continue;
            if (!i->started) {
                i->started = true;
                Callback(*i, i->loaded ? "restore" : "start");
                // Startup can destroy this owner or an ancestor. The script
                // map can retain the old node until the next synchronization.
                i = resolve(slot);
                if (!i || i->fault)
                    continue;
                if (world) {
                    const auto *owner = world->RuntimeDefinition(slot.key.first);
                    if (!owner)
                        continue;
                    const auto matches = [&](const auto &s) {
                        return s.enabled && s.id == slot.key.second && s.asset == i->slot.asset &&
                               s.properties == i->slot.properties;
                    };
                    if (order != frameOrder &&
                        std::none_of(owner->scripts.begin(), owner->scripts.end(), matches))
                        continue;
                }
            }
            visit(*i);
        }
    }
    void Callback(Instance &i, const char *name, bool presentation = false) {
        struct AnimationControlScope {
            Impl &s;
            bool previous;
            AnimationControlScope(Impl &v, const char *n) : s(v), previous(v.animationControl) {
                s.animationControl = std::strcmp(n, "fixedUpdate") == 0;
            }
            ~AnimationControlScope() { s.animationControl = previous; }
        } animationScope(*this, name);
        const bool destroying = std::strcmp(name, "destroy") == 0;
        struct AIRetirement {
            Impl &self;
            Instance &instance;
            bool retire, previous;
            AIRetirement(Impl &s, Instance &i, bool r)
                : self(s), instance(i), retire(r), previous(s.retiringAI) {
                if (retire) {
                    self.retiringAI = true;
                    self.bindingStates.ReleaseClaims(instance.entity, instance.slot.id);
                }
            }
            ~AIRetirement() {
                if (retire)
                    self.RetireAI(instance.entity, instance.slot.id);
                self.retiringAI = previous;
            }
        } aiRetirement{*this, i, destroying};
        if (destroying) {
            i.play.reset();
            SignalRetire({i.entity, i.slot.id});
        }
        if (i.fault)
            return;
        struct CallScope {
            Impl &s;
            CallScope(Impl &v) : s(v) {
                ++s.invocationDepth;
            }
            ~CallScope() { --s.invocationDepth; }
        } callScope(*this);
        Invocation invocation(*this, i, std::strcmp(name, "destroy") == 0);
        // A slot lookup can be a miss. Recording every attempt even with
        // script attribution disabled distorts comparisons between runtimes
        // that can prove absence at different points in dispatch.
        auto &profiler = PerformanceProfiler::Get();
        std::optional<ProfileScope> lifecycle, assetScope;
        if (profiler.Active() && profiler.ScriptAttribution()) {
            static ProfileLabel label("Script lifecycle callback");
            lifecycle.emplace(label);
            assetScope.emplace(AssetLabel(i));
        }
        currentOwner = i.entity;
        currentSlot = i.slot.id;
        polls = 0;
        auto fn = JS_GetPropertyStr(ctx, i.value, name);
        if (JS_IsException(fn)) {
            Error(i, name);
            return;
        }
        if (JS_IsFunction(ctx, fn)) {
            JUDAS_PROFILE_COUNTER("Script callback calls", 1, ProfileCounterMode::Sum);
            JSValue args[] = {JS_NewFloat64(ctx, delta), JS_NewFloat64(ctx, presentationAlpha)};
            auto result = JS_Call(ctx, fn, i.value, presentation ? 2 : 1, args);
            TraceBinding("callback", name, result);
            if (JS_IsException(result))
                Error(i, name);
            else if (JS_IsPromise(result)) {
                JS_ThrowTypeError(ctx, "async gameplay callbacks are unsupported");
                Error(i, name);
            }
            if (!i.fault && traceLifecycle && (!std::strcmp(name,"start") || !std::strcmp(name,"restore") ||
                                               !std::strcmp(name,"destroy")))
                std::fprintf(stderr,"CompiledScript owner=%llu slot=%llu phase=%s\n",
                             (unsigned long long)i.entity,(unsigned long long)i.slot.id,name);
            JS_FreeValue(ctx, result);
        } else if (i.loaded && !std::strcmp(name, "restore")) {
            // Absence is valid. Retain the result of normal dispatch for a
            // later fault without looking up a getter or proxy a second time.
            i.missingRestore = true;
        }
        if (traceSamples && !i.fault)
            TraceState(i, name);
        JS_FreeValue(ctx, fn);
    }
    void Stop() {
        if (stopping)
            return;
        stopping = true;
        std::vector<Instance *> order;
        for (auto &entry : instances)
            order.push_back(&entry.second);
        std::sort(order.begin(), order.end(), [](auto *a, auto *b) {
            return a->entity != b->entity ? a->entity < b->entity : a->order < b->order;
        });
        for (auto *i : order) {
            Callback(*i, "destroy");
            JS_FreeValue(ctx, i->value);
        }
        frameOrder.reset();
        instances.clear();
        signals.reset();
    }
    static JSValue Native(JSContext *c, JSValueConst, int argc, JSValueConst *argv);
    JSValue RuntimeOperation(const std::string &, int, JSValueConst *) override;
};
