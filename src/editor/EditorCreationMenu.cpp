#include "EditorPlayerInputs.h"
#include "Project.h"
#include "EnginePaths.h"
#include <stdexcept>
#include <filesystem>
#include "EditorCreationMenu.h"
#include "EditorPanels.h"
#include "imgui.h"
#include "AssetDatabase.h"
#include "TextureLoader.h"

const std::vector<EditorAction> &EditorCreationActions() {
    struct CreationItem { const char* label; const char* kind; const char* description; };
    static constexpr CreationItem items[] = {
        {"Empty object", "empty", "A transform to organize children or attach your own components."},
        {"2D box (static)","planar-box","Native XY-plane collision and an editable sprite."},
        {"2D box (dynamic)","planar-dynamic-box","Native lamina mass, gravity, contacts and CCD."},
        {"2D circle (dynamic)","planar-circle","Exact circular contact, not a polygonal thin sphere."},
        {"2D capsule (dynamic)","planar-capsule","Native rounded 2D contact; set rotation lock in Body."},
        {"2D one-way platform","planar-one-way","Static straight segment; jump through from below and land on its upper side."},
        {"2D grid RPG player","planar-grid-player","Editable cardinal grid-step controller with native kinematic collision."},
        {"2D terrain chain","planar-chain","Static open, two-sided edges. Edit vertices in Body."},
        {"2D platformer player","planar-player","Editable project script, native capsule collision and jumping. Requires scene gravity."},
        {"2D top-down player","planar-topdown-player","Editable project script with native 2D collision. Use a scene without gravity."},
        {"Sprite (2D image)","sprite","A world-space image with pivot, flips and sorting; no hidden collision."},
        {"First-person player (JS + motor)", "first-person-player", "Controllable capsule with CharacterMotor, editable movement/camera script and V view toggle."},
        {"Third-person player (JS + motor)", "third-person-player", "The same script-owned player starting with a camera behind it."},
        {"Pause menu + controls (JS + UI)", "pause-menu-example", "Optional editable pause and settings UI, including project control rebinding."},
        {"Static box", "box", "Visible box with solid collision; useful for floors and walls."},
        {"Static sphere", "sphere", "Visible sphere with solid collision."},
        {"Capsule", "capsule", "Native capsule collider with rounded ends. Starts static and two metres tall."},
        {"Cylinder", "cylinder", "Native cylinder collider with flat ends. Starts static and two metres tall."},
        {"Dynamic box", "dynamic-box", "A box that falls and responds to physical forces."},
        {"Dynamic sphere", "dynamic-sphere", "A ball that falls and responds to physical forces."},
        {"Vehicle: car (electric + JS)","vehicle-car","Dynamic chassis, finite-width wheels, electric drive and an editable driver/camera script."},
        {"Vehicle: truck (3 axles)","vehicle-truck","Six-wheel authored vehicle using the same native wheel and powertrain components."},
        {"Vehicle: bus (4 axles)","vehicle-bus","Eight-wheel authored vehicle with project-owned steering controls."},
        {"Vehicle: unpowered trailer","vehicle-trailer","Four-wheel trailer chassis. Connect its body with an ordinary ball or hinge joint."},
        {"Mesh", "mesh", "An empty mesh renderer. Choose an imported mesh in the Render component."},
        {"Point light", "point-light", "Light emitted in all directions around a point."},
        {"Spot light", "spot-light", "A directional cone of light."},
        {"Gravity region", "gravity-region", "Start with a 40 m box pulling down. Choose Uniform or Radial in the Inspector."},
        {"Basic water", "basic-water", "Inexpensive visible water and swimming; does not require advanced fluid simulation."},
        {"Render camera", "render-camera", "An additional rendered view; script-owned main cameras use world.setCamera."},
        {"Audio emitter", "audio-emitter", "A sound source. Choose an audio asset in the inspector."},
        {"Audio listener", "audio-listener", "An authored listening position for scene audio."}
    };
    static const auto actions = [] {
        std::vector<EditorAction> result{
            {"open.landscape", "Landscape (terrain)...", "Open landscape creation.", "World",
             "hills ground sculpt paint heightmap caves", {}},
            {"open.road", "Road spline...", "Open the spline tool.", "World",
             "railway rails street pavement highway kerb T-junction intersection crossroads roundabout lanes merge split switch", {}},
            {"open.water", "Water Brush...", "Open the water body tool.", "World",
             "pond lake river coast sea shoreline", {}}
        };
        for (const auto &item : items) {
            const std::string kind = item.kind;
            result.push_back({"create." + kind, item.label, item.description, "Create",
                              kind == "third-person-player" ? "third person character tps 3rd person" :
                              kind == "gravity-region" ? "faithful radical planet gravity field zero g weightless" : "", {}});
        }
        return result;
    }();
    return actions;
}

std::string CreationBlocker(const EditorPanelState &state, const EditorAction &action, SceneObjectId parent) {
    if (state.mode != EditorMode::Edit)
        return "Stop Play to author the scene.";
    const auto &id = action.id;
    const bool tool = id.rfind("open.", 0) == 0;
    if (tool && parent != kInvalidSceneObjectId)
        return "Open this tool from the root Create menu.";
    if ((tool || id.find("-player") != std::string::npos || id.rfind("create.vehicle-", 0) == 0 ||
         id == "create.pause-menu-example" || id == "create.capsule" || id == "create.cylinder" ||
         id == "create.planar-circle" || id == "create.planar-capsule") &&
        (!state.project || !state.project->IsLoaded()))
        return "Open a project first.";
    if (id == "create.third-person-player" || id == "create.first-person-player")
        return EditorPlayerInputBlocker(state.project->Settings().input);
    return {};
}

bool RequestEditorCreation(EditorPanelState &state, EditorRequests &requests, const std::string &id,
                           SceneObjectId parent) {
    const auto &all = EditorCreationActions();
    const auto found = std::find_if(all.begin(), all.end(), [&](const auto &a) { return a.id == id; });
    if (found == all.end() || !CreationBlocker(state, *found, parent).empty())
        return false;
    if (id == "open.landscape") {
        state.terrainCreateRequested = state.showTerrain = true;
        state.focusCommandWindow = "Terrain - sculpt / paint";
    } else if (id == "open.road" || id == "open.water") {
        state.showRoadSpline = id == "open.road";
        state.showLakeBrush = !state.showRoadSpline;
        state.showInspector = true;
        state.focusCommandWindow = "Inspector";
        state.session.active = EditorToolSession::Select;
    } else {
        requests.createKind = id.substr(7);
        requests.createPosition = state.cameraFocus;
        requests.createParent = parent;
    }
    return true;
}

bool OpenAssetTools(EditorPanelState &state, bool details) {
    if (state.mode != EditorMode::Edit || !state.project || !state.project->IsLoaded() || !state.assets ||
        (details && !state.assets->Find(state.browserSelection)))
        return false;
    state.showAssetBrowser = true;
    state.selectModelImportTools = !details;
    state.selectAssetDetails = details;
    state.focusCommandWindow = "Asset Browser";
    return true;
}

void DrawEditorCreationItems(EditorPanelState& state, EditorRequests& requests, SceneObjectId parent) {
    // Only one creation popup is active at a time; each opening starts unfiltered.
    static ImGuiTextFilter filter;
    if (ImGui::IsWindowAppearing()) { filter.Clear(); ImGui::SetKeyboardFocusHere(); }
    ImGui::SetNextItemWidth(300);
    if (ImGui::InputTextWithHint("##createSearch", "Find an object or capability...", filter.InputBuf, sizeof(filter.InputBuf))) filter.Build();
    ImGui::Separator();
    bool any = false;
    for (const auto &action : EditorCreationActions()) {
        if (parent != kInvalidSceneObjectId && action.id.rfind("open.", 0) == 0) continue;
        const std::string search = action.label + " " + action.description + " " + action.aliases;
        if (!filter.PassFilter(search.c_str())) continue;
        any = true;
        const auto reason = CreationBlocker(state, action, parent);
        const bool checked = (action.id == "open.road" && state.showRoadSpline) ||
                             (action.id == "open.water" && state.showLakeBrush);
        if (ImGui::MenuItem(action.label.c_str(), nullptr, checked, reason.empty()))
            RequestEditorCreation(state, requests, action.id, parent);
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("%s", reason.empty() ? action.description.c_str() : reason.c_str());
    }
    if (!any) ImGui::TextDisabled("No matching objects. Try a name such as light or player.");
}

void DrawHierarchyCreationPopup(EditorPanelState& state, EditorRequests& requests) {
    if (state.mode == EditorMode::Edit &&
        ImGui::BeginPopupContextWindow("Create object", ImGuiPopupFlags_MouseButtonRight |
                                                      ImGuiPopupFlags_NoOpenOverItems)) {
        ImGui::TextDisabled("Create object");
        ImGui::Separator();
        DrawEditorCreationItems(state, requests);
        if (ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
}

SceneObjectId CreateObjectOfKind(EditorDocument& doc, const std::string& kind, const glm::vec3& position,
                                 const std::string& meshAssetId, const SceneAnimationComponent* animation,
                                 SceneObjectId parent,const glm::vec2* spriteSize) {
    if (parent != kInvalidSceneObjectId && !doc.GetScene().Find(parent)) return kInvalidSceneObjectId;
    doc.BeginEdit();
    Scene& scene = doc.GetScene();
    SceneObject& o = scene.CreateObject(kind == "empty" ? "Empty" : kind == "box" ? "Box"
                                        : kind == "sphere" ? "Sphere" : kind == "dynamic-box" ? "Dynamic box"
                                        : kind == "dynamic-sphere" ? "Dynamic sphere" : kind == "mesh" ? "Mesh"
                                        : kind == "point-light" ? "Point light" : kind == "spot-light" ? "Spot light"
                                        : kind == "door" ? "Door" : kind == "gravity-region" ? "Gravity region"
                                        : kind == "render-camera" ? "Render camera" : kind == "audio-emitter" ? "Audio emitter" : kind == "audio-listener" ? "Audio listener" : "Object");
    o.parent = parent;
    o.transform.position = parent == kInvalidSceneObjectId ? position : glm::vec3(0.0f);
    if (kind == "box" || kind == "dynamic-box") {
        o.render = SceneRenderComponent{};
        o.render->shape = SceneShape::Box;
        o.body = SceneBodyComponent{};
        o.body->shape = SceneShape::Box;
        o.body->motion = kind == "box" ? SceneBodyMotion::Static : SceneBodyMotion::Dynamic;
        o.body->mass = 5.0f;

    } else if (kind == "sphere" || kind == "dynamic-sphere") {
        o.render = SceneRenderComponent{};
        o.render->shape = SceneShape::Sphere;
        o.body = SceneBodyComponent{};
        o.body->shape = SceneShape::Sphere;
        o.body->motion = kind == "sphere" ? SceneBodyMotion::Static : SceneBodyMotion::Dynamic;
        o.body->mass = 4.0f;

    } else if (kind == "mesh") {
        o.render = SceneRenderComponent{};
        o.render->shape = SceneShape::Mesh;
        o.render->meshAsset = meshAssetId;
        o.render->color = glm::vec3(1.0f);
    } else if(kind.rfind("planar-",0)==0) {
        o.name=kind=="planar-chain"?"2D terrain chain":"2D physical object";
        o.body=SceneBodyComponent{};o.body->shape=SceneShape::Planar;
        o.body->motion=(kind=="planar-box"||kind=="planar-chain"||kind=="planar-one-way")?SceneBodyMotion::Static:SceneBodyMotion::Dynamic;
        o.body->managed=false;
        o.body->planar=kind=="planar-circle"?PlanarCircle(.5):kind=="planar-capsule"?PlanarCapsule(.3,.4):
            kind=="planar-chain"?PlanarChain({{-2,0},{0,0},{2,1}}):kind=="planar-one-way"?PlanarChain({{-2,0},{2,0}},true):PlanarBox({.5,.5});
        if(kind!="planar-chain") {
            o.render=SceneRenderComponent{};o.render->shape=SceneShape::Sprite;
            o.render->color={.3f,.7f,.8f};
            if(kind=="planar-one-way"){o.name="2D one-way platform";o.render->sprite.size={4,.12f};o.render->sprite.pivot={.5f,0};}
            if(kind=="planar-circle"||kind=="planar-capsule")o.render->textureAsset=meshAssetId;
            if(kind=="planar-capsule")o.render->sprite.size={.6f,1.4f};
        }
    } else if(kind=="sprite") {
        o.name="Sprite";o.render=SceneRenderComponent{};
        o.render->shape=SceneShape::Sprite;o.render->textureAsset=meshAssetId;o.render->color=glm::vec3(1);
        if(spriteSize)o.render->sprite.size=*spriteSize;
    } else if (kind == "point-light" || kind == "spot-light") {
        o.light = SceneLightComponent{};
        o.light->kind = kind == "point-light" ? SceneLightKind::Point : SceneLightKind::Spot;
        o.light->color = glm::vec3(3.0f, 2.8f, 2.4f);
    } else if (kind == "basic-water") {
        o.name="Basic water";o.basicWater=BasicWaterSettings{};
    } else if (kind == "gravity-region") {
        o.gravity = SceneGravityComponent{};
        o.gravity->kind = SceneGravityKind::Uniform;
        o.gravity->regionShape = SceneRegionShape::Box;
        o.gravity->regionHalfExtents = glm::vec3(20.0f);
    } else if (kind == "render-camera") {
        o.renderCamera = SceneRenderCameraComponent{};
    } else if (kind == "audio-emitter") {
        o.audioEmitter=SceneAudioEmitterComponent{};
    } else if (kind == "audio-listener") {
        o.audioListener=SceneAudioListenerComponent{};
    }
    if(kind=="mesh"&&animation)o.animation=*animation;
    const SceneObjectId id = o.id;
    doc.CommitEdit();
    doc.Select(id);
    return id;
}

SceneObjectId CreateEditorSpriteFromImage(EditorDocument& doc,const AssetDatabase& assets,const std::string& image,
                                         glm::vec3 position,SceneObjectId parent,std::string& error) {
    const auto* record=assets.Find(image);TextureData pixels;
    if(!record||record->missing||record->type!=AssetType::Texture){error="Choose a tracked image asset";return 0;}
    if(!LoadTextureFromFile(record->path,pixels,error))return 0;
    const glm::vec2 size(float(pixels.width)/32,float(pixels.height)/32);
    const auto id=CreateObjectOfKind(doc,"sprite",position,image,nullptr,parent,&size);
    error=id?"":"Sprite parent no longer exists";return id;
}

// Matching visuals are ordinary project-owned assets, independent of the native
// collider. Reuse the image after its first import; never replace user artwork.
SceneObjectId CreateEditorPlanarPrimitive(EditorDocument& doc,const Project& project,AssetDatabase& assets,
    const std::string& kind,glm::vec3 position,SceneObjectId parent,std::string& error) {
    try {
        if(kind!="planar-circle"&&kind!="planar-capsule")throw std::runtime_error("Unknown rounded 2D primitive");
        if(!project.IsLoaded())throw std::runtime_error("Open a project before creating 2D image assets");
        if(parent&&!doc.GetScene().Find(parent))throw std::runtime_error("The chosen parent no longer exists");
        const auto root=std::filesystem::canonical(std::filesystem::u8path(project.AssetsDir()));
        if(root!=std::filesystem::canonical(std::filesystem::u8path(assets.AssetsDir())))throw std::runtime_error("Asset database belongs to another project");
        auto directory=root;
        for(const auto* part:{"Generated","Planar"}){directory/=part;
            if(std::filesystem::is_symlink(std::filesystem::symlink_status(directory)))throw std::runtime_error("Generated asset folders must not be symbolic links");
            std::filesystem::create_directories(directory);}
        const std::string file=kind=="planar-circle"?"circle.png":"capsule.png";
        const auto destination=directory/file;
        if(!std::filesystem::exists(destination))std::filesystem::copy_file(ResolveEngineDataPath("docs/judasjs/examples/2d/"+file),destination,std::filesystem::copy_options::none);
        AssetRecord image;
        const auto relative=destination.lexically_relative(std::filesystem::u8path(project.RootDir())).generic_u8string();
        if(const auto* existing=assets.FindByRelativePath(relative)) {
            if(existing->missing||existing->type!=AssetType::Texture)throw std::runtime_error("The generated sprite asset is missing or has the wrong type");
            image=*existing;
        } else if(!assets.Track(destination.u8string(),image,error))return 0;
        const auto id=CreateObjectOfKind(doc,kind,position,image.id,nullptr,parent);
        if(!id){error="Creation failed: parent no longer exists";return 0;}
        error.clear();return id;
    }catch(const std::exception& e){error=e.what();return 0;}
}
