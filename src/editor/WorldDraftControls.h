#pragma once

#include "EditorDesign.h"
#include "EditorVisuals.h"
#include "InspectorFieldLabel.h"
#include "TransformField.h"
#include "Scene.h"
#include "imgui.h"

// Keep drawing, applying and abandoning distinct. The road and water owners
// decide when a shape is valid and how to commit it.
namespace WorldDraft {
enum class Choice { None, Apply, Discard };

// Draw the plan view beside a real named, keyboard-focusable action. Fall
// back to the text when a narrow Inspector has no room for the diagram.
enum class Shape { Road, Tee, Cross, Circle, Pond, River, Coast, Terrain, Foundation };
inline bool ShapeButton(const char *label, Shape shape, bool selected, float width, const char *id = nullptr) {
    const float size = ImGui::GetFontSize();
    const auto pad = ImGui::GetStyle().FramePadding.x;
    const bool icon = width >= ImGui::CalcTextSize(label).x + 2 * pad + 1.7f * size;
    const bool hit = EditorDesign::ActionButton(label, selected ? EditorDesign::Tone::Primary : EditorDesign::Tone::Secondary,
                                                {width, 0}, icon ? size * 1.5f : 0, id);
    if (!icon || !ImGui::IsItemVisible()) return hit;
    auto *draw = ImGui::GetWindowDrawList();
    const auto lo = ImGui::GetItemRectMin(), hi = ImGui::GetItemRectMax();
    const auto color = ImGui::GetColorU32(selected ? EditorVisuals::AccentColor() : ImGui::GetStyleColorVec4(ImGuiCol_Text));
    auto at = [&](float x, float y) { return ImVec2(lo.x + pad + x * size, (lo.y + hi.y) * .5f + (y - .5f) * size); };
    auto line = [&](float x, float y, float u, float v) { draw->AddLine(at(x, y), at(u, v), color, .16f * size); };
    switch (shape) {
    case Shape::Terrain:
        line(0,.82f,.42f,.15f); line(.42f,.15f,.9f,.82f);
        line(.59f,.4f,.73f,.27f); line(.73f,.27f,1,.71f);
        break;
    case Shape::Foundation:
        line(.06f,.4f,.5f,.14f); line(.5f,.14f,.94f,.4f);
        line(.06f,.4f,.5f,.67f); line(.5f,.67f,.94f,.4f);
        line(.06f,.67f,.5f,.93f); line(.5f,.93f,.94f,.67f);
        break;
    case Shape::Tee:
    case Shape::Cross:
        line(0, .5f, 1, .5f);
        line(.5f, 0, .5f, shape == Shape::Tee ? .5f : 1);
        break;
    case Shape::Road:
    case Shape::River:
        draw->AddBezierCubic(at(.1f, 1), at(.15f, .1f), at(.9f, .9f), at(.9f, 0), color, size * .21f);
        break;
    case Shape::Circle:
        draw->AddCircle(at(.5f, .5f), size * .28f, color, 20, size * .14f);
        line(.5f, 0, .5f, .23f); line(.5f, .77f, .5f, 1);
        line(0, .5f, .23f, .5f); line(.77f, .5f, 1, .5f);
        break;
    case Shape::Pond:
        draw->AddCircleFilled(at(.5f, .5f), size * .42f, color);
        break;
    case Shape::Coast:
        for (float y : {.27f, .72f})
            draw->AddBezierCubic(at(0, y), at(.36f, y - .4f), at(.66f, y + .4f), at(1, y), color, .14f * size);
        break;
    }
    return hit;
}

inline bool Option(const char *name, bool active, float width) {
    return active ? EditorDesign::HighlightButton(name, {width, 0}) : ImGui::Button(name, {width, 0});
}

inline void Ground(const Scene &scene, SceneObjectId first, SceneObjectId second) {
    const auto *a = scene.Find(first), *b = scene.Find(second);
    if (second) ImGui::TextWrapped("%s  +  %s", a ? a->name.c_str() : "Missing tile", b ? b->name.c_str() : "Missing tile");
    else if (a) ImGui::TextWrapped("%s", a->name.c_str());
}


inline bool FitsPair(const char *label) {
    const float half = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * .5f;
    return half >= std::max(ImGui::CalcTextSize("Discard draft").x, ImGui::CalcTextSize(label).x) +
                   2 * ImGui::GetStyle().FramePadding.x;
}

// Keep decisions reachable while a long spline or its settings scroll.
inline float FooterHeight(const char *label, bool dirty, bool extra) {
    const int rows = 1 + int(dirty && !FitsPair(label)) + int(extra);
    return rows * ImGui::GetFrameHeightWithSpacing() + 2 * ImGui::GetStyle().ItemSpacing.y + 2;
}

inline Choice Actions(const char *label, unsigned count, unsigned required, bool dirty) {
    const bool ready = count >= required;
    ImGui::Separator();
    const float half = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * .5f;
    const bool row = FitsPair(label);
    ImGui::BeginDisabled(!ready);
    const bool apply = EditorDesign::HighlightButton(label, {dirty && row ? half : -1, 0});
    ImGui::EndDisabled();
    if (!ready && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("Place %u more %s in Scene to apply.", required - count, required - count == 1 ? "point" : "points");
    if (dirty) {
        if (row) ImGui::SameLine();
        if (ImGui::Button("Discard draft", {row ? half : -1, 0})) return Choice::Discard;
        ImGui::SetItemTooltip("Drop the draft. The applied scene stays as it is.");
    }
    return apply ? Choice::Apply : Choice::None;
}

// Draft history is owned by the viewport. Keep the normal numeric gestures
// here without opening a second, scene-owned edit on the same drag.
inline void Distance(const char *label, float &value, float step, float minimum = 0, float maximum = 0,
                     ImGuiSliderFlags flags = 0) {
    InspectorRows::Caption(label);
    ImGui::PushOverrideID(ImGui::GetID(label));
    EditorDesign::FieldFrame frame;
    TransformField(value, step, "%.4g", minimum, maximum, flags);
    ImGui::PopID();
}

inline void Target(const char *target, unsigned points, bool dirty, bool sceneDirty) {
    const char *state = dirty ? "Draft" : !target ? "New" : sceneDirty ? "Applied, scene unsaved" : "Saved";
    ImGui::PushStyleColor(ImGuiCol_Text, EditorVisuals::AccentColor());
    ImGui::TextWrapped("%s   /   %u %s", state, points, points == 1 ? "point" : "points");
    ImGui::PopStyleColor();
    if (target && *target) ImGui::TextWrapped("%s", target);
}

inline bool Draw(const char *label, bool drawing) {
    return drawing ? ImGui::Button("Pause drawing", {-1, 0}) : EditorDesign::HighlightButton(label, {-1, 0});
}

// A single landscape is already named above the drawing controls. Offer
// these choices only when they resolve an ambiguity or a missing target.
inline bool LandscapeTargets(const Scene &scene, unsigned long long &primary, unsigned long long *second,
                             bool (*eligible)(const SceneObject &) = nullptr, const char *scope = "This tile only") {
    const auto *target = scene.Find(primary);
    bool other = false;
    for (const auto &o : scene.Objects())
        if (o.landscape && !o.landscape->planet && o.id != primary) {
            other = true;
            break;
        }
    if (!other && (!second || !*second) && (!primary || (target && target->landscape))) return false;
    bool changed = false;
    auto choose = [&](const char *label, unsigned long long &id, bool extra) {
        const auto *current = scene.Find(id);
        const char *empty = extra ? scope : "Choose landscape";
        const auto *preview = current ? current->name.c_str() : id ? "Missing tile" : empty;
        InspectorFieldLabel field(label, nullptr, 20.f);
        // Leave room for the arrow. A long landscape name is also shown
        // in full above and in the picker, with the tile position on hover.
        const float room = ImGui::CalcItemWidth() - ImGui::GetFrameHeight() - 2 * ImGui::GetStyle().FramePadding.x;
        std::string shortened;
        if (ImGui::CalcTextSize(preview).x > room) {
            const char *end = preview;
            ImGui::GetFont()->CalcTextSizeA(ImGui::GetFontSize(),
                std::max(1.f, room - ImGui::CalcTextSize("...").x), 0, preview, nullptr, &end);
            shortened.assign(preview, end);
            shortened += "...";
        }
        const float available = ImGui::GetWindowViewport()->WorkSize.x;
        ImGui::SetNextWindowSizeConstraints({std::min(available, 26 * ImGui::GetFontSize()), 0},
                                            {available, ImGui::GetTextLineHeightWithSpacing() * 12});
        if (ImGui::BeginCombo(field, shortened.empty() ? preview : shortened.c_str())) {
            if (extra && ImGui::Selectable(empty, !id) && id) {
                id = 0;
                changed = true;
            }
            for (const auto &o : scene.Objects()) {
                if (!o.landscape || o.landscape->planet || (extra && (o.id == primary || (eligible && !eligible(o)))))
                    continue;
                ImGui::PushID(std::to_string(o.id).c_str());
                const auto pos = o.transform.position;
                if (ImGui::Selectable(o.name.c_str(), id == o.id) && id != o.id) {
                    id = o.id;
                    if (!extra && second) *second = 0;
                    changed = true;
                }
                ImGui::SetItemTooltip("%s\nX %.2f m   Z %.2f m", o.name.c_str(), pos.x, pos.z);
                ImGui::PopID();
            }
            ImGui::EndCombo();
        }
        ImGui::SetItemTooltip("%s", preview);
    };
    ImGui::PushItemWidth(ImGui::GetContentRegionAvail().x * .6f);
    choose("Landscape", primary, false);
    if (primary && second) choose("Second tile", *second, true);
    ImGui::PopItemWidth();
    return changed;
}
} // namespace WorldDraft
