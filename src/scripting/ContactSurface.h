#pragma once
#include "../ResourceManager.h"
#include "../RuntimeWorld.h"
#include "BindingTypes.h"

namespace ScriptBindings {
// Resolve the actual solver witness. Never load an asset or cast a second ray here.
inline void SetContactSurface(JSContext* c, const JSValue& result, RuntimeWorld& world,
                              const BodyHandle* body, glm::vec3 point) {
    std::string id;
    float friction = 0, restitution = 0;
    if (body) world.Physics().GetPhysicalMaterial(*body, id, friction, restitution);
    JS_SetPropertyStr(c, result, "physicalMaterial", id.empty() ? JS_NULL : JS_NewString(c, id.c_str()));
    if (body && world.HasRuntimeLandscapes()) {
        const auto painted = world.LiveTerrain().ContactSurface(*body, point);
        if (!painted.empty()) {
            JS_SetPropertyStr(c, result, "surface", JS_NewString(c, painted.c_str()));
            return;
        }
    }
    const auto* material = !id.empty() && world.Resources()
        ? world.Resources()->TryGetPhysicalMaterial(id) : nullptr;
    JS_SetPropertyStr(c, result, "surface", material && !material->surface.empty()
        ? JS_NewString(c, material->surface.c_str()) : JS_NULL);
}
}
