#include "EditorApplication.h"
#include "EditorAutomation.h"
#include "InteractivePlay.h"
#include "LiveScriptFields.h"
#include "RuntimeWorld.h"
#include "Window.h"
#include "imgui_internal.h"
#include "../../third_party/nlohmann/json.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>

// Opt-in toolbar fixture for projects/native_delivery/Tests/prove_live_fields.py.
// Queue real widget activations after rendering. No synthetic simulation steps.
struct EditorAutomation::LiveInspectorCheck {
    PlayScriptSnapshot first;
    uint64_t generation = 0, step = 0;
    int phase = 0, inputStep = 0;
    ImGuiID target = 0;
    std::string entry;
    double ticks = 0;
    float palmY = 0;
};

bool EditorAutomation::RunLiveInspectorCheck(const std::string &prefix) {
    if (!liveInspector)
        liveInspector = std::make_shared<LiveInspectorCheck>();
    auto &test = *liveInspector;
    auto &doc = app.m_document;
    auto &world = *app.m_playSession.world;
    if (playFrame == 3) {
        doc.Select(10);
        test.phase = 0;
        test.generation = doc.Generation();
        test.step = 0;
        test.entry.clear();
    } else if (playFrame == 10) {
        // A later Play can keep focus on the last tool. Enter the existing
        // Game tab as a user would, with the game's real capture request.
        ImGui::SetWindowFocus("Game###Judas.Game");
        window.SetMouseCaptured(world.pointerCapture);
    } else if (playFrame == 16) {
        navigationCheck(app.m_shell.views.ShouldRenderGame() && app.m_shell.views.Game().focused &&
                        world.pointerCapture && window.IsMouseCaptured(), "Game captured input before Inspector focus");
        ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, true);
        ImGui::GetIO().AddKeyEvent(ImGuiKey_F1, true);
    } else if (playFrame == 17) {
        ImGui::GetIO().AddKeyEvent(ImGuiKey_F1, false);
        ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, false);
    } else if (playFrame == 20) {
        auto *focused = ImGui::GetCurrentContext()->NavWindow;
        std::fprintf(stderr, "[live Inspector] focus=%s game=%d captured=%d\n",
                     focused ? focused->Name : "none", app.m_shell.views.ShouldRenderGame(), window.IsMouseCaptured());
        navigationCheck(focused && focused->RootWindow == ImGui::FindWindowByName("Inspector") &&
                        app.m_shell.views.ShouldRenderGame() && !app.m_shell.views.Game().focused &&
                        world.pointerCapture && !window.IsMouseCaptured(),
                        "Shift+F1 focuses the Inspector with the Game camera still running");
    }
    const auto step = app.m_playSession.play->FixedStepsSinceReset();
    if (playFrame < 32 || step < 4)
        return true;
    auto a = PlayScriptInspector::Read(world, 10, 1);
    auto b = PlayScriptInspector::Read(world, 11, 1);
    auto lookup = [](const PlayScriptSnapshot &s, const char *key) -> const PlayScriptField * {
        for (const auto &field : s.fields)
            if (field.value.name == key)
                return &field;
        return nullptr;
    };
    ImGuiWindow *properties = nullptr;
    for (auto *w : ImGui::GetCurrentContext()->Windows)
        if (w->ParentWindow == ImGui::FindWindowByName("Inspector") &&
            std::strstr(w->Name, "Inspector component properties"))
            properties = w;
    const auto *grip = world.RuntimeDefinition(20);
    if (!properties || !grip || !a.token || !b.token || !lookup(a, "ammo") || !lookup(b, "ammo") ||
        !lookup(a, "ticks") || !lookup(a, "heldHeight") || !lookup(a, "offHandY") || !lookup(b, "heldHeight") ||
        !lookup(a, "visible") || !lookup(a, "label") || !lookup(a, "follow")) {
        navigationCheck(false, "live Inspector fixture ready");
        return false;
    }
    const auto seed = properties->GetID(std::to_string(a.token).c_str());
    auto widget = [&](const char *key, const char *label) {
        int index = int(lookup(a, key) - a.fields.data());
        return ImHashStr(label, 0, ImHashData(&index, sizeof(index), seed));
    };
    auto counter = [&](const char *id) {
        auto *element = world.UI().Element(world.UI().Find("lab"), id);
        return element ? element->text : std::string{};
    };
    auto ammo = [&](int value, bool locked) {
        auto *cell = lookup(a, "ammo");
        return cell->unavailable.empty() && cell->value.number == value && cell->locked == locked &&
               counter("A") == "A    /    AMMO    " + std::to_string(value) &&
               lookup(b, "ammo")->value.number == 12 && !lookup(b, "ammo")->locked &&
               counter("B") == "B    /    AMMO    12";
    };
    using Action = PlayScriptInspector::Action;
    std::string error;
    auto &g = *ImGui::GetCurrentContext();
    auto &io = ImGui::GetIO();
    auto type = [&](const char *key, const char *entry) {
        test.entry = entry;
        test.inputStep = 0;
        test.target = widget(key, "##value");
        ImGui::ActivateItemByID(test.target);
        g.NavNextActivateFlags = ImGuiActivateFlags_PreferInput;
    };
    auto &log = world.Scripts()->ConsoleMessages();
    const auto height = world.SimulationTransform(20, grip->transform).position.y;
    auto ticks = lookup(a, "ticks")->value.number;
    SceneTransform palm;
    const bool solved = world.JointPose(10, "PalmA", "model", 1, palm);
    auto delay = [&] { test.step = step + 3; };
    if (!test.entry.empty()) {
        switch (test.inputStep++) {
        case 0:
            navigationCheck(g.ActiveId == test.target, "selected live field received keyboard focus");
            io.AddInputCharactersUTF8(test.entry.c_str());
            break;
        case 1: io.AddKeyEvent(ImGuiKey_Enter, true); break;
        default:
            io.AddKeyEvent(ImGuiKey_Enter, false);
            test.entry.clear();
            delay();
        }
        return true;
    }
    // uiUpdate and the Inspector sample before the fixed loop. A frame
    // that catches up three ticks still needs its next UI presentation.
    if (test.phase && test.step) {
        if (step >= test.step)
            test.step = 0;
        return true;
    }
    if (playCycle == 2 && test.phase) {
        // Use the numeric drag widget's keyboard nudge after re-opening the
        // copied scene. Reuse the same game and the normal input routing.
        if (test.phase == 1) {
            io.AddKeyEvent(ImGuiKey_RightArrow, true);
        } else if (test.phase == 2) {
            io.AddKeyEvent(ImGuiKey_RightArrow, false);
            delay();
        } else {
            navigationCheck(height > 1.25f && std::abs(height - lookup(a, "heldHeight")->value.number) < .001 &&
                            doc.Generation() == test.generation, "drag control nudged the live prop only");
            return false;
        }
        ++test.phase;
        return true;
    }
    switch (test.phase++) {
    case 0: {
        navigationCheck(app.m_shell.views.ShouldRenderGame() && a.token != b.token && solved &&
                        ammo(playCycle == 2 ? 30 : 12, false) &&
                        std::abs(height - (playCycle == 2 ? 1.25f : 1.05f)) < .001f &&
                        lookup(a, "offHandY")->value.number == 0,
                        "fresh actors, Game HUD, initial transform and no stale locks");
        if (playCycle) {
            navigationCheck(!PlayScriptInspector::Edit(world, test.first, lookup(a, "ammo")->value,
                                                        Action::Set, error), "old Play token rejected");
            if (playCycle == 2) {
                ImGui::ActivateItemByID(widget("heldHeight", "##drag"));
                break;
            }
        }
        test.first = a;
        test.ticks = ticks;
        auto *getter = lookup(a, "computed");
        auto invalid = lookup(a, "ammo")->value;
        invalid.name = "lastAttempt";
        navigationCheck(!lookup(a, "shared") && !lookup(a, "internal") && getter &&
                        !getter->unavailable.empty() &&
                        !PlayScriptInspector::Edit(world, a, invalid, Action::Set, error),
                        "static, hidden, getter and unexposed fields excluded");
        invalid = lookup(a, "ammo")->value;
        invalid.number = std::numeric_limits<double>::infinity();
        const bool finite = !PlayScriptInspector::Edit(world, a, invalid, Action::Set, error);
        invalid.type = "string";
        auto ref = lookup(a, "follow")->value;
        ref.text = "999999";
        navigationCheck(finite && !PlayScriptInspector::Edit(world, a, invalid, Action::Set, error) &&
                        !PlayScriptInspector::Edit(world, a, ref, Action::Set, error) &&
                        !CopyLiveScriptFields(doc, world, a, {"ammo", "shared"}, error) && !doc.IsDirty(),
                        "invalid number, wrong type, missing entity and mixed invalid copy rejected");
        screenshot(prefix + ".before.png");
        type("ammo", "999");
        break;
    }
    case 1:
        navigationCheck(ammo(30, false) && std::count(log.begin(), log.end(), "A cap requested 999") == 1,
                        "typed 999 reached script, Inspector and HUD now 30, B still 12");
        screenshot(prefix + ".capped.png");
        ImGui::ActivateItemByID(widget("ammo", "Lock"));
        break;
    case 2:
        navigationCheck(lookup(a, "ammo")->locked, "temporary lock button");
        type("ammo", "999");
        break;
    case 3:
        navigationCheck(ammo(999, true), "lock held through normal caps on A only");
        screenshot(prefix + ".locked.png");
        doc.Select(11);
        delay();
        break;
    case 4: {
        auto selected = SelectedLiveScripts(doc, app.m_panels);
        navigationCheck(selected.size() == 1 && selected.front().token == b.token && ammo(999, true),
                        "B remains independent while A is locked off selection");
        doc.Select(10);
        delay();
        break;
    }
    case 5:
        ImGui::ActivateItemByID(widget("ammo", "Unlock"));
        delay();
        break;
    case 6:
        navigationCheck(ammo(30, false), "unlock restored game control");
        type("heldHeight", "1.25");
        break;
    case 7:
        navigationCheck(std::abs(height - 1.25f) < .001f && solved, "held prop moved in the running world");
        test.palmY = palm.position.y;
        type("offHandY", "-0.18");
        break;
    case 8:
        std::fprintf(stderr, "[live Inspector] A token=%llu ticks=%.0f..%.0f prop=%.3f palm=%.4f..%.4f\n",
                     static_cast<unsigned long long>(a.token), test.ticks, ticks, height,
                     test.palmY, palm.position.y);
        navigationCheck(solved && palm.position.y < test.palmY - .10f && a.token == test.first.token &&
                        ticks > test.ticks && std::count(log.begin(), log.end(), "started A") == 1 &&
                        std::count(log.begin(), log.end(), "constructed A") == 1 &&
                        ammo(30, false) && lookup(b, "heldHeight")->value.number == 1.05 &&
                        doc.Generation() == test.generation && !doc.IsDirty(),
                        "solved off hand moved, uninterrupted state, second actor and scene untouched");
        screenshot(prefix + ".tuned.png");
        if (!playCycle) {
            ImGui::ActivateItemByID(widget("ammo", "Lock"));
            break;
        }
        ImGui::ActivateItemByID(widget("ammo", "##copy"));
        break;
    case 9:
        if (!playCycle) {
            ImGui::ActivateItemByID(widget("visible", "##value"));
            break;
        }
        ImGui::ActivateItemByID(widget("heldHeight", "##copy"));
        break;
    case 10:
        if (!playCycle) {
            type("label", "LIVE");
            break;
        }
        ImGui::ActivateItemByID(ImHashStr("Copy selected to scene", 0, seed));
        break;
    case 11:
        if (!playCycle) {
            auto ref = lookup(a, "follow")->value;
            ref.text = "11";
            navigationCheck(PlayScriptInspector::Edit(world, a, ref, Action::Set, error), "set live entity reference");
            delay();
            break;
        }
        navigationCheck(doc.Generation() == test.generation + 1 && doc.IsDirty() && !doc.EditInProgress(),
                        "explicit copy is one document transaction");
        delay();
        break;
    default:
        if (playCycle) {
            navigationCheck(test.first.token == a.token && ammo(30, false) &&
                            lookup(a, "offHandY")->value.number == -.18, "copy did not restart the instance");
            return false;
        }
        navigationCheck(!lookup(a, "visible")->value.boolean && !world.RenderVisible(20) &&
                        world.RenderVisible(21) && lookup(a, "label")->value.text == "LIVE" &&
                        counter("A") == "A    /    LIVE    30" && lookup(a, "follow")->value.text == "11" &&
                        std::abs(world.SimulationTransform(20, grip->transform).position.x - .78f) < .001f,
                        "boolean, string and entity edits reached gameplay");
        doc.Select(11);
        navigationCheck(!CopyLiveScriptFields(doc, world, a, {"ammo"}, error) && lookup(a, "ammo")->locked,
                        "different selection rejected copy, Stop while original lock is active");
        return false;
    }
    return true;
}

void EditorAutomation::AfterLiveInspectorStop() {
    auto &doc = app.m_document;
    navigationCheck(!app.m_panels.playFieldSelection && !app.m_panels.runtime, "Stop released live targets");
    if (playCycle == 0) {
        navigationCheck(!doc.CanUndo() && !doc.IsDirty(), "temporary edits left no author history");
    } else {
        const auto *actor = doc.GetScene().Find(10);
        auto data = actor && !actor->scripts.empty() ? actor->scripts[0].properties : "{}";
        const nlohmann::json expected = {{"ammo", 30}, {"heldHeight", 1.25}, {"label", "AMMO"}, {"internal", 19}};
        navigationCheck(nlohmann::json::parse(data, nullptr, false) == expected && doc.CanUndo(),
                        "only selected effective values persisted in document after Stop");
        doc.Undo(); // The regular Play gate checks exact baseline bytes next.
    }
}
