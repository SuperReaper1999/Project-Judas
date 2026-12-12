#pragma once
// This side of the export ABI must build and run without an interpreter.
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <string_view>

namespace JudasFixed {
struct Retry {};
inline double finiteValue(double x) {
    if (!std::isfinite(x)) throw Retry{};
    return x;
}
struct Row {
    std::array<double, 4> values{};
    double size() const { return double(values.size()); }
    double &at(double i) {
        if (!(i >= 0 && i < size()) || double(unsigned(i)) != i) throw Retry{};
        return values[unsigned(i)];
    }
    double get(double i) { return finiteValue(at(i)); }
    void set(double i, double value) { at(i) = finiteValue(value); }
};
struct Body {
    virtual void setVelocity(float x, float y, float z) = 0;
  protected:
    ~Body() = default;
};
struct Vector { double x, y, z; };
struct Motion { Vector position, velocity; };
inline float component(double value) {
    if (std::abs(finiteValue(value)) > std::numeric_limits<float>::max()) throw Retry{};
    return static_cast<float>(value);
}
struct Program {
    std::string_view source;
    uint64_t body;
    double (*step)(std::array<Row, 2> &);
    bool standalone = false;
    void (*start)(Body &) = nullptr;
    Vector (*control)(const Motion &, double) = nullptr;
    // Class programs bind the owning slot and initialize a private state row.
    Row initial{};
    Vector (*fixedUpdate)(Row &, const Motion &, double) = nullptr;
    uint64_t target(uint64_t owner) const { return fixedUpdate ? owner : body; }
};
inline const Program *compiled = nullptr;
inline bool only() {
    return (compiled && compiled->standalone) || std::getenv("JUDAS_NATIVE_ONLY") != nullptr;
}
class Instance {
    const Program &program;
    const uint64_t entity;
    Row state;
    bool started = false;
    uint64_t ticks = 0;
    const bool trace = std::getenv("JUDAS_TRACE_FIXED") != nullptr;
  public:
    explicit Instance(const Program &p, uint64_t owner = 0)
        : program(p), entity(p.target(owner)), state(p.initial) {
        if (trace) std::fprintf(stderr, "NativeFixed start body=%llu\n", (unsigned long long)body());
    }
    Instance(const Instance &) = delete;
    Instance &operator=(const Instance &) = delete;
    uint64_t body() const { return entity; }
    const auto &snapshot() const { return state.values; }
    void start(Body &target) {
        if (started) return;
        if (program.start) {
            program.start(target);
            if (trace) std::fprintf(stderr, "NativeFixed callback=start body=%llu\n",
                                    (unsigned long long)body());
        }
        started = true;
    }
    void restore(const Row &saved, uint64_t count) {
        started = true; // Physics already contains the saved velocity.
        state = saved;
        ticks = count;
        if (trace)
            std::fprintf(stderr, "NativeFixed restored ticks=%llu state=%.17g,%.17g,%.17g,%.17g\n",
                         (unsigned long long)ticks, state.values[0], state.values[1],
                         state.values[2], state.values[3]);
    }
    uint64_t count() const { return ticks; }
    bool tick(double dt, double x, double z, double speed,
              Body *target = nullptr, const Motion *motion = nullptr) {
        std::array<Row, 2> args{Row{{dt, x, z, speed}}, state};
        try {
            // Commit neither state nor motion if either generated function rejects.
            if (!program.fixedUpdate) finiteValue(program.step(args));
            if (program.fixedUpdate || program.control) {
                if (!target || !motion) return false;
                const auto v = program.fixedUpdate ? program.fixedUpdate(args[1], *motion, dt)
                                                   : program.control(*motion, dt);
                target->setVelocity(component(v.x), component(v.y), component(v.z));
            }
        } catch (const Retry &) {
            return false;
        }
        state = args[1];
        ++ticks;
        if (trace)
            std::fprintf(stderr, "NativeFixed tick=%llu state=%.17g,%.17g,%.17g,%.17g\n",
                         (unsigned long long)ticks, state.values[0], state.values[1],
                         state.values[2], state.values[3]);
        return true;
    }
    ~Instance() {
        if (trace) std::fprintf(stderr, "NativeFixed stop ticks=%llu\n", (unsigned long long)ticks);
    }
};
}
