#pragma once
#include "InputSystem.h"
#include <string>

// Both the command surface and the actual authoring transaction must agree.
inline std::string EditorPlayerInputBlocker(const InputMap &inputs) {
    for (const auto *name : {"move_x", "move_y", "look_x", "look_y", "jump", "pause", "view_toggle"}) {
        const auto *entry = inputs.Find(name);
        const bool axis = std::string(name) != "jump" && std::string(name) != "pause" &&
                          std::string(name) != "view_toggle";
        if (!entry || entry->axis != axis)
            return std::string("Configure logical input '") + name + "' in Project Settings > Input first.";
    }
    return {};
}
