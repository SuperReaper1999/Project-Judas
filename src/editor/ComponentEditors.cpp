#include "authoring/AuthoringDocument.h"
#include "InspectorFieldLabel.h"
#include "InspectorRows.h"
#include "../PowertrainAuthoring.h"
#include "SkeletonAuthoring.h"
#include <set>
#include "CollisionAsset.h"
#include "NavigationAsset.h"
#include "Prefab.h"
#include "RuntimeWorld.h"
#include "ComponentEditors.h"
#include "TerrainV2Inspector.h"
#include "ParticleEmitterEditor.h"
#include "DeformableEditor.h"
#include "deformables/StructuralSkin.h"
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <optional>
#include <fstream>
#include "ModelLoader.h"
#include "SceneFingerprint.h"
#include "ScriptSystem.h"
#include "scripting/compiled/ModuleHost.h"
#include "ResourceManager.h"

#include <glm/gtc/quaternion.hpp>

#include "imgui.h"
#include "imgui_internal.h"

#include "AssetDatabase.h"
#include "Project.h"
#include "EditorPanels.h"
#include "CollisionAsset.h"
#include "EditorWidgets.h"
#include "EditorPanelWidgets.h"
#include "EditorDesign.h"
#include "AssetBrowserPanel.h"
#include "AssetBrowserModel.h"

bool DrawTypedAssetRows(EditorPanelState &state, AssetType type, const std::string &current, std::string &chosen) {
    if (!state.assets) return false;
    if (!state.assetBrowser) state.assetBrowser = std::make_shared<EditorAssetBrowserState>();
    auto &browser = *state.assetBrowser;
    browser.BindLibrary(state.assets->AssetsDir());
    if (ImGui::IsWindowAppearing()) {
        browser.query[0] = 0;
        browser.pickerFilter = 0;
        ImGui::SetKeyboardFocusHere();
    }
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##query", "Name, folder, ID or source...", browser.query, sizeof(browser.query));
    ImGui::TextDisabled("%s", AssetTypeName(type));
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-1);
    ImGui::Combo("##collection", &browser.pickerFilter, "All\0Favourites\0Recent\0");
    ImGuiTextFilter filter(browser.query);
    unsigned matches = 0;
    for (const auto &[id, record] : state.assets->Records()) {
        if (record.type != type || !browser.Included(id, browser.pickerFilter)) continue;
        const auto path = EditorAssetBrowserPath(record, browser.library);
        if (!filter.PassFilter((path + " " + id + " " + record.source).c_str())) continue;
        ++matches;
        ImGui::PushID(id.c_str());
        const bool marked = browser.favourites.count(id);
        if (ImGui::Selectable(marked ? "[*]" : "[ ]", false, ImGuiSelectableFlags_NoAutoClosePopups,
                              {ImGui::GetFontSize()*2,0})) {
            if (marked) browser.favourites.erase(id);
            else browser.favourites.insert(id);
        }
        ImGui::SetItemTooltip("Toggle favourite");
        ImGui::SameLine();
        ImGui::BeginDisabled(record.missing);
        const bool clicked = ImGui::Selectable((path + (record.missing ? " [missing]" : "")).c_str(), current == id);
        ImGui::SetItemTooltip("%s\n%s", id.c_str(), record.path.c_str());
        ImGui::EndDisabled();
        ImGui::PopID();
        if (clicked && EditorCanAssignAsset(&record, type)) {
            chosen = id;
            browser.Remember(id);
            return true;
        }
    }
    if (!matches) {
        if (type == AssetType::Material && !browser.query[0] && !browser.pickerFilter)
            ImGui::TextWrapped("No materials yet. Open Asset tools and choose Create material.");
        else
            ImGui::TextDisabled("No matches");
    }
    return false;
}

bool DrawMaterialOverrideControls(MaterialOverride& candidate,const MaterialDefinition& base,EditorPanelState& state) {
    auto resolved=ApplyMaterialOverride(base,candidate);bool changed=false;
    auto colour=resolved.baseColor;if(ImGui::ColorEdit4(InspectorFieldLabel("Base colour / opacity (linear)"),&colour.x)){candidate.baseColor=colour;changed=true;}
    int alpha=int(resolved.alpha);if(ImGui::Combo(InspectorFieldLabel("Alpha mode"),&alpha,"Opaque\0Cutout\0Alpha blend\0")){candidate.alpha=MaterialAlpha(alpha);changed=true;}
    float cutoff=resolved.alphaCutoff;if(ImGui::SliderFloat(InspectorFieldLabel("Cutout threshold"),&cutoff,0,1)){candidate.alphaCutoff=cutoff;changed=true;}
    float rough=resolved.roughness;if(ImGui::SliderFloat(InspectorFieldLabel("Roughness"),&rough,0,1)){candidate.roughness=rough;changed=true;}
    float metal=resolved.metallic;if(ImGui::SliderFloat(InspectorFieldLabel("Metallic"),&metal,0,1)){candidate.metallic=metal;changed=true;}
    auto emission=resolved.emissive;if(ImGui::ColorEdit3(InspectorFieldLabel("Emission (linear)"),&emission.x,ImGuiColorEditFlags_HDR)){candidate.emissive=emission;changed=true;}
    float intensity=resolved.emissiveIntensity;if(ImGui::DragFloat(InspectorFieldLabel("Emission intensity"),&intensity,.05f,0,100000)){candidate.emissiveIntensity=intensity;changed=true;}
    float normal=resolved.normalStrength;if(ImGui::SliderFloat(InspectorFieldLabel("Normal strength"),&normal,0,8)){candidate.normalStrength=normal;changed=true;}
    float occlusion=resolved.occlusionStrength;if(ImGui::SliderFloat(InspectorFieldLabel("Occlusion strength"),&occlusion,0,1)){candidate.occlusionStrength=occlusion;changed=true;}
    bool sided=resolved.doubleSided;if(ImGui::Checkbox("Double sided",&sided)){candidate.doubleSided=sided;changed=true;}
    auto uvScale=resolved.uvScale;if(ImGui::DragFloat2(InspectorFieldLabel("UV scale"),&uvScale.x,.05f)){candidate.uvScale=uvScale;changed=true;}
    auto uvOffset=resolved.uvOffset;if(ImGui::DragFloat2(InspectorFieldLabel("UV offset"),&uvOffset.x,.01f)){candidate.uvOffset=uvOffset;changed=true;}
    const char* labels[]={"Base colour texture","Metallic / roughness texture","Normal texture","Occlusion texture","Emission texture"};
    for(size_t i=0;i<5;++i) {
        ImGui::PushID(int(i));auto& override=candidate.textures[i];const auto* asset=override&&state.assets?state.assets->Find(*override):nullptr;
        std::string label=!override?"Inherit source":override->empty()?"Remove texture":asset?asset->relativePath:*override;
        if (InspectorFieldLabel field(labels[i]); ImGui::BeginCombo(field,label.c_str())) {
            if(ImGui::Selectable("Inherit source",!override)){override.reset();changed=true;}
            if(ImGui::Selectable("Remove texture",override&&override->empty())){override=std::string{};changed=true;}
            std::string picked;
            if (DrawTypedAssetRows(state, AssetType::Texture, override.value_or(""), picked)) {
                override = picked;
                changed = true;
            }
            ImGui::EndCombo();
        }
        if(override&&!override->empty()&&state.resources) {
            auto resourceState=state.resources->StateOf(*override);ImGui::TextDisabled("%s",ResourceStateName(resourceState));
            if(resourceState==ResourceState::Failed)ImGui::TextWrapped("%s",state.resources->ErrorOf(*override).c_str());
        }
        ImGui::PopID();
    }
    if (!MaterialOverrideEmpty(candidate)) {
        ImGui::TextWrapped("Local changes. The source material is unchanged.");
        if (ImGui::Button("Reset local changes")) {
            candidate = {};
            changed = true;
        }
    }
    ImGui::TextWrapped("Opaque ignores opacity; cutout tests colour × texture alpha; alpha blend uses opacity. The camera screen uses cheaper rendering.");
    return changed;
}


// The inspector's asset fields: a combo over the project's assets of one
// type (name shown, id stored), a drop target for the Asset Browser's
// drag payload, full identity on hover, and explicit missing-file status.
void CommitInspectorAsset(EditorDocument &doc, std::string &field, const std::string &id) {
    doc.BeginEdit();
    field = id;
    doc.CommitEdit();
}

// Return a choice without opening a document transaction. A primitive can
// then create its first slot and assign the picked ID in a single edit.
static std::optional<std::string> PickAsset(const char *label, const std::string &assetId, AssetType type,
                                            bool allowNone, EditorPanelState &state) {
    std::optional<std::string> choice;
    const auto *existing = state.assets ? state.assets->Find(assetId) : nullptr;
    const auto preview = existing ? std::filesystem::u8path(existing->relativePath).filename().u8string() :
                         assetId.empty() ? "Choose asset..." : "Missing asset";
    // Keep the useful end of long paths visible. The picker and tooltip still
    // distinguish files with the same name by path and stable ID.
    InspectorRows::Caption(label, std::max(9.f, (ImGui::CalcTextSize(preview.c_str()).x +
                           ImGui::GetFrameHeight() + 2 * ImGui::GetStyle().FramePadding.x) / ImGui::GetFontSize()));
    ImGui::PushOverrideID(ImGui::GetID(label));
    if (ImGui::BeginCombo("", preview.c_str(), ImGuiComboFlags_HeightLarge | ImGuiComboFlags_PopupAlignLeft)) {
        std::string picked;
        const bool clear = allowNone && ImGui::Selectable("(none)", assetId.empty());
        if ((clear || DrawTypedAssetRows(state, type, assetId, picked)) && picked != assetId)
            choice = picked;
        ImGui::EndCombo();
    }
    ImGui::PopID();
    if(ImGui::BeginItemTooltip()){
        ImGui::PushTextWrapPos(ImGui::GetFontSize()*35);
        const AssetRecord* selected=state.assets?state.assets->Find(assetId):nullptr;
        if(selected)ImGui::TextUnformatted(selected->relativePath.c_str());
        if(!assetId.empty())ImGui::Text("Stored asset ID: %s",assetId.c_str());
        ImGui::Text("Select a %s asset or drop one from Assets.",AssetTypeName(type));
        ImGui::PopTextWrapPos();ImGui::EndTooltip();
    }
    if (ImGui::BeginDragDropTarget()) {
        if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(kAssetDragPayload)) {
            const std::string droppedId(static_cast<const char*>(payload->Data), payload->DataSize);
            const AssetRecord* record = state.assets ? state.assets->Find(droppedId) : nullptr;
            if (EditorCanAssignAsset(record, type)) {
                if (assetId != droppedId) choice = droppedId;
            } else {
                state.status = std::string("Drop requires an available asset of type ") + AssetTypeName(type);
            }
        }
        ImGui::EndDragDropTarget();
    }
    if (assetId.empty() || choice) return choice;
    const AssetRecord* record = state.assets ? state.assets->Find(assetId) : nullptr;
    ImGui::PushTextWrapPos(0);
    if (!record) {
        ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.3f, 1.0f), "  unknown asset id %s", assetId.c_str());
    } else if (record->type != type) {
        ImGui::TextWrapped("Wrong type: expected %s", AssetTypeName(type));
    } else if (record->missing) {
        ImGui::TextColored(ImVec4(1.0f, 0.6f, 0.2f, 1.0f), "  file missing: %s", record->relativePath.c_str());
    }
    ImGui::PopTextWrapPos();
    return choice;
}

void AssetField(EditorDocument &doc, const char *label, std::string &assetId, AssetType type, bool allowNone,
                EditorPanelState &state) {
    if (auto picked = PickAsset(label, assetId, type, allowNone, state))
        CommitInspectorAsset(doc, assetId, *picked);
}

namespace {
const char* const kMotionNames[] = {"static", "dynamic", "kinematic"};
const char* const kGravityKindNames[] = {"Radial (Radical)", "Uniform"};
const char* const kRegionNames[] = {"sphere", "box"};
const char* const kLightKindNames[] = {"point", "spot"};
const char* const kVehicleGravityNames[] = {"local", "celestial"};
const char* const kViewNames[] = {"third-person", "first-person"};


void DrawUIComponent(EditorDocument& doc,SceneObject& o,EditorPanelState& state){
    auto& u=*o.ui;AssetField(doc,"UI document",u.asset,AssetType::UI,false,state);Checkbox(doc,"Enabled",u.enabled);
    TextField(doc,"Runtime document name",u.name);
    ImGui::TextWrapped("Edit UI document opens this shared asset. Save its changes separately from the scene.");
}
void DrawWheel(EditorDocument& doc,SceneObject& object,EditorPanelState& state){
    auto& v=*object.wheel;Checkbox(doc,"Wheel enabled",v.enabled);
    const auto* chassis=doc.GetScene().Find(v.chassis);
    if (InspectorFieldLabel field("Chassis"); ImGui::BeginCombo(field,chassis?chassis->name.c_str():"Select dynamic body")){
        for(const auto& candidate:doc.GetScene().Objects())if(((candidate.body&&candidate.body->motion==SceneBodyMotion::Dynamic)||candidate.deformable)&&candidate.id!=object.id&&ImGui::Selectable((candidate.name+" ##"+std::to_string(candidate.id)).c_str(),candidate.id==v.chassis)){
            doc.BeginEdit();v.chassis=candidate.id;doc.CommitEdit();}
        ImGui::EndCombo();
    }
    TextField(doc,"Rigid partition part key (optional)",v.part);
    DragVec3(doc,"Mount (chassis/part local)",v.mount);
    auto degrees=glm::degrees(glm::eulerAngles(glm::normalize(v.orientation)));
    if(ImGui::DragFloat3(InspectorFieldLabel("Frame rotation degrees"),&degrees.x,.5f))v.orientation=glm::normalize(glm::quat(glm::radians(degrees)));
    TrackEdit(doc);
    DragScalar(doc,"Wheel radius m",v.radius,.01f);
    DragScalar(doc,"Tread width m",v.width,.01f);
    DragScalar(doc,"Minimum suspension m",v.minLength,.01f);DragScalar(doc,"Rest suspension m",v.restLength,.01f);DragScalar(doc,"Maximum suspension m",v.maxLength,.01f);
    DragScalar(doc,"Spring N/m",v.springStiffness,100);DragScalar(doc,"Damping N s/m",v.damping,20);
    DragScalar(doc,"Spin inertia kg m2",v.spinInertia,.1f);DragScalar(doc,"Tyre friction",v.friction,.05f);DragScalar(doc,"Rolling resistance",v.rollingResistance,.001f);
    if(state.project){const auto& categories=state.project->Settings().classification;
        DrawCategoryLayer(doc,"Wheel collision layer",v.collisionLayer,categories.collision);DrawCategoryMask(doc,"Wheel collision mask",v.collisionMask,categories.collision);
        DrawCategoryMask(doc,"Wheel required tags",v.requiredTags,categories.tags,false);DrawCategoryMask(doc,"Wheel excluded tags",v.excludedTags,categories.tags,false);}
    ImGui::TextWrapped("Local frame: suspension -Y, axle +X, rolling forward -Z. Mount and frame are relative to the chassis; no world-up assumption. This entity presents the wheel only. fixedUpdate supplies torque, brake and steering.");
    if(ImGui::TreeNode("Tyre response and belt contact")) {
        DragScalar(doc,"Rebound damping multiplier",v.reboundRatio,.05f);
        DragScalar(doc,"Longitudinal slip stiffness",v.longitudinalStiffness,.25f);
        DragScalar(doc,"Lateral slip stiffness",v.lateralStiffness,.25f);
        ImGui::TextWrapped("Load-scaled running tyre stiffness; low-speed contact uses static grip. Higher values resist slip more strongly. Grip still shares a combined friction limit.");
        const float span=2.f*std::max(0.f,v.radius);
        DragScalar(doc,"Belt sample offset (m)",v.beltSampleOffset,.01f,-span,span);
        ImGui::TextWrapped("Leave at 0 for ordinary wheels. For a track, sample in front (+) or behind (-) the axle, up to %.3g m. This shares the wheel's suspension.",span);
        ImGui::TreePop();
    }
    if(state.runtime)if(const auto* live=state.runtime->RuntimeWheel(object.id)) {
        const auto& current=live->state;
        ImGui::SeparatorText("Live wheel");
        ImGui::TextUnformatted(current.sleeping?"Sleeping":current.contact?"Ground contact":"No support");
        const float compression=(v.restLength-current.length)/std::max(1e-4f,v.restLength-v.minLength);
        ImGui::ProgressBar(std::clamp(compression,0.f,1.f),ImVec2(-1,0),"Suspension compression");
        ImGui::Text("Travel %.3f m | Support %.0f N",current.length,current.normalForce);
        ImGui::Text("Spin %.1f rpm | Grip %.0f%%",current.angularVelocity*9.5492966f,current.gripUtilization*100);
        ImGui::Text("Slip ratio %.3f | Lateral angle %.1f deg",current.slipRatio,glm::degrees(current.slipAngle));
        ImGui::Text("Tyre impulse %.3f / %.3f N s",current.longitudinalImpulse,current.lateralImpulse);
        if(!current.diagnostic.empty())ImGui::TextWrapped("%s",current.diagnostic.c_str());
    }
    std::string error;if(!ValidateWheelSettings(v,error))ImGui::TextColored(ImVec4(1,.3f,.2f,1),"%s",error.c_str());
}
void PowertrainNumber(EditorDocument& doc,const char* label,double& value){double next=value;if(ImGui::InputDouble(label,&next,0,0,"%.8g")&&std::isfinite(next)){doc.BeginEdit();value=next;doc.CommitEdit();}}
void DrawPowertrain(EditorDocument& doc,SceneObject& object,EditorPanelState& state){
    auto& train=*object.powertrain;Checkbox(doc,"Mechanical assembly enabled",train.enabled);
    auto entity=[&](const char* label,uint64_t& id,bool wheel,bool allowNone){const auto* target=doc.GetScene().Find(id);if (InspectorFieldLabel field(label); ImGui::BeginCombo(field,target?target->name.c_str():"None / missing")){if(allowNone&&ImGui::Selectable("World / no bearing",id==0)){doc.BeginEdit();id=0;doc.CommitEdit();}for(const auto& candidate:doc.GetScene().Objects())if((wheel?bool(candidate.wheel):bool(candidate.body))&&ImGui::Selectable((candidate.name+" ##"+std::to_string(candidate.id)).c_str(),candidate.id==id)){doc.BeginEdit();id=candidate.id;doc.CommitEdit();}ImGui::EndCombo();}};
    auto shaft=[&](const char* label,unsigned& index){const char* preview=index<train.shafts.size()?train.shafts[index].name.c_str():"Missing shaft";if (InspectorFieldLabel field(label); ImGui::BeginCombo(field,preview)){for(unsigned i=0;i<train.shafts.size();++i)if(ImGui::Selectable((train.shafts[i].name+" ##"+std::to_string(i)).c_str(),i==index)){doc.BeginEdit();index=i;doc.CommitEdit();}ImGui::EndCombo();}};
    const char* shaftKinds[]={"Internal rotor","Wheel terminal","Body rotor"};
    for(size_t i=0;i<train.shafts.size();++i){ImGui::PushID(int(i));auto& v=train.shafts[i];if(ImGui::TreeNode("shaft", "%zu: %s",i,v.name.c_str())){
        TextField(doc,"Shaft name",v.name);int representation=int(v.kind);if(EnumCombo("Shaft representation",representation,shaftKinds,3)){doc.BeginEdit();v.kind=PowertrainShaftKind(representation);if(v.kind==PowertrainShaftKind::Internal)v.target=0;if(v.kind==PowertrainShaftKind::Wheel)v.bearing=0;doc.CommitEdit();}
        if(v.kind==PowertrainShaftKind::Internal){PowertrainNumber(doc,"Rotor inertia kg m2",v.inertia);PowertrainNumber(doc,"Initial speed rad/s",v.initialAngularVelocity);}
        else entity("Physical terminal",v.target,v.kind==PowertrainShaftKind::Wheel,false);
        PowertrainNumber(doc,"Shaft viscous drag N m s",v.viscousDrag);
        if(v.kind!=PowertrainShaftKind::Wheel){entity("Reaction bearing",v.bearing,false,true);DragVec3(doc,"Rotation axis (bearing local / world)",v.axis);}else ImGui::TextWrapped("Wheel axle, inertia and chassis reaction come from the selected M81 component.");
        if(ImGui::Button("Remove shaft and incident elements")){doc.BeginEdit();const auto affected=[&](unsigned n){return n==i;};train.sources.erase(std::remove_if(train.sources.begin(),train.sources.end(),[&](const auto& x){return affected(x.shaft);}),train.sources.end());train.brakes.erase(std::remove_if(train.brakes.begin(),train.brakes.end(),[&](const auto& x){return affected(x.shaft);}),train.brakes.end());train.links.erase(std::remove_if(train.links.begin(),train.links.end(),[&](const auto& x){return affected(x.input)||affected(x.output)||(x.kind==PowertrainLinkKind::Differential&&affected(x.outputB));}),train.links.end());for(auto& x:train.sources)if(x.shaft>i)--x.shaft;for(auto& x:train.brakes)if(x.shaft>i)--x.shaft;for(auto& x:train.links){if(x.input>i)--x.input;if(x.output>i)--x.output;if(x.outputB>i)--x.outputB;}train.shafts.erase(train.shafts.begin()+i);doc.CommitEdit();ImGui::TreePop();ImGui::PopID();break;}
        ImGui::TreePop();}ImGui::PopID();}
    if(train.shafts.size()<32&&ImGui::Button("Add internal shaft")){doc.BeginEdit();PowertrainShaft v;v.name="shaft_"+std::to_string(train.shafts.size());train.shafts.push_back(v);doc.CommitEdit();}
    const char* sourceKinds[]={"Combustion curve","Electric torque / power","Custom script torque"};
    for(size_t i=0;i<train.sources.size();++i){ImGui::PushID(100+int(i));auto& v=train.sources[i];if(ImGui::TreeNode("source","Source: %s",v.name.c_str())){TextField(doc,"Source name",v.name);shaft("Driven shaft",v.shaft);Combo(doc,"Power source",v.kind,sourceKinds,3);PowertrainNumber(doc,"Maximum torque N m",v.maxTorque);PowertrainNumber(doc,"Maximum power W",v.maxPower);PowertrainNumber(doc,"Starter torque N m",v.starterTorque);
        for(size_t p=0;p<v.torqueCurve.size();++p){ImGui::PushID(int(p));PowertrainNumber(doc,"Curve RPM",v.torqueCurve[p].rpm);PowertrainNumber(doc,"Curve torque N m",v.torqueCurve[p].torque);if(ImGui::Button("Remove curve point")){doc.BeginEdit();v.torqueCurve.erase(v.torqueCurve.begin()+p);doc.CommitEdit();ImGui::PopID();break;}ImGui::PopID();}if(v.torqueCurve.size()<64&&ImGui::Button("Add torque point")){doc.BeginEdit();v.torqueCurve.push_back({v.torqueCurve.empty()?0:v.torqueCurve.back().rpm+1000,100});doc.CommitEdit();}
        if(ImGui::Button("Remove source")){doc.BeginEdit();train.sources.erase(train.sources.begin()+i);doc.CommitEdit();ImGui::TreePop();ImGui::PopID();break;}ImGui::TreePop();}ImGui::PopID();}
    if(!train.shafts.empty()&&train.sources.size()<32&&ImGui::Button("Add custom source")){doc.BeginEdit();PowertrainSource v;v.name="source_"+std::to_string(train.sources.size());train.sources.push_back(v);doc.CommitEdit();}
    const char* linkKinds[]={"Ideal gear","Torque-limited clutch","Open differential"};
    for(size_t i=0;i<train.links.size();++i){ImGui::PushID(200+int(i));auto& v=train.links[i];if(ImGui::TreeNode("link","Coupling: %s",v.name.c_str())){TextField(doc,"Coupling name",v.name);Combo(doc,"Coupling mechanism",v.kind,linkKinds,3);shaft("Input shaft",v.input);shaft("Output shaft",v.output);if(v.kind==PowertrainLinkKind::Differential)shaft("Second output shaft",v.outputB);PowertrainNumber(doc,"Output / input speed ratio",v.ratio);if(v.kind==PowertrainLinkKind::Clutch)PowertrainNumber(doc,"Clutch output torque capacity N m",v.maxTorque);if(ImGui::TreeNode("Physical connection prerequisite (optional)")){
            auto& connection=v.connection;
            const auto* owner=doc.GetScene().Find(connection.owner);
            if (InspectorFieldLabel field("Material owner"); ImGui::BeginCombo(field,owner?owner->name.c_str():"None (M82 independent link)")){
                if(ImGui::Selectable("None",connection.owner==0)){doc.BeginEdit();connection={};doc.CommitEdit();}
                for(const auto& candidate:doc.GetScene().Objects())if(candidate.deformable&&ImGui::Selectable((candidate.name+" ##material"+std::to_string(candidate.id)).c_str(),candidate.id==connection.owner)){
                    doc.BeginEdit();connection={};connection.owner=candidate.id;doc.CommitEdit();
                }
                ImGui::EndCombo();
            }
            if(connection.owner){
                owner=doc.GetScene().Find(connection.owner);
                Checkbox(doc,"Use material groups (no attachment constraint)",connection.groups);
                auto group=[&](const char* label,std::string& key,bool optional){
                    if (InspectorFieldLabel field(label); ImGui::BeginCombo(field,key.empty()?(optional?"None (attachment only)":"Select attachment"):key.c_str())){
                        if(optional&&ImGui::Selectable("None",key.empty())){doc.BeginEdit();key.clear();doc.CommitEdit();}
                        if(connection.groups)TextField(doc,label,key);
                        if(!connection.groups&&owner&&owner->deformable)for(const auto& attachment:owner->deformable->attachments)if(ImGui::Selectable(attachment.group.c_str(),attachment.group==key)){doc.BeginEdit();key=attachment.group;doc.CommitEdit();}
                        ImGui::EndCombo();
                    }
                };
                group("Physical terminal attachment",connection.attachment,false);
                group("Material path to root attachment",connection.rootAttachment,true);
                ImGui::TextWrapped("Released, disabled or missing attachments disconnect this link. A root also requires an intact material path. Commands do not heal damage.");
            }
            ImGui::TreePop();
        }
        if(ImGui::Button("Remove coupling")){doc.BeginEdit();train.links.erase(train.links.begin()+i);doc.CommitEdit();ImGui::TreePop();ImGui::PopID();break;}ImGui::TreePop();}ImGui::PopID();}
    if(train.shafts.size()>=2&&train.links.size()<64&&ImGui::Button("Add gear / coupling")){doc.BeginEdit();PowertrainLink v;v.name="coupling_"+std::to_string(train.links.size());train.links.push_back(v);doc.CommitEdit();}
    for(size_t i=0;i<train.brakes.size();++i){ImGui::PushID(300+int(i));auto& v=train.brakes[i];if(ImGui::TreeNode("brake","Brake: %s",v.name.c_str())){TextField(doc,"Brake name",v.name);shaft("Braked shaft",v.shaft);PowertrainNumber(doc,"Brake torque capacity N m",v.maxTorque);if(ImGui::Button("Remove brake")){doc.BeginEdit();train.brakes.erase(train.brakes.begin()+i);doc.CommitEdit();ImGui::TreePop();ImGui::PopID();break;}ImGui::TreePop();}ImGui::PopID();}
    if(!train.shafts.empty()&&train.brakes.size()<32&&ImGui::Button("Add mechanical brake")){doc.BeginEdit();PowertrainBrake v;v.name="brake_"+std::to_string(train.brakes.size());train.brakes.push_back(v);doc.CommitEdit();}
    ImGui::TextWrapped("Mechanical graph only: fixedUpdate supplies source inputs, clutch engagement, ratio selection and brakes. Internal/body axes are bearing-local, or world-space without a bearing. An open differential constrains average output speed; it does not force equal wheel speed.");
    std::string error;if(!ValidatePowertrainSettings(train,error))ImGui::TextColored(ImVec4(1,.3f,.2f,1),"%s",error.c_str());
    if(state.runtime)if(const auto* runtime=state.runtime->RuntimePowertrain(object.id)){ImGui::Text("Mechanical solve: %s | residual %.5g",runtime->state.converged?"converged":"failed",runtime->state.residual);for(size_t i=0;i<runtime->state.shafts.size();++i)ImGui::Text("%s: %.1f RPM",runtime->settings.shafts[i].name.c_str(),runtime->state.shafts[i].angularVelocity*60/(2*3.141592653589793));}
}
void DrawCharacter(EditorDocument &doc, SceneObject &object, EditorPanelState &state) {
    auto &m = *object.characterMotor;
    Checkbox(doc, "Motor enabled", m.enabled);
    DragScalar(doc, "Radius", m.radius, .01f);
    ImGui::SetItemTooltip("Width of the character's collision capsule, in metres.");
    DragScalar(doc, "Cylinder half height", m.halfHeight, .01f);
    ImGui::SetItemTooltip(
        "Half the straight middle section; total height is twice this value plus twice the radius.");
    DragScalar(doc, "Step height", m.stepHeight, .01f);
    DragScalar(doc, "Maximum slope degrees", m.maxSlopeDegrees, 1);
    ImGui::TextWrapped("Walking speed, jumping and input are set by the character's script.");
    if (InspectorDisclosure("Advanced character settings")) {
        DragScalar(doc, "Support probe", m.supportDistance, .01f);
        DragScalar(doc, "Skin", m.skin, .001f);
        DragScalar(doc, "Gravity multiplier", m.gravityScale, .1f);
        DragScalar(doc, "Reorientation degrees/sec", m.reorientationDegreesPerSecond, 1);
        DragScalar(doc, "Interaction mass kg", m.interactionMass, 1);
        DragScalar(doc, "Max push impulse", m.maxPushImpulse, 1);
        DragVec3(doc, "Shape offset", m.offset);
        if (state.project) {
            const auto &categories = state.project->Settings().classification;
            DrawCategoryLayer(doc, "Collision layer", m.collisionLayer, categories.collision);
            DrawCategoryMask(doc, "Collision mask", m.collisionMask, categories.collision);
            DrawCategoryMask(doc, "Required collider tags", m.requiredTags, categories.tags, false);
            DrawCategoryMask(doc, "Excluded collider tags", m.excludedTags, categories.tags, false);
        }
    }
}

std::string ScriptPropertyLabel(const std::string &key) {
    std::string result;
    for (size_t i = 0; i < key.size(); ++i) {
        const auto c = static_cast<unsigned char>(key[i]);
        const bool separator = c == '_' || c == '-';
        const bool boundary = i && std::isupper(c) &&
                              (std::islower(static_cast<unsigned char>(key[i - 1])) ||
                               (i + 1 < key.size() && std::isupper(static_cast<unsigned char>(key[i - 1])) &&
                                std::islower(static_cast<unsigned char>(key[i + 1]))));
        if ((separator || boundary) && !result.empty() && result.back() != ' ')
            result += ' ';
        if (!separator)
            result += char(c);
    }
    if (!result.empty())
        result[0] = char(std::toupper(static_cast<unsigned char>(result[0])));
    return result;
}

void DrawScripts(EditorDocument &doc, SceneObject &o, EditorPanelState &state) {
    size_t remove = o.scripts.size();
    for (size_t i = 0; i < o.scripts.size(); ++i) {
        auto &slot = o.scripts[i];
        ImGui::PushID(static_cast<int>(i));
        const auto *record = state.assets ? state.assets->Find(slot.asset) : nullptr;
        if (record && !record->missing) {
            ImGui::AlignTextToFramePadding();
            const auto name = std::filesystem::u8path(record->relativePath).filename().u8string();
            ImGui::TextWrapped("%s", name.c_str());
            ImGui::SetItemTooltip("%s", record->relativePath.c_str());
        } else if (slot.asset.empty()) {
            ImGui::TextDisabled("Choose a script for this slot");
            AssetField(doc, "Script asset", slot.asset, AssetType::Script, false, state);
        } else if (state.assets) {
            ImGui::TextWrapped("Script is missing. Choose Replace or remove script below.");
        } else {
            ImGui::TextWrapped("Script attached. Open its project to inspect the source.");
        }
        const bool focused = state.inspectorTask == "Scripts" && state.mode == EditorMode::Edit &&
                             record && !record->missing;
        auto editSource = [&] {
            ImGui::BeginDisabled(slot.asset.empty());
            if (EditorDesign::ActionButton(focused ? "Edit shared script" : "Edit script", EditorDesign::Tone::Secondary))
                state.editScriptAsset = slot.asset;
            ImGui::SetItemTooltip("Edit the source used by every object with this script.");
            ImGui::EndDisabled();
        };
        if (focused) {
            ImGui::TextDisabled("Settings on this object");
            if (!slot.enabled) ImGui::TextWrapped("Script is disabled. These settings take effect when enabled.");
        } else {
            if (record && !record->missing) EditorPanelWidgets::NextActionOnRow("Edit script");
            editSource();
            Checkbox(doc, "Enabled", slot.enabled);
        }
        // Native inspection may need a first compile. A folded section
        // must never pay that cost just because the entity was selected.
        const bool native = JudasCompiled::ModuleHost::load != nullptr;
        if (state.mode == EditorMode::Edit && record && !record->missing &&
            (focused || !native || InspectorDisclosure("Script settings", false, ImGui::GetID("Script settings")))) {
            struct Metadata {
                std::filesystem::file_time_type time;
                std::string schema, error;
            };
            static std::map<std::string, Metadata> cache;
            std::error_code ec;
            const auto stamp = std::filesystem::last_write_time(record->path, ec);
            auto it = cache.find(record->path);
            if (it == cache.end() || it->second.time != stamp) {
                Metadata metadata;
                metadata.time = stamp;
                ScriptSystem::Inspect(*state.assets, slot.asset, metadata.schema, metadata.error);
                it = cache.insert_or_assign(record->path, std::move(metadata)).first;
            }
            auto &metadata = it->second;
            std::vector<ScriptProperty> fields;
            std::string error = metadata.error;
            if (error.empty() &&
                ScriptSystem::ReadProperties(metadata.schema, slot.properties, fields, error)) {
                const auto settingsLabel = "Settings (" + std::to_string(fields.size()) + ")";
                if (native && fields.empty())
                    ImGui::TextDisabled("No script settings");
                if (!fields.empty() &&
                    (focused || native || InspectorDisclosure(settingsLabel.c_str(), false, ImGui::GetID("Script settings")))) {
                    for (auto &f : fields) {
                        const auto fieldId = ImGui::GetID(f.name.c_str());
                        const auto label = ScriptPropertyLabel(f.name);
                        if (f.type != "boolean")
                            InspectorRows::Caption(label.c_str(), f.type == "number" ? 7.f : 14.f);
                        ImGui::PushOverrideID(fieldId);
                        bool changed = false;
                        if (f.type == "boolean") {
                            changed = EditorDesign::Toggle("", &f.boolean, label.c_str());
                        } else if (f.type == "number") {
                            EditorDesign::FieldFrame field;
                            changed = ImGui::InputDouble("", &f.number, 0, 0, "%.9g");
                        } else if (f.type == "entity") {
                            SceneObjectId id = 0;
                            try {
                                id = std::stoull(f.text);
                            } catch (...) {
                            }
                            const auto *target = doc.GetScene().Find(id);
                            bool open;
                            {
                                EditorDesign::FieldFrame field;
                                open =
                                    ImGui::BeginCombo("", target ? target->name.c_str() : "None / missing");
                            }
                            if (open) {
                                if (ImGui::Selectable("None", id == 0)) {
                                    f.text = "0";
                                    changed = true;
                                }
                                for (const auto &candidate : doc.GetScene().Objects())
                                    if (ImGui::Selectable(
                                            (candidate.name + " ##" + std::to_string(candidate.id)).c_str(),
                                            candidate.id == id)) {
                                        f.text = std::to_string(candidate.id);
                                        changed = true;
                                    }
                                ImGui::EndCombo();
                            }
                        } else {
                            char value[1024];
                            std::snprintf(value, sizeof(value), "%s", f.text.c_str());
                            EditorDesign::FieldFrame field;
                            changed = ImGui::InputText("", value, sizeof(value));
                            if (changed)
                                f.text = value;
                        }
                        ImGui::SetItemTooltip("Script property: %s", f.name.c_str());
                        ImGui::PopID();
                        if (changed) {
                            doc.BeginEdit();
                            slot.properties = ScriptSystem::WriteProperties(fields);
                            if (f.type == "boolean" || f.type == "entity") doc.CommitEdit();
                        }
                        if (f.type != "boolean" && f.type != "entity") TrackEdit(doc);
                    }
                }
            }
            if (!error.empty())
                ImGui::TextWrapped("Script metadata: %s", error.c_str());
        }
        if (focused) {
            Checkbox(doc, "Enabled", slot.enabled);
            editSource();
        }
        if (InspectorDisclosure("Replace or remove script", false, ImGui::GetID("Script options"))) {
            if (!slot.asset.empty())
                AssetField(doc, "Script asset", slot.asset, AssetType::Script, false, state);
            if (EditorDesign::ActionButton("Remove behaviour", EditorDesign::Tone::Danger))
                remove = i;
        }
        if (i + 1 < o.scripts.size())
            ImGui::Separator();
        ImGui::PopID();
    }
    if (remove < o.scripts.size()) {
        doc.BeginEdit();
        o.scripts.erase(o.scripts.begin() + remove);
        doc.CommitEdit();
    }

}


void DrawAudioEmitter(EditorDocument& doc,SceneObject& o,EditorPanelState& state){
    auto& a=*o.audioEmitter;
    AssetField(doc,"Audio clip",a.asset,AssetType::Audio,true,state);
    Checkbox(doc,"Enabled",a.enabled);Checkbox(doc,"Play on start",a.playOnStart);
    Checkbox(doc,"Loop",a.loop);Checkbox(doc,"Spatial (3D)",a.spatial);
    DragScalar(doc,"Volume",a.volume,.01f,0,1);DragScalar(doc,"Pitch",a.pitch,.01f,.125f,8);
    if (InspectorDisclosure("Streaming and mixing")) {
        const char* const policies[]={"Buffered (short effects)","Streamed (bounded PCM)"};Combo(doc,"Loading policy",a.loading,policies,2);
        if(a.loading==AudioLoading::Streamed){int frames=int(a.streamPageFrames);bool changed=ImGui::InputInt(InspectorFieldLabel("Stream page frames (4 pages)"),&frames);if(ImGui::IsItemActivated())doc.BeginEdit();if(changed)a.streamPageFrames=unsigned(std::clamp(frames,1024,16384));if(ImGui::IsItemDeactivatedAfterEdit())doc.CommitEdit();else if(ImGui::IsItemDeactivated())doc.CancelEdit();}
        TextField(doc,"Sound group (empty = master)",a.group);
        Checkbox(doc,"Effect bypass",a.bypass);DragScalar(doc,"Environment send",a.send,.01f,0,1);
    }
    if(a.spatial && InspectorDisclosure("Distance and obstruction")){
        const char* const models[]={"None","Inverse distance","Linear distance"};
        Combo(doc,"Attenuation",a.attenuation,models,3);
        DragScalar(doc,"Reference distance",a.referenceDistance,.1f,.001f,a.maximumDistance-.001f);
        DragScalar(doc,"Maximum distance",a.maximumDistance,.1f,a.referenceDistance+.001f,100000);
        DragScalar(doc,"Rolloff",a.rolloff,.01f,0,100);
        DragScalar(doc,"Doppler scale (0 = off)",a.doppler,.01f,0,4);
        Checkbox(doc,"Geometry obstruction",a.occlusion);
        if(a.occlusion){
            bool linked=a.doorway.has_value();
            if(EditorDesign::Toggle("Route around walls through a doorway",&linked)){
                doc.BeginEdit();
                if(linked)a.doorway=glm::vec3(0);
                else a.doorway.reset();
                doc.CommitEdit();
            }
            if(a.doorway){
                DragVec3(doc,"Opening centre (scene metres)",*a.doorway);
                ImGui::TextWrapped("Place this point in the empty opening. A solid door blocks sound when closed. Direct sound wins when clear.");
            }
        }
        if(a.occlusion){if(state.project)DrawCategoryMask(doc,"Sound obstruction layers",a.occlusionMask,state.project->Settings().classification.collision);DragScalar(doc,"Obstructed gain",a.occludedGain,.01f,0,1);DragScalar(doc,"Obstructed cutoff Hz",a.occludedCutoff,10,40,24000);}

    }
}
void DrawAudioZone(EditorDocument& doc,SceneObject& o,EditorPanelState& state){
 auto& z=*o.audioZone;AssetField(doc,"Reverb settings",z.asset,AssetType::AudioEffect,true,state);Checkbox(doc,"Enabled",z.enabled);
 const char* const shapes[]={"Sphere","Box"};Combo(doc,"Zone shape",z.shape,shapes,2);
 if(z.shape==SceneRegionShape::Box)DragVec3(doc,"Half extents",z.halfExtents,.1f);else DragScalar(doc,"Radius",z.radius,.1f,.01f,10000);
 DragScalar(doc,"Blend distance",z.blendDistance,.1f,0,1000);DragScalar(doc,"Amount",z.amount,.01f,0,1);
 DragInt(doc,"Zone priority",z.priority,-100000,100000);
 ImGui::TextWrapped("Listener-weighted reverb, independent of gravity and render visibility. Equal priorities blend; higher priority wins. Use the entity pose for orientation.");
}
void DrawAudioListener(EditorDocument& doc,SceneObject& o,EditorPanelState&){
    auto& l=*o.audioListener;Checkbox(doc,"Enabled",l.enabled);Checkbox(doc,"Follow active camera view",l.followActiveView);
    ImGui::TextDisabled("One enabled listener per scene. Local -Z forward / +Y up.");
}

void DrawRenderCamera(EditorDocument& doc, SceneObject& o, EditorPanelState& state) {
    auto& c = *o.renderCamera;
    Checkbox(doc, "Enabled", c.enabled);
    int projection=int(c.lens.projection);
    if(ImGui::Combo(InspectorFieldLabel("Projection"),&projection,"Perspective\0Orthographic (2D)\0")){doc.BeginEdit();c.lens.projection=CameraProjectionKind(projection);if(projection==0)c.lens.pixelPerfect=false;doc.CommitEdit();}
    if(projection==0)DragScalar(doc, "Vertical FOV (deg)", c.verticalFovDegrees, 0.1f, 1.0f, 178.0f);
    else {
        DragScalar(doc,"Visible height (world units)",c.lens.height,.1f,.01f,1e8f);
        Checkbox(doc,"Pixel-perfect canvas",c.lens.pixelPerfect);
        if(c.lens.pixelPerfect){DragInt(doc,"Canvas width",c.lens.referenceWidth,1,4096);DragInt(doc,"Canvas height",c.lens.referenceHeight,1,4096);DragScalar(doc,"Pixels per world unit",c.lens.pixelsPerUnit,.1f,.01f,65536);ImGui::TextWrapped("Canvas / pixels per unit sets the visible size. Integer scaling adds letterboxing; smaller windows downscale.");}
    }
    if (InspectorDisclosure("Output and clipping")) {
        Checkbox(doc, "Shadows", c.shadows);
        DragInt(doc, "Target width", c.width, 1, 4096);
        DragInt(doc, "Target height", c.height, 1, 4096);
        DragInt(doc, "Every N rendered frames", c.updateEveryFrames, 1, 100000);
        if (state.project)
            DrawCategoryMask(doc, "Render mask", c.renderMask, state.project->Settings().classification.render);
        DragScalar(doc, "Near plane", c.nearPlane, 0.01f, 0.001f, 100000.0f);
        DragScalar(doc, "Far plane", c.farPlane, 1.0f, 0.002f, 1000000.0f);
    }
    ImGui::TextWrapped("Forward is local -Z. Check the image in Play.");
}

void DrawRender(EditorDocument& doc, SceneObject& o, EditorPanelState& state) {
    SceneRenderComponent& r = *o.render;
    Checkbox(doc,"Render component visible",r.visible);
    int shape=r.shape==SceneShape::Sprite?5:int(r.shape);
    if(ImGui::Combo(InspectorFieldLabel("Shape"),&shape,"Box\0Sphere\0Compound\0Mesh\0Terrain\0Sprite (2D)\0")) {
        doc.BeginEdit();
        r.shape = shape == 5 ? SceneShape::Sprite : SceneShape(shape);
        if (r.shape != SceneShape::Mesh) { r.shadowMeshAsset.clear(); r.castShadows = true; }
        doc.CommitEdit();
    }
    if(r.shape==SceneShape::Sprite) {
        AssetField(doc,"Sprite image",r.textureAsset,AssetType::Texture,true,state);
        if(ImGui::CollapsingHeader("Sprite sheet / animation")){
            if(!r.spritePlayback){if(ImGui::Button("Use a sprite sheet")){doc.BeginEdit();r.spritePlayback=SpritePlayback{};doc.CommitEdit();}}
            if(r.spritePlayback){
                auto& p=*r.spritePlayback;AssetField(doc,"Sheet asset",p.sheet,AssetType::SpriteSheet,true,state);
                if(state.resources&&!p.sheet.empty()){
                    std::string error;if(auto sheet=state.resources->GetSpriteSheet(p.sheet,error)){
                        if (InspectorFieldLabel field("Clip (or still frame)"); ImGui::BeginCombo(field,p.clip.empty()?"Still frame":p.clip.c_str())){
                            if(ImGui::Selectable("Still frame",p.clip.empty())){doc.BeginEdit();p.clip.clear();p.time=0;doc.CommitEdit();}
                            for(const auto& c:sheet->clips)if(ImGui::Selectable(c.name.c_str(),p.clip==c.name)){doc.BeginEdit();p.clip=c.name;p.time=0;doc.CommitEdit();}
                            ImGui::EndCombo();
                        }
                        if(p.clip.empty()) if (InspectorFieldLabel field("Named frame"); ImGui::BeginCombo(field,p.frame.c_str())){for(const auto& f:sheet->frames)if(ImGui::Selectable((f.name+"##"+f.id).c_str(),p.frame==f.id)){doc.BeginEdit();p.frame=f.id;doc.CommitEdit();}ImGui::EndCombo();}
                        SpriteSettings sampled=r.sprite;if(SampleSpriteFrame(*sheet,p,sampled,error)&&!(sampled==r.sprite)){doc.BeginEdit();r.sprite=sampled;doc.CommitEdit();}
                    }
                    if(!error.empty())ImGui::TextWrapped("%s",error.c_str());
                }
                Checkbox(doc,"Play on start",p.playing);Checkbox(doc,"Loop clip",p.loop);{float speed=p.speed;if(ImGui::DragFloat(InspectorFieldLabel("Playback speed"),&speed,.05f,-100,100)){doc.BeginEdit();p.speed=speed;doc.CommitEdit();}}
                if(ImGui::Button("Edit sheet / clips")){state.spriteSheetEdit=p.sheet;state.showSpriteSheetEditor=true;}
                ImGui::SameLine();if(ImGui::Button("Remove animation")){doc.BeginEdit();r.spritePlayback.reset();doc.CommitEdit();}
            }
        }
        auto& sprite=r.sprite;
        DragVec2(doc,"Size (world units)",sprite.size,.02f,.001f,1e6f);
        DragVec2(doc,"Pivot (image top-left 0..1)",sprite.pivot,.01f,0,1);
        Checkbox(doc,"Flip horizontally",sprite.flipX);Checkbox(doc,"Flip vertically",sprite.flipY);
        auto tint=sprite.tint;
        const bool tintChanged=ImGui::ColorEdit4(InspectorFieldLabel("Tint / opacity"),&tint.x);
        if(ImGui::IsItemActivated())doc.BeginEdit();
        if(tintChanged)sprite.tint=glm::clamp(tint,glm::vec4(0),glm::vec4(1));
        TrackEdit(doc);
        DragInt(doc,"Sorting layer",sprite.sortingLayer,-32768,32767);
        DragInt(doc,"Order in layer",sprite.order,-32768,32767);
        Checkbox(doc,"Top-down Y sorting",sprite.ySort);
        Checkbox(doc,"Nearest / pixel-art sampling",sprite.nearest);
        if(ImGui::CollapsingHeader("Sprite picking and image rectangle")) {
            Checkbox(doc,"Select visible pixels (off = bounds)",sprite.alphaPick);
            Checkbox(doc,"Snap presentation in pixel-perfect cameras",sprite.pixelSnap);
            auto rect=sprite.rect;
            const bool changed=ImGui::DragFloat4(InspectorFieldLabel("Source x / y / width / height"),&rect.x,.005f,0,1,"%.4g",ImGuiSliderFlags_AlwaysClamp);
            if(ImGui::IsItemActivated())doc.BeginEdit();
            if(changed){auto candidate=sprite;candidate.rect=rect;if(ValidSprite(candidate))sprite=candidate;}
            TrackEdit(doc);
            ImGui::TextWrapped("Normalized top-left image rectangle; width/height must stay positive and inside the image.");
        }
        ImGui::TextWrapped("Drag an image here or into the scene. Sorting changes drawing only; sprite visuals add no collision. Add a Body component and choose Native 2D for real collision.");
        return;
    }
    if (r.shape == SceneShape::Mesh) AssetField(doc, "Mesh", r.meshAsset, AssetType::Mesh, false, state);
    if (r.shape == SceneShape::Box) DragVec3(doc, "Half extents", r.halfExtents, 0.01f);
    if (r.shape == SceneShape::Sphere) DragScalar(doc, "Radius", r.radius, 0.01f, 0.001f, 100000.0f);
    const bool primitive = !o.deformable && (r.shape == SceneShape::Box || r.shape == SceneShape::Sphere);
    if (primitive) {
        // Plain boxes and spheres use binding zero. Never allocate a slot
        // just to show the field, or disturb existing per-slot overrides.
        const std::string current = r.materials.empty() ? "" : r.materials.front().asset;
        if (auto picked = PickAsset("Shared material", current, AssetType::Material, true, state)) {
            doc.BeginEdit();
            if (r.materials.empty()) r.materials.emplace_back();
            auto &slot = r.materials.front();
            slot.asset = *picked;
            if (picked->empty() && r.materials.size() == 1 && !slot.useSource && MaterialOverrideEmpty(slot.overrides))
                r.materials.clear();
            doc.CommitEdit();
        }
    }
    auto publish=[&](MaterialOverride& destination,const MaterialDefinition& source){
        auto candidate=destination;
        // The group forwards the active child and its deactivation. Keep one
        // scene transaction for the entire slider/colour drag. Live previews
        // use their own publish path and never enter this authored transaction.
        ImGui::BeginGroup();
        const bool changed = DrawMaterialOverrideControls(candidate,source,state);
        ImGui::EndGroup();
        if(changed){
            std::string error;if(!ValidateMaterial(ApplyMaterialOverride(MaterialDefinition{},candidate),error)){state.status=error;return;}
            doc.BeginEdit();
            destination=std::move(candidate);
            if (!ImGui::IsItemActive()) doc.CommitEdit();
        }
        TrackEdit(doc);
    };
    MaterialDefinition wholeBase;
    wholeBase.model = MaterialModel::Legacy;
    // The shader multiplies the material by the object's tint. Do not
    // present the tint itself as a second, inherited colour factor.
    if (!primitive) wholeBase.baseColor = glm::vec4(r.color, r.alpha);
    auto sharedActions = [&](MaterialSlot &slot, std::string &asset, bool primary) {
        if (!asset.empty() && state.assets && EditorCanAssignAsset(state.assets->Find(asset), AssetType::Material)) {
            if (!primary)
                ImGui::TextWrapped("%s: %s", slot.asset.empty() ? "Inherited shared asset" : "Shared asset",
                                   state.assets->Find(asset)->relativePath.c_str());
            ImGui::TextWrapped("Shared edits affect every user.");
            if (ImGui::Button("Edit shared material")) {
                state.browserSelection = asset;
                state.moveAssetInput = EditorAssetBrowserPath(*state.assets->Find(asset), state.assets->AssetsDir());
                state.revealModelStructure = false;
                state.selectAssetDetails = state.showAssetBrowser = true;
            }
            EditorPanelWidgets::NextActionOnRow("Make unique");
            if (ImGui::Button("Make unique")) ImGui::OpenPopup("Copy shared material");
            ImGui::SetItemTooltip("Copy the saved material and assign the copy here.");
            if (ImGui::BeginPopup("Copy shared material")) {
                ImGui::PushTextWrapPos(ImGui::GetFontSize() * 21);
                ImGui::TextWrapped("Copy the saved source and bind it here. Overrides stay. Undo restores the binding and keeps the new file.");
                ImGui::PopTextWrapPos();
                if (ImGui::Button("Copy and assign")) {
                    AssetRecord copy;
                    std::string error;
                    if (EditorCopySharedMaterial(*state.assets, asset, copy, error)) {
                        CommitInspectorAsset(doc, slot.asset, copy.id);
                        asset = copy.id;
                        state.status = "Assigned " + copy.relativePath + ". Save the scene to keep the binding.";
                    } else state.status = error;
                    ImGui::CloseCurrentPopup();
                }
                ImGui::EndPopup();
            }
        }
    };
    // Show the inherited values at this layer, excluding later part/runtime edits.
    auto editSlot=[&](MaterialSlot& slot, unsigned index, const MaterialSlot* shared,
                      const MaterialSlot* positional, const MaterialDefinition* fallback=nullptr){
        const bool primary = primitive && !r.materials.empty() && &slot == &r.materials.front();
        if (!primary) AssetField(doc, "Shared material", slot.asset, AssetType::Material, true, state);
        auto inherited=r.instanceOverrides;
        std::string asset;
        for(const auto* lower:{shared,positional})if(lower){
            if(lower->useSource||!lower->asset.empty())asset=lower->asset;
            inherited=ComposeMaterialOverrides(inherited,lower->overrides);
        }
        if(slot.useSource||!slot.asset.empty())asset=slot.asset;
        if (!primary) sharedActions(slot, asset, false);
        ImGui::TextDisabled("Instance overrides");
        MaterialDefinition base=wholeBase;
        if(!asset.empty()&&state.assets){
            if(auto* record=state.assets->Find(asset)){
                std::string error;LoadMaterial(record->path,base,error);
            }
        }else if(fallback)base=MaterialSettings(*fallback);
        else if(state.resources){
            if(auto imported=state.resources->TryGetMeshMaterial(r.meshAsset,index))base=MaterialSettings(*imported);
        }
        publish(slot.overrides,ApplyMaterialOverride(base,inherited));
    };
    if (primitive && !r.materials.empty()) {
        ImGui::PushID(0);
        auto asset = r.materials.front().asset;
        sharedActions(r.materials.front(), asset, true);
        ImGui::PopID();
    }
    ColorEdit(doc, "Color", r.color);
    ImGui::SetItemTooltip("Object tint multiplies the material colour. White leaves it unchanged.");
    DragScalar(doc, "Alpha", r.alpha, 0.01f, 0.0f, 1.0f);
    if (InspectorDisclosure("Material on this object", false, ImGui::GetID("Whole renderable material"))) {
        auto local = wholeBase;
        ImGui::TextWrapped("Overrides apply to this object only.");
        if (primitive && !r.materials.empty() && !r.materials.front().asset.empty() && state.resources)
            if (auto material = state.resources->TryGetMaterialDefinition(r.materials.front().asset))
                local = *material;
        if (primitive && local.model != MaterialModel::PBR)
            ImGui::TextWrapped("Choose a PBR material for roughness and metallic effects.");
        if (primitive && !r.materials.empty() && !MaterialOverrideEmpty(r.materials.front().overrides))
            ImGui::TextWrapped("Advanced slot overrides take priority over these values.");
        publish(r.instanceOverrides, local);
    }
    if(!r.runtimeMaterials.empty()&&ImGui::Button("Clear saved runtime material bindings")){doc.BeginEdit();r.runtimeMaterials.clear();doc.CommitEdit();}
    auto sharedSlot=[&](const std::string& key)->const MaterialSlot*{
        auto it=r.sourceMaterials.find(key);
        return it==r.sourceMaterials.end()?nullptr:&it->second;
    };
    const auto* meshParts=state.resources?state.resources->TryGetModelParts(r.meshAsset):nullptr;
    if (r.shape == SceneShape::Mesh && meshParts && !meshParts->empty())
        ImGui::TextWrapped("Open a part to edit a shared material or make a separate copy.");
    if (InspectorDisclosure(primitive ? "Advanced material slots" : "Positional material slots",
                            !primitive && !r.materials.empty(), ImGui::GetID("Positional material slots"))) {
        ImGui::TextWrapped("Use draw order only when a stable part or source binding is unavailable.");
        ImGui::BeginDisabled(r.materials.size() >= 64);
        if (ImGui::Button("Add positional material slot")) {
            doc.BeginEdit();
            r.materials.push_back({});
            doc.CommitEdit();
        }
        ImGui::EndDisabled();
        for(size_t i=0;i<r.materials.size();++i){
            ImGui::PushID(int(i));auto& slot=r.materials[i];
            if(ImGui::TreeNode("Material slot","Part position %zu (numeric binding)",i)){
                const auto* part=meshParts&&i<meshParts->size()?&meshParts->at(i):nullptr;
                if(part)ImGui::TextWrapped("%s -> source %s",part->part.c_str(),part->sourceMaterialKey.c_str());
                editSlot(slot,unsigned(i),part?sharedSlot(part->sourceMaterialKey):nullptr,nullptr);
                ImGui::TreePop();
            }
            ImGui::PopID();
        }
    }
    if((r.shape==SceneShape::Mesh||o.deformable)&&state.resources) {
        std::shared_ptr<const DeformableAsset> material;
        if(o.deformable){std::string error;material=state.resources->GetDeformable(o.deformable->asset,error);}
        else state.resources->RequestMesh(r.meshAsset);
        const auto* parts=material?(material->structuralSkin?&material->structuralSkin->Parts():&material->render.primitives):state.resources->TryGetModelParts(r.meshAsset);
        if(parts) {
            ImGui::TextWrapped("Part positions index the draw list. Source keys affect every matching part. "
                               "Positional bindings take precedence over source keys, then exact parts win.");
            if(!doc.GetScene().Settings().linearRendering && !parts->empty())
                ImGui::TextWrapped("Enable Linear HDR world rendering in Scene Settings to display imported defaults.");
            std::set<std::string> sources;
            for(size_t i=0;i<parts->size();++i) {
                const auto& key=parts->at(i).sourceMaterialKey;
                if(key.empty() || !sources.insert(key).second)continue;
                ImGui::PushID(int(i));
                if(ImGui::TreeNode("source","Source key: %s",key.c_str())){
                    auto found=r.sourceMaterials.find(key);
                    if(found==r.sourceMaterials.end()){
                        if(ImGui::Button("Override all matching parts") && r.sourceMaterials.size()<64){
                            doc.BeginEdit();r.sourceMaterials[key]={};doc.CommitEdit();
                        }
                    }else{
                        editSlot(found->second,unsigned(i),nullptr,nullptr);
                        if(ImGui::Button("Remove source binding")){
                            doc.BeginEdit();r.sourceMaterials.erase(found);doc.CommitEdit();
                        }
                    }
                    ImGui::TreePop();
                }
                ImGui::PopID();
            }
            if(!sources.empty() && sources.size()==r.materials.size() && sources.size()!=parts->size())
                ImGui::TextColored(ImVec4(1,.7f,.2f,1),"Check %zu positional slots for %zu parts",r.materials.size(),parts->size());
            for(const auto& [key,_]:r.sourceMaterials)if(!sources.count(key)){
                ImGui::TextColored(ImVec4(1,.4f,.2f,1),"Missing source key: %s",key.c_str());
                ImGui::PushID(key.c_str());
                bool remove=ImGui::Button("Remove missing binding");
                ImGui::PopID();
                if(remove){doc.BeginEdit();r.sourceMaterials.erase(key);doc.CommitEdit();break;}
            }
            for(size_t index=0;index<parts->size();++index) {
                const auto& part=parts->at(index);ImGui::PushID(part.part.c_str());
                bool visible=std::find(r.hiddenParts.begin(),r.hiddenParts.end(),part.part)==r.hiddenParts.end();
                if(ImGui::Checkbox("Part visible",&visible)) {
                    doc.BeginEdit();r.hiddenParts.erase(std::remove(r.hiddenParts.begin(),r.hiddenParts.end(),part.part),r.hiddenParts.end());
                    if(!visible)r.hiddenParts.push_back(part.part);
                    doc.CommitEdit();
                }
                ImGui::TextWrapped("Part %zu: %s -> source %s",index,part.part.c_str(),
                                   part.sourceMaterialKey.empty()?"(none)":part.sourceMaterialKey.c_str());
                if(ImGui::TreeNode("Part material")) {
                    auto found=r.partMaterials.find(part.part);
                    if(found==r.partMaterials.end()) {
                        if(ImGui::Button("Add part material override")&&r.partMaterials.size()<64){doc.BeginEdit();r.partMaterials[part.part]={};doc.CommitEdit();}
                    } else {
                        const MaterialDefinition* fallback=nullptr;
                        if(material){
                            const auto& materials=material->structuralSkin?material->structuralSkin->Materials():material->render.materials;
                            if(part.material>=0&&size_t(part.material)<materials.size())fallback=&materials[part.material];
                        }
                        editSlot(found->second,unsigned(index),sharedSlot(part.sourceMaterialKey),
                                 index<r.materials.size()?&r.materials[index]:nullptr,fallback);
                        if(ImGui::Button("Remove part material binding")){doc.BeginEdit();r.partMaterials.erase(part.part);doc.CommitEdit();}
                    }
                    ImGui::TreePop();
                }
                ImGui::PopID();
            }
            for(const auto& [key,_]:r.partMaterials)if(std::none_of(parts->begin(),parts->end(),[&](const auto& part){return part.part==key;}))ImGui::TextColored(ImVec4(1,.4f,.2f,1),"Missing imported part: %s",key.c_str());
            for(const auto& key:r.hiddenParts)if(std::none_of(parts->begin(),parts->end(),[&](const auto& part){return part.part==key;}))ImGui::TextColored(ImVec4(1,.4f,.2f,1),"Missing hidden part: %s",key.c_str());
        } else ImGui::TextDisabled("Imported parts become available when the mesh is ready.");
    }

    if ((r.shape == SceneShape::Box || r.shape == SceneShape::Sphere || r.shape == SceneShape::Mesh) &&
        InspectorDisclosure("Textures, shadows and distance")) {
        Checkbox(doc, "Optional decoration", r.decorative);
        if (r.decorative)
            DragScalar(doc, "Decorative distance (m, 0 unlimited)", r.decorativeDistance, 1, 0, 1000000);
        if (r.shape == SceneShape::Mesh || r.shape == SceneShape::Sphere) {
            DragScalar(doc, "LOD tolerance multiplier", r.lodMultiplier, .1f, 0, 32);
            ImGui::TextWrapped("Use 0 for full detail or 1 for automatic screen detail.");
        }
        {
            const auto* selected = doc.GetScene().Find(r.textureCamera);
            const std::string label = selected ? selected->name : (r.textureCamera ? "(missing camera)" : "(disk/untextured)");
            if (InspectorFieldLabel field("Camera texture"); ImGui::BeginCombo(field, label.c_str())) {
                if (ImGui::Selectable("(disk/untextured)", r.textureCamera == 0)) {
                    doc.BeginEdit(); r.textureCamera = 0; doc.CommitEdit();
                }
                for (const auto& camera : doc.GetScene().Objects()) {
                    if (!camera.renderCamera) continue;
                    ImGui::PushID(static_cast<int>(camera.id));
                    if (ImGui::Selectable(camera.name.c_str(), r.textureCamera == camera.id)) {
                        doc.BeginEdit(); r.textureCamera = camera.id; r.textureAsset.clear(); doc.CommitEdit();
                    }
                    ImGui::PopID();
                }
                ImGui::EndCombo();
            }
        }
        if (r.shape == SceneShape::Mesh) {
            Checkbox(doc, "Cast shadows", r.castShadows);
            AssetField(doc, "Shadow mesh", r.shadowMeshAsset, AssetType::Mesh, true, state);
            if (!r.textureCamera) AssetField(doc, "Texture", r.textureAsset, AssetType::Texture, true, state);
            ImGui::TextDisabled("Drag an asset from the Asset Browser onto a field.");
        }
    }
    if (r.shape == SceneShape::Compound) {
        ColorEdit(doc, "Wall color", r.secondaryColor);
        DragScalar(doc, "Wall alpha", r.secondaryAlpha, 0.01f, 0.0f, 1.0f);
        ImGui::TextDisabled("Geometry comes from the compound body.");
    }
}

void JointPicker(EditorDocument& doc,SceneObject& source,EditorPanelState& state,const char* label,std::string& key,bool optional=false){
 std::shared_ptr<const SkeletalAsset> asset;if(source.render&&state.resources){state.resources->RequestMesh(source.render->meshAsset);asset=state.resources->TryGetSkeletal(source.render->meshAsset);}
 if (InspectorFieldLabel field(label); ImGui::BeginCombo(field,key.empty()?"None / select imported joint":key.c_str())){
  if(optional&&ImGui::Selectable("None",key.empty())){doc.BeginEdit();key.clear();doc.CommitEdit();}
  if(asset)for(size_t i=0;i<asset->skeleton.names.size();++i){auto name=SkeletonJointKey(asset->skeleton,int(i));if(ImGui::Selectable(name.c_str(),name==key)){doc.BeginEdit();key=name;doc.CommitEdit();}}
  else ImGui::TextDisabled("Select/load a skinned mesh first");
  ImGui::EndCombo();
 }
 if(!key.empty()&&asset&&FindSkeletonJoint(asset->skeleton,key)<0)ImGui::TextColored(ImVec4(1,.4f,.2f,1),"Missing joint: %s",key.c_str());
}
void DrawSocket(EditorDocument& doc,SceneObject& object,EditorPanelState& state){
 auto& s=*object.socket;auto* target=doc.GetScene().Find(s.target);
 if (InspectorFieldLabel field("Skeleton entity"); ImGui::BeginCombo(field,target?target->name.c_str():"Select skeleton")){for(auto& o:doc.GetScene().Objects())if(o.animation&&o.id!=object.id&&ImGui::Selectable((o.name+" ##"+std::to_string(o.id)).c_str(),o.id==s.target)){doc.BeginEdit();s.target=o.id;doc.CommitEdit();}ImGui::EndCombo();}
 target=doc.GetScene().Find(s.target);if(target)JointPicker(doc,*target,state,"Socket joint",s.joint);
 Checkbox(doc,"Socket enabled",s.enabled);DragVec3(doc,"Socket local offset",s.offset.position,.01f);auto angles=glm::degrees(glm::eulerAngles(s.offset.rotation));if(ImGui::DragFloat3(InspectorFieldLabel("Socket local orientation"),&angles.x,1))s.offset.rotation=glm::quat(glm::radians(angles));TrackEdit(doc);DragVec3(doc,"Socket local scale",s.offset.scale,.01f);
 ImGui::TextWrapped("Visual/query attachment only. Dynamic physical attachment uses joints. Local X/Y/Z axes appear in viewport.");
}
void DrawAnimation(EditorDocument& doc,SceneObject& object,EditorPanelState& state){
    auto& a=*object.animation;Checkbox(doc,"Animation enabled",a.enabled);Checkbox(doc,"Play on start",a.playOnStart);Checkbox(doc,"Loop clip",a.loop);
    TextField(doc,"Clip name (empty = first)",a.clip);DragScalar(doc,"Playback speed",a.speed);DragScalar(doc,"Start time (seconds)",a.time,.05f,0,100000);
    if (InspectorDisclosure("Pose layers and masks")) {
        if(ImGui::Button("Add pose layer")&&a.layers.size()<16){doc.BeginEdit();AnimationLayerSettings l;l.id="Layer "+std::to_string(a.layers.size()+1);a.layers.push_back(l);doc.CommitEdit();}
        for(size_t i=0;i<a.layers.size();++i){ImGui::PushID(int(i));auto& l=a.layers[i];if(ImGui::TreeNode(l.id.c_str())){
            TextField(doc,"Layer ID",l.id);TextField(doc,"Clip",l.clip);Checkbox(doc,"Enabled",l.enabled);Checkbox(doc,"Additive",l.additive);DragScalar(doc,"Weight",l.weight,.01f,0,1);DragScalar(doc,"Speed",l.speed);DragScalar(doc,"Time",l.time,.05f,0,100000);TextField(doc,"Reference clip (empty = rest)",l.referenceClip);DragScalar(doc,"Reference time",l.referenceTime,.05f,0,100000);
            if(ImGui::Button("Add masked joint")){doc.BeginEdit();l.mask.push_back("Root");doc.CommitEdit();}for(size_t n=0;n<l.mask.size();++n){ImGui::PushID(int(n));JointPicker(doc,object,state,"Masked joint",l.mask[n]);ImGui::SameLine();if(ImGui::Button("Remove")){doc.BeginEdit();l.mask.erase(l.mask.begin()+n);doc.CommitEdit();ImGui::PopID();break;}ImGui::PopID();}
            if(ImGui::Button("Remove layer")){doc.BeginEdit();a.layers.erase(a.layers.begin()+i);doc.CommitEdit();ImGui::TreePop();ImGui::PopID();break;}ImGui::TreePop();}ImGui::PopID();}
        ImGui::TextWrapped("Layers resolve in order. An empty mask affects every joint.");
    }
    if (InspectorDisclosure("Limb IK")) {
        if(ImGui::Button("Add limb IK")&&a.limbs.size()<16){doc.BeginEdit();LimbIKSettings k;k.id="Limb "+std::to_string(a.limbs.size()+1);a.limbs.push_back(k);doc.CommitEdit();}
        for(size_t i=0;i<a.limbs.size();++i){auto& k=a.limbs[i];ImGui::PushID(int(100+i));if(ImGui::TreeNode(k.id.c_str())){
            TextField(doc,"Contributor ID",k.id);JointPicker(doc,object,state,"Root",k.root);JointPicker(doc,object,state,"Middle",k.middle);JointPicker(doc,object,state,"End",k.end);
            DragVec3(doc,"Target (world metres)",k.target,.01f);DragVec3(doc,"Pole (world point)",k.pole,.01f);DragScalar(doc,"Weight",k.weight,.01f,0,1);Checkbox(doc,"Enabled",k.enabled);int order=k.order;if(ImGui::InputInt(InspectorFieldLabel("Order 1..999"),&order)){doc.BeginEdit();k.order=std::clamp(order,1,999);doc.CommitEdit();}
            if(ImGui::Button("Remove limb")){doc.BeginEdit();a.limbs.erase(a.limbs.begin()+i);doc.CommitEdit();ImGui::TreePop();ImGui::PopID();break;}ImGui::TreePop();}ImGui::PopID();}
    }
    if (InspectorDisclosure("Full-body IK and contacts")) {
        if(!a.fullBodyIK&&ImGui::Button("Add shared full-body IK")){doc.BeginEdit();a.fullBodyIK=FullBodyIKSettings{};doc.CommitEdit();}
        if(a.fullBodyIK&&ImGui::CollapsingHeader("Shared full-body IK")){
            auto& k=*a.fullBodyIK;Checkbox(doc,"Shared IK enabled",k.enabled);JointPicker(doc,object,state,"Skeletal body root",k.bodyRoot);Checkbox(doc,"Root rotation participates",k.rootRotation);DragVec3(doc,"Root correction minimum (model m)",k.rootMin,.01f);DragVec3(doc,"Root correction maximum (model m)",k.rootMax,.01f);
            auto frame=[&](const char* label,glm::quat& q){auto v=glm::degrees(glm::eulerAngles(q));if(ImGui::DragFloat3(label,&v.x,.5f))q=glm::normalize(glm::quat(glm::radians(v)));TrackEdit(doc);};
            if(ImGui::Button("Add spine participant")){doc.BeginEdit();k.spine.push_back("");doc.CommitEdit();}for(size_t n=0;n<k.spine.size();++n){ImGui::PushID(int(1000+n));JointPicker(doc,object,state,"Spine joint",k.spine[n]);ImGui::SameLine();if(ImGui::Button("Remove")){doc.BeginEdit();k.spine.erase(k.spine.begin()+n);doc.CommitEdit();ImGui::PopID();break;}ImGui::PopID();}
            if(ImGui::Button("Add effector chain")&&k.chains.size()<12){doc.BeginEdit();k.chains.push_back({"chain"+std::to_string(k.chains.size()+1),{}});doc.CommitEdit();}
            for(size_t n=0;n<k.chains.size();++n){ImGui::PushID(int(2000+n));auto& chain=k.chains[n];if(ImGui::TreeNode("Chain","%s",chain.id.c_str())){TextField(doc,"Stable chain ID",chain.id);if(ImGui::Button("Add chain joint")){doc.BeginEdit();chain.joints.push_back("");doc.CommitEdit();}for(size_t j=0;j<chain.joints.size();++j){ImGui::PushID(int(j));JointPicker(doc,object,state,"Ancestor / end joint",chain.joints[j]);ImGui::SameLine();if(ImGui::Button("Remove")){doc.BeginEdit();chain.joints.erase(chain.joints.begin()+j);doc.CommitEdit();ImGui::PopID();break;}ImGui::PopID();}if(ImGui::Button("Remove chain")){doc.BeginEdit();k.chains.erase(k.chains.begin()+n);doc.CommitEdit();ImGui::TreePop();ImGui::PopID();break;}ImGui::TreePop();}ImGui::PopID();}
            if(ImGui::Button("Add contact target")&&k.targets.size()<12){doc.BeginEdit();FullBodyIKTarget t;t.id="target"+std::to_string(k.targets.size()+1);if(!k.chains.empty())t.chain=k.chains.front().id;k.targets.push_back(t);doc.CommitEdit();}
            for(size_t n=0;n<k.targets.size();++n){ImGui::PushID(int(3000+n));auto& target=k.targets[n];if(ImGui::TreeNode("Target","%s",target.id.c_str())){TextField(doc,"Stable target ID",target.id);TextField(doc,"Mapped chain ID",target.chain);Checkbox(doc,"Target enabled",target.enabled);const char* spaces[]={"Model","World"};Combo(doc,"Target space",target.space,spaces,2);auto v=glm::vec3(target.position);DragVec3(doc,"Contact position (m)",v,.01f);target.position=v;frame("Contact orientation",target.orientation);DragScalar(doc,"Position influence",target.positionWeight,.01f,0,1);DragScalar(doc,"Orientation influence",target.orientationWeight,.01f,0,1);DragVec3(doc,"Effector-local contact offset",target.offset,.01f);frame("Effector-local contact frame",target.frame);if(ImGui::Button("Remove target")){doc.BeginEdit();k.targets.erase(k.targets.begin()+n);doc.CommitEdit();ImGui::TreePop();ImGui::PopID();break;}ImGui::TreePop();}ImGui::PopID();}
            if(ImGui::Button("Add local joint limit")&&k.limits.size()<64){doc.BeginEdit();k.limits.push_back({});doc.CommitEdit();}
            for(size_t n=0;n<k.limits.size();++n){ImGui::PushID(int(4000+n));auto& limit=k.limits[n];if(ImGui::TreeNode("Limit","%s",limit.joint.c_str())){JointPicker(doc,object,state,"Limited joint",limit.joint);frame("Authored limit frame",limit.frame);DragVec3(doc,"Minimum rotation-vector (rad)",limit.min,.01f);DragVec3(doc,"Maximum rotation-vector (rad)",limit.max,.01f);DragVec3(doc,"Preferred bend (rad)",limit.preferred,.01f);DragScalar(doc,"Bend preference influence",limit.preferenceWeight,.01f,0,1);if(ImGui::Button("Remove limit")){doc.BeginEdit();k.limits.erase(k.limits.begin()+n);doc.CommitEdit();ImGui::TreePop();ImGui::PopID();break;}ImGui::TreePop();}ImGui::PopID();}
            std::string error;if(!ValidFullBodyIKSettings(k,error))ImGui::TextColored(ImVec4(1,.4f,.2f,1),"%s",error.c_str());
            ImGui::TextWrapped("One shared bounded solve; contact frames are explicit. Root correction changes the pose, never the entity or motor. Live residuals are available through animation.ikStatus.");
            if(ImGui::Button("Remove shared IK")){doc.BeginEdit();a.fullBodyIK.reset();doc.CommitEdit();}
        }
    }
    ImGui::TextWrapped("Use a self-contained GLB/glTF mesh. Pose is independent of playback.");
    if(!object.render||object.render->shape!=SceneShape::Mesh)ImGui::TextColored(ImVec4(1,.3f,.2f,1),"Requires a mesh Render component");
}

void DrawRagdoll(EditorDocument& doc,SceneObject& object,EditorPanelState& state){
    auto frame=[&](const char* label,glm::quat& q){auto degrees=glm::degrees(glm::eulerAngles(glm::normalize(q)));if(ImGui::DragFloat3(label,&degrees.x,.5f))q=glm::normalize(glm::quat(glm::radians(degrees)));TrackEdit(doc);};
    auto& r=*object.ragdoll;Checkbox(doc,"Ragdoll enabled",r.enabled);Checkbox(doc,"Start in ragdoll",r.playOnStart);Checkbox(doc,"Self collision",r.selfCollision);Checkbox(doc,"Receive mapped contact events",r.receiveContactEvents);
    ImGui::TextWrapped("Joint keys are imported hierarchy paths or unique names. Parent mapping must precede children. Bodies use normal physics. Optional physical regions drive the separate pose reference. Positive uniform scales only.");
    if(ImGui::Button("Add mapped bone")&&r.bones.size()<32){doc.BeginEdit();RagdollBone b;b.joint="Root";r.bones.push_back(b);doc.CommitEdit();}
    if(object.render&&state.resources){auto asset=state.resources->TryGetSkeletal(object.render->meshAsset);if(asset&&ImGui::CollapsingHeader("Skeleton selection / mapping tools")){static std::set<std::string> selected;static std::string owner;static char search[256]{};static float thickness=.15f,resistance=.05f,lower=-.75f,upper=.75f;static bool editLimits=false,editResistance=false;static RagdollDefinition preview;static bool hasPreview=false;auto key=object.render->meshAsset+":"+std::to_string(object.id);if(owner!=key){owner=key;selected.clear();hasPreview=false;state.skeletonFitPreview.reset();}ImGui::InputText("Filter joints",search,sizeof(search));ImGui::BeginChild("Joint hierarchy",{0,160},true);for(auto n:asset->skeleton.order){auto& name=asset->skeleton.names[n];if(*search&&name.find(search)==std::string::npos)continue;if(ImGui::Selectable(name.c_str(),selected.count(name))){if(!ImGui::GetIO().KeyCtrl)selected.clear();if(selected.count(name))selected.erase(name);else selected.insert(name);hasPreview=false;state.skeletonFitPreview.reset();}}ImGui::EndChild();state.skeletonPicked.assign(selected.begin(),selected.end());ImGui::InputFloat(InspectorFieldLabel("Fit thickness (joint-local m)"),&thickness);if(ImGui::Button("Preview fit selected chain")){std::vector<std::string> keys(selected.begin(),selected.end());std::string error;hasPreview=FitSkeletonChain(asset->skeleton,r,keys,thickness,preview,error);state.skeletonFitPreview=hasPreview?std::optional<RagdollDefinition>(preview):std::nullopt;state.skeletonFitOwner=object.id;state.skeletonFitGeneration=doc.Generation();state.status=hasPreview?"Preview ready. Existing mass, limits and resistance are retained.":error;}if(hasPreview&&state.skeletonFitGeneration==doc.Generation()){ImGui::Text("Preview: %zu mapped bodies; rest-pose fit is a starting estimate",preview.bones.size());if(ImGui::Button("Accept fitted mappings")){doc.BeginEdit();r=preview;doc.CommitEdit();hasPreview=false;state.skeletonFitPreview.reset();}}
    ImGui::Checkbox("Set limits on selected mappings",&editLimits);ImGui::InputFloat(InspectorFieldLabel("Lower radians/metres"),&lower);ImGui::InputFloat(InspectorFieldLabel("Upper radians/metres"),&upper);ImGui::Checkbox("Set rotational resistance",&editResistance);ImGui::InputFloat(InspectorFieldLabel("Resistance N m s/rad"),&resistance);if(ImGui::Button("Apply selected constraint fields")){auto candidate=r;for(auto& b:candidate.bones)if(selected.count(b.joint)){if(editLimits){b.constraint.limits=true;b.constraint.lower=lower;b.constraint.upper=upper;}if(editResistance)b.constraint.rotationalResistance=resistance;}std::string error;if(!ValidRagdollDefinition(candidate,error))state.status=error;else{doc.BeginEdit();r=std::move(candidate);doc.CommitEdit();}}
    }}
    size_t remove=r.bones.size();
    for(size_t i=0;i<r.bones.size();++i){auto& b=r.bones[i];ImGui::PushID(int(i));if(ImGui::TreeNode("Mapped bone","%s",b.joint.c_str())){
        JointPicker(doc,object,state,"Skeleton joint",b.joint);JointPicker(doc,object,state,"Physical parent key",b.parent,true);const char* shapes[]={"Box","Sphere","Capsule"};Combo(doc,"Shape",b.shape,shapes,3);
        DragVec3(doc,"Shape offset",b.offset,.01f);frame("Shape orientation",b.orientation);
        if(b.shape==RagdollShape::Box) DragVec3(doc,"Half extents",b.halfExtents,.01f);
        else DragScalar(doc,"Radius",b.radius,.01f,.001f,100000.f);
        if(b.shape==RagdollShape::Capsule) DragScalar(doc,"Straight half-height (m)",b.halfExtents.y,.01f,.001f,100000.f);
        DragScalar(doc,"Mass",b.mass,.1f);DragScalar(doc,"Friction",b.friction,.01f);DragScalar(doc,"Restitution",b.restitution,.01f);
        if (state.project && InspectorDisclosure("Collision filtering")) {
        DrawCategoryLayer(doc,"Collision layer",b.collisionLayer,state.project->Settings().classification.collision);
        DrawCategoryMask(doc,"Collision mask",b.collisionMask,state.project->Settings().classification.collision);
    }
        Checkbox(doc,"Suppress parent collision",b.suppressParentCollision);Checkbox(doc,"Capture anchors from current pose",b.autoAnchors);
        const char* types[]={"Fixed","Hinge","Ball","Slider"};Combo(doc,"Constraint",b.constraint.type,types,4);Checkbox(doc,"Constraint enabled",b.constraint.enabled);Checkbox(doc,"Limits",b.constraint.limits);DragScalar(doc,"Lower",b.constraint.lower,.01f);DragScalar(doc,"Upper",b.constraint.upper,.01f);DragScalar(doc,"Rotational resistance (N m s/rad)",b.constraint.rotationalResistance,.01f,0,100000);
        if(!b.autoAnchors){DragVec3(doc,"Child anchor",b.constraint.anchorA,.01f);DragVec3(doc,"Parent anchor",b.constraint.anchorB,.01f);}
        frame("Child frame",b.constraint.frameA);frame("Parent frame",b.constraint.frameB);
        if(ImGui::Button("Remove mapping"))remove=i;
        ImGui::TreePop();}ImGui::PopID();
    }
    if(remove<r.bones.size()){doc.BeginEdit();r.bones.erase(r.bones.begin()+remove);doc.CommitEdit();}
    if(!r.physicalAnimation&&ImGui::Button("Add physical-animation regions")){doc.BeginEdit();r.physicalAnimation=PhysicalAnimationSettings{};doc.CommitEdit();}
    if(r.physicalAnimation&&ImGui::CollapsingHeader("Physical-animation regions")){
        auto& settings=*r.physicalAnimation;Checkbox(doc,"Physical animation enabled",settings.enabled);
        if(ImGui::Button("Add region")&&settings.regions.size()<8){doc.BeginEdit();PhysicalAnimationRegion region;region.id="region"+std::to_string(settings.regions.size()+1);settings.regions.push_back(region);doc.CommitEdit();}
        for(size_t n=0;n<settings.regions.size();++n){ImGui::PushID(int(5000+n));auto& region=settings.regions[n];if(ImGui::TreeNode("Physical region","%s",region.id.c_str())){TextField(doc,"Stable region ID",region.id);Checkbox(doc,"Region enabled",region.enabled);DragScalar(doc,"Stiffness (N m/rad)",region.stiffness,.5f,0,10000);DragScalar(doc,"Damping (N m s/rad)",region.damping,.1f,0,1000);DragScalar(doc,"Torque cap (N m)",region.maxTorque,.5f,0,10000);DragScalar(doc,"Drive effort",region.effortWeight,.01f,0,1);DragScalar(doc,"Physical pose influence",region.poseWeight,.01f,0,1);if(ImGui::Button("Add driven mapped joint")){doc.BeginEdit();region.joints.push_back("");doc.CommitEdit();}for(size_t j=0;j<region.joints.size();++j){ImGui::PushID(int(j));JointPicker(doc,object,state,"Driven mapped joint",region.joints[j]);ImGui::SameLine();if(ImGui::Button("Remove")){doc.BeginEdit();region.joints.erase(region.joints.begin()+j);doc.CommitEdit();ImGui::PopID();break;}ImGui::PopID();}if(ImGui::Button("Remove region")){doc.BeginEdit();settings.regions.erase(settings.regions.begin()+n);doc.CommitEdit();ImGui::TreePop();ImGui::PopID();break;}ImGui::TreePop();}ImGui::PopID();}
        ImGui::TextWrapped("Later enabled regions win overlaps. Drive effort and visual influence are separate. Partial mode preserves motor authority; full active/passive modes need an explicit handoff. Live torque/error/saturation is available through ragdoll.physicalState.");
        if(ImGui::Button("Remove physical settings")){doc.BeginEdit();r.physicalAnimation.reset();doc.CommitEdit();}
    }
    if(!r.balance&&ImGui::Button("Add physical balance mapping")){doc.BeginEdit();BalanceDefinition value;for(auto& e:value.settings.effectors)e.patches.push_back({{0,-.2f,0},{0,-1,0},.2f});r.balance=std::move(value);doc.CommitEdit();}
    if(r.balance&&ImGui::CollapsingHeader("Physical balance / recovery")){
        auto& d=*r.balance;auto& s=d.settings;Checkbox(doc,"Balance configuration enabled",d.enabled);Checkbox(doc,"Draw physical balance diagnostics",d.visualize);
        ImGui::TextWrapped("Explicit two-leg mapping. Configuring does not activate a task. JS must hand off the motor and request stand/recover. Real bodies/contact effort determine success; no root position servo. Non-adjacent self collision remains enabled.");
        DragVec3(doc,"Root-local up",s.up,.01f);DragVec3(doc,"Root-local forward",s.forward,.01f);
        for(unsigned f=0;f<2;++f){ImGui::PushID(int(7000+f));if(ImGui::TreeNode("Support chain","Support chain %u",f)){auto& c=d.chains[f];auto& e=s.effectors[f];JointPicker(doc,object,state,"Upper physical joint",c.upper);JointPicker(doc,object,state,"Lower physical joint",c.lower);JointPicker(doc,object,state,"Foot physical joint",c.foot);DragVec3(doc,"Foot contact offset (m)",e.contactOffset,.01f);DragVec3(doc,"Foot clearance half extents (m)",e.halfExtents,.01f);DragScalar(doc,"Accepted support normal dot",e.normalAcceptance,.01f,0,1);
            for(size_t n=0;n<e.patches.size();++n){ImGui::PushID(int(n));auto& p=e.patches[n];DragVec3(doc,"Patch centre",p.offset,.01f);DragVec3(doc,"Outward patch normal",p.normal,.01f);DragScalar(doc,"Patch radius (m)",p.radius,.01f,.001f,2);if(ImGui::Button("Remove patch")){doc.BeginEdit();e.patches.erase(e.patches.begin()+n);doc.CommitEdit();ImGui::PopID();break;}ImGui::PopID();}
            if(e.patches.size()<8&&ImGui::Button("Add patch")){doc.BeginEdit();e.patches.push_back({{0,-.2f,0},{0,-1,0},.2f});doc.CommitEdit();}ImGui::TreePop();}ImGui::PopID();}
        DragScalar(doc,"Balance stiffness (N m/rad)",s.stiffness,1,.001f,10000);DragScalar(doc,"Balance damping (N m s/rad)",s.damping,.5f,.001f,1000);DragScalar(doc,"Balance torque cap (N m)",s.maxTorque,1,.001f,10000);
        DragScalar(doc,"Standing root/support height (m)",s.standingHeight,.01f,.01f,10);DragScalar(doc,"Standing height tolerance (m)",s.standingTolerance,.01f,.001f,2);DragScalar(doc,"Settled relative speed (m/s)",s.standingSpeed,.01f,.001f,2);DragScalar(doc,"Physical standing dwell (s)",s.settleSeconds,.1f,.01f,30);DragScalar(doc,"Attempt deadline (s)",s.attemptSeconds,.1f,.01f,120);DragScalar(doc,"Initial reference fade (s)",s.referenceSeconds,.1f,.01f,30);
        DragScalar(doc,"COM position response (rad/m)",s.positionResponse,.01f,.001f,10);DragScalar(doc,"COM velocity response (rad s/m)",s.velocityResponse,.01f,.001f,10);DragScalar(doc,"Maximum lean (rad)",s.maximumLean,.01f,.001f,1);DragScalar(doc,"Leg lean fraction",s.legLeanFraction,.01f,0,1);DragScalar(doc,"Trunk lean fraction",s.trunkLeanFraction,.01f,0,1);DragScalar(doc,"Planted orientation weight",s.plantedOrientationWeight,.01f,0,1);DragScalar(doc,"Per-body gravity coherence dot",s.gravityCoherence,.001f,.001f,1);
        DragScalar(doc,"Capture step trigger (m)",s.stepTrigger,.01f,.001f,2);DragScalar(doc,"Maximum step reach (m)",s.stepReach,.01f,.001f,3);DragScalar(doc,"Swing clearance (m)",s.stepHeight,.01f,.001f,2);DragScalar(doc,"Swing reference duration (s)",s.stepSeconds,.01f,.01f,5);DragScalar(doc,"Touchdown tolerance (m)",s.touchdownTolerance,.01f,.001f,1);DragScalar(doc,"Stance load fraction",s.transferLoadFraction,.01f,.001f,1);DragScalar(doc,"Stance patch radius fraction",s.transferRadiusFraction,.01f,.001f,1);DragScalar(doc,"Load transfer deadline (s)",s.transferSeconds,.1f,.01f,10);
        int steps=int(s.maximumSteps);if(ImGui::SliderInt(InspectorFieldLabel("Maximum corrective landings"),&steps,0,8)){doc.BeginEdit();s.maximumSteps=unsigned(steps);doc.CommitEdit();}
        if(state.project){DrawCategoryMask(doc,"Foothold layers",s.query.includeLayers,state.project->Settings().classification.collision);DrawCategoryMask(doc,"Excluded foothold layers",s.query.excludeLayers,state.project->Settings().classification.collision);DrawCategoryMask(doc,"Required foothold tags",s.query.requiredTags,state.project->Settings().classification.tags);DrawCategoryMask(doc,"Excluded foothold tags",s.query.excludedTags,state.project->Settings().classification.tags);}
        if(ImGui::Button("Remove balance configuration")){doc.BeginEdit();r.balance.reset();doc.CommitEdit();}
    }
    std::string error;if(!ValidRagdollDefinition(r,error))ImGui::TextColored(ImVec4(1,.3f,.2f,1),"%s",error.c_str());
}

void DrawGravitySelection(EditorDocument& doc,SceneObject& object,EditorPanelState&){
    auto& selection=*object.gravitySelection;
    const bool uniform=selection.mode==GravitySelection::Mode::Uniform;
    auto label=[](const SceneObject& field){
        return (field.name.empty()?std::string("Unnamed"):field.name)+" (#"+std::to_string(field.id)+")";
    };
    const auto* current=uniform?nullptr:doc.GetScene().Find(selection.source);
    const std::string preview=uniform?"World acceleration":
        current&&current->gravity?label(*current):"Missing field";
    GravitySelection next;
    bool change=false;
    if(InspectorFieldLabel field("Gravity selection mode","Use gravity from");ImGui::BeginCombo(field,preview.c_str())){
        if(ImGui::Selectable("World acceleration",uniform)&&!uniform)change=true;
        ImGui::Separator();
        bool found=false;
        for(const auto& source:doc.GetScene().Objects())if(source.gravity){
            found=true;
            if(ImGui::Selectable(label(source).c_str(),source.id==selection.source)){
                next.mode=GravitySelection::Mode::Field;
                next.source=source.id;
                change=next.source!=selection.source;
            }
        }
        if(!found)ImGui::TextWrapped("Create a Gravity region to choose a field.");
        ImGui::EndCombo();
    }
    if(change){
        doc.BeginEdit();
        selection=next;
        doc.CommitEdit();
        return;
    }
    if(!uniform){
        ImGui::TextWrapped("Uses the chosen field even outside its bounds. A missing source falls back to spatial gravity.");
        return;
    }
    ImGui::TextWrapped("World axes, independent of this object's rotation. A new override starts at zero.");
    const bool zero=ImGui::Button("Zero gravity");
    if(ImGui::GetContentRegionAvail().x>210)ImGui::SameLine();
    const bool earth=ImGui::Button("Earth down");
    if(zero||earth){
        doc.BeginEdit();
        selection.acceleration=glm::vec3(0,earth?-9.81f:0,0);
        doc.CommitEdit();
        return;
    }
    DragVec3(doc,"Acceleration (m/s^2)",selection.acceleration,.05f);
}
void DrawJoint(EditorDocument& doc, SceneObject& object, EditorPanelState&) {
    auto& joint=*object.joint;auto& settings=joint.settings;
    const char* names[]={"Fixed","Hinge","Ball/socket","Slider","2D pin","2D weld"};
    int jointType=int(settings.type);
    if(ImGui::Combo(InspectorFieldLabel("Joint type"),&jointType,names,6)) {
        doc.BeginEdit();settings.type=JointType(jointType);
        if(settings.type==JointType::PlanarWeld){settings.motor=settings.spring=settings.limits=false;settings.rotationalResistance=0;}
        doc.CommitEdit();
    }
    auto bodyField=[&](const char* label,SceneObjectId& id,bool world){
        const auto* body=doc.GetScene().Find(id);const std::string preview=body?body->name:world&&id==0?"World anchor":"Select body";
        if (InspectorFieldLabel field(label); ImGui::BeginCombo(field,preview.c_str())){
            if(world&&ImGui::Selectable("World anchor",id==0)){doc.BeginEdit();id=0;doc.CommitEdit();}
            for(const auto& candidate:doc.GetScene().Objects())if(candidate.body&&ImGui::Selectable((candidate.name+" ##"+std::to_string(candidate.id)).c_str(),candidate.id==id)){doc.BeginEdit();id=candidate.id;doc.CommitEdit();}
            ImGui::EndCombo();
        }
    };
    bodyField("Body A",joint.bodyA,false);bodyField("Body B",joint.bodyB,true);
    DragVec3(doc,"Anchor A (body local)",settings.anchorA);
    DragVec3(doc,joint.bodyB?"Anchor B (body local)":"Anchor B (owner local)",settings.anchorB);
    auto frame=[&](const char* label,glm::quat& q){auto degrees=glm::degrees(glm::eulerAngles(glm::normalize(q)));if(ImGui::DragFloat3(label,&degrees.x,.5f))q=glm::normalize(glm::quat(glm::radians(degrees)));TrackEdit(doc);};
    frame("Frame A (degrees)",settings.frameA);frame(joint.bodyB?"Frame B (degrees)":"World frame (owner local)",settings.frameB);
    Checkbox(doc,"Joint enabled",settings.enabled);
    if(settings.type==JointType::PlanarPin||settings.type==JointType::PlanarWeld)
        ImGui::TextWrapped("Native 2D: anchors use local XY and frame Z is the plane normal. Pin angle/speed are B minus A in radians/radians per second.");
    else ImGui::TextDisabled("Local frame X is the hinge/slider axis. Hinge values are radians.");
    if(settings.type==JointType::Hinge||settings.type==JointType::Slider||settings.type==JointType::PlanarPin){
        Checkbox(doc,"Limits",settings.limits);DragScalar(doc,"Lower",settings.lower);DragScalar(doc,"Upper",settings.upper);
        Checkbox(doc,"Motor",settings.motor);DragScalar(doc,"Target speed",settings.speed);
        DragScalar(doc,"Maximum force / torque",settings.maxForce,.1f,0,100000);
        Checkbox(doc,"Spring",settings.spring);DragScalar(doc,"Rest coordinate",settings.rest);
        DragScalar(doc,"Stiffness",settings.stiffness,.1f,0,100000);DragScalar(doc,"Damping",settings.damping,.1f,0,100000);
    }
    if(settings.type!=JointType::PlanarWeld)DragScalar(doc,"Rotational resistance (N m s/rad)",settings.rotationalResistance,.01f,0,100000);
    if(!ValidJointSettings(settings)||joint.bodyA==0||joint.bodyA==joint.bodyB)ImGui::TextColored(ImVec4(1,.3f,.2f,1),"Invalid joint settings or body references");
}

// Copy-on-edit keeps the immutable native collider valid throughout undo/redo.
void DrawPlanarCollider(EditorDocument& doc,SceneObject& o,EditorPanelState& state) {
    auto& body=*o.body;auto shape=body.planar?*body.planar:*PlanarBox({.5,.5});
    int kind=int(shape.kind);bool changed=false;
    if(ImGui::Combo(InspectorFieldLabel("2D geometry"),&kind,"Circle\0Box\0Capsule\0Convex polygon\0Static chain\0")){
        shape=kind==0?*PlanarCircle(.5):kind==1?*PlanarBox({.5,.5}):kind==2?*PlanarCapsule(.3,.4):
            kind==3?*PlanarConvex({{-.5,-.5},{.5,-.5},{0,.5}}):*PlanarChain({{-2,0},{0,0},{2,1}});changed=true;
    }
    changed|=ImGui::Checkbox("Lock 2D rotation",&shape.lockRotation);
    if(shape.kind==PlanarKind::Chain&&shape.vertices.size()==2){changed|=ImGui::Checkbox("One-way platform (jump through)",&shape.oneWay);ImGui::TextWrapped("Jump through the non-blocking side; land on the blocking side. Enable Preview collision to see its arrow. A left-to-right edge blocks from above. Static straight segments only.");}
    if(shape.kind==PlanarKind::Circle||shape.kind==PlanarKind::Capsule){float r=float(shape.radius);if(ImGui::DragFloat(InspectorFieldLabel("Radius (m)"),&r,.01f,.001f,10000)){shape.radius=r;changed=true;}}
    if(shape.kind==PlanarKind::Box){glm::vec2 half=-glm::vec2(shape.vertices[0]);if(ImGui::DragFloat2(InspectorFieldLabel("Half size (m)"),&half.x,.01f,.001f,10000)){shape.vertices={{-half.x,-half.y},{half.x,-half.y},{half.x,half.y},{-half.x,half.y}};changed=true;}}
    if(shape.kind==PlanarKind::Capsule){float h=float(shape.vertices[1].y);if(ImGui::DragFloat(InspectorFieldLabel("Core half height (m)"),&h,.01f,0,10000)){shape.vertices={{0,-h},{0,h}};changed=true;}}
    if(shape.kind==PlanarKind::Convex||shape.kind==PlanarKind::Chain){
        for(size_t i=0;i<shape.vertices.size();++i){ImGui::PushID(int(i));glm::vec2 v(shape.vertices[i]);if(ImGui::DragFloat2(InspectorFieldLabel("Vertex XY"),&v.x,.01f)){shape.vertices[i]=v;changed=true;}ImGui::PopID();}
        if(shape.vertices.size()<(shape.kind==PlanarKind::Chain?1024u:64u)&&ImGui::Button("Add vertex")) {
            if(shape.kind==PlanarKind::Chain) {
                shape.vertices.push_back(2.*shape.vertices.back()-shape.vertices[shape.vertices.size()-2]);changed=true;
            } else {
                // Split the closing edge slightly outward. Appending an
                // arbitrary +X point usually creates a concave polygon which
                // the validator correctly rejects, making Add unusable.
                const auto a=shape.vertices.back(),b=shape.vertices.front(),edge=b-a;
                double winding=0;for(size_t i=0;i<shape.vertices.size();++i){const auto p=shape.vertices[i],q=shape.vertices[(i+1)%shape.vertices.size()];winding+=p.x*q.y-p.y*q.x;}
                const auto outward=glm::dvec2(edge.y,-edge.x)*(winding>0?1.:-1.);
                for(int attempt=0;attempt<16;++attempt){auto candidate=shape;
                    candidate.vertices.push_back((a+b)*.5+outward*(.1/std::pow(2.,attempt)));std::string error;
                    if(ValidatePlanar(candidate,error)){shape=std::move(candidate);changed=true;break;}}
            }
        }
        ImGui::SameLine();if(shape.vertices.size()>(shape.kind==PlanarKind::Chain?2u:3u)&&ImGui::Button("Remove last vertex")){shape.vertices.pop_back();changed=true;}
    }
    std::string error;
    if(changed&&ValidatePlanar(shape,error)){doc.BeginEdit();body.planar=std::make_shared<const PlanarCollider>(shape);if(shape.kind==PlanarKind::Chain)body.motion=SceneBodyMotion::Static;doc.CommitEdit();}
    else if(!error.empty())ImGui::TextColored(ImVec4(1,.4f,.2f,1),"%s (last valid shape retained)",error.c_str());
    ImGui::TextWrapped("Real collision in local XY, spin about local Z. Keep transform scale 1. Sprite size, sorting and flips do not change collision. Chains are static and open; straight two-vertex chains can opt into one-way response. 3D physics cannot share this runtime world.");
    if(ImGui::Button("Preview 2D collision")) {
        state.collisionPreview.Clear();const auto q=o.transform.rotation;const auto p=o.transform.position;
        auto line=[&](glm::dvec2 a,glm::dvec2 b){state.collisionPreview.Line(p+q*glm::vec3(a,0),p+q*glm::vec3(b,0),{.3f,1,.5f});};
        const auto& c=*body.planar;
        if(c.oneWay){const auto e=glm::normalize(c.vertices[1]-c.vertices[0]),n=glm::dvec2(-e.y,e.x),mid=(c.vertices[0]+c.vertices[1])*.5,tip=mid+n*.5;line(mid,tip);line(tip,tip-n*.15+e*.1);line(tip,tip-n*.15-e*.1);}
        const double pi=3.141592653589793;
        if(c.kind==PlanarKind::Circle)for(int k=0;k<32;++k){double a=k*2*pi/32,b=(k+1)*2*pi/32;line(c.radius*glm::dvec2(cos(a),sin(a)),c.radius*glm::dvec2(cos(b),sin(b)));}
        else if(c.kind==PlanarKind::Capsule){const double h=c.vertices[1].y;
            line({-c.radius,-h},{-c.radius,h});line({c.radius,-h},{c.radius,h});
            for(int side:{-1,1})for(int k=0;k<16;++k){double a=k*pi/16,b=(k+1)*pi/16;
                line({c.radius*cos(a),side*(h+c.radius*sin(a))},{c.radius*cos(b),side*(h+c.radius*sin(b))});}}
        else for(size_t i=0;i+1<c.vertices.size();++i)line(c.vertices[i],c.vertices[i+1]);
        if(c.kind==PlanarKind::Box||c.kind==PlanarKind::Convex)line(c.vertices.back(),c.vertices.front());
    }
}

} // namespace

bool AssignInspectorSurface(EditorDocument& doc, AssetDatabase& assets, const std::string& id,
                            std::string& error) {
    auto* object=doc.SelectedObject();
    if(!object || !object->body || doc.EditInProgress()){
        error="Finish editing and select a physics body.";return false;
    }
    auto read=[&](const std::string& key,PhysicalMaterial& material){
        auto* asset=assets.Find(key);
        if(!EditorCanAssignAsset(asset,AssetType::PhysicalMaterial)){
            error="Select an available physical material.";return false;
        }
        return LoadPhysicalMaterial(asset->path,material,error);
    };
    auto& body=*object->body;
    PhysicalMaterial effective{body.friction,body.restitution}, selected;
    if(!id.empty() && !read(id,selected))return false;
    if(body.physicalMaterial==id)return true;
    // A surface selection must not change the collision response. Preserve
    // shared factors too, even if the body has different unused inline values.
    if(!body.physicalMaterial.empty() && !body.physicalMaterialOverride &&
       !read(body.physicalMaterial,effective))return false;
    doc.BeginEdit();
    body.friction=effective.friction;
    body.restitution=effective.restitution;
    body.physicalMaterial=id;
    body.physicalMaterialOverride=!id.empty();
    doc.CommitEdit();
    error=doc.ValidationError();
    return error.empty();
}

bool CreateInspectorSurface(Project& project,AssetDatabase& assets,const std::string& name,
                            std::string& id,std::string& error){
    namespace fs=std::filesystem;
    PhysicalMaterial material;
    material.surface=name;
    if(name.empty()){error="Enter a surface name.";return false;}
    if(!ValidPhysicalMaterial(material,error))return false;
    try{
        const auto root=fs::path(assets.AssetsDir());
        if(!project.IsLoaded() || !fs::equivalent(root,project.AssetsDir())){
            error="Open the project containing this asset library.";return false;
        }
        const auto dir=root/"Surfaces";
        if(fs::is_symlink(dir)){error="Use a local Surfaces folder.";return false;}
        fs::create_directories(dir);
        const auto path=dir/(name+".judasphysmat");
        const auto meta=path.string()+kAssetMetaExtension;
        if(fs::exists(path) || fs::is_symlink(path) || fs::exists(meta) || fs::is_symlink(meta)){
            error="This surface file already exists. Pick it from the list.";return false;
        }
        if(!PublishAuthoringOutputs(dir.string(),{{path.string(),SerializePhysicalMaterial(material),{},false}},error))
            return false;
        AssetRecord record;
        if(!assets.Track(path.string(),record,error))return false;
        id=record.id;
        return true;
    }catch(const std::exception& e){error=e.what();return false;}
}

namespace {
static void DrawSurface(EditorDocument& doc,SceneObject& o,EditorPanelState& state){
    if(!state.assets || !state.project || !state.project->IsLoaded() || doc.SelectedObject()!=&o)return;
    auto& assets=*state.assets;
    const auto current=o.body->physicalMaterial;
    auto* record=assets.Find(current);
    const char* label=current.empty()?"Unassigned":record?record->relativePath.c_str():"Missing physical material";
    ImGui::TextUnformatted("Surface profile");
    ImGui::SetNextItemWidth(-1);
    if(ImGui::BeginCombo("##bodySurface",label,ImGuiComboFlags_HeightLarge)){
        std::string picked;
        if(ImGui::Selectable("Unassigned",current.empty()) ||
           DrawTypedAssetRows(state,AssetType::PhysicalMaterial,current,picked)){
            std::string error;
            state.status=AssignInspectorSurface(doc,assets,picked,error)?"Surface assigned. Save the scene.":error;
        }
        ImGui::EndCombo();
    }
    ImGui::SetItemTooltip("Cast hits use this material's surface name. Assignment keeps current friction and restitution as body values.");
    if(ImGui::TreeNode("New surface profile")){
        static char name[49]={};
        ImGui::SetNextItemWidth(-1);
        ImGui::InputTextWithHint("##surfaceName","e.g. gravel",name,sizeof(name));
        ImGui::TextWrapped("Creates a reusable physical material. Undo removes the assignment and keeps the asset.");
        if(ImGui::Button("Create and assign")){
            std::string id,error;
            if(CreateInspectorSurface(*state.project,assets,name,id,error) &&
               AssignInspectorSurface(doc,assets,id,error)){
                state.status="Surface created. Save the scene.";
                name[0]=0;
            }else state.status=error;
        }
        ImGui::TreePop();
    }
}

void DrawBody(EditorDocument& doc, SceneObject& o, EditorPanelState& state) {
    SceneBodyComponent& b = *o.body;
    Checkbox(doc,"Collider enabled",b.enabled);
    Combo(doc, "Motion", b.motion, kMotionNames, 3);
    ImGui::SetItemTooltip("Static holds its pose. Dynamic responds to forces and contacts. Kinematic follows explicit script targets or velocities.");
    // SceneShape also contains visual-only kinds. Menu positions are not scene IDs.
    struct Choice { SceneShape kind; const char* label; };
    static constexpr Choice choices[] = {
        {SceneShape::Box,"Box"}, {SceneShape::Sphere,"Sphere"},
        {SceneShape::Cylinder,"Cylinder"}, {SceneShape::Capsule,"Capsule"},
        {SceneShape::Compound,"Compound"}, {SceneShape::ConvexHull,"Convex hull"},
        {SceneShape::TriangleMesh,"Static triangle mesh"}, {SceneShape::Planar,"Native 2D"}
    };
    const char* current="Choose a collider";
    for(const auto& item:choices) if(b.shape==item.kind) current=item.label;
    if(ImGui::BeginCombo(InspectorFieldLabel("Collider"),current)) {
        for(const auto& item:choices) {
            if(!ImGui::Selectable(item.label,b.shape==item.kind) || b.shape==item.kind) continue;
            doc.BeginEdit();
            b.shape=item.kind;
            if(b.shape==SceneShape::Cylinder || b.shape==SceneShape::Capsule) {
                b.collisionAsset.clear();
                if(!(b.radius>0)) b.radius=.5f;
                if(!(b.halfExtents.y>0)) b.halfExtents.y=.5f;
            }
            b.planar=b.shape==SceneShape::Planar?PlanarBox({.5,.5}):nullptr;
            doc.CommitEdit();
        }
        ImGui::EndCombo();
    }
    if(b.shape==SceneShape::Planar)DrawPlanarCollider(doc,o,state);

    if(b.shape==SceneShape::ConvexHull||b.shape==SceneShape::TriangleMesh){
        AssetField(doc,"Cooked geometry",b.collisionAsset,AssetType::Collision,false,state);
        ImGui::TextWrapped("Cook physical geometry in Assets. Rigid instances require unit scale. Triangle meshes are static surfaces and cannot be sensors.");
        if(state.assets){auto record=state.assets->Find(b.collisionAsset);CollisionAsset asset;std::string error;if(record&&LoadCollisionAsset(record->path,asset,error)){
            ImGui::Text("%zu vertices, %zu faces, %zu BVH nodes",asset.vertices.size(),asset.faces.size(),asset.nodes.size());
            if(ImGui::Button("Preview collision wireframe / normals / bounds")){state.collisionPreview.Clear();auto point=[&](glm::dvec3 p){return o.transform.position+o.transform.rotation*glm::vec3(p);};for(auto& face:asset.faces){for(unsigned k=0;k<3;++k)state.collisionPreview.Line(point(asset.vertices[face.vertices[k]]),point(asset.vertices[face.vertices[(k+1)%3]]),face.active[k]?glm::vec3(1,.5f,.2f):glm::vec3(.2f,.8f,1));auto center=(asset.vertices[face.vertices[0]]+asset.vertices[face.vertices[1]]+asset.vertices[face.vertices[2]])/3.;state.collisionPreview.Line(point(center),point(center+face.normal*.15),{.4f,1,.4f});}state.collisionPreview.Box(point((asset.minimum+asset.maximum)*.5),o.transform.rotation,glm::vec3((asset.maximum-asset.minimum)*.5),{1,1,.1f});}
            if(ImGui::Button("Clear collision preview"))state.collisionPreview.Clear();
        }}
    }
    if (b.shape == SceneShape::Box) DragVec3(doc, "Half extents##body", b.halfExtents, 0.01f);
    if (b.shape==SceneShape::Cylinder || b.shape==SceneShape::Capsule) {
        DragScalar(doc,"Radius (m)",b.radius,.01f,.001f,100000.f);
        DragScalar(doc,"Straight half-height (m)",b.halfExtents.y,.01f,.001f,100000.f);
        ImGui::TextDisabled("Local Y  /  %.3g m total height",2*(b.halfExtents.y+(b.shape==SceneShape::Capsule?b.radius:0)));
    }
    if (b.shape == SceneShape::Sphere) DragScalar(doc, "Radius##body", b.radius, 0.01f, 0.001f, 100000.0f);
    Checkbox(doc,"Sensor (events, no response)",b.sensor);
    DrawSurface(doc,o,state);
    if (state.project && InspectorDisclosure("Collision filtering")) {
        DrawCategoryLayer(doc,"Collision layer",b.collisionLayer,state.project->Settings().classification.collision);
        DrawCategoryMask(doc,"Collision mask",b.collisionMask,state.project->Settings().classification.collision);
    }
    if (b.shape == SceneShape::Compound) {
        ImGui::Text("%zu children (one body; summed mass volumes)", b.compoundBoxes.size());
        for (std::size_t i = 0; i < b.compoundBoxes.size(); ++i) {
            ImGui::PushID(static_cast<int>(i));
            const auto key=b.compoundBoxes[i].key?b.compoundBoxes[i].key:unsigned(i+1);
            if(!ImGui::TreeNodeEx("Child details",ImGuiTreeNodeFlags_DefaultOpen|ImGuiTreeNodeFlags_NoTreePushOnOpen,"Child %zu  (key %u)",i+1,key)){ImGui::PopID();continue;}
            // Folding changes only layout: the child widgets keep their
            // existing index scope and edit/undo identities.
            DragVec3(doc, "Center", b.compoundBoxes[i].localCenter, 0.005f);
            auto& child=b.compoundBoxes[i];
            const ShapeType types[]={ShapeType::Box,ShapeType::Sphere,ShapeType::ConvexHull,ShapeType::Cylinder,ShapeType::Capsule};
            const char* kinds[]={"Box","Sphere","Convex hull","Cylinder","Capsule"};
            int kind=int(std::find(std::begin(types),std::end(types),child.type)-std::begin(types));
            if(ImGui::Combo(InspectorFieldLabel("Child type"),&kind,kinds,5)){
                doc.BeginEdit();
                child.type=types[kind];
                if(child.type!=ShapeType::ConvexHull){child.asset.reset();child.assetId.clear();}
                if((kind==1||AxialShape(child.type))&&child.radius<=0)child.radius=.1f;
                if(AxialShape(child.type)&&child.halfExtents.y<=0)child.halfExtents.y=.1f;
                doc.CommitEdit();
            }
            glm::vec3 angles=glm::degrees(glm::eulerAngles(child.rotation));if(ImGui::DragFloat3(InspectorFieldLabel("Local rotation (degrees)"),&angles.x,.5f)){doc.BeginEdit();child.rotation=glm::normalize(glm::quat(glm::radians(angles)));doc.CommitEdit();}
            ImGui::Text("Child key: %u",child.key?child.key:unsigned(i+1));
            if(child.type==ShapeType::Box)DragVec3(doc, "Half extents", child.halfExtents, 0.005f);
            else if(child.type==ShapeType::Sphere||AxialShape(child.type)){
                DragScalar(doc,"Radius",child.radius,.005f,.001f,100000.f);
                if(AxialShape(child.type))DragScalar(doc,"Straight half-height",child.halfExtents.y,.005f,.001f,100000.f);
            }
            else AssetField(doc,"Hull geometry",child.assetId,AssetType::Collision,false,state);
            bool remove=ImGui::SmallButton("Remove child");
            if(remove){doc.BeginEdit();b.compoundBoxes.erase(b.compoundBoxes.begin()+i);doc.CommitEdit();ImGui::PopID();break;}
            ImGui::PopID();
        }
        if (ImGui::SmallButton("Add child box")) {
            doc.BeginEdit();
            CompoundBox child{glm::vec3(0),glm::vec3(.1f)};child.key=1;for(size_t i=0;i<b.compoundBoxes.size();++i)child.key=std::max(child.key,(b.compoundBoxes[i].key?b.compoundBoxes[i].key:unsigned(i+1))+1);b.compoundBoxes.push_back(child);
            doc.CommitEdit();
        }
    }

}

void DrawGravity(EditorDocument& doc, SceneObject& o, EditorPanelState&) {
    SceneGravityComponent& g = *o.gravity;
    Combo(doc, "Pull", g.kind, kGravityKindNames, 2);
    if(g.kind==SceneGravityKind::Uniform){
        ImGui::TextWrapped("Rotate the region to aim its local -Y. Zero strength makes a weightless volume.");
        if(!o.parent){
            const auto a=glm::normalize(o.transform.rotation)*glm::vec3(0,-g.magnitude,0);
            ImGui::TextWrapped("World acceleration (m/s^2)  %.3g, %.3g, %.3g",a.x,a.y,a.z);
        }
    }else ImGui::TextWrapped("Pulls toward this centre at constant strength. At the centre the pull is zero.");
    DragScalar(doc, "Strength (m/s^2)", g.magnitude, 0.01f, 0.0f, 1000.0f);
    Combo(doc, "Boundary", g.regionShape, kRegionNames, 2);
    if (g.regionShape == SceneRegionShape::Sphere)
        DragScalar(doc, "Radius (m)", g.regionRadius, 0.1f, 0.0f, 1.0e6f);
    else {
        DragVec3(doc, "Half extents (m)", g.regionHalfExtents, 0.1f);
        const auto size=2.f*g.regionHalfExtents;
        ImGui::TextWrapped("Full box  %.3g x %.3g x %.3g m. Rotates with the region.",size.x,size.y,size.z);
    }
    int order=0;
    for(const auto& item:doc.GetScene().Objects()){
        if(item.gravity)++order;
        if(item.id==o.id)break;
    }
    ImGui::TextWrapped("Scene field %d. First match wins, even at zero strength. Outside all fields the pull is zero.",order);
}

void DrawLight(EditorDocument& doc, SceneObject& o, EditorPanelState&) {
    SceneLightComponent& l = *o.light;
    Checkbox(doc,"Enabled##light",l.enabled);
    Combo(doc, "Kind##light", l.kind, kLightKindNames, 2);
    DragScalar(doc,"Intensity##light",l.intensity,.1f,0,10000);
    ColorEdit(doc, "Color##light", l.color);
    DragScalar(doc, "Range", l.range, 0.1f, 0.0f, 10000.0f);
    if (l.kind == SceneLightKind::Spot) {
        DragScalar(doc, "Inner cone (deg)", l.innerConeDegrees, 0.5f, 0.0f, 89.0f);
        DragScalar(doc, "Outer cone (deg)", l.outerConeDegrees, 0.5f, 0.0f, 89.0f);
        ImGui::TextDisabled("A spot light faces this object's local -Z.");
    }
    Checkbox(doc, "Request shadow##light", l.castsShadow);
    if (InspectorDisclosure("Shadow settings")) {
        DragScalar(doc, "Shadow priority##light", l.shadowPriority, .1f, -10000, 10000);
        ImGui::TextWrapped("Lights share a shadow budget. Higher priority favours this light.");
    }
}







void DrawCelestial(EditorDocument& doc, SceneObject& o, EditorPanelState&) {
    DragScalar(doc, "Gravitational parameter (static, m^3/s^2)", o.celestial->gravitationalParameter, 10.0f, 0.0f, 1.0e30f);
    if(!o.body)ImGui::TextWrapped("Add a Body before Play. Choose Dynamic for mutual attraction.");
    else if(o.body->motion==SceneBodyMotion::Dynamic)
        ImGui::TextWrapped("Uses Body mass (kg). Add Celestial to a second dynamic body for mutual attraction. The static value is unused.");
    else if(o.body->motion==SceneBodyMotion::Static)
        ImGui::TextWrapped("Static sources require a positive parameter (G times mass). This supplies source data for systems such as atmospheres. Static bodies do not join the dynamic pair solver.");
    else ImGui::TextWrapped("Kinematic motion is prescribed. Use Dynamic for mutual attraction.");
}

void DrawAtmosphere(EditorDocument& doc, SceneObject& o, EditorPanelState&) {
    SceneAtmosphereComponent& a = *o.atmosphere;
    DragScalar(doc, "Reference radius (m)", a.referenceRadius, 0.1f, 0.001f, 1.0e9f);
    DragScalar(doc, "Top radius (m)", a.topRadius, 0.1f, 0.001f, 1.0e9f);
    DragScalar(doc, "Reference density (kg/m^3)", a.referenceDensity, 0.001f, 0.0f, 1000.0f);
    DragScalar(doc, "Polytropic exponent", a.polytropicExponent, 0.001f, 1.001f, 1.999f);
    DragScalar(doc, "Oxidizer mass fraction", a.oxidizerMassFraction, 0.001f, 0.0f, 1.0f);
    DragScalar(doc, "Reference temperature (K)", a.referenceTemperatureKelvin, 1.0f, 1.0f, 10000.0f);
    ImGui::TextDisabled("Needs a static Celestial gravitational parameter.");
}

void DrawCombustible(EditorDocument& doc, SceneObject& o, EditorPanelState&) {
    SceneCombustibleComponent& c = *o.combustible;
    DragScalar(doc, "Heat capacity (J/K)", c.heatCapacityJPerK, 1.0f, 0.001f, 1.0e9f);
    DragScalar(doc, "Fuel mass (kg)", c.initialFuelMassKg, 0.001f, 0.0f, 1.0e6f);
    DragScalar(doc, "Ignition temperature (K)", c.ignitionTemperatureK, 1.0f, 0.0f, 10000.0f);
    DragScalar(doc, "Max fuel rate (kg/s)", c.maximumFuelRateKgPerSecond, 0.0001f, 0.0f, 1000.0f);
    DragScalar(doc, "Radiative area (m^2)", c.radiativeAreaSquareMeters, 0.01f, 0.0f, 1.0e6f);
    DragScalar(doc, "Retained heat fraction", c.retainedCombustionHeatFraction, 0.01f, 0.0f, 1.0f);
}

void DrawFluidVolume(EditorDocument& doc, SceneObject& o, EditorPanelState&) {
    SceneFluidVolumeComponent& f = *o.fluidVolume;
        ImGui::TextWrapped("Experimental: conserved game-resolution water. Requires Project Settings > Experimental > Advanced Fluid Dynamics;");
        DragScalar(doc,"Cell size (m)",f.spacing,.01f,.02f,10);
        int dimensions[3]={f.countX,f.countY,f.countZ};
        if(ImGui::DragInt3(InspectorFieldLabel("Domain cells"),dimensions,1,2,256)){f.countX=dimensions[0];f.countY=dimensions[1];f.countZ=dimensions[2];}
        TrackEdit(doc);
        const auto cells=std::int64_t(f.countX)*f.countY*f.countZ;
        ImGui::Text("Domain: %.2f x %.2f x %.2f m | %lld cells",f.countX*f.spacing,f.countY*f.spacing,f.countZ*f.spacing,(long long)cells);
        if(cells>262144)ImGui::TextWrapped("Too many cells. Reduce the domain dimensions or increase cell size before Play.");
        if(f.finiteLink){
            Checkbox(doc,"Connect adjacent tanks",f.finiteLink);
            ImGui::TextWrapped("Legacy X pair. Disable on both tanks before choosing individual faces.");
        }else if(f.fillOutline.empty() && ImGui::TreeNode("Connect tank faces")){
            ImGui::TextWrapped("Select the opposite face on each neighbour too. Match cell size, orientation, density and the entire touching face.");
            const char* labels[]={"+X","-X","+Z","-Z"};
            for(int i=0;i<4;++i){
                if(i%2)ImGui::SameLine();
                bool active=(f.finiteFaces & (1<<i))!=0;
                if(ImGui::Checkbox(labels[i],&active)){
                    doc.BeginEdit();
                    f.finiteFaces^=1<<i;
                    doc.CommitEdit();
                }
            }
            ImGui::TreePop();
        }
        DragScalar(doc,"Initial fill height (m)",f.fillHeight,.05f,0,f.countY*f.spacing);
        DragScalar(doc,"Density (kg/m3)",f.density,1,1,10000);
        ImGui::ColorEdit3(InspectorFieldLabel("Water colour"),&f.color.x);TrackEdit(doc);
        DragScalar(doc,"Opacity",f.opacity,.01f,0,1);
        DragScalar(doc,"Wind response",f.windResponse,.01f,0,1);
        ImGui::TextWrapped("0 off, 1 full. Local weather pushes exposed water. Upwind obstacles shelter it.");
        ImGui::TextWrapped("The owner is the bottom centre of a stationary domain. Rotate local +Y away from gravity. Cells below your resolution are approximate; use larger domains sparingly.");

}




void DrawHairGroom(EditorDocument& doc, SceneObject& object, EditorPanelState& state) {
    auto candidate = *object.hairGroom;
    bool changed = false;
    const char* presets[] = {"Animal coat", "Mane", "Tail", "Human hair", "Beard"};
    if (InspectorFieldLabel field("Starting preset"); ImGui::BeginCombo(field, "Choose preset")) {
        for (unsigned i = 0; i < 5; ++i)
            if (ImGui::Selectable(presets[i])) {
                candidate = JudasHair::MakePreset(static_cast<JudasHair::Preset>(i));
                changed = true;
            }
        ImGui::EndCombo();
    }
    changed |= ImGui::Checkbox("Enabled", &candidate.enabled);
    changed |= ImGui::Checkbox("Simulate guides", &candidate.simulated);
    changed |= ImGui::Checkbox("Cast shadows", &candidate.castsShadow);
    changed |= ImGui::Checkbox("Sweep guide tips against world", &candidate.worldCollision);
    changed |= ImGui::DragFloat3(InspectorFieldLabel("Patch centre"), &candidate.center.x, .005f, -64, 64, "%.3f", ImGuiSliderFlags_AlwaysClamp);
    changed |= ImGui::DragFloat3(InspectorFieldLabel("Patch extent"), &candidate.extent.x, .005f, .001f, 32, "%.3f", ImGuiSliderFlags_AlwaysClamp);
    changed |= ImGui::DragFloat3(InspectorFieldLabel("Comb direction"), &candidate.flow.x, .025f, -1, 1, "%.2f", ImGuiSliderFlags_AlwaysClamp);
    changed |= ImGui::ColorEdit3(InspectorFieldLabel("Groom colour"), &candidate.color.x);
    const auto scalar = [&](const char* label, float& value, float step, float low, float high) {
        changed |= ImGui::DragFloat(label, &value, step, low, high, "%.3f", ImGuiSliderFlags_AlwaysClamp);
    };
    scalar("Strand length (m)",candidate.length,.002f,.003f,8);
    scalar("Root width (m)",candidate.width,.0005f,.0001f,.3f);
    scalar("Length variation",candidate.variation,.02f,0,.9f);
    scalar("Comb strength",candidate.comb,.02f,0,1);
    scalar("Clumping",candidate.clump,.02f,0,1);
    scalar("Patch coverage (degrees)",candidate.coverageDegrees,1,18,165);
    scalar("Base coat coverage",candidate.undercoat,.02f,0,1);
    scalar("Strand wave",candidate.wave,.02f,0,1);
    scalar("Stiffness",candidate.stiffness,.02f,0,1);
    scalar("Damping",candidate.damping,.02f,0,1);
    scalar("Wind response",candidate.wind,.02f,0,2);
    scalar("LOD start (m)",candidate.lodStart,.25f,.1f,std::min(5000.f,candidate.lodEnd));
    scalar("LOD end (m)",candidate.lodEnd,.25f,candidate.lodStart,10000);
    int guides=int(candidate.guides), segments=int(candidate.segments), strands=int(candidate.strands);
    if (ImGui::SliderInt(InspectorFieldLabel("Guides"), &guides, 4, 32)) {
        candidate.guides=unsigned(guides);
        candidate.strands=std::max(candidate.strands,candidate.guides);
        changed=true;
    }
    if (ImGui::SliderInt(InspectorFieldLabel("Guide segments"), &segments, 2, 8)) {
        candidate.segments=unsigned(segments); changed=true;
    }
    if (ImGui::SliderInt(InspectorFieldLabel("Rendered fibres"), &strands, guides, 512)) {
        candidate.strands=unsigned(strands); changed=true;
    }
    for (size_t i=0;i<candidate.colliders.size();++i) {
        ImGui::PushID(int(i));
        auto& collider=candidate.colliders[i];
        changed |= ImGui::DragFloat3(InspectorFieldLabel("Capsule start"), &collider.start.x, .005f, -64, 64, "%.3f", ImGuiSliderFlags_AlwaysClamp);
        changed |= ImGui::DragFloat3(InspectorFieldLabel("Capsule end"), &collider.end.x, .005f, -64, 64, "%.3f", ImGuiSliderFlags_AlwaysClamp);
        scalar("Capsule radius (m)", collider.radius, .005f, .001f, 16);
        const bool remove=ImGui::Button("Remove capsule");
        ImGui::PopID();
        if (remove) {
            candidate.colliders.erase(candidate.colliders.begin()+i);
            changed=true;
            break;
        }
    }
    if (candidate.colliders.size()<4 && ImGui::Button("Add collision capsule")) {
        candidate.colliders.emplace_back();
        changed=true;
    }
    if (changed) {
        std::string error;
        if (JudasHair::Validate(candidate,error)) {
            doc.BeginEdit();
            object.hairGroom=std::move(candidate);
            doc.CommitEdit();
        } else state.status=error;
    }
    ImGui::TextWrapped("Select the groom owner to preview roots and capsules. Use a parent or bone socket to place its local growth patch. Enter Play to see simulated hair.");
}

void DrawBasicWater(EditorDocument& doc,SceneObject& o,EditorPanelState&){
    auto& w=*o.basicWater;Checkbox(doc,"Enabled",w.enabled);
    DragVec3(doc,"Half width / depth / half length",w.halfExtents,.1f);
    ColorEdit(doc,"Water colour",w.color);
    DragScalar(doc,"Wave amplitude (visual metres)",w.waveAmplitude,.01f,0,5);
    DragScalar(doc,"Wavelength (metres)",w.wavelength,.1f,.1f,10000);
    DragScalar(doc,"Wave speed",w.waveSpeed,.05f,-20,20);
    DragScalar(doc,"Opacity",w.opacity,.01f,0,1);
    DragVec3(doc,"Local swimming current",w.flow,.05f);
    DragScalar(doc,"Swimming density",w.density,10,1,10000);
    ImGui::TextWrapped("Lightweight prescribed volume: local +Y surface, water below it. Visual waves do not simulate flow or change the mean swimming volume. Scale must be one; use explicit extents. No rigid-body buoyancy or conserved quantity.");
    std::string error;if(!ValidateBasicWater(w,error))ImGui::TextColored({1,.4f,.3f,1},"%s",error.c_str());
}





void NavProfile(EditorDocument& doc,unsigned& profile,EditorPanelState& state){if(!state.project)return;CategoryRegistry registry;registry.names.clear();for(auto [id,p]:state.project->Settings().navigation.profiles)registry.names[id]=p.name;DrawCategoryLayer(doc,"Agent profile",profile,registry);}
void DrawNavSurface(EditorDocument& doc,SceneObject& o,EditorPanelState& state){if(o.landscape){DrawTerrainV2Navigation(doc,o,state);return;}auto& n=*o.navigationSurface;Checkbox(doc,"Enabled",n.enabled);NavProfile(doc,n.profile,state);Checkbox(doc,"Include dynamic bake sources",n.includeDynamic);if(state.project)DrawCategoryMask(doc,"Physical source layers",n.sources,state.project->Settings().classification.collision);DragVec3(doc,"Local bounds half extents",n.halfExtents);DragScalar(doc,"Cell size",n.cellSize,.01f,.02f,2);DragScalar(doc,"Cell height",n.cellHeight,.01f,.01f,1);DragInt(doc,"Tile size (cells)",n.tileSize,16,128);DragInt(doc,"Minimum region (cells)",n.minRegion,0,100);DragScalar(doc,"Simplification",n.simplification,.1f,.1f,10);AssetField(doc,"Baked navigation",n.asset,AssetType::Navigation,true,state);ImGui::TextWrapped("Object rotation defines the navigation frame; local +Y is its traversal up. Gravity is independent.");
 if(state.mode==EditorMode::Edit&&state.project&&state.assets){Scene resolved;std::string error;NavigationGeometry geometry;
 // Borrow only an already flat, uniquely ordered scene. This test and source
 // collection run on every draw, including live edits without a new revision.
 // Prefab, socket, parent and ambiguous ID cases keep full resolution.
 const auto sources = [&]() -> const Scene* {
     if (n.asset.empty()) return nullptr;
     const auto& scene = doc.GetScene();
     SceneObjectId previous = 0;
     bool flat = true;
     for (const auto& object : scene.Objects()) {
         if (object.id <= previous || object.parent || object.socket || object.prefabRoot ||
             !object.prefabAsset.empty() || !object.prefabIds.empty()) {
             flat = false;
             break;
         }
         previous = object.id;
     }
     if (flat) return &scene;
     if (!ResolvePrefabs(scene,state.assets,resolved,error) ||
         !FlattenHierarchy(resolved,resolved,error)) return nullptr;
     return &resolved;
 }();
 const SceneObject* surface = sources ? sources->Find(o.id) : nullptr;
 const auto previewTransform = surface ? surface->transform : SceneTransform{};
 if (surface) {
     auto* record=state.assets->Find(n.asset);
     NavigationData data;
     if (record && LoadNavigation(record->path,data,error) &&
         CollectNavigationGeometry(*sources,*surface,state.project->Settings().navigation,geometry,error,state.assets))
         ImGui::Text("Bake: %s | %zu tile layers",data.fingerprint==geometry.fingerprint?"current":"STALE",data.layers.size());
     else ImGui::TextWrapped("Bake error: %s",error.c_str());
 }
 if(ImGui::Button("Bake selected surface"))BakeEditorNavigation(doc,o.id,state);
 if(ImGui::Button("Preview baked polygons")){auto* record=state.assets->Find(n.asset);NavigationData data;if(record&&surface&&LoadNavigation(record->path,data,error)){NavigationSystem preview(state.project->Settings().navigation);if(preview.LoadSurface(o.id,previewTransform,std::make_shared<NavigationData>(data),error)){state.navigationPreview.Clear();preview.Debug(state.navigationPreview);state.debug.navigation=true;state.status="Baked polygons displayed (preview snapshot).";}}if(!error.empty())state.status=error;}
 if(ImGui::Button("Clear baked reference")){doc.BeginEdit();n.asset.clear();doc.CommitEdit();state.status="Navigation reference cleared; asset retained for other users.";}}
 if(state.runtime){for(auto [id,error]:state.runtime->Navigation().Errors())if(id==o.id)ImGui::TextWrapped("Runtime: %s",error.c_str());}
}
void DrawNavAgent(EditorDocument& doc,SceneObject& o,EditorPanelState& state){auto& n=*o.navigationAgent;Checkbox(doc,"Enabled",n.enabled);NavProfile(doc,n.profile,state);if(state.project){DrawCategoryMask(doc,"Allowed navigation areas",n.areas,state.project->Settings().navigation.areas);for(auto [id,name]:state.project->Settings().navigation.areas.names){float cost=n.costs.count(id)?n.costs[id]:1;ImGui::PushID(int(id));if(ImGui::DragFloat((name+" cost").c_str(),&cost,.1f,1,100)){doc.BeginEdit();n.costs[id]=cost;doc.CommitEdit();}ImGui::PopID();}}Checkbox(doc,"Local avoidance",n.avoidance);DragScalar(doc,"Guidance speed",n.speed,.1f,.1f,100);DragScalar(doc,"Arrival distance",n.arrival,.05f,.01f,10);DragScalar(doc,"Corner tolerance",n.cornerDistance,.05f,.01f,5);DragScalar(doc,"Repath cadence (s)",n.repathSeconds,.05f,.02f,10);ImGui::TextWrapped("Guidance only. Project scripts feed CharacterMotor; navigation never moves this entity.");}
void DrawNavObstacle(EditorDocument& doc,SceneObject& o,EditorPanelState&){auto& n=*o.navigationObstacle;Checkbox(doc,"Enabled",n.enabled);Checkbox(doc,"Cylinder",n.cylinder);DragVec3(doc,"Box half extents",n.halfExtents);DragScalar(doc,"Radius",n.radius,.05f,.01f,100);DragScalar(doc,"Height",n.height,.05f,.01f,100);DragScalar(doc,"Update distance",n.updateDistance,.01f,.01f,10);ImGui::TextWrapped("Tile-cache carving; physical collision is a separate Body component.");}
void DrawNavLink(EditorDocument& doc,SceneObject& o,EditorPanelState& state){auto& n=*o.navigationLink;Checkbox(doc,"Enabled",n.enabled);Checkbox(doc,"Bidirectional",n.bidirectional);DragVec3(doc,"Local start",n.start);DragVec3(doc,"Local end",n.end);DragScalar(doc,"Endpoint tolerance",n.radius,.05f,.01f,5);if(state.project)DrawCategoryLayer(doc,"Navigation area",n.area,state.project->Settings().navigation.areas);ImGui::TextWrapped("Traversal is explicit script behaviour. No automatic teleport.");}
void DrawNavModifier(EditorDocument& doc,SceneObject& o,EditorPanelState& state){auto& n=*o.navigationModifier;Checkbox(doc,"Enabled",n.enabled);Checkbox(doc,"Exclude own collider source",n.excludeSource);Checkbox(doc,"Blocked volume",n.blocked);DragVec3(doc,"Local volume half extents",n.halfExtents);if(state.project)DrawCategoryLayer(doc,"Navigation area",n.area,state.project->Settings().navigation.areas);ImGui::TextWrapped("Volume is conservatively projected into each surface frame during bake.");}

template <typename T>
ComponentEditor Make(const char* name, char indicator, std::optional<T> SceneObject::*member,
                     void (*draw)(EditorDocument&, SceneObject&, EditorPanelState&)) {
    // Function pointers cannot capture, so the member pointer is threaded
    // through a static per-instantiation slot; each component type is a
    // distinct T, so each instantiation has its own slot.
    static std::optional<T> SceneObject::*slot = nullptr;
    slot = member;
    ComponentEditor editor;
    editor.name = name;
    editor.indicator = indicator;
    editor.has = [](const SceneObject& o) { return (o.*slot).has_value(); };
    editor.add = [](SceneObject& o) { o.*slot = T{}; };
    editor.remove = [](SceneObject& o) { (o.*slot).reset(); };
    editor.draw = draw;
    return editor;
}
ComponentEditor GridWaterEditor(){
    auto editor=Make<SceneFluidVolumeComponent>("Fluid volume",'W',&SceneObject::fluidVolume,DrawFluidVolume);
    editor.add=[](SceneObject& object){SceneFluidVolumeComponent component;
        component.spacing=.4f;component.countX=30;component.countY=12;component.countZ=20;object.fluidVolume=component;};
    return editor;
}
}  // namespace

namespace {
void DrawWeather(EditorDocument& doc,SceneObject& o,EditorPanelState&) {
    auto candidate=*o.weather;
    bool changed=false;
    changed|=ImGui::Checkbox("Enabled##weather",&candidate.enabled);
    if (InspectorFieldLabel field("Apply profile preset"); ImGui::BeginCombo(field,"Choose explicit starting values")) {
        for(const char* preset:{"sunny","cloudy","rain","snow","blizzard","thunderstorm","tornado","fog"}) {
            if(ImGui::Selectable(preset))changed|=WeatherPreset(preset,candidate.profile);
        }
        ImGui::EndCombo();
    }
    ImGui::TextWrapped("Presets populate the profile below. Regions and transitions use these ordinary values; no weather sequence runs automatically.");
    auto number=[&](const char* name,double& value,double step=.01) {
        changed|=ImGui::InputDouble(name,&value,step,step*10,"%.8g");
    };
    auto vector=[&](const char* name,glm::dvec3& value) {
        changed|=ImGui::InputScalarN(name,ImGuiDataType_Double,&value.x,3,nullptr,nullptr,"%.8g");
    };
    if(ImGui::TreeNodeEx("Region and coordinate frame",ImGuiTreeNodeFlags_DefaultOpen)) {
        changed|=ImGui::InputInt(InspectorFieldLabel("Region priority"),&candidate.priority);
        changed|=ImGui::InputScalar(InspectorFieldLabel("Deterministic seed"),ImGuiDataType_U32,&candidate.seed);
        int shape=int(candidate.regionShape);
        if(ImGui::Combo(InspectorFieldLabel("Region shape"),&shape,"Global\0Sphere\0Box\0")) {
            candidate.regionShape=WeatherRegionShape(shape);changed=true;
        }
        if(candidate.regionShape!=WeatherRegionShape::Global) {
            vector("Region centre (owner local metres)",candidate.regionCenter);
            if(candidate.regionShape==WeatherRegionShape::Sphere)number("Region radius (m)",candidate.regionRadius,1);
            else {
                vector("Region half extents (local m)",candidate.regionHalfExtents);
                glm::vec3 degrees=glm::degrees(glm::eulerAngles(glm::quat(candidate.regionRotation)));
                if(ImGui::DragFloat3(InspectorFieldLabel("Region rotation (local degrees)"),&degrees.x,.5f)) {
                    candidate.regionRotation=glm::dquat(glm::quat(glm::radians(degrees)));changed=true;
                }
            }
            number("Boundary blend distance (m)",candidate.blendDistance,1);
        }
        changed|=ImGui::Checkbox("Radial weather frame",&candidate.frame.radial);
        vector(candidate.frame.radial?"Planet centre (absolute metres)":"Ground-plane anchor (owner local m)",candidate.frame.center);
        if(candidate.frame.radial)number("Planet reference radius (m)",candidate.frame.radius,100);
        else vector("Frame up (owner local direction)",candidate.frame.up);
        vector("Frame north (owner local direction)",candidate.frame.north);
        number("Maximum weather altitude (m)",candidate.topAltitude,100);
        ImGui::TextWrapped("Region bounds follow this entity's transform. A flat frame follows its owner; a radial frame references an absolute planet centre. Weather does not select or replace gravity.");
        ImGui::TreePop();
    }
    auto& p=candidate.profile;
    if(ImGui::TreeNodeEx("Clouds",ImGuiTreeNodeFlags_DefaultOpen)) {
        number("Cloud coverage (0..1)",p.cloudCoverage);
        number("Cloud density (0..2)",p.cloudDensity);
        number("Cloud base altitude (m)",p.cloudBase,10);
        number("Cloud thickness (m)",p.cloudThickness,10);
        ImGui::TreePop();
    }
    if(ImGui::TreeNodeEx("Wind and gusts",ImGuiTreeNodeFlags_DefaultOpen)) {
        vector("Wind (owner local m/s)",p.wind);
        number("Peak gust speed (m/s)",p.gust,.5);
        ImGui::TextWrapped("The sampled field also drives opted-in physical bodies. Graphics quality does not change wind forces.");
        ImGui::TreePop();
    }
    if(ImGui::TreeNodeEx("Rain, snow and fog",ImGuiTreeNodeFlags_DefaultOpen)) {
        number("Rain intensity (0..1)",p.rain);
        number("Snow intensity (0..1)",p.snow);
        number("Fog intensity (0..1)",p.fog);
        ImGui::TreePop();
    }
    if(ImGui::TreeNode("Lightning and tornado")) {
        number("Lightning strikes per minute",p.lightningRate,1);
        number("Tornado intensity (0..1)",p.tornado);
        number("Tornado radius (m)",p.tornadoRadius,1);
        number("Tornado height (m)",p.tornadoHeight,10);
        number("Tornado travel speed (m/s)",p.tornadoSpeed,.5);
        changed|=ImGui::InputScalarN(InspectorFieldLabel("Tornado north/east offset (m)"),ImGuiDataType_Double,&candidate.tornadoOffset.x,2,nullptr,nullptr,"%.8g");
        vector("Tornado travel direction (owner local)",candidate.tornadoDirection);
        ImGui::TreePop();
    }
    static SceneObjectId errorOwner=0;static std::string error;
    if(errorOwner!=o.id){errorOwner=o.id;error.clear();}
    if(changed&&ValidateWeatherSettings(candidate,error)) {
        doc.BeginEdit();o.weather=std::move(candidate);doc.CommitEdit();error.clear();
    }
    if(!error.empty())ImGui::TextWrapped("Weather edit rejected: %s",error.c_str());
}

void DrawWeatherResponse(EditorDocument& doc,SceneObject& o,EditorPanelState& state) {
    auto candidate=*o.weatherResponse;
    bool changed=ImGui::Checkbox("Enabled##weather-response",&candidate.enabled);
    changed|=ImGui::InputDouble(InspectorFieldLabel("Effective wind area (m2)"),&candidate.area,.1,1,"%.6g");
    changed|=ImGui::InputDouble(InspectorFieldLabel("Wind drag coefficient"),&candidate.dragCoefficient,.1,1,"%.6g");
    changed|=ImGui::InputDouble(InspectorFieldLabel("Maximum wind acceleration (m/s2)"),&candidate.maxAcceleration,1,10,"%.6g");
    static SceneObjectId errorOwner=0;static std::string error;
    if(errorOwner!=o.id){errorOwner=o.id;error.clear();}
    if(changed&&ValidateWeatherResponseSettings(candidate,error)) {
        doc.BeginEdit();o.weatherResponse=candidate;doc.CommitEdit();error.clear();
    }
    if(state.project)DrawCategoryMask(doc,"Wind shelter collision layers",o.weatherResponse->occlusionMask,state.project->Settings().classification.collision);
    if(!error.empty())ImGui::TextWrapped("Wind response edit rejected: %s",error.c_str());
    ImGui::TextWrapped("Opt-in centred pressure drag on an ordinary dynamic body. This component does not create a rigid body or replace gravity. Avoid applying equivalent atmospheric drag twice.");
}

void DrawPlanet(EditorDocument& doc,SceneObject& o,EditorPanelState&){
 auto candidate=*o.planet;bool changed=false;
 changed|=ImGui::InputDouble(InspectorFieldLabel("Radius (m)"),&candidate.radius,10,1000,"%.12g");
 changed|=ImGui::InputScalarN(InspectorFieldLabel("Absolute centre"),ImGuiDataType_Double,&candidate.center.x,3);
 if(ImGui::TreeNode("Detail and collision")){
 ImGui::TextWrapped("Lower pixel error adds detail. Collision follows the areas requested by your game.");
 changed|=ImGui::InputDouble(InspectorFieldLabel("Screen error (pixels)"),&candidate.pixelError,.25,1);
 changed|=ImGui::InputDouble(InspectorFieldLabel("Collision spacing (m)"),&candidate.collisionSpacing,.05,.25);
 changed|=ImGui::InputDouble(InspectorFieldLabel("Collision radius (m)"),&candidate.collisionRadius,1,10);
 int budget=int(candidate.maxTiles);if(ImGui::InputInt(InspectorFieldLabel("Visible tile limit"),&budget)){candidate.maxTiles=unsigned(std::max(6,budget));candidate.maxResident=std::max(candidate.maxResident,candidate.maxTiles*2);changed=true;}
 ImGui::TreePop();
 }
 if(ImGui::TreeNode("Procedural height bands")){
  for(size_t i=0;i<candidate.bands.size();++i){ImGui::PushID(int(i));auto& b=candidate.bands[i];changed|=ImGui::InputDouble(InspectorFieldLabel("Amplitude (m)"),&b.amplitude,.1,10,"%.9g");changed|=ImGui::InputScalarN(InspectorFieldLabel("Wave (radians/metre)"),ImGuiDataType_Double,&b.wave.x,3);if(ImGui::SmallButton("Remove band")){candidate.bands.erase(candidate.bands.begin()+i);changed=true;ImGui::PopID();break;}ImGui::Separator();ImGui::PopID();}
  if(candidate.bands.size()<16&&ImGui::Button("Add height band")){candidate.bands.push_back({10,{.0001,0,.0001}});changed=true;}ImGui::TreePop();
 }
 if(ImGui::TreeNode("Authored height patches")){
  for(size_t i=0;i<candidate.patches.size();++i){ImGui::PushID(int(i));auto& p=candidate.patches[i];changed|=ImGui::InputScalarN(InspectorFieldLabel("Model direction"),ImGuiDataType_Double,&p.direction.x,3);changed|=ImGui::InputDouble(InspectorFieldLabel("Half width (m)"),&p.extent,1,10);
   static int cell[2]{0,0};ImGui::InputInt2(InspectorFieldLabel("Sample column / row"),cell);for(auto& c:cell)c=std::clamp(c,0,int(p.resolution)-1);changed|=ImGui::InputDouble(InspectorFieldLabel("Sample elevation (m)"),&p.heights[size_t(cell[1])*p.resolution+cell[0]],.01,.1,"%.9g");ImGui::Text("%u x %u embedded source samples",p.resolution,p.resolution);
   if(ImGui::SmallButton("Remove patch")){candidate.patches.erase(candidate.patches.begin()+i);changed=true;ImGui::PopID();break;}ImGui::Separator();ImGui::PopID();}
  if(candidate.patches.size()<64&&ImGui::Button("Add 5 x 5 height patch")){PlanetHeightPatch p;p.extent=20;p.resolution=5;p.heights.assign(25,0);candidate.patches.push_back(std::move(p));changed=true;}ImGui::TreePop();
 }
 static std::string error;if(changed&&ValidatePlanetSettings(candidate,error)){doc.BeginEdit();o.planet=candidate;doc.CommitEdit();}
 if(!error.empty())ImGui::TextWrapped("%s",error.c_str());
 ImGui::TextWrapped("Use the absolute centre to position the planet. Keep its object transform at the default.");
}
}
const std::vector<ComponentEditor>& ComponentEditorRegistry() {
    static const std::vector<ComponentEditor> registry = {
        TerrainV2ComponentEditor(),
        Make<WeatherSettings>("Weather region",'W',&SceneObject::weather,DrawWeather),
        Make<WeatherResponseSettings>("Weather wind response",'W',&SceneObject::weatherResponse,DrawWeatherResponse),
        Make<PlanetSettings>("Planet terrain",'T',&SceneObject::planet,DrawPlanet),
        Make<DeformableSettings>("Deformable",'D',&SceneObject::deformable,DrawDeformable),
        Make<JudasHair::Groom>("Hair and fur",'H',&SceneObject::hairGroom,DrawHairGroom),
        Make<BasicWaterSettings>("Basic water",'W',&SceneObject::basicWater,DrawBasicWater),
        Make<NavigationSurfaceSettings>("Navigation surface",'N',&SceneObject::navigationSurface,DrawNavSurface),
        Make<NavigationAgentSettings>("Navigation agent",'N',&SceneObject::navigationAgent,DrawNavAgent),
        Make<NavigationObstacleSettings>("Navigation obstacle",'N',&SceneObject::navigationObstacle,DrawNavObstacle),
        Make<NavigationLinkSettings>("Navigation link",'N',&SceneObject::navigationLink,DrawNavLink),
        Make<NavigationModifierSettings>("Navigation modifier",'N',&SceneObject::navigationModifier,DrawNavModifier),
        Make<SceneUIComponent>("Runtime UI",'U',&SceneObject::ui,DrawUIComponent),
        {"Scripts",'J',[](const SceneObject& o){return !o.scripts.empty();},[](SceneObject& o){o.scripts.push_back({1,"",true,"{}"});},[](SceneObject& o){o.scripts.clear();},DrawScripts},
        Make<ParticleEmitterSettings>("Particle emitter", 'E', &SceneObject::particleEmitter, DrawParticleEmitter),
        Make<SceneAudioEmitterComponent>("Audio emitter", 'U', &SceneObject::audioEmitter, DrawAudioEmitter),
        Make<SceneAudioZoneComponent>("Audio environment", 'Z', &SceneObject::audioZone, DrawAudioZone),
        Make<SceneAudioListenerComponent>("Audio listener", 'N', &SceneObject::audioListener, DrawAudioListener),
        Make<SceneRenderCameraComponent>("Render camera", 'K', &SceneObject::renderCamera, DrawRenderCamera),
        Make<SceneRenderComponent>("Render", 'R', &SceneObject::render, DrawRender),
        Make<GravitySelection>("Gravity selection",'G',&SceneObject::gravitySelection,DrawGravitySelection),
        Make<WheelSettings>("Wheel",'W',&SceneObject::wheel,DrawWheel),
        {"Powertrain",'P',[](const SceneObject& o){return o.powertrain.has_value();},[](SceneObject& o){o.powertrain=PowertrainSettings{};PowertrainShaft shaft;shaft.name="rotor";o.powertrain->shafts.push_back(shaft);},[](SceneObject& o){o.powertrain.reset();},DrawPowertrain},
        Make<CharacterMotorSettings>("Character motor",'M',&SceneObject::characterMotor,DrawCharacter),
        Make<SceneAnimationComponent>("Animation",'A',&SceneObject::animation,DrawAnimation),
        Make<SceneSocketComponent>("Visual socket",'S',&SceneObject::socket,DrawSocket),
        Make<RagdollDefinition>("Ragdoll",'R',&SceneObject::ragdoll,DrawRagdoll),
        Make<SceneJointComponent>("Joint",'J',&SceneObject::joint,DrawJoint),
        Make<SceneBodyComponent>("Body", 'B', &SceneObject::body, DrawBody),
        Make<SceneGravityComponent>("Gravity region", 'G', &SceneObject::gravity, DrawGravity),
        Make<SceneLightComponent>("Light", 'L', &SceneObject::light, DrawLight),
        Make<SceneCelestialComponent>("Celestial", 'C', &SceneObject::celestial, DrawCelestial),
        Make<SceneAtmosphereComponent>("Atmosphere", 'A', &SceneObject::atmosphere, DrawAtmosphere),
        Make<SceneCombustibleComponent>("Combustible", 'F', &SceneObject::combustible, DrawCombustible),
        GridWaterEditor(),
    };
    return registry;
}

void DrawTransformEditor(EditorDocument& doc, SceneObject& o) {
    ImGui::SeparatorText("Transform");
    DragVec3(doc, "Position", o.transform.position);
    DragRotation(doc, "Rotation (deg)", o.transform.rotation);
    DragVec3(doc, "Scale", o.transform.scale, 0.01f);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Scale applies to mesh rendering only; physical shape dimensions are configured in their component.");
}

std::string ComponentIndicators(const SceneObject& object) {
    std::string out;
    for (const ComponentEditor& editor : ComponentEditorRegistry()) {
        if (editor.has(object)) out += editor.indicator;
    }
    return out;
}

void DrawCategoryLayer(EditorDocument& doc,const char* label,unsigned& value,const CategoryRegistry& registry){
    auto it=registry.names.find(value);const std::string preview=it==registry.names.end()?"[unregistered ID "+std::to_string(value)+"]":it->second;
    ImGui::TextWrapped("%s",label);
    ImGui::SetNextItemWidth(-1);
    ImGui::PushOverrideID(ImGui::GetID(label));
    if(ImGui::BeginCombo("",preview.c_str())){
        for(const auto& [id,name]:registry.names)if(ImGui::Selectable(name.c_str(),id==value)){doc.BeginEdit();value=id;doc.CommitEdit();}
        ImGui::EndCombo();
    }
    ImGui::PopID();
}
void DrawCategoryMask(EditorDocument& doc,const char* label,CategoryMask& mask,const CategoryRegistry& registry,bool allowAll){
    if(ImGui::TreeNode(label)){
        if(allowAll&&ImGui::Button("All (including future layers)")){doc.BeginEdit();mask=kAllCategories;doc.CommitEdit();}
        if(ImGui::Button("None")){doc.BeginEdit();mask=0;doc.CommitEdit();}
        for(const auto& [id,name]:registry.names){bool selected=(mask&CategoryBit(id))!=0;ImGui::PushID(int(id));
            if(ImGui::Checkbox(name.c_str(),&selected)){doc.BeginEdit();if(selected)mask|=CategoryBit(id);else mask&=~CategoryBit(id);doc.CommitEdit();}
            ImGui::PopID();
        }
        if(!allowAll&&(mask&~registry.ActiveMask()))ImGui::TextColored(ImVec4(1,.3f,.2f,1),"Contains retired/unregistered tags");
        ImGui::TreePop();
    }
}

bool BakeEditorNavigation(EditorDocument& doc,SceneObjectId id,EditorPanelState& state){
    if(state.mode!=EditorMode::Edit||!state.project||!state.assets){state.status="Open an editable project before baking";return false;}
    Scene resolved,flat;std::string error;NavigationData data;
    if(!ResolvePrefabs(doc.GetScene(),state.assets,resolved,error)||!FlattenHierarchy(resolved,flat,error)){state.status=error;return false;}
    auto* surface=flat.Find(id);if(!surface||!surface->navigationSurface){state.status="Selected entity has no navigation surface";return false;}
    if(!BakeNavigation(flat,*surface,state.project->Settings().navigation,data,error,state.assets)){state.status=error;return false;}
    if(surface->landscape){
        NavigationSystem preview(state.project->Settings().navigation);
        if(!preview.LoadSurface(id,surface->transform,std::make_shared<NavigationData>(data),error)){state.status=error;return false;}
        state.navigationPreview.Clear();preview.Debug(state.navigationPreview);state.debug.navigation=true;
        state.status="Live terrain navigation preview: "+std::to_string(data.layers.size())+" layers. Play rebuilds after source edits; no static asset is written.";
        return true;
    }
    auto path=std::filesystem::path(state.project->AssetsDir())/"navigation"/("surface-"+std::to_string(id)+".judasnav");
    std::error_code ec;std::filesystem::create_directories(path.parent_path(),ec);if(ec){state.status=ec.message();return false;}
    if(!SaveNavigation(path.string(),data,error)){state.status=error;return false;}
    auto* existing=state.assets->FindByRelativePath(std::filesystem::relative(path,state.project->RootDir()).generic_string());AssetRecord asset;
    if(existing)asset=*existing;else if(!state.assets->Track(path.string(),asset,error)){state.status=error;return false;}
    doc.BeginEdit();doc.GetScene().Find(id)->navigationSurface->asset=asset.id;doc.CommitEdit();if(state.resources)state.resources->Invalidate(asset.id);
    state.navigationPreview.Clear();NavigationSystem preview(state.project->Settings().navigation);if(preview.LoadSurface(id,surface->transform,std::make_shared<NavigationData>(data),error))preview.Debug(state.navigationPreview);state.debug.navigation=true;
    state.status="Baked "+std::to_string(data.layers.size())+" tile layers. Save scene to persist reference.";return true;
}
