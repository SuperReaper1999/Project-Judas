#pragma once
#include "NativeMath.h"
#include <vector>
#include <initializer_list>
#include <stdexcept>
#include <string>

namespace JudasFixed {
enum class Component { wheel, powertrain };

// References and child snapshots are local to one callback. Resolve each
// component against the live world, never against saved pointers to bodies.
struct QueryFilter {
    bool sensors, explicitLayers;
    std::initializer_list<std::string_view> include, exclude, requiredTags, excludedTags;
    std::initializer_list<uint64_t> ignored;
};
struct QueryHit {
    bool hit, initialOverlap;
    uint64_t owner;
    Vector point, normal;
    double distance, fraction;
    const QueryHit &require() const {
        if (!hit) throw Retry{};
        return *this;
    }
};
struct PlanarVertices {
    struct Point { double x, y; };
    std::vector<Point> points;
    Point at(double i) const {
        if (!(i >= 0 && i < points.size()) || double(size_t(i)) != i) throw Retry{};
        return points[size_t(i)];
    }
};
struct PlanarSnapshot {
    bool present = false, lockRotation = false, oneWay = false;
    double radius = 0;
    std::string_view kind;
    Vector normal{};
    PlanarVertices vertices;
    const PlanarSnapshot &require() const {
        if (!present) throw Retry{};
        return *this;
    }
};
struct AnimationSnapshot {
    bool present = false, ready = false, playing = false, finished = false;
    std::string clip, error;
    std::vector<std::string> events;
    const AnimationSnapshot &require() const {
        if (!present) throw Retry{};
        return *this;
    }
};
struct CharacterState {
    Vector velocity, actualDisplacement, supportNormal, supportVelocity, gravity, up;
    bool supported, collided;
};
struct FluidSample {
    double immersion, density;
    Vector velocity, acceleration;
};
struct EntityQueries {
    virtual bool characterExists(uint64_t id) const = 0;
    virtual CharacterState characterState(uint64_t id) const = 0;
    virtual void characterVelocity(uint64_t id, Vector value) const = 0;
    virtual void characterAccelerate(uint64_t id, Vector value) const = 0;
    virtual FluidSample fluidSample(Vector point, Vector up, double halfHeight, double radius, Vector tangent) const = 0;
    virtual AnimationSnapshot animation(uint64_t owner) const = 0;
    virtual bool flippedX(uint64_t owner) const = 0;
    virtual void play(uint64_t owner, std::string_view clip, double time, bool playing, bool loop) const = 0;
    virtual QueryHit castCircle2D(double radius, RigidTransform transform, Vector direction,
                                  double maximum, QueryFilter filter) const = 0;
#include "NativeBodyAccess.inc"
    virtual QueryHit cast(bool sphere, Vector origin, double radius, Vector direction,
                          double maximum, QueryFilter filter) const = 0;
    virtual QueryHit castCapsule2D(double radius, double halfHeight, RigidTransform transform,
                                   Vector direction, double maximum, QueryFilter filter) const = 0;
    virtual Vector pointVelocity(uint64_t id, Vector point) const = 0;
    virtual void flipSpriteX(uint64_t id, bool flip) const = 0;
    virtual int64_t counter(std::string_view key, int64_t fallback) const = 0;
    virtual void setCounter(std::string_view key, double value) const = 0;
    virtual void setVisible(uint64_t owner, bool visible) const = 0;
    bool matchesPlanar(uint64_t other, std::string_view kind) const {
        if (!other || !exists(other)) return false;
        const auto snapshot = body2D(other);
        return snapshot.present && snapshot.kind == kind;
    }
    virtual Vector gravity(Vector point) const = 0;
    virtual void kinematic(uint64_t owner, Vector linear, Vector angular) const = 0;
    virtual bool exists(uint64_t) const = 0;
    virtual std::vector<uint64_t> children(uint64_t) const = 0;
    virtual bool has(uint64_t, Component) const = 0;
    virtual Vector mount(uint64_t) const = 0;
    virtual Vector velocity(uint64_t) const = 0;
    virtual Vector planarNormal(uint64_t) const = 0;
    virtual RigidTransform transform(uint64_t, bool presented = false) const = 0;
    virtual void setTransform(uint64_t, RigidTransform) const = 0;
    virtual void setView(RigidTransform, double fov, double nearPlane, double farPlane,
                         bool orthographic, double height) const = 0;
  protected:
    ~EntityQueries() = default;
};
inline const EntityQueries &queries(const Motion &motion) {
    if (!motion.entities) throw Retry{};
    return *motion.entities;
}
// A Character is a live handle. Only the explicit .state getter takes a snapshot.
struct CharacterRef {
    const EntityQueries &world;
    uint64_t id;
    bool present() const { return world.characterExists(id); }
    CharacterState state() const { return world.characterState(id); }
};
struct EntityList;
struct EntityRef {
    const EntityQueries *world;
    uint64_t id;
    bool valid() const { return world->exists(id); }
    void requireValid() const { if (!valid()) throw Retry{}; }
    EntityList children() const;
    Vector velocity() const { return world->velocity(id); }
    RigidTransform transform() const { return world->transform(id); }
    Vector mount() const { return world->mount(id); }
    bool has(Component c) const { requireValid(); return world->has(id, c); }
};
inline EntityRef entityRef(const Motion &motion, uint64_t id) {
    // world.entity(id) constructs a handle even when the object has gone.
    // The validity test and component reads resolve against the live world.
    if (!id) throw Retry{};
    return {&queries(motion), id};
}
struct EntityList {
    const EntityQueries *world;
    std::vector<uint64_t> ids;
    double size() const { return double(ids.size()); }
    EntityRef at(double index) const {
        if (!(index >= 0 && index < size()) || double(size_t(index)) != index) throw Retry{};
        return {world, ids[size_t(index)]};
    }
    EntityList filter(Component component, bool present) && {
        ids.erase(std::remove_if(ids.begin(), ids.end(), [&](auto id) {
            return world->has(id, component) != present;
        }), ids.end());
        return std::move(*this);
    }
    EntityList filter(Component component, bool present) const & {
        return EntityList(*this).filter(component, present);
    }
    double minimumMount(double Vector::*component) const {
        double minimum = std::numeric_limits<double>::infinity();
        for (auto id : ids)
            if (world->has(id, Component::wheel))
                minimum = std::min(minimum, world->mount(id).*component);
        return minimum;
    }
};
inline EntityList EntityRef::children() const { requireValid(); return {world, world->children(id)}; }
}
