#pragma once

#include <cstdint>
#include <memory>
#include <string>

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
    UtilityDecisionStamp stamp;
    struct Impl;
    std::unique_ptr<Impl> m;
};
