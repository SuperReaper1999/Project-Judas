#include "EditorWidgets.h"
#include "EditorFieldFrame.h"
#include "TransformField.h"
#include "EditorDesign.h"
#include "InspectorRows.h"

#include <cstring>

#include "imgui.h"
#include "imgui_internal.h"

namespace {
// Preserve the original ID even when the label wraps above the value.
class ValueField {
  public:
    explicit ValueField(const char *label, float minimumEm = 7.f) {
        const auto id = ImGui::GetID(label);
        InspectorRows::Caption(label, minimumEm);
        ImGui::PushOverrideID(id);
    }
    ~ValueField() { ImGui::PopID(); }
};
thread_local InspectorReadOnlyScope *inspectorReadOnly = nullptr;
} // namespace

InspectorReadOnlyScope::InspectorReadOnlyScope(bool readOnly) : enabled(readOnly) {
    if (enabled) {
        previous = inspectorReadOnly;
        inspectorReadOnly = this;
        ImGui::BeginDisabled();
    }
}
InspectorReadOnlyScope::~InspectorReadOnlyScope() {
    if (enabled) {
        IM_ASSERT(inspectorReadOnly == this);
        inspectorReadOnly = previous;
        ImGui::EndDisabled();
    }
}
bool InspectorDisclosure(const char *label, bool defaultOpen, ImGuiID explicitId, float leadingIconSpace) {
    auto *owner = inspectorReadOnly;
    if (!owner)
        return EditorDesign::Disclosure(label, defaultOpen, explicitId, leadingIconSpace, true);
    // Lift this Inspector-owned value lock only while submitting the navigation
    // item. Any separately owned outer disabled scope remains effective.
    ImGui::EndDisabled();
    inspectorReadOnly = owner->previous;
    const bool open = EditorDesign::Disclosure(label, defaultOpen, explicitId, leadingIconSpace, true);
    ImGui::BeginDisabled();
    inspectorReadOnly = owner;
    return open;
}

// Match DragScalarN grouping and IDs so focus, width and history stay stable.
static bool VectorField(float *values, int count, float speed, const char *format,
                        float min = 0, float max = 0, ImGuiSliderFlags flags = 0) {
    if (ImGui::GetCurrentWindow()->SkipItems) return false;
    ImGui::BeginGroup();
    ImGui::PushID("");
    ImGui::PushMultiItemsWidths(count, ImGui::CalcItemWidth());
    bool changed = false;
    for (int axis = 0; axis < count; ++axis) {
        ImGui::PushID(axis);
        if (axis) ImGui::SameLine(0, ImGui::GetStyle().ItemInnerSpacing.x);
        if (InspectorRows::Active() && ImGui::CalcItemWidth() > 4.6f * ImGui::GetFontSize()) {
            const float size = ImGui::GetFontSize();
            ImGui::AlignTextToFramePadding();
            ImGui::TextDisabled("%c", "XYZ"[axis]);
            ImGui::SameLine(0, size * .25f);
            ImGui::SetNextItemWidth(ImGui::CalcItemWidth() - size);
        }
        changed |= TransformField(values[axis], speed, format, min, max, flags);
        ImGui::PopID();
        ImGui::PopItemWidth();
    }
    ImGui::PopID();
    ImGui::EndGroup();
    return changed;
}

void TrackEdit(EditorDocument &doc) {
    if (ImGui::IsItemActivated())
        doc.BeginEdit();
    EditorFieldFrame::Observe(doc);
    if (ImGui::IsItemDeactivatedAfterEdit())
        doc.CommitEdit();
    else if (ImGui::IsItemDeactivated())
        doc.CancelEdit();
}

// Releasing a stationary drag can deactivate it and open temporary text
// input under the same ID, without a second activation. Snapshot before the
// first typed change too. BeginEdit keeps the original through later digits.
static void BeginNumericEdit(EditorDocument &doc, bool changed) {
    if (changed || ImGui::IsItemActivated())
        doc.BeginEdit();
}

bool DragVec2(EditorDocument &doc, const char *label, glm::vec2 &value, float speed, float min, float max) {
    const ValueField field(label, 11.f);
    auto candidate = value;
    EditorDesign::FieldFrame frame;
    const bool changed =
        VectorField(&candidate.x, 2, speed, "%.4g", min, max, ImGuiSliderFlags_AlwaysClamp);
    BeginNumericEdit(doc, changed);
    if (changed)
        value = candidate;
    TrackEdit(doc);
    return changed;
}

bool DragVec3(EditorDocument &doc, const char *label, glm::vec3 &value, float speed) {
    const ValueField field(label, 16.f);
    auto candidate = value;
    EditorDesign::FieldFrame frame;
    const bool changed = VectorField(&candidate.x, 3, speed, "%.4g");
    BeginNumericEdit(doc, changed);
    if (changed)
        value = candidate;
    TrackEdit(doc);
    return changed;
}

bool DragRotation(EditorDocument &doc, const char *label, glm::quat &value) {
    const ValueField field(label, 16.f);
    auto candidate = glm::degrees(glm::eulerAngles(glm::normalize(value)));
    EditorDesign::FieldFrame frame;
    const bool changed = VectorField(&candidate.x, 3, 0.5f, "%.3g");
    // Keep the authored quaternion, including its sign, in the undo snapshot
    // before converting the first changed Euler value back to a quaternion.
    BeginNumericEdit(doc, changed);
    if (changed)
        value = glm::normalize(glm::quat(glm::radians(candidate)));
    TrackEdit(doc);
    return changed;
}

bool DragScalar(EditorDocument &doc, const char *label, float &value, float speed, float min, float max) {
    const ValueField field(label);
    auto candidate = value;
    EditorDesign::FieldFrame frame;
    const bool changed = TransformField(candidate, speed, "%.4g", min, max);
    BeginNumericEdit(doc, changed);
    if (changed)
        value = candidate;
    TrackEdit(doc);
    return changed;
}

bool DragInt(EditorDocument &doc, const char *label, int &value, int min, int max) {
    const ValueField field(label);
    auto candidate = value;
    EditorDesign::FieldFrame frame;
    const bool changed = TransformField(candidate, 1.0f, "%d", min, max);
    BeginNumericEdit(doc, changed);
    if (changed)
        value = candidate;
    TrackEdit(doc);
    return changed;
}

bool ColorEdit(EditorDocument &doc, const char *label, glm::vec3 &value) {
    const ValueField field(label, 20.f);
    auto candidate = value;
    EditorDesign::FieldFrame frame;
    const bool changed =
        ImGui::ColorEdit3("", &candidate.x, ImGuiColorEditFlags_Float | ImGuiColorEditFlags_HDR);
    if (ImGui::IsItemActivated())
        doc.BeginEdit();
    if (changed)
        value = candidate;
    TrackEdit(doc);
    return changed;
}

bool Checkbox(EditorDocument &doc, const char *label, bool &value) {
    bool v = value;
    if (EditorDesign::Toggle(label, &v)) {
        doc.BeginEdit();
        value = v;
        doc.CommitEdit();
        return true;
    }
    return false;
}

bool TextField(EditorDocument &doc, const char *label, std::string &value) {
    const ValueField field(label, 14.f);
    // Preserve long authored UTF-8 names, including bytes beyond the visible row.
    std::string buffer = value;
    buffer.resize(value.size() + 512);
    EditorDesign::FieldFrame frame;
    const bool changed = ImGui::InputText("", buffer.data(), buffer.size());
    if (ImGui::IsItemActivated())
        doc.BeginEdit();
    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(0))
        if (auto *input = ImGui::GetInputTextState(ImGui::GetItemID())) {
            input->SelectAll();
            input->SelectedAllMouseLock = true;
        }
    if (changed)
        value = buffer.c_str();
    EditorFieldFrame::Observe(doc);
    if (ImGui::IsItemDeactivatedAfterEdit())
        doc.CommitEdit();
    else if (ImGui::IsItemDeactivated())
        doc.CancelEdit();
    return changed;
}

bool StringCombo(EditorDocument &doc, const char *label, std::string &value,
                 const std::vector<std::string> &options, bool allowNone) {
    return LabelledCombo(doc, label, value, options, options, allowNone);
}

bool LabelledCombo(EditorDocument &doc, const char *label, std::string &value,
                   const std::vector<std::string> &labels, const std::vector<std::string> &values,
                   bool allowNone, const char *noneLabel) {
    const ValueField field(label, 14.f);
    bool changed = false;
    std::string preview = value.empty() ? noneLabel : value;
    for (std::size_t i = 0; i < values.size() && i < labels.size(); ++i) {
        if (values[i] == value)
            preview = labels[i];
    }
    bool open;
    {
        EditorDesign::FieldFrame frame;
        open = ImGui::BeginCombo("", preview.c_str());
    }
    if (open) {
        if (allowNone) {
            const bool selected = value.empty();
            if (EditorDesign::Row(noneLabel, selected)) {
                doc.BeginEdit();
                value.clear();
                doc.CommitEdit();
                changed = true;
            }
            if (selected)
                ImGui::SetItemDefaultFocus();
        }
        for (std::size_t i = 0; i < values.size() && i < labels.size(); ++i) {
            ImGui::PushID(static_cast<int>(i));
            const bool selected = values[i] == value;
            if (EditorDesign::Row(labels[i].c_str(), selected)) {
                doc.BeginEdit();
                value = values[i];
                doc.CommitEdit();
                changed = true;
            }
            if (selected)
                ImGui::SetItemDefaultFocus();
            if (labels[i] != values[i])
                ImGui::SetItemTooltip("%s\nStored value: %s", labels[i].c_str(), values[i].c_str());
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    if (!value.empty() && *label && preview != value)
        ImGui::SetItemTooltip("%s\nStored value: %s", preview.c_str(), value.c_str());
    return changed;
}

bool EnumCombo(const char *label, int &value, const char *const *names, int count) {
    const char *preview = value >= 0 && value < count ? names[value] : nullptr;
    const float minimum = preview ? ImGui::CalcTextSize(preview).x + ImGui::GetFrameHeight() +
                                        2 * ImGui::GetStyle().FramePadding.x : 0;
    const ValueField field(label, std::max(7.f, minimum / ImGui::GetFontSize()));
    bool open;
    {
        EditorDesign::FieldFrame frame;
        open = ImGui::BeginCombo("", preview);
    }
    bool changed = false;
    if (open) {
        for (int i = 0; i < count; ++i) {
            ImGui::PushID(i);
            const bool selected = value == i;
            if (EditorDesign::Row(names[i], selected)) {
                value = i;
                changed = true;
            }
            if (selected)
                ImGui::SetItemDefaultFocus();
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    return changed;
}
