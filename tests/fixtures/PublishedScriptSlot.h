#pragma once

#include "RuntimeWorld.h"
#include "ScriptSystem.h"
#include <stdexcept>

// Tests can simulate a same-owner change between phases. The public definition
// is deliberately read-only. Just like publishing or retiring a live owner,
// the fixture must notify the schedule, without synchronizing it prematurely.
template<class Edit>
void EditPublishedSlotForTest(RuntimeWorld& world, EntityId entity, uint64_t id, Edit edit) {
    const auto* definition = world.RuntimeDefinition(entity);
    if (definition && world.Scripts()) {
        for (const auto& slot : definition->scripts) {
            if (slot.id != id) continue;
            edit(const_cast<SceneScriptSlot&>(slot));
            world.Scripts()->InvalidateRuntimeSchedule();
            return;
        }
    }
    throw std::runtime_error("missing published test script slot");
}
