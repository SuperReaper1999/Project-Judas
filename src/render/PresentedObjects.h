#pragma once

#include "../RuntimeWorld.h"
#include "StaticVisibility.h"

namespace JudasRender {
// The chart and colour draw paths share the exact same presentation sample.
struct PresentedObject {
    SceneTransform pose;
    const std::vector<glm::mat4>* skin = nullptr;
    unsigned layer = 0;
    bool visible = false;
};
struct PresentedObjects {
    std::vector<std::optional<PresentedObject>> statics, dynamics;
    const StaticVisibility* visibility = nullptr;
    StaticTraversalStats* casterStats = nullptr;
};

template<class SamplePose>
PresentedObject SampleObject(const RuntimeWorld& world, SceneObjectId id, float alpha,
                             std::optional<PresentedObject>* slot, bool staticObject,
                             SamplePose samplePose,const SceneObject* knownDefinition=nullptr) {
    if (slot && *slot) return **slot;
    PresentedObject result;
    const auto* definition = knownDefinition?knownDefinition:world.RuntimeDefinition(id);
    if (definition && definition->renderVisible &&
        (!definition->render || definition->render->visible) &&
        (!staticObject || (!definition->deformable && !world.HasRuntimeTerrain(id)))) {
        result = {samplePose(), world.AnimationDrawSkin(id, alpha), world.RenderLayerOf(id), true};
    }
    // The owner and its layer are fixed for this presentation sample. The
    // receiving view still owns distance, frustum, resource and LOD tests.
    if (slot) *slot = result;
    return result;
}

inline PresentedObject SampleStatic(const RuntimeWorld& world, std::size_t i, float alpha,
                                    PresentedObjects* objects, const StaticVisibility::Presentation* indexed,
                                    const SceneObject* definition = nullptr) {
    const auto& s = world.StaticRenderables()[i];
    if (indexed) {
        // Region publication and component visibility can change without
        // moving a leaf. The entity gate is updated by SetRenderVisible.
        return {indexed->pose, nullptr, indexed->layer,
                indexed->entityVisible && s.render.visible && world.IsPublished(s.id)};
    }
    return SampleObject(world, s.id, alpha, objects ? &objects->statics[i] : nullptr, true, [&] {
        return world.PresentedTransform(s.id, {s.position, s.rotation, s.scale}, alpha);
    }, definition);
}

} // namespace JudasRender
