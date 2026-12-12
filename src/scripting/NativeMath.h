#pragma once
#include "NativeFixed.h"
#include <algorithm>
#include <charconv>
#include <string>

namespace JudasFixed {
struct Quaternion { double w, x, y, z; };
struct ScaledTransform { Vector position; Quaternion rotation; Vector scale; };
struct RigidTransform { Vector position; Quaternion rotation; bool unitScale = true; };
inline Quaternion withW(Vector v, double w) { return {w, v.x, v.y, v.z}; }
inline Vector xyz(Quaternion q) { return {q.x, q.y, q.z}; }
inline double numberSign(double x) {
    return x == 0 || std::isnan(x) ? x : std::copysign(1., x);
}
inline double nonzero(double v, double fallback) {
    return v == 0 || std::isnan(v) ? fallback : v;
}
// JS rounds halfway cases away from zero. Exact binary halfway values
// at two decimals are odd eighths. to_chars rounds .125 and .625 down.
inline std::string fixedTwo(double v) {
    if (v == 0) return "0.00";
    if (std::isnan(v)) return "NaN";
    if (std::isinf(v)) return v < 0 ? "-Infinity" : "Infinity";
    char buf[64];
    const auto n = std::abs(v);
    const auto result = n >= 1e21 ?
        std::to_chars(buf, buf + sizeof buf, v, std::chars_format::scientific) :
        std::to_chars(buf, buf + sizeof buf, v, std::chars_format::fixed, 2);
    if (result.ec != std::errc{}) throw Retry{};
    if (std::fmod(n, .5) == .125 && result.ptr[-1] == '2') ++result.ptr[-1];
    return {buf, result.ptr};
}
}
