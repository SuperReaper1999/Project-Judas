#pragma once
#include <cstdint>

// Owner-local version for small editors that have no document generation.
// The widget is cleared on release, even if the next gesture uses the same ID.
struct EditorEditSeries {
    uint64_t revision = 0;
    unsigned widget = 0;
    void Reset() { ++revision; widget = 0; }
    void Observe(unsigned active, bool activated) {
        if (active != widget || activated) widget = 0;
    }
    bool Begin(unsigned active) {
        ++revision;
        const bool first = !active || active != widget;
        widget = active;
        return first;
    }
};
