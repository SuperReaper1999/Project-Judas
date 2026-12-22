#include "BuildIdentity.h"
#include "PhysicsWorld.h"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <limits>
#include <memory>
#include <random>
#include <sstream>

// A process owns exactly one isolated rigid body experiment. The caller owns
// scoring and control. Recreate the world so no solver or sleep history leaks.
namespace {
struct Settings {
    float range, separation, boundary, acceleration, positionTolerance, speedTolerance;
    int repeat, limit, hold;

    bool Valid() const {
        return range > 0 && range <= 100 && separation >= 0 && separation < 2 * range &&
               boundary >= range && boundary <= 1000 && acceleration > 0 && acceleration <= 100 &&
               positionTolerance >= 0 && positionTolerance <= boundary && speedTolerance >= 0 &&
               speedTolerance <= 100 && repeat >= 1 && repeat <= 120 && limit >= 1 && limit <= 36000 &&
               hold >= 1 && hold <= limit;
    }
};

struct Experiment {
    PhysicsWorld world;
    Settings config;
    BodyHandle body;
    float x = 0, speed = 0, target = 0;
    int tick = 0, stable = 0;
    const char *reason = nullptr;

    bool Init(uint32_t seed, Settings settings) {
        config = settings;
        std::mt19937 rng(seed);
        auto sample = [&] {
            return -config.range + (2 * config.range - config.separation) *
                (static_cast<float>(rng() >> 8) / 16777216.f);
        };
        x = sample();
        target = sample();
        if (x > target)
            std::swap(x, target);
        target += config.separation;
        if (rng() & 1)
            std::swap(x, target);
        if (!world.Init())
            return false;
        body = world.CreateDynamicSphere({x, 0, 0}, .25f, 1, .6f, 0);
        return body.IsValid();
    }

    void Observe(float applied) const {
        std::cout << "state " << tick << ' ' << x << ' ' << speed << ' ' << target << ' '
                  << applied << ' ' << stable << ' ' << (reason ? reason : "running") << '\n';
    }

    void Step(float applied) {
        constexpr float dt = 1.f / 120;
        for (int i = 0; i < config.repeat && !reason; ++i) {
            world.ApplyLinearAcceleration(body, {applied * config.acceleration, 0, 0}, dt);
            world.Step(dt);
            ++tick;
            x = world.GetTransform(body).position.x;
            speed = world.GetLinearVelocity(body).x;
            if (!std::isfinite(x) || !std::isfinite(speed)) {
                reason = "invalid";
                std::cout << "error invalid-state\n";
                return;
            }
            stable = std::abs(x - target) <= config.positionTolerance &&
                     std::abs(speed) <= config.speedTolerance ? stable + 1 : 0;
            if (std::abs(x) > config.boundary)
                reason = "boundary";
            else if (stable >= config.hold)
                reason = "settled";
            else if (tick >= config.limit)
                reason = "timeout";
        }
        Observe(applied);
    }
};

template <class T> bool Number(std::istringstream &in, T &value) {
    std::string token;
    if (!(in >> token))
        return false;
    const auto end = token.data() + token.size();
    const auto parsed = std::from_chars(token.data(), end, value);
    return parsed.ec == std::errc{} && parsed.ptr == end && std::isfinite(value);
}

template <class... T> bool Parse(std::istringstream &in, T &...values) {
    std::string extra;
    return (Number(in, values) && ...) && !(in >> extra);
}
} // namespace

int main(int argc, char **argv) {
    if (HandleBuildIdentityArguments(argc, argv, "physics_runner"))
        return 0;
    if (argc != 2 || std::string(argv[1]) != "--axis-v1") {
        std::cerr << "usage: judas_physics_runner --axis-v1 (see PHYSICS_RUNNER.md)\n";
        return 2;
    }
    std::unique_ptr<Experiment> active;
    std::cout << std::setprecision(std::numeric_limits<float>::max_digits10) << "axis-v1 120\n";
    char line[257];
    while (std::cin.getline(line, sizeof line)) {
        std::istringstream in(std::string(line, static_cast<size_t>(std::cin.gcount()) - (std::cin.eof() ? 0 : 1)));
        std::string op;
        in >> op;
        if (op == "close" && Parse(in)) {
            active.reset();
            std::cout << "closed\n";
            return 0;
        }
        if (op == "reset") {
            Settings s{};
            long long seed;
            if (!Parse(in, seed, s.range, s.separation, s.boundary, s.acceleration, s.positionTolerance,
                       s.speedTolerance, s.repeat, s.limit, s.hold) || seed < 0 || seed > UINT32_MAX || !s.Valid()) {
                std::cout << "error settings\n";
                continue;
            }
            auto next = std::make_unique<Experiment>();
            if (!next->Init(static_cast<uint32_t>(seed), s)) {
                std::cout << "error initialization\n";
                continue;
            }
            active = std::move(next);
            active->Observe(0);
        } else if (op == "step") {
            int expected;
            double action;
            if (!Parse(in, expected, action) || !std::isfinite(action))
                std::cout << "error action\n";
            else if (!active || active->reason)
                std::cout << "error inactive\n";
            else if (expected != active->tick)
                std::cout << "error tick\n";
            else
                active->Step(static_cast<float>(std::clamp(action, -1., 1.)));
        } else {
            std::cout << "error command\n";
        }
    }
    if (!std::cin.eof()) {
        std::cout << "error line-too-long\n";
        return 2;
    }
}
