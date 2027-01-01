#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

// Editor observation only. A restore starts a new observation lifetime.
// Counts successful agent ticks, independent of world frames and elapsed time.
struct UtilityDecisionStamp {
    std::uint64_t lifetime = 0, tick = 0, evaluationTick = 0;
};

// Optional, deterministic utility decisions. This class owns no world entities,
// script callbacks, navigation or movement. The caller supplies observations and
// executes the selected (action,target) through its normal gameplay mechanisms.
class UtilityAgent {
public:
    explicit UtilityAgent(const std::string& definitionJson);
    ~UtilityAgent();
    UtilityAgent(const UtilityAgent&) = delete;
    UtilityAgent& operator=(const UtilityAgent&) = delete;

    // Strict schema validation and canonical defaults, shared by editor/runtime.
    // Malformed data throws std::invalid_argument; failed Tick/Restore leave the
    // last published state unchanged. Candidate snapshots are bounded to 256.
    static std::string NormalizeDefinition(const std::string& definitionJson);
    bool Due(double dt) const;
    std::string Tick(double dt, const std::string& candidatesJson);
    void Finish(const std::string& status); // success, failure or cancelled
    std::string Snapshot() const;
    // The script VM can clone the immutable definition independently.
    std::string SnapshotWithoutDefinition() const;
    std::string SnapshotDefinition() const;
    void Restore(const std::string& snapshotJson);
    std::string Inspect() const;
    UtilityDecisionStamp DecisionStamp() const { return stamp; }

private:
    friend class ScriptUtilityAI;
    struct SelectionView { std::string_view action, target; };
    struct OrdinaryTick {
        double elapsed, untilEvaluation, commitmentRemaining;
        std::string_view name, reason, status;
        std::optional<SelectionView> selected;
        const std::map<std::string, double>& cooldowns;
    };
    // Only for validated empty candidate input. The bridge consumes this view
    // immediately, without invoking project code or keeping references.
    std::optional<OrdinaryTick> TryAdvanceOrdinaryTick(double dt);

    UtilityDecisionStamp stamp;
    struct Impl;
    std::unique_ptr<Impl> m;
};
