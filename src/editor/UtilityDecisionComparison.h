#pragma once
#include "UtilityAI.h"
#include "imgui.h"
#include "../../third_party/nlohmann/json.hpp"
#include <iomanip>
#include <limits>
#include <sstream>

// Only the selected observation lifetime is retained by the editor. Never
// resolve an old pin by name, script slot or index in the current agent list.
inline std::string UtilityDecisionComparison(std::uint64_t pin, UtilityDecisionStamp stamp,
                                             const nlohmann::json& inspection) {
    using Json = nlohmann::json;
    if (!pin || pin != stamp.lifetime || !inspection.is_object()) return {};
    std::ostringstream text;
    text << std::setprecision(std::numeric_limits<double>::max_digits10)
         << "Agent tick " << stamp.tick;
    if (!stamp.evaluationTick) {
        text << " | No evaluation since creation or restore.";
        return text.str();
    }
    const auto age = stamp.tick - stamp.evaluationTick;
    text << " | Scores from tick " << stamp.evaluationTick;
    if (age) text << " (" << age << (age == 1 ? " tick ago)" : " ticks ago)");
    else text << " (current)";
    if (inspection.at("status") != "running" && inspection.at("status") != "idle") {
        text << "\nAction ended. Scores are historical until the next evaluation.";
        return text.str();
    }

    const auto& rows = inspection.at("candidates");
    const auto& selection = inspection.at("selected");
    const Json *chosen = nullptr, *alternative = nullptr, *rejected = nullptr;
    std::size_t blocked = 0;
    // Native rows are sorted by action / target. Keep the first equal score,
    // exactly as the scorer does. Never re-run sensing or touch a lease here.
    for (const auto& row : rows) {
        if (!row.at("eligible").get<bool>()) {
            if (!rejected) rejected = &row;
            ++blocked;
        } else if (!selection.is_null() && row.at("action") == selection.at("action")
                   && row.at("target") == selection.at("target")) {
            chosen = &row;
        } else if (!alternative || row.at("score").get<double>() > alternative->at("score").get<double>()) {
            alternative = &row;
        }
    }
    const auto identity = [&](const Json& row) {
        text << row.at("action").dump() << " / " << row.at("target").dump();
    };
    if (chosen) {
        text << "\nSelected ";
        identity(*chosen);
        const double score = chosen->at("score");
        text << " = " << score;
        if (alternative) {
            text << "\nBest other eligible ";
            identity(*alternative);
            const double other = alternative->at("score");
            text << " = " << other << " (other minus selected = " << other - score << ")";
        } else text << "\nNo other eligible candidate.";
    } else text << (rows.empty() ? "\nNo candidates supplied." : "\nNo eligible candidate.");
    text << "\nDecision at evaluation: " << inspection.at("reason").get<std::string>();
    if (rejected) {
        text << "\nRejected " << blocked << " of " << rows.size() << ". First rejection: ";
        identity(*rejected);
        text << " - " << rejected->at("reason").dump();
    }
    return text.str();
}

inline void DrawUtilityDecisionComparison(std::uint64_t& pin, UtilityDecisionStamp stamp,
                                          const nlohmann::json& inspection) {
    if (pin && pin != stamp.lifetime) {
        pin = 0;
        ImGui::TextDisabled("Agent changed or restored. Comparison cleared.");
    }
    if (!stamp.lifetime) return;
    bool enabled = pin != 0;
    if (ImGui::Checkbox("Compare selected action with alternatives", &enabled))
        pin = enabled ? stamp.lifetime : 0;
    if (pin) {
        const auto summary = UtilityDecisionComparison(pin, stamp, inspection);
        ImGui::TextWrapped("%s", summary.c_str());
    }
}
