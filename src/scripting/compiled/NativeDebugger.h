#pragma once
#include "../../ScriptSystem.h"
#include "Debug.h"

namespace JudasCompiled {
// A session belongs to one runtime thread and a single ScriptSystem. Only
// source-facing executables install an instruction handler.
struct NativeDebugger : DebugSession {
    static inline Hook installed = nullptr;
    ScriptDebugHandler handler;
    std::vector<ScriptBreakpoint> points;
    ScriptDebugAction step = ScriptDebugAction::Continue;
    unsigned stepDepth = 0;
    bool pauseNext = false, inside = false;
    const SceneObjectId *owner = nullptr;
    const std::uint64_t *slot = nullptr;
};
void NativeDebugHook(DebugSession &, DebugActivation &, const Fault *);
} // namespace JudasCompiled
