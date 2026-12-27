#include "EngineHost.h"
#include "Project.h"
#include "RuntimeWorld.h"
#include "ScreenshotWriter.h"
#include "editor/TerrainPlanetPreview.h"
#include "editor/TerrainV2Editor.h"
#include "editor/PlanetEarthworks.h"
#include "editor/LakeBrush.h"
#include "editor/TerrainV2Inspector.h"
#include "imgui.h"
#include "imgui_internal.h"
#include "terrain/TerrainPlanetBinding.h"
#include <chrono>
#include <filesystem>
#include <glm/gtc/matrix_transform.hpp>
#include <iostream>
#include <thread>

int main(int argc, char **argv) {
    unsigned checks = 0;
    try {
        auto check = [&](bool ok, const std::string &why) {
            ++checks;
            if (!ok)
                throw std::runtime_error(why);
        };
        namespace fs = std::filesystem;
        const auto root =
            argc > 1
                ? fs::path(argv[1])
                : fs::temp_directory_path() /
                      ("terrain-planet-editor-" +
                       std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        check(!fs::exists(root), "fresh editor project required");
        Project project;
        std::string error;
        check(Project::CreateNew(root.string(), "Planet editor workflow", project, error), error);
        EngineHost host;
        check(host.Init("Planetary terrain authoring", 256, 256, false, error), error);
        host.OpenProjectAssets(project.RootDir(), project.AssetsDir());
        auto *context = ImGui::CreateContext();
        auto &io = ImGui::GetIO();
        io.IniFilename = io.LogFilename = nullptr;
        io.DisplaySize = {1000, 1000};
        io.DeltaTime = 1.f / 60;
        io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
        unsigned char *pixels;
        int width, height;
        io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
        PlanetSettings planet;
        planet.radius = 1000;
        planet.collisionSpacing = 1;
        TerrainV2::Source known;
        check(TerrainV2::CreatePlanetPatch(planet, {1. / 16, 1, 1. / 16}, 128, known, error),
              error);
        const auto chart = *known.chart;
        EditorDocument document;
        document.NewScene();
        document.GetScene().Settings().worldOrigin = chart.ModelOrigin();
        document.GetScene().CreateObject("Planet").planet = planet;
        document.Select(1);
        EditorPanelState state;
        state.project = &project;
        state.assets = &host.Assets();
        state.resources = &host.Resources();
        state.importJobs = &host.Jobs();
        state.showTerrain = true;
        EditorRequests requests;
        TerrainV2Editor tools;
        auto frame = [&] {
            ImGui::NewFrame();
            ImGui::SetNextWindowPos({0, 0}, ImGuiCond_Always);
            ImGui::SetNextWindowSize({800, 950}, ImGuiCond_Always);
            tools.Panel(document, state, requests);
            ImGui::Render();
            tools.Prepare(host.GetRenderer(), state);
        };
        auto click = [&](const char *label) {
            auto *window = ImGui::FindWindowByName("Terrain - sculpt / paint");
            for (const auto &popup : context->OpenPopupStack)
                if (popup.Window && popup.Window->Active)
                    window = popup.Window;
            ImGui::ActivateItemByID(window->GetID(label));
            frame();
        };
        auto combo = [&](const char *label, const char *item, int index) {
            click(label);
            auto *popup = context->OpenPopupStack.back().Window;
            ImGui::ActivateItemByID(ImHashStr(item, 0, popup->GetID(index)));
            frame();
        };
        auto wait = [&] {
            for (unsigned i = 0; i < 10000; ++i) {
                frame();
                if (!tools.Busy())
                    return;
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            throw std::runtime_error("planet creation/edit preparation timeout");
        };
        frame();
        frame();
        click("New landscape");
        frame();
        combo("Landscape type", "Planetary patch", 1);
        click("Create landscape");
        wait();
        const auto id = document.Selected();
        const auto *owner = document.GetScene().Find(id);
        check(id != 1 && owner && owner->landscape && owner->landscape->planet == 1,
              "normal project UI creates a geographic native owner: " + state.status);
        check(tools.Loaded() && tools.Preview() && tools.Sources().size() == 1,
              "new planetary source opens directly in the existing terrain tools");
        check(TerrainV2::ValidatePlanetTerrains(document.GetScene(), state.assets, error), error);
        const auto pose = owner->transform;
        const auto point = [&](glm::dvec3 p) {
            return pose.position + pose.rotation * glm::vec3(chart.LocalPoint(p));
        };
        const auto a = point({0, 8, 0}), b = point({0, -8, 0});
        combo("Tool", "Excavate", 5);
        check(tools.Stroke(document.GetScene(), id, a, glm::normalize(b - a), true, true, false,
                               true, error),
              "actual planetary viewport excavation: " + error);
        wait();
        tools.Stroke(document.GetScene(), id, a, glm::normalize(b - a), false, false, false,
                         true, error);
        check(!tools.Guard(state), "unpublished source changes cannot silently enter Play");
        click("Save and update playable terrain");
        wait();
        check(tools.Guard(state), "normal publish action releases the existing Play guard");
        auto inspector = [&] {
            ImGui::NewFrame();
            ImGui::SetNextWindowSize({700, 900}, ImGuiCond_Always);
            ImGui::Begin("Landscape card");
            TerrainV2ComponentEditor().draw(document, *document.GetScene().Find(id), state);
            ImGui::End();
            ImGui::Render();
        };
        inspector();
        inspector();
        auto *card = ImGui::FindWindowByName("Landscape card");
        ImGui::ActivateItemByID(card->GetID("Live terrain navigation"));
        inspector();
        check(document.GetScene().Find(id)->navigationSurface.has_value(),
              "Inspector enables source-owned navigation on projected terrain");
        check(document.SaveAs((root / "Scenes/main.judas").string(), error), error);
        EditorContext ctx{document, project, state, requests, host, host.Assets()};
        {
            EditorDocument site;
            site.NewScene();
            auto& scene=site.GetScene();
            scene.Settings().worldOrigin={0,1000,0};
            auto& globe=scene.CreateObject("Rotated corner");
            globe.planet=planet;
            const auto corner=glm::normalize(glm::dvec3(1));
            globe.planet->rotation=glm::dquat(corner,glm::dvec3(0,1,0));
            const auto parent=globe.id;
            EditorContext control{site,project,state,requests,host,host.Assets()};
            LakeBrush::Draft pond;
            pond.terrain=parent;
            pond.points={{-9,-9},{9,-9},{9,9},{-9,9}};
            pond.mode=LakeBrush::Draft::Mode::Advanced;
            check(!LakeBrush::Apply(pond,control,error) && globe.planet->patches.empty() &&
                  error.find("Project Settings")!=std::string::npos,
                  "a new project must explicitly opt in before creating planetary fluid");
            project.Settings().advancedFluidDynamics=true;
            const bool refused=!LakeBrush::Apply(pond,control,error);
            check(refused && globe.planet->patches.empty() && error.find("cube face")!=std::string::npos,
                  "Advanced water needs an interior patch, Basic keeps the cube corner: "+error);
            project.Settings().advancedFluidDynamics=false;
            pond.mode=LakeBrush::Draft::Mode::Basic;
            pond.points[0].x=-35;
            check(!LakeBrush::Apply(pond,control,error) && globe.planet->patches.empty(),
                  "oversize site refused before publication");
            pond.points[0].x=-9;
            error.clear();
            check(LakeBrush::Apply(pond,control,error),error);
            const auto wet=EncodePlanetSettings(*scene.Find(parent)->planet);
            const PlanetSurface flooded(*scene.Find(parent)->planet);
            for(int f=0;f<3;++f){
                auto ray=corner;
                ray[f]+=.001;
                check(flooded.HeightAt(ray)<-2.5,"pond bed crosses each cube face");
            }
            LakeBrush::Draft loaded;
            check(LakeBrush::Load(loaded,control,error,pond.water),error);
            loaded.depth=1;
            loaded.points={{-6,-6},{6,-6},{6,6},{-6,6}};
            check(LakeBrush::Apply(loaded,control,error),error);
            const PlanetSurface shallow(*scene.Find(parent)->planet);
            check(shallow.settings.patches.size()==1 && std::abs(shallow.HeightAt(corner)+1)<.01,
                  "editing replaces the original bed instead of stacking");
            check(!PlanetStamp::Apply(control,parent,corner,12,1,error),"protect editable water ownership");
            site.Undo();
            check(EncodePlanetSettings(*site.GetScene().Find(parent)->planet)==wet,
                  "undo restores prior planetary bed exactly");
        }
        const auto originalAsset = document.GetScene().Find(id)->landscape->asset;
        const auto axis = glm::normalize(chart.ModelOrigin());
        check(!PlanetStamp::Apply(ctx,1,axis,12,2,error,std::vector<glm::dvec3>(129,axis)) &&
              !document.IsDirty() && document.GetScene().Find(1)->planet->patches.empty(),
              "overlong drag rejected before cooking");
        check(!PlanetStamp::Apply(ctx,1,axis,12,1,error,{axis},4) && !document.IsDirty(),
              "invalid paint layer rejected before cooking");
        const std::vector<glm::dvec3> trace{{0,1,0},glm::normalize(glm::dvec3(.006,1,0)),{0,1,0}};
        PlanetStamp::Stroke sweep{trace,1000,12};
        PlanetHeightPatch raster;
        raster.direction = trace.front();
        check(sweep.Raster(raster,-2) && sweep.Weight(trace.front())==1 &&
              raster.heights[raster.heights.size()/2]>=-2 && raster.heights[raster.heights.size()/2]<-1.98 &&
              sweep.Weight(glm::normalize(glm::dvec3(.04,1,0)))==0,
              "retracing hollow applies once, and distant samples remain dry");
        {
            PlanetSettings hill;
            hill.radius = 1000;
            auto corner = glm::normalize(glm::dvec3(1));
            hill.patches.push_back({corner,12,2,{2,2,2,2}});
            PlanetSurface initial(hill);
            const std::vector<glm::dvec3> dab{corner};
            PlanetHeightPatch softened;
            softened.direction = corner;
            check(PlanetStamp::Stroke{dab,1000,12}.Raster(softened,1,&initial),
                  "smooth corner samples one immutable radial field");
            hill.patches.push_back(softened);
            PlanetSurface result(hill);
            for(int face=0;face<3;++face) {
                auto ray=corner;
                ray[face]+=.001;
                ray=glm::normalize(ray);
                check(result.HeightAt(ray)>0 && result.HeightAt(ray)<initial.HeightAt(ray),
                      "smoothing reduces peak on each side of cube corner");
            }
            check(result.HeightAt(-corner)==initial.HeightAt(-corner),"opposite hemisphere unchanged");
        }
        std::map<SceneObjectId,TerrainV2::Source> lonely;
        auto &single = lonely[1];
        single = TerrainV2::Create(33,33,.5f);
        single.chart = chart;
        single.chart->tile = PlanetSurface::Locate(trace.front(),7);
        check(!PlanetStamp::Paint(lonely,sweep,1,error) && !document.IsDirty(),
              "missing neighbour under brush refuses partial paint");
        error.clear();
        PlanetSettings globe;
        globe.radius=1000;
        const PlanetPaintStroke stripe{1,12,trace};
        single.layerTextures[0]="textured";
        check(!PlanetStamp::PaintGlobe(lonely,globe,stripe,error) && globe.paint.empty(),
              "refuse inconsistent texture slots without changing globe");
        single.layerTextures[0].clear();
        single.weights.front()={0,1,0,0};
        check(!PlanetStamp::PaintGlobe(lonely,globe,stripe,error) && globe.paint.empty(),
              "refuse pre-existing edge mismatch");
        single.weights.front()={1,0,0,0};
        {
            auto textured=lonely;
            auto first=globe;
            first.paintTextures[0]=textured.at(1).layerTextures[0]="8a220000000000000000000000000007";
            check(PlanetStamp::PaintGlobe(textured,first,stripe,error,nullptr,true) &&
                  first.geography && PlanetGeography::Painted(first) &&
                  first.paintTextures==textured.at(1).layerTextures && !first.paintTextures[0].empty(),
                  "first regional paint adopts an already textured native palette");
        }
        check(PlanetStamp::PaintGlobe(lonely,globe,stripe,error) && globe.paint.size()==1 &&
              !lonely.empty(),"paint through an exposed terrain edge");
        check(PlanetStamp::PaintGlobe(lonely,globe,{2,12,trace},error) && globe.paint.size()==2,
              "paint over a previously aligned exposed edge");
        const std::string material="8a220000000000000000000000000007", clear;
        check(PlanetStamp::PaintGlobe(lonely,globe,stripe,error,&material) &&
              globe.paintTextures[1]==material && lonely.at(1).layerTextures==globe.paintTextures,
              "texture assignment reaches globe and terrain together");
        check(PlanetStamp::PaintGlobe(lonely,globe,stripe,error,&clear) &&
              globe.paintTextures[1].empty() && lonely.at(1).layerTextures==globe.paintTextures,
              "clear texture without dropping layer weights");
        check(!PlanetStamp::Apply(ctx, 1, axis, 12, 400, error) && !document.IsDirty(),
              "over-budget stamp leaves document clean");
        check(!PlanetStamp::Apply(ctx, 1, axis, 12, -2, error) &&
                  error.find("volume edits") != std::string::npos &&
                  document.GetScene().Find(id)->landscape->asset == originalAsset &&
                  document.GetScene().Find(1)->planet->patches.empty() && !document.IsDirty(),
              "refuse to recook through a cave without changing its planet or revision");
        error.clear();
        RuntimeWorld world;

        check(world.Build(document.GetScene(), &host.Resources(), error), error);
        check(world.LiveTerrain().Status(id)->navigation,
              "Inspector-authored coverage builds actual projected navigation");
        auto hit = world.Physics().Raycast(a, glm::normalize(b - a), 16);
        check(hit.hit && world.EntityIdOfBody(hit.body) == id &&
                  chart.ChartPoint(glm::inverse(pose.rotation) * (hit.point - pose.position)).y <
                      -.5,
              "ordinary Play uses actual excavated collision rather than the base planet");
        world.Destroy();
        auto &renderer = host.GetRenderer();
        TerrainPlanetPreview preview;
        const auto view =
            glm::lookAt(point({0, 30, 0}), point({0, 0, 0}), pose.rotation * glm::vec3(0, 0, -1));
        const auto projection = glm::ortho(-8.f, 8.f, -8.f, 8.f, 1.f, 60.f);
        auto draw = [&](bool native) {
            auto scene = document.GetScene();
            renderer.BeginFrame(256, 256);
            renderer.SetCamera(view, projection);
            renderer.SetLighting(pose.rotation * glm::normalize(glm::vec3(.2f, 1, .3f)), {1, 1, 1},
                                 {.25f, .25f, .25f});
            if (native)
                tools.Draw(renderer, scene, host.Resources());
            error.clear();
            preview.Draw(renderer, scene, host.Resources(), error);
            check(error.empty(), error);
            renderer.EndMeshBatch();
            float depth = 0;
            glReadPixels(128, 128, 1, 1, GL_DEPTH_COMPONENT, GL_FLOAT, &depth);
            if (native) {
                std::vector<unsigned char> rgb;
                renderer.CaptureFrame(256, 256, rgb);
                check(WriteRgbPng((root / "native-pit-editor.png").string(), 256, 256, rgb),
                      "capture actual editor-preview composition");
            }
            renderer.EndFrame();
            return depth;
        };
        check(draw(false) == 1, "scene view removes base render over the actual native footprint");
        check(draw(true) > 0 && draw(true) < 1, "scene view shows the native excavation floor");
        check(glGetError() == GL_NO_ERROR, "native creation and editor rendering leave GL clean");
        preview.Clear();
        tools.Shutdown(renderer, state.importJobs);
        ImGui::DestroyContext(context);
        host.Shutdown();
        std::cout << "SUMMARY " << checks << " checks 0 failures\n";
        return 0;
    } catch (const std::exception &exception) {
        std::cerr << "FAIL " << exception.what() << " after " << checks << " checks\n";
        return 1;
    }
}
