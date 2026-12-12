#pragma once
#include "NativeUI.h"
// This side of the export ABI must build and run without an interpreter.
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <map>
#include <string_view>

namespace JudasFixed {
struct Retry {};
inline double finiteValue(double x) {
    if (!std::isfinite(x)) throw Retry{};
    return x;
}
inline std::string integerText(double value) {
    if (std::abs(finiteValue(value)) > 9007199254740991. || std::trunc(value) != value) throw Retry{};
    return std::to_string(static_cast<int64_t>(value));
}
inline std::string roundedText(double value) {
    // JavaScript rounds ties toward positive infinity, including negative halves.
    const double lower = std::floor(finiteValue(value));
    return integerText(value - lower >= .5 ? lower + 1 : lower);
}
template <size_t N> struct NumericRow {
    std::array<double, N> values{};
    double size() const { return double(values.size()); }
    unsigned index(double i) const {
        if (!(i >= 0 && i < size()) || double(unsigned(i)) != i) throw Retry{};
        return unsigned(i);
    }
    double &at(double i) { return values[index(i)]; }
    double get(double i) const { return finiteValue(values[index(i)]); }
    void set(double i, double value) { at(i) = finiteValue(value); }
};
// A callback owns its storage. Passing views preserves JS aliasing while
// keeping writes private until the callback commits its state and velocity.
struct IntBuffer {
    int32_t *data;
    size_t count;
    double size() const { return double(count); }
    int32_t &at(double i) const {
        if (!(i >= 0 && i < size()) || double(size_t(i)) != i) throw Retry{};
        return data[size_t(i)];
    }
    double get(double i) const { return at(i); }
    void set(double i, double x) const {
        double v = std::fmod(std::trunc(finiteValue(x)), 4294967296.);
        if (v > INT32_MAX) v -= 4294967296.;
        if (v < INT32_MIN) v += 4294967296.;
        at(i) = static_cast<int32_t>(v);
    }
};
using Row = NumericRow<4>; // Mixed fixed snapshot ABI stays four doubles.
struct State : NumericRow<16> {
    // Never persist a world pointer or round an entity ID through a double.
    std::array<uint64_t, 4> references{};
};
struct Module { std::string_view name, source; };
struct Property {
    std::string_view name;
    double initial;
    bool boolean = false;
};
struct Body {
    virtual void setVelocity(float x, float y, float z) = 0;
  protected:
    ~Body() = default;
};
struct Vector { double x, y, z; };
enum class InputRead { axis, held, pressed, released };
struct DataNode;
using ModuleState = std::map<const DataNode *, double>;
struct Contact {
    Vector normal, relativeVelocity, point;
    bool available;
    double normalImpulse;
};
struct Signal {
    std::string_view name;
    std::map<std::string_view, double> numbers;
    std::map<std::string_view, Vector> vectors;
    double number(std::string_view key) const {
        const auto it = numbers.find(key);
        if (it == numbers.end()) throw Retry{};
        return it->second;
    }
};
struct EntityQueries;
struct Motion {
    Vector position, velocity;
    const void *input = nullptr;
    double (*read)(const void *, InputRead, std::string_view) = nullptr;
    ModuleState *shared = nullptr;
    const EntityQueries *entities = nullptr;
    uint64_t owner = 0, other = 0;
    UIContext *ui = nullptr;
    const UIFields *fields = nullptr;
    bool documentFlag(unsigned index, DocumentFlag flag) const {
        if (!ui || !fields || index >= fields->documents.size()) throw Retry{};
        auto handle = fields->documents[index];
        return handle && ui->flag(handle,flag);
    }
    double action(InputRead op, std::string_view name) const {
        if (!read) throw Retry{};
        return finiteValue(read(input, op, name));
    }
};
inline float component(double value) {
    if (std::abs(finiteValue(value)) > std::numeric_limits<float>::max()) throw Retry{};
    return static_cast<float>(value);
}
struct Program {
    using FrameCallback = void (*)(State &, State &, const Motion &, double);
    std::string_view source;
    uint64_t body;
    double (*step)(std::array<Row, 2> &);
    bool standalone = false;
    void (*start)(Body &) = nullptr;
    Vector (*control)(const Motion &, double) = nullptr;
    // Class programs bind the owning slot and initialize a private state row.
    State initial{};
    Vector (*fixedUpdate)(State &, State &, const Motion &, double) = nullptr;
    size_t width = 4;
    const Property *properties = nullptr;
    size_t propertyCount = 0;
    const Module *modules = nullptr; // Entry first, then named imports.
    size_t moduleCount = 0;
    void (*collision)(const Contact &, Signal &) = nullptr;
    std::string_view subscription{};
    void (*receive)(State &, uint64_t, const Signal &) = nullptr;
    std::string_view restoredSubscription{};
    bool writesVelocity = true;
    bool readsVelocity = false;
    void (*ui)(UIContext &, UIPhase, State &, UIFields &) = nullptr;
    bool uiOnly = false;
    FrameCallback frame = nullptr, present = nullptr;
    bool clearViewOnDestroy = false;
    FrameCallback triggerEnter = nullptr;
    bool frameUI = false;
    std::array<std::string_view,16> stateNames{};
    void (*initialize)(State &, const State &) = nullptr;
    bool needsBody() const { return start || writesVelocity || readsVelocity; }
    State defaults() const {
        State result;
        for (size_t i = 0; i < propertyCount; ++i) result.values[i] = properties[i].initial;
        return result;
    }
    uint64_t target(uint64_t owner) const { return (fixedUpdate || collision) ? owner : body; }
};
struct ScriptAsset {
    std::string_view id, path, source;
    const Program *entry; // Null for a shared helper.
};
inline const ScriptAsset *project = nullptr;
inline size_t projectSize = 0;
inline const Program *compiled = nullptr;
inline const ScriptAsset *assetFor(std::string_view id) {
    for (size_t i = 0; i < projectSize; ++i)
        if (project[i].id == id) return &project[i];
    return nullptr;
}
inline const Program *entryFor(std::string_view id) {
    if (!project) return compiled;
    const auto *asset = assetFor(id);
    return asset ? asset->entry : nullptr;
}
inline bool only() {
    return project || (compiled && compiled->standalone) || std::getenv("JUDAS_NATIVE_ONLY") != nullptr;
}
class Instance {
    const Program &program;
    const uint64_t entity;
    State state, properties;
    bool started = false, failed = false;
    UIFields handles;
    bool pendingUI = true, restoredUI = false;
    std::string_view channel{};
    uint64_t ticks = 0;
    const bool trace = std::getenv("JUDAS_TRACE_FIXED") != nullptr;
  public:
    explicit Instance(const Program &p, uint64_t owner = 0)
        : program(p), entity(p.target(owner)), state(p.initial), properties(p.defaults()) {
        if (p.initialize) p.initialize(state,properties);
        if (trace) std::fprintf(stderr, "NativeFixed start body=%llu\n", (unsigned long long)body());
    }
    Instance(const Instance &) = delete;
    Instance &operator=(const Instance &) = delete;
    bool faulted() const { return failed; }
    void fault() { failed = true; }
    const Program &definition() const { return program; }
    uint64_t body() const { return entity; }
    std::string_view subscription() const { return channel; }
    void deliver(uint64_t sender, const Signal &signal) {
        State next = state;
        program.receive(next, sender, signal);
        state = next;
    }
    void configure(const State &values) {
        properties = values;
        if (!started && program.initialize) program.initialize(state,properties);
    }
    const UIFields &uiFields() const { return handles; }
    void runFrame(Program::FrameCallback callback, const Motion &motion, double dt) {
        State next = state;
        callback(next, properties, motion, dt);
        state = next;
    }
    const auto &snapshot() const { return state.values; }
    std::array<double, 4> fixedSnapshot() const {
        return {state.values[0], state.values[1], state.values[2], state.values[3]};
    }
    void traceState() const {
        for (size_t i = 0; i < program.width; ++i)
            std::fprintf(stderr, "%s%.17g", i ? "," : "", state.values[i]);
        std::fputc('\n', stderr);
    }
    void start(Body &target) {
        if (started) return;
        if (program.start) {
            program.start(target);
            if (trace) std::fprintf(stderr, "NativeFixed callback=start body=%llu\n",
                                    (unsigned long long)body());
        }
        channel = program.subscription;
        started = true;
    }
    void dispatch(UIContext &context, UIPhase phase) {
        if (!program.ui || failed) return;
        if (phase == UIPhase::Start) {
            if (!pendingUI) return;
            pendingUI = false;
            if (restoredUI) phase = UIPhase::Restore;
        }
        context.owner = entity;
        context.properties = &properties;
        program.ui(context, phase, state, handles);
        if (trace && phase != UIPhase::Update && phase != UIPhase::Frame && phase != UIPhase::Event)
            std::fprintf(stderr, "NativeUI owner=%llu phase=%s\n", (unsigned long long)body(),
                         phase == UIPhase::Start ? "start" : phase == UIPhase::Restore ? "restore" : "destroy");
    }
    void restore(const State &saved, uint64_t count) {
        pendingUI = restoredUI = true;
        handles = {};
        started = true; // Physics already contains the saved velocity.
        channel = program.restoredSubscription;
        state = saved;
        state.references = {};
        // Only the prefix is serialized. Restore constructor defaults for
        // per-instance fields even when reusing a live machine.
        for (size_t i = program.width; i < state.values.size(); ++i)
            state.values[i] = program.initial.values[i];
        ticks = count;
        if (trace && !program.collision) {
            if (project) std::fprintf(stderr, "body=%llu ", (unsigned long long)body());
            std::fprintf(stderr, "NativeFixed restored ticks=%llu state=", (unsigned long long)ticks);
            traceState();
        }
    }
    uint64_t count() const { return ticks; }
    bool tick(double dt, double x, double z, double speed,
              Body *target = nullptr, const Motion *motion = nullptr) {
        auto next = state;
        try {
            // Commit neither state nor motion if either generated function rejects.
            if (!program.fixedUpdate) {
                std::array<Row, 2> args{Row{{dt, x, z, speed}}, Row{fixedSnapshot()}};
                finiteValue(program.step(args));
                for (size_t i = 0; i < 4; ++i) next.values[i] = args[1].values[i];
            }
            if (program.fixedUpdate || program.control) {
                if ((!target && program.writesVelocity) || !motion) return false;
                const auto v = program.fixedUpdate ? program.fixedUpdate(next, properties, *motion, dt)
                                                   : program.control(*motion, dt);
                if (program.writesVelocity) target->setVelocity(component(v.x), component(v.y), component(v.z));
            }
        } catch (const Retry &) {
            return false;
        }
        state = next;
        ++ticks;
        if (trace && !program.collision) {
            if (project) std::fprintf(stderr, "body=%llu ", (unsigned long long)body());
            std::fprintf(stderr, "NativeFixed tick=%llu state=", (unsigned long long)ticks);
            traceState();
        }
        return true;
    }
    ~Instance() {
        if (trace) std::fprintf(stderr, "NativeFixed stop ticks=%llu\n", (unsigned long long)ticks);
    }
};
}
