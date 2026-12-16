#pragma once
#include "ScriptSystem.h"

// Editor-only, value snapshots. A slot can be reused across Play sessions,
// script reloads and restores, so a write also needs its live instance token.
struct PlayScriptField {
    ScriptProperty value;
    bool locked = false;
    std::string unavailable;
};

struct PlayScriptSnapshot {
    SceneObjectId entity = 0;
    std::uint64_t slot = 0, token = 0;
    std::string asset;
    std::vector<PlayScriptField> fields;
};

class PlayScriptInspector {
public:
    enum class Action { Set, Lock, Unlock };
    // List IDs from running slot metadata only. Never inspect data fields on
    // unselected instances or pin automatic field resolution while browsing.
    static std::vector<SceneObjectId> Targets(RuntimeWorld &, std::size_t limit);
    static PlayScriptSnapshot Read(RuntimeWorld &, SceneObjectId entity, std::uint64_t slot);
    static bool Edit(RuntimeWorld &, const PlayScriptSnapshot &, const ScriptProperty &, Action,
                     std::string &error);

private:
    static bool Access(RuntimeWorld &, PlayScriptSnapshot &, const ScriptProperty *, Action,
                       std::string &error);
};
