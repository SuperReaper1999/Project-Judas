#pragma once
#include "AIReservations.h"
#include "imgui_internal.h"
#include "editor/UtilityAIEditor.h"
#include "editor/UtilityDecisionComparison.h"

// Exercise the editor's live tab with a real lease, candidate scorer and ImGui
// context. Only synthetic shop keys appear in this fixture.
template<class Check>
void CheckShopDecisions(Check check) {
    using Json = nlohmann::json;
    const std::string definition = R"({
        "interval":0.25,"actions":[
          {"id":"deliver","weight":1},
          {"id":"wait","weight":0.25,"minCommitment":0.5}]})";
    AIReservationBoard shop;
    check(shop.Acquire("counter", 1, 0, .25), "first delivery holds the counter");
    UtilityAgent courier(definition), control(definition);
    UtilityAIEditor panel;
    const auto view = [&]() {
        return UtilityDecisionComparison(panel.comparisonLifetime, courier.DecisionStamp(),
                                         Json::parse(courier.Inspect()));
    };
    std::string rendered;
    const auto draw = [&](const UtilityAgent& source, SceneObjectId filter = 7) {
        const ScriptAIInspection row{7, 1, "Courier", source.Inspect(), source.DecisionStamp()};
        ImGui::NewFrame();
        ImGui::SetNextWindowSize({800, 620});
        ImGui::Begin("Shop live decisions");
        // Capture only the synthetic frame in memory. No files or clipboard.
        ImGui::LogToBuffer(0);
        panel.LiveDecisions(EditorAIAgentsForEntity({row}, filter));
        rendered = ImGui::GetCurrentContext()->LogBuffer.c_str();
        ImGui::LogFinish();
        ImGui::End();
        ImGui::Render();
        check(ImGui::GetDrawData()->TotalVtxCount > 0, "live decisions tab produces ImGui geometry");
    };
    const auto tick = [&](double dt, double now) {
        Json rows = Json::array();
        if (courier.Due(dt)) {
            const bool free = shop.Available("counter", 2, now);
            rows.push_back({{"action","deliver"},{"target","counter"},{"eligible",free},
                            {"reason",free ? "" : "counter reserved"}});
            rows.push_back({{"action","wait"},{"target","queue"}});
        }
        check(courier.Tick(dt, rows.dump()) == control.Tick(dt, rows.dump()),
              "inspection preserves the unobserved courier's tick response");
    };
    tick(0, 0);
    draw(courier);
    check(view().empty() && rendered.find("Agent tick") == std::string::npos,
          "comparison starts disabled");
    const auto first = courier.DecisionStamp().lifetime;
    panel.comparisonLifetime = first;
    draw(courier);
    check(rendered.find("Selected \"wait\" / \"queue\" = 0.25") != std::string::npos &&
          rendered.find("counter reserved") != std::string::npos, "lease explains waiting");
    tick(.125, .125);
    check(view().find("Agent tick 2 | Scores from tick 1") != std::string::npos,
          "skipped evaluation labels retained scores");
    tick(.125, .25);
    draw(courier);
    check(rendered.find("other minus selected = 0.75") != std::string::npos &&
          rendered.find("minimum commitment") != std::string::npos,
          "expired lease leaves a higher-scoring delivery blocked by commitment");
    const auto save = courier.Snapshot();
    check(save == control.Snapshot() && courier.Inspect() == control.Inspect(),
          "read-only comparison leaves gameplay and inspection bytes unchanged");
    try { courier.Restore("{}"); } catch (const std::invalid_argument&) {}
    try { courier.Tick(.25, "[{}]"); } catch (const std::invalid_argument&) {}
    check(courier.DecisionStamp().lifetime == first && courier.DecisionStamp().tick == 3 &&
          courier.Snapshot() == save, "failed tick and restore preserve observation identity and time");
    courier.Restore(save);
    check(view().empty(), "restore invalidates old observation handle");
    draw(courier);
    check(!panel.comparisonLifetime, "restore clears checkbox");
    panel.comparisonLifetime = courier.DecisionStamp().lifetime;
    check(view().find("No evaluation") != std::string::npos && courier.Snapshot() == save,
          "restore retains gameplay without fabricating scores");
    tick(.25, .5);
    draw(courier);
    check(rendered.find("Selected \"deliver\" / \"counter\" = 1") != std::string::npos &&
          view().find("higher utility") != std::string::npos && courier.Snapshot() == control.Snapshot(),
          "restored delivery switches at the same tick as uninterrupted control");
    draw(control);
    check(!panel.comparisonLifetime && rendered.find("Agent tick") == std::string::npos,
          "same owner, slot and name cannot inherit a stale pin");
    panel.comparisonLifetime = courier.DecisionStamp().lifetime;
    draw(courier, 8);
    check(!panel.comparisonLifetime, "missing agent clears comparison");
    panel.comparisonLifetime = courier.DecisionStamp().lifetime;
    courier.Finish("success");
    check(view().find("historical") != std::string::npos, "finished action has no active comparison");
    Json rejected = Json::array();
    for (int i = 0; i < 256; ++i)
        rejected.push_back({{"action","deliver"},{"target",std::to_string(i)},{"eligible",false},
                            {"reason",std::string(512, 'x')}});
    courier.Tick(0, rejected.dump());
    check(view().find("Rejected 256 of 256") != std::string::npos && view().size() < 1024,
          "full candidate budget shows only one rejection example");
}
