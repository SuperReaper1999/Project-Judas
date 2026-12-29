#include "CollisionGeometry.h"
#include "GameWater.h"
#include "GameWaterWork.h"
#include "DisplacementSearch.h"
#include <algorithm>
#include <array>
#include <bitset>
#include <chrono>
#include <cmath>
#include <deque>
#include <limits>

namespace JudasWater {
float Grid::StaticOpening(int a,int b) const {
    if(a<0||b<0||a>=int(incident_.size())||b>=int(incident_.size()))return 0;
    for(int index:incident_[a]){
        const auto &face=faces_[index];
        if((face.a==a&&face.b==b)||(face.a==b&&face.b==a))return staticFaces_[index];
    }
    return 0;
}
float SolidVolume(const SolidBox &solid) {
    constexpr float pi = 3.14159265358979323846f;
    if (solid.kind == SolidBox::Kind::Sphere)
        return 4 * pi * solid.radius * solid.radius * solid.radius / 3;
    if (solid.kind == SolidBox::Kind::Capsule)
        return pi * solid.radius * solid.radius * 2 * solid.halfHeight +
               4 * pi * solid.radius * solid.radius * solid.radius / 3;
    if (solid.kind == SolidBox::Kind::Convex && solid.asset)
        return float(ShapeMassProperties(Shape::Cooked(solid.asset, "")).volume);
    return 8 * solid.half.x * solid.half.y * solid.half.z;
}
bool Grid::Inside(glm::vec3 p, const SolidBox &b) const {
    auto local = glm::conjugate(b.rotation) * (p - b.center);
    if (b.kind == SolidBox::Kind::Sphere)
        return glm::dot(local, local) <= b.radius * b.radius;
    if (b.kind == SolidBox::Kind::Capsule) {
        local.y -= glm::clamp(local.y, -b.halfHeight, b.halfHeight);
        return glm::dot(local, local) <= b.radius * b.radius;
    }
    if (b.kind == SolidBox::Kind::Convex) {
        RigidBody body;
        body.position = {};
        body.orientation = {1, 0, 0, 0};
        return b.asset &&
               PointGeometry(glm::dvec3(local), PrimitiveAt(Shape::Cooked(b.asset, ""), body, 0))
                   .contains;
    }
    const auto q = glm::abs(local);
    return glm::all(glm::lessThanEqual(q, b.half + glm::vec3(settings_.cellSize * 1e-5f)));
}
bool Grid::WetPoint(glm::vec3 world) const {
    if (cells_.empty() || !std::isfinite(glm::dot(world, world)))
        return false;
    auto p = ToLocal(world);
    const float h = settings_.cellSize;
    if (glm::any(glm::lessThan(p, glm::vec3(0))) ||
        glm::any(glm::greaterThanEqual(p, glm::vec3(settings_.cells) * h)))
        return false;
    const auto at = glm::ivec3(glm::floor(p / h));
    const int i = Index(at.x, at.y, at.z);
    if (cells_[i].water <= 0 || p.y >= waterHeight_[i])
        return false;
    auto sub =
        glm::clamp(glm::ivec3(glm::floor(glm::fract(p / h) * 4.f)), glm::ivec3(0), glm::ivec3(3));
    return !(samples_[i] & (std::uint64_t(1) << ((sub.z * 4 + sub.y) * 4 + sub.x)));
}
void Grid::ShiftOrigin(glm::dvec3 delta) {
    settings_.origin = glm::vec3(glm::dvec3(settings_.origin) - delta);
    for (auto &solid : solids_)
        solid.center = glm::vec3(glm::dvec3(solid.center) - delta);
}
void Grid::BakeStatic(const std::function<bool(glm::vec3)> &occupied) {
    BakeStaticLocal([&](glm::vec3 p) { return occupied && occupied(ToWorld(p)); });
}
void Grid::BakeStaticLocal(const std::function<bool(glm::vec3)> &occupied) {
    const float h = settings_.cellSize, volume = h * h * h;
    staticSamples_.assign(cells_.size(), 0);
    sealedAmbiguousCells_ = 0;
    for (int i = 0; i < int(cells_.size()); ++i) {
        unsigned solid = 0, bit = 0;
        for (int z = 0; z < 4; ++z)
            for (int y = 0; y < 4; ++y)
                for (int x = 0; x < 4; ++x, ++bit) {
                    const auto p =
                        Center(i) + h * ((glm::vec3(x, y, z) + .5f) / 4.f - .5f);
                    if (occupied && occupied(p)) {
                        staticSamples_[i] |= std::uint64_t(1) << bit;
                        ++solid;
                    }
                }
        // One pressure control cannot represent two disconnected pieces of
        // free space in one voxel. Seal that ambiguous static voxel rather
        // than inventing a route through a thin wall. No extra cut cells.
        const std::uint64_t free = ~staticSamples_[i];
        if (free && solid) {
            unsigned first = 0;
            while (!(free & (std::uint64_t(1) << first)))
                ++first;
            std::array<unsigned, 64> queue{};
            unsigned begin = 0, end = 1;
            queue[0] = first;
            std::uint64_t visited = std::uint64_t(1) << first;
            while (begin < end) {
                unsigned at = queue[begin++];
                int x = int(at % 4), y = int((at / 4) % 4), z = int(at / 16);
                for (int axis = 0; axis < 3; ++axis)
                    for (int sign : {-1, 1}) {
                        int coord = axis == 0 ? x : axis == 1 ? y : z;
                        if (coord + sign < 0 || coord + sign > 3)
                            continue;
                        unsigned other = unsigned(int(at) + sign * (axis == 0   ? 1
                                                                    : axis == 1 ? 4
                                                                                : 16));
                        auto bit = std::uint64_t(1) << other;
                        if ((free & bit) && !(visited & bit)) {
                            visited |= bit;
                            queue[end++] = other;
                        }
                    }
            }
            if (visited != free) {
                staticSamples_[i] = ~std::uint64_t(0);
                solid = 64;
                ++sealedAmbiguousCells_;
            }
        }
        auto &c = cells_[i];
        c.staticCapacity = c.capacity = volume * (64 - solid) / 64.f;
        if (c.water > c.capacity) {
            c.displaced += c.water - c.capacity;
            c.water = c.capacity;
        }
        if (!airInitialized_)
            c.airMass = 1.2 * std::max(0., double(c.capacity) - c.water);
    }
    for (std::size_t f = 0; f < faces_.size(); ++f) {
        const auto &face = faces_[f];
        const int a = (face.axis + 1) % 3, b = (face.axis + 2) % 3;
        const auto center = .5f * (Center(face.a) + Center(face.b));
        unsigned open = 0, bit = 0;
        std::uint16_t mask = 0;
        for (int u = 0; u < 4; ++u)
            for (int v = 0; v < 4; ++v, ++bit) {
                auto p = center;
                p[a] += h * ((u + .5f) / 4 - .5f);
                p[b] += h * ((v + .5f) / 4 - .5f);
                if (!occupied || !occupied(p)) {
                    ++open;
                    mask |= std::uint16_t(1) << bit;
                }
            }
        if (cells_[face.a].staticCapacity == 0 || cells_[face.b].staticCapacity == 0) {
            open = 0;
            mask = 0;
        }
        staticFaces_[f] = faces_[f].open = open / 16.f;
        staticFaceSamples_[f] = mask;
    }
    samples_ = staticSamples_;
    faceSamples_ = staticFaceSamples_;
    UpdateHeights();
}
bool Grid::Geometry(std::string &error) {
    const auto start = std::chrono::steady_clock::now();
    const float h = settings_.cellSize, volume = h * h * h;
    if (staticSamples_.empty())
        staticSamples_.assign(cells_.size(), 0);
    auto mask = staticSamples_;
    solidOwner_.assign(cells_.size(), -1);
    std::vector<SolidBox> local;
    for (auto box : solids_) {
        if (!(box.half.x > 0 && box.half.y > 0 && box.half.z > 0) ||
            !std::isfinite(glm::dot(box.half, box.half)) ||
            !std::isfinite(glm::dot(box.center, box.center)) ||
            !std::isfinite(glm::dot(box.velocity, box.velocity)) ||
            !std::isfinite(glm::dot(box.angularVelocity, box.angularVelocity)) ||
            ((box.kind == SolidBox::Kind::Sphere || box.kind == SolidBox::Kind::Capsule) &&
             (!(box.radius > 0) || !std::isfinite(box.radius) || !(box.halfHeight >= 0) ||
              !std::isfinite(box.halfHeight))) ||
            (box.kind == SolidBox::Kind::Convex && !box.asset) ||
            !(glm::dot(box.rotation, box.rotation) > 1e-10f &&
              std::isfinite(glm::dot(box.rotation, box.rotation)))) {
            error = "Invalid game-water solid shape or velocity.";
            return false;
        }
        box.center = ToLocal(box.center);
        box.rotation = glm::normalize(glm::conjugate(settings_.rotation) * box.rotation);
        local.push_back(box);
        auto ext = glm::abs(box.rotation * glm::vec3(box.half.x, 0, 0)) +
                   glm::abs(box.rotation * glm::vec3(0, box.half.y, 0)) +
                   glm::abs(box.rotation * glm::vec3(0, 0, box.half.z));
        if (glm::any(glm::lessThan(box.center + ext, glm::vec3(0))) ||
            glm::any(glm::greaterThan(box.center - ext, glm::vec3(settings_.cells) * h)))
            continue;
        const auto lo = glm::ivec3(glm::floor(glm::clamp(
            (box.center - ext) / h, glm::vec3(0), glm::vec3(settings_.cells - glm::ivec3(1)))));
        const auto hi = glm::ivec3(glm::floor(glm::clamp(
            (box.center + ext) / h, glm::vec3(0), glm::vec3(settings_.cells - glm::ivec3(1)))));
        for (int z = lo.z; z <= hi.z; ++z)
            for (int y = lo.y; y <= hi.y; ++y)
                for (int x = lo.x; x <= hi.x; ++x) {
                    int i = Index(x, y, z);
                    unsigned bit = 0;
                    for (int c = 0; c < 4; ++c)
                        for (int b = 0; b < 4; ++b)
                            for (int a = 0; a < 4; ++a, ++bit) {
                                const auto p =
                                    Center(i) + h * ((glm::vec3(a, b, c) + .5f) / 4.f - .5f);
                                if (Inside(p, box)) {
                                    mask[i] |= std::uint64_t(1) << bit;
                                    solidOwner_[i] = int(local.size()) - 1;
                                }
                            }
                }
    }
    samples_ = mask;
    faceSamples_ = staticFaceSamples_;
    for (std::size_t i = 0; i < cells_.size(); ++i) {
        auto &c = cells_[i];
        c.capacity = volume * (64 - std::bitset<64>(mask[i]).count()) / 64.f;
        if (c.water > c.capacity) {
            c.displaced += c.water - c.capacity;
            c.water = c.capacity;
        }
    }
    for (std::size_t f = 0; f < faces_.size(); ++f) {
        auto &face = faces_[f];
        face.open = staticFaces_[f];
        if (face.open == 0) {
            face.velocity = 0;
            continue;
        }
        if (mask[face.a] == staticSamples_[face.a] && mask[face.b] == staticSamples_[face.b])
            continue;
        unsigned bit = 0;
        std::uint16_t free = staticFaceSamples_[f];
        const auto center = .5f * (Center(face.a) + Center(face.b));
        int a = (face.axis + 1) % 3, b = (face.axis + 2) % 3;
        for (int u = 0; u < 4; ++u)
            for (int v = 0; v < 4; ++v, ++bit) {
                auto p = center;
                p[a] += h * ((u + .5f) / 4 - .5f);
                p[b] += h * ((v + .5f) / 4 - .5f);
                for (const auto &box : local)
                    if (Inside(p, box)) {
                        free &= ~(std::uint16_t(1) << bit);
                        break;
                    }
            }
        faceSamples_[f] = free;
        face.open = float(std::bitset<16>(free).count()) / 16.f;
        if (face.open == 0)
            face.velocity = 0;
    }
    stats_.geometryMs =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    return true;
}
void Grid::UpdateFields(JobSystem *jobs, Fields fields) {
    waterHeight_.resize(cells_.size());
    const float h = settings_.cellSize;
    static const auto layers = []() {
        std::array<std::uint64_t, 4> masks{};
        for (int y = 0; y < 4; ++y)
            for (int z = 0; z < 4; ++z)
                for (int x = 0; x < 4; ++x)
                    masks[y] |= std::uint64_t(1) << ((z * 4 + y) * 4 + x);
        return masks;
    }();
    const auto height = [&](int i) {
        const auto free = ~samples_[i];
        const auto count = std::bitset<64>(free).count();
        float level = Coordinates(i).y * h;
        double left = cells_[i].water;
        if (count > 0 && left > 0)
            for (int y = 0; y < 4; ++y) {
                double capacity =
                    double(cells_[i].capacity) * std::bitset<64>(free & layers[y]).count() / count;
                if (capacity <= 0)
                    continue;
                level = h * (Coordinates(i).y + y * .25f) +
                        h * .25f * float(std::min(1., left / capacity));
                left -= capacity;
                if (left <= 1e-14)
                    break;
            }
        waterHeight_[i] = level;
    };
    const auto heights = [&](std::size_t first, std::size_t end) {
        for (auto i = first; i < end; ++i)
            height(int(i));
    };
    // Size the output before dispatch. Velocity has its own output and
    // retains the original ordered incident-face accumulation.
    if (Detail::ParallelGrid(jobs, cells_.size())) {
        std::function<void()> velocity;
        if (fields == Fields::HeightAndVelocity)
            velocity = [&] { UpdateVelocity(); };
        Detail::GridRanges(*jobs, "Water sampled fields", cells_.size(), 1024, velocity, heights);
    } else {
        heights(0, cells_.size());
        if (fields == Fields::HeightAndVelocity)
            UpdateVelocity();
    }
}
float Grid::DryArea(std::size_t index) const {
    const auto &face = faces_[index];
    // Faces are stored from the lower to the upper grid coordinate. An
    // air-filled upper cell exposes its bottom opening. Compare material
    // occupancy directly, avoiding separately rounded world-plane positions.
    if (face.axis == 1)
        return cells_[face.b].water <= settings_.minimumMobileFraction * cells_[face.b].capacity
                   ? face.open
                   : 0;

    const auto samples = faceSamples_[index];
    if (samples == 0)
        return 0;
    const float level = std::max(waterHeight_[face.a], waterHeight_[face.b]);
    const float h = settings_.cellSize;
    // Both horizontal neighbours have the same chart Y centre. The four
    // samples at each elevation share the same wet/dry comparison. In the
    // (u, v) mask, Y is u on X faces and v on Z faces.
    const float centerY = ((face.a / settings_.cells.x) % settings_.cells.y + .5f) * h;
    const unsigned firstRow = face.axis == 0 ? 0x000f : 0x1111;
    const unsigned rowStride = face.axis == 0 ? 4 : 1;
    unsigned dry = 0;
    for (int y = 3; y >= 0; --y) {
        if (!(centerY + h * ((y + .5f) / 4 - .5f) >= level))
            break;
        dry |= firstRow << (y * rowStride);
    }
    return std::bitset<16>(samples & dry).count() / 16.f;
}
void Grid::ReleaseDisplacement() {
    // Explicit unresolved storage is quantity, not extra collision geometry.
    // Route it through connected free cells; retain it when no capacity exists.
    std::vector<int> seen(cells_.size(), -1), queue;
    Detail::DisplacementSearch search;
    for (int root = 0; root < int(cells_.size()); ++root) {
        if (cells_[root].displaced <= 1e-15)
            continue;
        // Commit only a proven first recipient that can take the whole
        // amount. Multiple recipients, solid exits and misses use FIFO.
        if (solidOwner_[root] < 0) {
            const int dest = search.Nearest(root, cells_, faces_, staticFaces_, incident_, queue);
            if (dest >= 0 && cells_[dest].capacity - cells_[dest].water >= cells_[root].displaced) {
                cells_[dest].water += cells_[root].displaced;
                cells_[root].displaced = 0;
                continue;
            }
        }
        queue.clear();
        queue.push_back(root);
        seen[root] = root;
        std::size_t at = 0;
        for (; at < queue.size() && cells_[root].displaced > 1e-15; ++at) {
            int i = queue[at];
            auto &target = cells_[i];
            const double amount = std::min(cells_[root].displaced,
                                           std::max(0., double(target.capacity) - target.water));
            target.water += amount;
            cells_[root].displaced -= amount;
            for (int f : incident_[i]) {
                auto face = faces_[f];
                int other = face.a == i ? face.b : face.a;
                // Start inside an excluded body, then exit through its old
                // static free-space graph. Never route through a static wall.
                const bool leavesOwner =
                    solidOwner_[root] >= 0 && solidOwner_[i] == solidOwner_[root] &&
                    (solidOwner_[other] == solidOwner_[root] || solidOwner_[other] < 0);
                if (staticFaces_[f] > 0 && cells_[other].staticCapacity > 0 &&
                    seen[other] != root && (faces_[f].open > 0 || leavesOwner)) {
                    seen[other] = root;
                    queue.push_back(other);
                }
            }
        }
        search.RecordWalk(at);
    }
}
} // namespace JudasWater
