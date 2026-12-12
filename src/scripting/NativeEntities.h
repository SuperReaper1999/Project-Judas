#pragma once
#include "NativeMath.h"
#include <vector>

namespace JudasFixed {
enum class Component { wheel, powertrain };

// References and child snapshots are local to one callback. Resolve each
// component against the live world, never against saved pointers to bodies.
struct EntityQueries {
    virtual bool exists(uint64_t) const = 0;
    virtual std::vector<uint64_t> children(uint64_t) const = 0;
    virtual bool has(uint64_t, Component) const = 0;
    virtual Vector mount(uint64_t) const = 0;
    virtual Vector velocity(uint64_t) const = 0;
    virtual RigidTransform transform(uint64_t) const = 0;
  protected:
    ~EntityQueries() = default;
};
struct EntityList;
struct EntityRef {
    const EntityQueries *world;
    uint64_t id;
    EntityList children() const;
    Vector velocity() const { return world->velocity(id); }
    RigidTransform transform() const { return world->transform(id); }
    Vector mount() const { return world->mount(id); }
    bool has(Component c) const { return world->has(id, c); }
};
inline EntityRef entityRef(const Motion &motion, uint64_t id) {
    if (!motion.entities || !motion.entities->exists(id)) throw Retry{};
    return {motion.entities, id};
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
inline EntityList EntityRef::children() const { return {world, world->children(id)}; }
}
