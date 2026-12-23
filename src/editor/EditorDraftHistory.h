#pragma once
#include "EditorToolSession.h"
#include <vector>
#include <optional>

// Bounded snapshots of authoring inputs only. The caller strips transient pointer
// capture and cached terrain before recording. A drag commits on release.
template<class Draft> struct EditorDraftHistory {
    std::vector<Draft> past, future;
    std::optional<Draft> start;
    uint64_t revision = 0;
    void Clear() {
        past.clear();
        future.clear();
        start.reset();
        ++revision;
    }
    void Observe(const Draft &before, Draft &after, bool changed, bool held, bool cancel) {
        if (changed && !start) start = before;
        if (!start) return;
        if (cancel) {
            after = *start;
            start.reset();
        } else if (!held) {
            if (past.size() == 64) past.erase(past.begin());
            past.push_back(std::move(*start));
            future.clear();
            start.reset();
            ++revision;
        }
    }
    bool Dirty() const { return start || !past.empty(); }
    void Publish(EditorToolSession &session, Draft &draft, EditorHistoryTarget::Kind kind) {
        auto &target = session.world;
        target = {kind, kind == EditorHistoryTarget::Road ? "road" : "water", draft.scene, revision,
                  !start && !past.empty(), !start && !future.empty()};
        const bool next = session.forward;
        if (session.Take(target, next)) {
            auto &from = next ? future : past;
            auto &to = next ? past : future;
            to.push_back(draft);
            draft = std::move(from.back());
            from.pop_back();
            target.revision = ++revision;
            target.undo = !past.empty();
            target.redo = !future.empty();
        }
    }
};
