#include "DiffuseBakePanel.h"
#include "DiffuseBake.h"
#include "EditorPanels.h"
#include "EditorWidgets.h"
#include "imgui.h"

#include <algorithm>
#include <string>

namespace {
std::string label(const Scene& scene, SceneObjectId id) {
    if(!id) return "None";
    const auto* obj=scene.Find(id);
    return (obj ? obj->name : "Missing object")+" #"+std::to_string(id);
}

void warn(const std::string& text) {
    ImGui::PushStyleColor(ImGuiCol_Text,ImVec4(1,.73f,.35f,1));
    ImGui::TextWrapped("%s",text.c_str());
    ImGui::PopStyleColor();
}
}

void DrawDiffuseBakePanel(EditorDocument& doc, EditorPanelState& state) {
    if(!ImGui::CollapsingHeader("Baked colour bounce (PBR)")) return;
    auto& scene=doc.GetScene();
    auto& settings=scene.Settings();
    auto& setup=settings.diffuseSetup;
    auto& active=settings.diffuseProbe;
    auto& status=state.diffuseStatus;
    if(status.context!=doc.ContextEpoch() || status.generation!=doc.Generation()){
        status={};
        status.context=doc.ContextEpoch();
        status.generation=doc.Generation();
    }
    ImGui::TextWrapped("One room, one fixed point light. Only selected walls and blockers contribute. "
                       "Save material files first. Moving a source needs a new bake.");
    // One transaction for each discrete action. Numeric widgets track their
    // own drags. Nothing is committed during status checks or a failed bake.
    auto edit=[&](auto apply){
        doc.BeginEdit();
        apply();
        doc.CommitEdit();
        status.actionError=doc.ValidationError();
        status.nextCheck=0;
    };
    if(!setup){
        if(active) warn("Existing bake has no source list. Set up its sources before rebaking.");
        else ImGui::TextDisabled("Off. Ordinary scene lighting is unchanged.");
        if(ImGui::Button("Set up colour bounce")){
            edit([&]{
                setup.emplace();
                if(active){
                    setup->centre=active->centre;
                    setup->halfSize=active->halfSize;
                    setup->fade=active->fade;
                }
            });
            return;
        }
        if(active && ImGui::Button("Remove bake")) edit([&]{active.reset();});
        return;
    }

    // Material files can change without a scene transaction. Recheck at most
    // once a second while open and always read fresh data for a bake.
    if(!doc.EditInProgress() && ImGui::GetTime()>=status.nextCheck){
        status.nextCheck=ImGui::GetTime()+1;
        if(!state.assets) status.error="Open a project with a registered material library.";
        else EvaluateDiffuseBake(scene,*state.assets,*setup,nullptr,status.signature,status.error);
    }
    if(!status.actionError.empty()) warn(status.actionError);
    if(!status.error.empty()) warn("Cannot bake. "+status.error);
    if(!active) ImGui::TextWrapped("Off. Set the bounds and sources, then bake.");
    else if(!settings.linearRendering) warn("Lighting is disabled until Linear HDR is enabled.");
    else if(doc.EditInProgress() || !status.error.empty() || setup->lastBake!=status.signature)
        warn("Out of date. The last bake stays in use until you rebake or remove it.");
    else ImGui::TextWrapped("Baked lighting matches the current inputs.");
    ImGui::BeginDisabled(!state.assets || !status.error.empty() || doc.EditInProgress());
    bool requested=ImGui::Button(active ? "Rebake colour bounce" : "Bake colour bounce");
    ImGui::EndDisabled();
    if(requested){
        DiffuseProbe next;
        std::string signature;
        if(EvaluateDiffuseBake(scene,*state.assets,*setup,&next,signature,status.actionError))
            edit([&]{active=next; setup->lastBake=signature;});
        status.nextCheck=0;
        return;
    }
    if(active){
        ImGui::SameLine();
        if(ImGui::Button("Remove bake")){
            edit([&]{active.reset(); setup->lastBake.clear();});
            return;
        }
    }
    ImGui::SeparatorText("Sources");
    ImGui::TextWrapped("Light: %s",label(scene,setup->lamp).c_str());
    if(ImGui::Button("Use selected light")){
        const auto* o=doc.SelectedObject();
        if(!o || !o->light || o->light->kind!=SceneLightKind::Point || doc.Selection().size()!=1)
            status.actionError="Select one point light in the Hierarchy.";
        else edit([&]{setup->lamp=o->id;});
        return;
    }
    ImGui::TextWrapped("Select static, axis-aligned boxes in the Hierarchy. Use opaque PBR materials without images.");
    if(ImGui::Button("Add selected boxes")){
        auto ids=setup->boxes;
        if(doc.Selection().empty()) status.actionError="Select at least one box.";
        else {
            for(auto id:doc.Selection()){
                const auto* o=scene.Find(id);
                if(!o || !o->render || o->render->shape!=SceneShape::Box){
                    status.actionError="Only boxes can be added. Check the selection.";
                    return;
                }
                if(std::find(ids.begin(),ids.end(),id)==ids.end()) ids.push_back(id);
            }
            if(ids.size()>32) status.actionError="Choose at most 32 boxes.";
            else edit([&]{setup->boxes=std::move(ids);});
        }
        return;
    }
    ImGui::SameLine();
    ImGui::Text("%u / 32",unsigned(setup->boxes.size()));
    ImGui::SeparatorText("Influence box");
    if(ImGui::Button("Fit to selected box")){
        const auto* o=doc.SelectedObject();
        if(!o || !o->render || o->render->shape!=SceneShape::Box || o->parent ||
           o->transform.rotation!=glm::quat(1,0,0,0) || o->transform.scale!=glm::vec3(1) ||
           doc.Selection().size()!=1)
            status.actionError="Select one unrotated, unit-scale root box to copy its bounds.";
        else edit([&]{
            setup->centre=o->transform.position;
            setup->halfSize=o->render->halfExtents;
        });
        return;
    }
    ImGui::TextWrapped("Centre the probe in open air. The fade runs inward from all six faces.");
    ImGui::PushID("Diffuse bounds");
    DragVec3(doc,"Centre (m)",setup->centre,.05f);
    DragScalar(doc,"Half width X (m)",setup->halfSize.x,.05f,.01f,10000);
    DragScalar(doc,"Half height Y (m)",setup->halfSize.y,.05f,.01f,10000);
    DragScalar(doc,"Half depth Z (m)",setup->halfSize.z,.05f,.01f,10000);
    DragScalar(doc,"Fade (m)",setup->fade,.01f,0,10000);
    ImGui::PopID();
    ImGui::SeparatorText("Walls and blockers");
    for(auto it=setup->boxes.begin();it!=setup->boxes.end();++it){
        ImGui::PushID(std::to_string(*it).c_str());
        bool remove=ImGui::SmallButton("Remove");
        ImGui::PopID();
        if(remove){
            edit([&]{setup->boxes.erase(it);});
            return;
        }
        ImGui::SameLine();
        ImGui::TextWrapped("%s",label(scene,*it).c_str());
    }
    if(ImGui::Button("Remove setup and bake")) edit([&]{active.reset();setup.reset();});
}
