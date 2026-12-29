#include "GameWater.h"
#include <algorithm>
#include <chrono>
#include <cmath>

namespace JudasWater {
void Grid::ApplyWind(float seconds, const WindStress &stress) {
    if (cells_.empty() || !stress || !(seconds > 0 && seconds <= .1f))
        return;
    if (!airInitialized_) {
        UpdateHeights();
        ClassifyAir();
        airInitialized_ = true;
    }
    // Body coupling and scripted impulses can change face momentum after
    // the last solve. Read the same current here as on a freshly loaded grid.
    UpdateVelocity();
    const auto n = settings_.cells;
    const auto rotation = settings_.rotation;
    const float h = settings_.cellSize;
    // Do not drive submerged layers or pressurised cavities. A full voxel can
    // have atmospheric gas on its upper face instead of inside it.
    auto surface = [&](int x, int z) {
        const auto vented = [&](int i) {
            const int air = cells_[i].air;
            return air >= 0 && air < int(air_.size()) && air_[air].atmosphere;
        };
        for (int y = n.y - 1; y >= 0; --y) {
            const int i = Index(x, y, z);
            float height;
            if (!CellSurface(i, height))
                continue;
            if (vented(i))
                return i;
            if (y + 1 < n.y && vented(Index(x, y + 1, z)))
                for (int f : incident_[i])
                    if (faces_[f].axis == 1 && faces_[f].a == i && faces_[f].open > 0)
                        return i;
            break;
        }
        return -1;
    };
    // One local weather query per wet patch. Sample the nearest wet column
    // to its centre so a narrow channel is not driven by a point on land.
    const int nx = std::min(n.x, 4), nz = std::min(n.z, 4);
    for (int b = 0; b < nz; ++b)
        for (int a = 0; a < nx; ++a) {
            const int x0 = a*n.x/nx, x1 = (a+1)*n.x/nx, z0 = b*n.z/nz, z1 = (b+1)*n.z/nz;
            int sample = -1;
            double closest = 0;
            for (int z=z0; z<z1; ++z)
                for (int x=x0; x<x1; ++x) {
                    const double dx = 2*x+1-x0-x1, dz = 2*z+1-z0-z1, d = dx*dx + dz*dz;
                    if (sample >= 0 && d >= closest)
                        continue;
                    const int i = surface(x, z);
                    if (i >= 0) {
                        sample = i;
                        closest = d;
                    }
                }
            if (sample < 0)
                continue;
            auto point = Center(sample);
            point.y = waterHeight_[sample];
            auto force = glm::conjugate(rotation) * stress(ToWorld(point), rotation * velocity_[sample]);
            force.y = 0;
            const float magnitude = glm::length(force);
            if (!(magnitude > 0) || !std::isfinite(magnitude))
                continue;
            for (int z=z0; z<z1; ++z)
                for (int x=x0; x<x1; ++x) {
                    const int i = surface(x, z);
                    if (i < 0)
                        continue;
                    // Cap the response at 2 m/s². Couple at least a quarter
                    // layer of inertia so a trace of liquid cannot launch a jet.
                    const double depth = std::max(.25 * h, cells_[i].water / (h*h));
                    const float scale = float(std::min(2. / magnitude, 1. / (depth * settings_.density)));
                    const auto delta = force * (seconds * scale);
                    for (int f : incident_[i]) {
                        auto &face = faces_[f];
                        if (face.axis != 1 && face.open > 0)
                            face.velocity += .5f * delta[face.axis];
                    }
                }
        }
}

void Grid::UpdateVelocity() {
    std::fill(velocity_.begin(), velocity_.end(), glm::vec3(0));
    std::vector<glm::vec3> weights(cells_.size(), glm::vec3(0));
    // The top vents air, not water. Its exterior water face has zero
    // normal velocity and is absent from faces_. Include it when averaging
    // at the top cell centre, or a downward trace clamped to that row
    // copies the bottom-face velocity back in as fresh vertical inflow.
    const auto n = settings_.cells;
    for (int z = 0; z < n.z; ++z)
        for (int x = 0; x < n.x; ++x)
            weights[Index(x, n.y - 1, z)].y = 1;
    for (auto f : faces_)
        if (f.open > 0) {
            velocity_[f.a][f.axis] += f.open * f.velocity;
            velocity_[f.b][f.axis] += f.open * f.velocity;
            weights[f.a][f.axis] += f.open;
            weights[f.b][f.axis] += f.open;
        }
    for (std::size_t i = 0; i < cells_.size(); ++i) {
        // Use the same mobile-water criterion as face advection. A drained
        // upper cell can retain an arbitrarily small residue. Reconstructing
        // a full velocity there feeds free-fall back into the wet cell below
        // on every trace, even after the surface has come to rest.
        if (cells_[i].water <= settings_.minimumMobileFraction * cells_[i].capacity) {
            velocity_[i] = {};
            continue;
        }
        for (int a = 0; a < 3; ++a)
            velocity_[i][a] = weights[i][a] > 0 ? velocity_[i][a] / weights[i][a] : 0;
    }
}
void Grid::AdvectVelocity(float dt, std::size_t first, std::size_t end) {
    const float h = settings_.cellSize;
    const auto gravity = glm::conjugate(settings_.rotation) * settings_.gravity;
    // Semi-Lagrangian Eulerian velocity transport. It is deliberately low-order
    // and numerically diffusive; authoritative water quantity is separate.
    auto sample = [&](glm::vec3 p) {
        p = p / h - .5f;
        const auto at = glm::ivec3(glm::floor(p));
        const auto t = glm::fract(p);
        // Clamp the two endpoints once per axis. Walk the same eight
        // x-major taps in order, including repeated taps at a boundary.
        const auto n = settings_.cells;
        const auto lo = glm::clamp(at, glm::ivec3(0), n - 1);
        const auto hi = glm::clamp(at + 1, glm::ivec3(0), n - 1);
        glm::vec3 value(0);
        for (int z = 0; z < 2; ++z)
            for (int y = 0; y < 2; ++y) {
                const int row = ((z ? hi.z : lo.z) * n.y + (y ? hi.y : lo.y)) * n.x;
                for (int x = 0; x < 2; ++x)
                    value += velocity_[row + (x ? hi.x : lo.x)] *
                             ((x ? t.x : 1 - t.x) * (y ? t.y : 1 - t.y) * (z ? t.z : 1 - t.z));
            }
        return value;
    };
    for (auto i = first; i < end; ++i) {
        auto &f = faces_[i];
        if (f.open == 0 ||
            (cells_[f.a].water <= settings_.minimumMobileFraction * cells_[f.a].capacity &&
             cells_[f.b].water <= settings_.minimumMobileFraction * cells_[f.b].capacity)) {
            f.velocity = 0;
            continue;
        }
        const auto p = .5f * (Center(f.a) + Center(f.b));
        const auto velocity = sample(p);
        f.velocity = sample(p - dt * velocity)[f.axis] +
                     dt * (gravity_.empty() ? gravity[f.axis]
                                            : (glm::conjugate(settings_.rotation) *
                                               (.5f * (gravity_[f.a] + gravity_[f.b])))[f.axis]);
    }
}
void Grid::Transport(float dt) {
    const auto start = std::chrono::steady_clock::now();
    const double area = settings_.cellSize * settings_.cellSize;
    std::vector<double> transfer(faces_.size()), incoming(cells_.size()), outgoing(cells_.size());
    bool fixedPasses = false;
    std::size_t active = 0;
    for (std::size_t f = 0; f < faces_.size(); ++f) {
        auto face = faces_[f];
        const auto &donor = cells_[face.velocity >= 0 ? face.a : face.b];
        double fraction = donor.capacity > 0 ? std::min(1., donor.water / donor.capacity) : 0;
        transfer[f] = face.velocity * face.open * area * dt * fraction;
        active += transfer[f] != 0;
        // Even -0 compares >= 0. With no water at a, this face's
        // outgoing scale stays zero and keeps all limiter passes active.
        if (transfer[f] == 0 && cells_[face.a].water == 0)
            fixedPasses = true;
    }
    // Monotone paired flux limiting enforces finite inventory/capacity.
    constexpr unsigned passes = 24;
    auto limits = [&] {
        // Every face incident to a cell uses the same inventory and capacity
        // limits. Convert the reductions once per cell without changing the
        // face accumulation order or when the limiter terminates.
        for (std::size_t i = 0; i < cells_.size(); ++i) {
            const auto &cell = cells_[i];
            const double out = outgoing[i];
            incoming[i] =
                std::max(0., double(cell.capacity) -
                                 (gasReserve_.empty() ? 0 : gasReserve_[i]) - cell.water + out) /
                std::max(incoming[i], 1e-30);
            outgoing[i] = cell.water / std::max(out, 1e-30);
        }
    };
    if (fixedPasses) {
        // Zero transfers cannot affect these sums or terminate iteration.
        // Scales are nonnegative, so each nonzero transfer keeps its direction
        // until it vanishes. Keep face order for reductions and final writes.
        struct Flux {
            int from, to;
            double quantity;
        };
        std::vector<Flux> flux;
        flux.reserve(active);
        for (std::size_t f = 0; f < faces_.size(); ++f) {
            const double q = transfer[f];
            if (q != 0) {
                const auto &face = faces_[f];
                flux.push_back({q >= 0 ? face.a : face.b, q >= 0 ? face.b : face.a, q});
            }
        }
        for (unsigned iteration = 0; iteration < passes; ++iteration) {
            std::fill(incoming.begin(), incoming.end(), 0);
            std::fill(outgoing.begin(), outgoing.end(), 0);
            for (const auto &v : flux) {
                outgoing[v.from] += std::abs(v.quantity);
                incoming[v.to] += std::abs(v.quantity);
            }
            limits();
            for (auto &v : flux)
                v.quantity *= std::min({1., outgoing[v.from], incoming[v.to]});
        }
        std::size_t next = 0;
        for (auto &q : transfer)
            if (q != 0)
                q = flux[next++].quantity;
    } else {
        // Zero faces can still decide early termination on these grids.
        for (unsigned iteration = 0; iteration < passes; ++iteration) {
            std::fill(incoming.begin(), incoming.end(), 0);
            std::fill(outgoing.begin(), outgoing.end(), 0);
            for (std::size_t f = 0; f < faces_.size(); ++f) {
                auto face = faces_[f];
                double q = transfer[f];
                outgoing[q >= 0 ? face.a : face.b] += std::abs(q);
                incoming[q >= 0 ? face.b : face.a] += std::abs(q);
            }
            limits();
            bool changed = false;
            for (std::size_t f = 0; f < faces_.size(); ++f) {
                auto face = faces_[f];
                double &q = transfer[f];
                int donor = q >= 0 ? face.a : face.b, receiver = q >= 0 ? face.b : face.a;
                double scale = std::min({1., outgoing[donor], incoming[receiver]});
                changed |= scale < 1. - 1e-10;
                q *= scale;
            }
            if (!changed)
                break;
        }
    }
    for (std::size_t f = 0; f < faces_.size(); ++f) {
        auto face = faces_[f];
        cells_[face.a].water -= transfer[f];
        cells_[face.b].water += transfer[f];
    }
    for (auto &c : cells_) {
        if (c.water > c.capacity) {
            c.displaced += c.water - c.capacity;
            c.water = c.capacity;
        }
        if (c.water < 0 && c.water > -1e-12)
            c.water = 0; // binary64 summation roundoff only
    }
    // A partly filled voxel is a mixed region at this resolution, not an
    // impermeable water film across its entire lower face. Let dense water
    // settle through that mixture while the same volume of gas rises. Without
    // this subgrid phase slip, numerical interface diffusion can strand a
    // compressed gas layer below a second, disconnected free-surface layer.
    // The gravity speed sets the finite exchange rate. This is a dissipative
    // unresolved phase closure, not a pressure clamp or discarded material.
    const auto gravity = glm::conjugate(settings_.rotation) * settings_.gravity;
    const double drift = std::sqrt(std::abs(gravity.y) * settings_.cellSize) * dt * area;
    for (const auto &face : faces_) {
        if (face.axis != 1 || face.open <= 0)
            continue;
        auto &lower = cells_[face.a];
        auto &upper = cells_[face.b];
        const double lowerGas = std::max(0., double(lower.capacity) - lower.water);
        const double upperGas = std::max(0., double(upper.capacity) - upper.water);
        if (lowerGas <= 0 || upperGas <= 0 || lower.capacity <= 0 || upper.capacity <= 0)
            continue;
        const double quantity = std::min(
            {lowerGas, upper.water,
             (gravity_.empty() ? drift
                               : std::sqrt(std::abs((glm::conjugate(settings_.rotation) *
                                                     (.5f * (gravity_[face.a] + gravity_[face.b])))
                                                        .y) *
                                           settings_.cellSize) *
                                     dt * area) *
                 face.open * std::min(lowerGas / lower.capacity, upper.water / upper.capacity)});
        // Form the bounded fraction first. With a trace of trapped gas,
        // (mass * volume) can round to a subnormal that, on division,
        // withdraws more than the donor owns and makes the grid unsavable.
        const double gasMass = lower.airMass * (quantity / lowerGas);
        lower.water += quantity;
        upper.water -= quantity;
        lower.airMass -= gasMass;
        upper.airMass += gasMass;
    }
    stats_.transportMs +=
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
}
} // namespace JudasWater
