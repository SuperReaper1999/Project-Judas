#pragma once
#include "AssetDatabase.h"
#include "EngineHost.h"
#include "JobSystem.h"
#include "Project.h"
#include "ResourceManager.h"
#include "RuntimeWorld.h"
#include "SceneSerialization.h"
#include "ScriptSystem.h"
#include "Simulation.h"
#include "WorldPersistence.h"
#include "editor/EditorContext.h"
#include "editor/EditorDocument.h"
#include "editor/EditorPanels.h"
#include "editor/LakeBrush.h"
#include "editor/TerrainRevision.h"
#include "fluid/GameWaterCoupling.h"
#include "fluid/GameWaterSurface.h"
#include "fluid/GameWaterRuntime.h"
#include "terrain/TerrainAsset.h"
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>

namespace fs=std::filesystem;
namespace WaterReview {
using Draft=LakeBrush::Draft;
inline void Check(bool ok,const std::string &message) {
    if(!ok) throw std::runtime_error(message);
}
struct Lab {
    fs::path root;
    std::string error;
    Project project;
    AssetDatabase assets;
    EngineHost host;
    EditorPanelState panels;
    EditorRequests requests;
    explicit Lab(fs::path p):root(std::move(p)){}
    void Load() {
        Check(project.Load((root/"WaterReview.judasproj").string(),error),error);
        assets.Scan(project.RootDir(),project.AssetsDir());
        Check(assets.Problems().empty(),"review asset catalog");
    }
    void Begin() {
        auto here=fs::path(__FILE__).parent_path().parent_path();
        Check(fs::create_directories(root),"choose a new review folder");
        fs::copy(here/"water_review"/"Assets",root/"Assets",fs::copy_options::recursive);
        fs::copy_file(here/"water_review"/"WaterReview.judasproj",root/"WaterReview.judasproj");
        fs::copy(here.parent_path()/"projects/terrain_coast_demo/Assets/fonts",root/"Assets/fonts",
                 fs::copy_options::recursive);
        fs::create_directories(root/"Scenes");
        Load();
    }
    void Base(EditorContext &ctx,const TerrainV2::Source &dry,const std::string &name) {
        auto &scene=ctx.document.GetScene();
        auto &settings=scene.Settings();
        settings.name=name;
        settings.sunDirection={-.4f,.80f,.44f};
        settings.ambientColor={.25f,.29f,.34f};
        settings.backgroundColor={.49f,.73f,.88f};
        auto &land=scene.CreateObject(name+" / edit water here");
        land.body.emplace();
        land.render.emplace();
        land.render->color={1,1,1};
        land.landscape.emplace();
        TerrainRevision::Products base;
        Check(TerrainRevision::Cook(dry,ctx,base,"dry-",error),error);
        TerrainRevision::Install(&land,base);
        auto &gravity=scene.CreateObject("Gravity").gravity.emplace();
        gravity.kind=SceneGravityKind::Uniform;
        gravity.regionRadius=10000;
    }
    void Planet(bool qualify);
    void Surf(bool qualify);
    void Wind(bool qualify);
    void River(bool qualify);
    void Beach();
    void StartBeach(EditorContext &ctx);
    void Breakwater(Scene &scene);
};
} // namespace WaterReview
