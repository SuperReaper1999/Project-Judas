// Fixture setup for test_material_workflow.py. Draws are performed by the real applications.
#include "AssetDatabase.h"
#include "ModelCook.h"
#include "Project.h"
#include "Scene.h"
#include "SceneSerialization.h"
#include "../third_party/nlohmann/json.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>

namespace fs = std::filesystem;
using Json = nlohmann::json;

int main(int argc, char** argv) try {
    if (argc != 2) return 2;
    const auto root = fs::absolute(argv[1]);
    const auto assets = root / "Assets";
    std::string error;
    auto require = [&](bool ok, const std::string& what) {
        if (!ok) throw std::runtime_error(what + ": " + error);
    };
    Project project;
    require(Project::CreateNew(root.string(), "Bindings", project, error), "create project");
    project.Settings().startupScene = "Scenes/test.judas";
    require(project.Save(error), "save project");
    auto cook = [&](const std::string& name, ModelCookTask& task) {
        std::string recipe;
        require(CreateModelRecipe(root.string(), (root / (name + ".gltf")).string(),
                                  "Assets/" + name + ".judasmodel", recipe, error), "recipe");
        if (!CookModelRecipe(recipe, task)) throw std::runtime_error(task.error);
        require(PublishModelImport(task, error), "publish model");
    };
    ModelCookTask board, skin;
    cook("board", board);
    cook("skin", skin);
    const auto report = Json::parse(std::ifstream(skin.output + ".import-report.json"));
    require(report.at("materialKeys") == Json::array({"A", "B"}) && report.at("parts").size() == 3,
            "two keys, three parts");
    for (int i = 0; i < 3; ++i) {
        const auto& p = report.at("parts").at(i);
        require(p.at("partIndex") == i && p.at("sourceMaterialIndex") == (i == 1 ? 0 : 1) &&
                p.at("sourceMaterialKey") == (i == 1 ? "A" : "B"), "B/A/B mapping");
    }
    AssetDatabase db;
    db.Scan(root.string(), assets.string());
    auto track = [&](const fs::path& path) {
        AssetRecord record;
        require(db.Track(path.string(), record, error), "track " + path.string());
        return record.id;
    };
    auto texture = [&](const std::string& name) {
        fs::copy_file(root / name, assets / name);
        return track(assets / name);
    };
    auto save = [&](const MaterialDefinition& m, const std::string& name) {
        auto path = assets / (name + ".judasmat");
        require(SaveMaterial(path.string(), m, error), "save native material");
        return track(path);
    };
    auto derived = MaterialSettings(board.preview->materials.at(0));
    require(derived.flipV, "glTF orientation");
    derived.maps[0].asset = texture("labels.png");
    derived.maps[3].asset = texture("ao.png");
    if (fs::exists(root / "height.png")) {
        require(derived.relief == MaterialDefinition::Relief::Displacement &&
                derived.heightScale == .18f, "glTF displacement metadata");
        derived.maps[5].asset = texture("height.png");
        derived.relief = MaterialDefinition::Relief::Parallax;
        derived.heightScale = .045f;
    }
    const auto normal = save(derived, "derived");
    derived.flipV = false;
    const auto flipped = save(derived, "custom");
    MaterialDefinition paint;
    paint.model = MaterialModel::Unlit;
    paint.baseColor = {0, 1, 0, 1};
    const auto green = save(paint, "shared");
    paint.baseColor = {1, 1, 0, 1};
    const auto yellow = save(paint, "part");
    Scene scene;
    scene.Settings().linearRendering = true; // Imported defaults use the modern material path.
    scene.Settings().sunEnabled = false;
    scene.Settings().ambientColor = glm::vec3(1);
    auto add = [&](const AssetId& mesh, float x, float y) -> SceneObject& {
        auto& obj = scene.CreateObject("Fixture");
        obj.transform.position = {x, y, -6};
        obj.render.emplace();
        obj.render->shape = SceneShape::Mesh;
        obj.render->meshAsset = mesh;
        return obj;
    };
    for (int i = 0; i < 3; ++i) {
        float x = 2.4f * (i - 1);
        auto& prop = add(board.assetId, x, 1.75f);
        if (i) prop.render->sourceMaterials["Board"].asset = i == 1 ? normal : flipped;
        for (int pose = 0; pose < 2; ++pose) {
            auto& actor = add(skin.assetId, x, pose ? -2.5f : -.45f);
            if (pose) actor.animation.emplace().clip = "Lift";
            if (i) actor.render->sourceMaterials["B"].asset = green;
            if (i == 2) actor.render->partMaterials[skin.preview->primitives.at(2).part].asset = yellow;
        }
    }
    Scene reopened;
    require(SaveSceneToFile(scene, project.StartupScenePath(), error) &&
            LoadSceneFromFile(project.StartupScenePath(), reopened, error) &&
            ScenesEqual(scene, reopened), "save and reopen");
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
