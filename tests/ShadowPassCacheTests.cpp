#include "EngineHost.h"
#include "AssetCook.h"
#include "fixtures/M93AssetFixtures.h"
#include <fstream>
#include "RuntimeWorld.h"
#include "NetworkSession.h"
#include "ScreenshotWriter.h"
#include "WorldPresentation.h"
#include "WorldGraphicsState.h"
#include "ShadowTransforms.h"
#include "render/ShadowPassCache.h"
#include "render/StaticVisibility.h"
#include "lighting/ShadowSystem.h"
#include "terrain/TerrainBrush.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <glm/gtc/matrix_transform.hpp>
#include <limits>
#include <string>

namespace {
unsigned checks = 0, failures = 0;
void Check(bool okay, const char *label) {
    ++checks;
    failures += !okay;
    std::printf("%s %s\n", okay ? "PASS" : "FAIL", label);
    std::fflush(stdout);
}
void Reuse(bool enabled) {
#ifdef _WIN32
    _putenv_s("JUDAS_SHADOW_REUSE", enabled ? "1" : "0");
#else
    setenv("JUDAS_SHADOW_REUSE", enabled ? "1" : "0", 1);
#endif
}
void Hierarchy(bool enabled) {
#ifdef _WIN32
    _putenv_s("JUDAS_STATIC_VISIBILITY", enabled ? "1" : "0");
#else
    setenv("JUDAS_STATIC_VISIBILITY", enabled ? "1" : "0", 1);
#endif
}

void VisibilityQueries() {
    constexpr unsigned size = 1027;
    JudasRender::StaticVisibility index(size, 2, 3);
    std::vector<VisualBounds> bounds(size);
    for (unsigned i = 0; i < size; ++i) {
        // Deliberately interleave distant clusters and cross 64-bit page boundaries.
        const glm::vec3 p(float((i * 37) % 61) - 30, float(i % 3) - 1, float((i * 23) % 41) - 20);
        if (i % 99 != 0) bounds[i] = {p - glm::vec3(.5f), p + glm::vec3(.5f)};
        index.Add(i, bounds[i], {{p}, i % 8, true, {}});
    }
    const auto* sample = index.Indexed(127);
    Check(!index.Indexed(0) && sample && sample->layer == 7 &&
          sample->pose.position == (bounds[127].min + bounds[127].max) * .5f,
          "only proven leaves supply the original pose and layer");
    index.SetEntityVisible(127, false);
    Check(!index.Indexed(127)->entityVisible && index.Indexed(128)->entityVisible,
          "entity visibility changes on one leaf without removing either bound");
    index.Exclude(127);
    Check(!index.Indexed(127), "moving an indexed owner retires its presentation with its bounds");
    bounds[127] = {};
    const auto matches = [&](const std::vector<Frustum>& views) {
        std::vector<std::size_t> actual, expected;
        for (unsigned i = 0; i < size; ++i)
            if (std::any_of(views.begin(), views.end(), [&](const Frustum& f) { return f.IsVisible(bounds[i]); }))
                expected.push_back(i);
        StaticTraversalStats work;
        JudasRender::StaticVisibility::ForEach(&index, size, views.data(), views.size(), work,
                                               [&](std::size_t i) { actual.push_back(i); });
        return actual == expected && work.inputs == size && work.visited == expected.size() &&
               work.branchesRejected && work.leafTests < size / 2;
    };
    const auto camera = glm::perspective(glm::radians(52.f), 1.5f, .1f, 12.f);
    Check(matches({Frustum(camera)}), "hierarchy prunes branches and preserves the exact ordered camera set");
    Check(matches({Frustum(camera), Frustum(glm::ortho(-4.f, 3.f, -5.f, 8.f, -5.f, 5.f)),
                   Frustum(camera * glm::translate(glm::mat4(1), glm::vec3(-13, 0, 2)))}),
          "overlapping frusta visit unknown and selected owners once in authored order");
    Check(index.Matches(size, 2, 3) && !index.Matches(size, 3, 3) &&
          !index.Matches(size, 2, 4) && !index.Matches(size - 1, 2, 3),
          "origin, resource and size changes invalidate cached bounds");
}
void Pure() {
    VisibilityQueries();
    using namespace JudasRender;
    const auto stable=ComputeStableDirectionalShadowMatrix({0,0,0},{0,1,0},16,48,1024);
    const auto subtexel=ComputeStableDirectionalShadowMatrix({.001f,.001f,.001f},{0,1,0},16,48,1024);
    const auto travelled=ComputeStableDirectionalShadowMatrix({1,0,0},{0,1,0},16,48,1024);
    Check(stable==subtexel,"sub-texel camera motion preserves an identical directional chart");
    Check(stable!=travelled,"meaningful camera travel advances the stabilized directional chart");
    ShadowPassCache allocation;
    auto group=[](std::initializer_list<unsigned> ids){std::vector<DynamicLight> result;for(auto id:ids){DynamicLight light;light.identity=id;light.shadowMapIndex=kLocalShadowBase;result.push_back(light);}return result;};
    auto first=group({1,2}),other=group({3,4});allocation.AssignLocalSlots(first);allocation.AssignLocalSlots(other);
    Check(first[0].shadowMapIndex==6&&first[1].shadowMapIndex==12&&other[0].shadowMapIndex==18&&other[1].shadowMapIndex==24,"distinct views retain independent local-source allocations within the shared pool");
    auto again=group({1,2});allocation.AssignLocalSlots(again);
    Check(again[0].shadowMapIndex==first[0].shadowMapIndex&&again[1].shadowMapIndex==first[1].shadowMapIndex,"returning camera retains its unchanged depth slots after another view");
    auto fill=group({5,6,7,8});allocation.AssignLocalSlots(fill);auto replacement=group({9});allocation.AssignLocalSlots(replacement);
    Check(replacement[0].shadowMapIndex==18,"pool pressure evicts the least-recent inactive source, not a current-view source");
    ShadowPassCache cache;
    ShadowPassKey key;
    key.slot = 1;
    key.source = 29;
    Check(!cache.Matches(key), "fresh render-sample cache has no completed shadow content");
    Check(cache.Remember(key) && cache.Matches(key),
          "completed exact chart/source/options can reuse the same physical slot");
    auto changed = key;
    changed.source++;
    Check(!cache.Matches(changed), "a different shadow source cannot inherit another light's slot");
    changed = key;
    changed.slot = 2;
    Check(!cache.Matches(changed) && cache.Remember(changed) && cache.Matches(key),
          "physical slots have independent latest-content keys");
    changed = key;
    changed.lightViewProjection[0][0] = std::nextafter(1.f, 2.f);
    Check(!cache.Matches(changed), "one-ULP light projection change invalidates exact chart reuse");
    changed = key;

    changed = key;
    changed.source = 55;
    cache.Remember(changed);
    Check(cache.Matches(changed) && !cache.Matches(key),
          "overwriting a physical slot retires its older chart key");
    key.viewDependentLod = true;
    key.viewport = {0, 0, 640, 360};
    cache.Remember(key);
    Check(cache.Matches(key), "view-dependent LOD permits reuse with an exactly identical colour view");
    changed = key;
    changed.cameraView[3][0] = .00001f;
    Check(!cache.Matches(changed),
          "different colour-eye position invalidates view-dependent caster LOD");
    changed = key;
    changed.cameraProjection[1][1] = std::nextafter(1.f, 2.f);
    Check(!cache.Matches(changed), "different colour projection invalidates view-dependent caster LOD");
    changed = key;
    changed.viewport.z++;
    Check(!cache.Matches(changed), "viewport resolution invalidates screen-error caster LOD");
    changed = key;
    changed.viewport.x++;
    Check(!cache.Matches(changed), "viewport origin is part of the exact view-dependent key");
    changed = key;
    changed.viewDependentLod = false;
    Check(!cache.Matches(changed), "LOD-policy changes cannot inherit a differently qualified chart");
    key.viewDependentLod = false;
    cache.Remember(key);
    changed = key;
    changed.cameraView[3][0] = 100;
    changed.cameraProjection[1][1] = 2;
    changed.viewport = {5, 8, 320, 240};
    Check(cache.Matches(changed),
          "view-independent caster geometry can share an identical spotlight chart across eyes");
    changed = key;
    changed.lightViewProjection[1][0] = -0.f;
    Check(!cache.Matches(changed),
          "exact matching conservatively distinguishes signed-zero chart bits");
    changed = key;
    changed.slot = -1;
    Check(!cache.Matches(changed) && !cache.Remember(changed),
          "invalid negative slots cannot index or publish cache storage");
    changed.slot = kShadowMapCount;
    Check(!cache.Remember(changed), "out-of-range slots cannot alias the final physical shadow layer");
    changed = key;
    changed.lightViewProjection[0][0] = std::numeric_limits<float>::quiet_NaN();
    Check(!cache.Matches(changed) && !cache.Remember(changed) && cache.Matches(key),
          "non-finite light charts cannot overwrite valid completed content");
    changed = key;
    changed.viewDependentLod = true;
    changed.viewport = {0, 0, 0, 360};
    Check(!cache.Remember(changed), "view-dependent reuse requires a nonempty actual viewport");
    changed.viewport = {0, 0, 640, 360};
    changed.cameraProjection[0][0] = std::numeric_limits<float>::infinity();
    Check(!cache.Remember(changed), "non-finite colour projections cannot qualify LOD-dependent reuse");
    cache.Clear();
    Check(!cache.Matches(key), "explicit clear retires every physical slot");
    cache.BeginCasterSnapshot();
    const auto token=cache.CasterToken("caster A");
    Check(token && cache.CasterToken("caster A")==token && cache.CasterToken("caster B")!=token,
          "compact caster tokens still compare exact content");
    Check(!cache.CasterToken(std::string(8*1024*1024+1,'a')),
          "an oversized caster fails closed to a redraw");
    cache.BeginCasterSnapshot();
    cache.BeginCasterSnapshot();
    Check(cache.CasterToken(std::string(8*1024*1024,'z')) && cache.CasterToken("caster A")==0,
          "old caster bytes can be reclaimed without exceeding the live budget");
    cache.BeginCasterSnapshot();
    cache.BeginCasterSnapshot();
    Check(cache.CasterToken("caster A")!=token,"retired token numbers never alias old chart keys");
    ShadowPassCache nextFrame;
    Check(!nextFrame.Matches(key), "a new render sample cannot inherit last frame's moving casters");
}


// A visible emitter is not the same thing as illumination of a receiving surface.
// Compare against an independent no-enclosure reference, not a golden image.
void EmitterContracts(const std::filesystem::path& output) {
    EngineHost host;
    std::string error;
    if (!host.Init("Point-emitter lighting contracts", 320, 240, false, error)) {
        Check(false, error.c_str());
        return;
    }
    auto& renderer = host.GetRenderer();
    Check(renderer.ShadowBudget() == 8,
          "default shadow capacity covers the Workshop's eight concurrent sources");
    renderer.SetShadowBudget(1);
    Scene scene;
    scene.Settings().sunEnabled = false;
    auto& floor = scene.CreateObject("Receiving floor");
    floor.render = SceneRenderComponent{};
    floor.render->halfExtents = {5, .15f, 5};
    floor.transform.position = {0, -.15f, 0};
    auto& bulb = scene.CreateObject("Point source inside a rendered bulb");
    bulb.render = SceneRenderComponent{};
    bulb.render->shape = SceneShape::Sphere;
    bulb.render->radius = .23f;
    bulb.transform.position = {0, 3.7f, 0};
    bulb.light = SceneLightComponent{};
    bulb.light->castsShadow = true;
    bulb.light->intensity = 65;
    bulb.light->range = 13;
    const auto bulbId = bulb.id;
    MaterialDefinition material;
    material.model = MaterialModel::PBR;
    material.roughness = .65f;
    MaterialBinding surface, emission, glass;
    surface.handle = renderer.CreateMaterial(material);
    material.emissive = {2, 1.2f, .35f};
    emission.handle = renderer.CreateMaterial(material);
    material.alpha = MaterialAlpha::Blend;
    material.baseColor.a = .8f;
    glass.handle = renderer.CreateMaterial(material);
    const auto view = glm::lookAt(glm::vec3(0, 3, 8), glm::vec3(0), glm::vec3(0, 1, 0));
    const auto projection = glm::perspective(glm::radians(60.f), 320.f / 240, .1f, 50.f);
    auto frame = [&](bool enclosure, bool enabled, bool singleSided, bool transparent) {
        scene.Find(bulbId)->light->enabled = enabled;
        renderer.ResetStats();
        renderer.SetSceneAppearance(true, 1, {}, 1, {1, 0, 0, 0}, false);
        renderer.BeginFrame(320, 240);
        renderer.SetCamera(view, projection);
        renderer.SetLighting({0, 1, 0}, {0, 0, 0}, {.015f, .02f, .035f});
        auto draw = [&]() {
            renderer.SetMaterialBindings({surface});
            renderer.DrawBox({0, -.15f, 0}, {1, 0, 0, 0}, {5, .15f, 5}, {.65f, .65f, .65f});
            if (enclosure) {
                renderer.SetMaterialBindings(singleSided ? std::vector<MaterialBinding>{transparent ? glass : emission}
                                                        : std::vector<MaterialBinding>{});
                renderer.DrawSphere({0, 3.7f, 0}, .23f, {1, .75f, .35f});
            }
        };
        auto casters = JudasLighting::AuthoredShadowScene(scene, host.Resources());
        casters.volatileContent = true; // Each independent control must actually redraw.
        JudasLighting::PrepareShadows(renderer, scene.Settings(), BuildAuthoredLights(scene), casters, draw);
        draw();
        renderer.EndFrame();
        std::vector<unsigned char> image;
        renderer.CaptureFrame(320, 240, image);
        return image;
    };
    std::filesystem::create_directories(output);
    double means[5]{};
    for (int mode = 0; mode < 5; ++mode) {
        const auto image = frame(mode != 1, mode != 2, mode != 3, mode == 4);
        Check(image.size() == 320 * 240 * 3, "point-emitter control captures the actual framebuffer");
        if (image.empty()) return;
        double energy = 0;
        for (auto channel : image) energy += channel;
        means[mode] = energy / image.size();
        std::printf("EMITTER mode=%d mean=%f\n", mode, means[mode]);
        WriteRgbPng((output / ("emitter-" + std::to_string(mode) + ".png")).string(), 320, 240, image);
    }
    Check(means[1] > means[2] + 20,
          "independent unobstructed point light visibly illuminates the receiving floor");
    Check(means[0] > means[2] + 20 && std::abs(means[0] - means[1]) < 2,
          "outward-facing PBR bulb does not shadow its own point source");
    Check(means[3] < means[1] - 20,
          "double-sided opaque enclosure remains an independent blocking negative control");
    Check(means[4] > means[2] + 20,
          "transmissive bulb material preserves emitted floor illumination");

    renderer.SetShadowBudget(8);
    auto& second = scene.CreateObject("Independent neighbouring source");
    second.transform.position = {-3, 3.7f, -2};
    second.light = SceneLightComponent{};
    second.light->castsShadow = true;
    second.light->color = {35, 25, 15};
    second.light->range = 13;
    const auto both = frame(true, true, true, false);
    const auto remaining = frame(true, false, true, false);
    unsigned brighter = 0, darker = 0;
    for (std::size_t i = 0; i < both.size(); ++i) {
        brighter += int(remaining[i]) > int(both[i]) + 1;
        darker += int(both[i]) > int(remaining[i]) + 1;
    }
    Check(brighter == 0 && darker > 100,
          "destroying a bulb removes light without brightening unrelated surfaces after list compaction");
    Check(renderer.Stats().shadowPasses == 6 && renderer.Stats().dynamicLights == 1,
          "the other point source retains illumination and its six correct shadow faces after destruction");
    WriteRgbPng((output / "two-sources.png").string(), 320, 240, both);
    WriteRgbPng((output / "one-source.png").string(), 320, 240, remaining);
    Check(glGetError() == GL_NO_ERROR, "emitter and multi-light shutoff controls complete without graphics errors");
    renderer.DestroyMaterial(glass.handle);
    renderer.DestroyMaterial(emission.handle);
    renderer.DestroyMaterial(surface.handle);
}

void WriteCube(const std::filesystem::path& path, float halfWidth = 1) {
    std::ofstream obj(path);
    for (int z : {-1, 1}) {
        obj << "v " << -halfWidth << " -1 " << z << "\nv " << halfWidth << " -1 " << z
            << "\nv " << halfWidth << " 1 " << z << "\nv " << -halfWidth << " 1 " << z << '\n';
    }
    obj << "f 1 4 3 2\nf 5 6 7 8\nf 1 2 6 5\nf 4 8 7 3\nf 1 5 8 4\nf 2 3 7 6\n";
}

// Exercise the editor viewport's authored path without rebuilding the scene
// between edits. The receiving floor is itself a non-casting mesh.
void AuthoredMeshSwitch(const std::filesystem::path& output) {
    const auto root = std::filesystem::absolute(output);
    std::filesystem::create_directories(root / "Assets");
    const auto obj = root / "cube.obj";
    WriteCube(obj);
    EngineHost host;
    std::string error;
    if (!host.Init("Authored mesh shadow switch", 320, 240, false, error)) {
        Check(false, error.c_str());
        return;
    }
    host.OpenProjectAssets(root.string(), (root / "Assets").string());
    auto& assets = host.Resources();
    assets.SetBlockingMode(true);
    AssetRecord mesh, proxy;
    auto load = [&](const char* name, AssetRecord& record) {
        const auto path = root / "Assets" / name;
        if (!CookAssetFile(obj.string(), path.string(), {}, error)) return false;
        if (const auto* existing = host.Assets().FindByRelativePath(std::string("Assets/") + name))
            record = *existing;
        else if (!host.Assets().Track(path.string(), record, error))
            return false;
        return assets.GetMesh(record.id, error).IsValid();
    };
    if (!load("visual.judasmesh", mesh) || !load("proxy.judasmesh", proxy)) {
        Check(false, error.c_str());
        return;
    }
    Scene scene;
    scene.Settings().sunEnabled = false;
    auto& floor = scene.CreateObject("Non-casting receiver");
    floor.transform.position = {0, -.1f, 0};
    floor.transform.scale = {5, .1f, 5};
    auto& receiver = floor.render.emplace();
    receiver.shape = SceneShape::Mesh;
    receiver.meshAsset = mesh.id;
    receiver.castShadows = false;
    auto& cube = scene.CreateObject("Switchable caster");
    const auto id = cube.id;
    cube.transform.position = {0, 1, 0};
    cube.transform.scale = {.65f, 1, .65f};
    cube.render.emplace();
    cube.render->shape = SceneShape::Mesh;
    cube.render->meshAsset = mesh.id;
    cube.render->shadowMeshAsset = proxy.id;
    auto& lamp = scene.CreateObject("Spotlight");
    lamp.transform.position = {-4, 6, 1};
    lamp.transform.rotation = glm::quat_cast(glm::inverse(
        glm::lookAt(lamp.transform.position, glm::vec3(0), glm::vec3(0, 1, 0))));
    lamp.light.emplace();
    lamp.light->kind = SceneLightKind::Spot;
    lamp.light->range = 30;
    lamp.light->color = {30, 30, 30};
    lamp.light->innerConeDegrees = 25;
    lamp.light->outerConeDegrees = 42;
    lamp.light->castsShadow = true;
    auto& renderer = host.GetRenderer();
    Reuse(true);
    float cameraX = 0;
    auto frame = [&](bool cast, const char* name) {
        scene.Find(id)->render->castShadows = cast;
        renderer.ResetStats();
        renderer.BeginFrame(320, 240);
        renderer.SetCamera(glm::lookAt(glm::vec3(cameraX, 5, 8), glm::vec3(0), glm::vec3(0, 1, 0)),
                           glm::perspective(glm::radians(60.f), 320.f / 240, .1f, 50.f));
        renderer.SetLighting({0, 1, 0}, {}, {.05f, .05f, .05f});
        auto draw = [&] { DrawAuthoredScene(renderer, scene, assets, false); };
        auto snapshot = JudasLighting::AuthoredShadowScene(scene, assets);
        Check(snapshot.casters.size() == (cast ? 1u : 0u), "authored snapshot includes only enabled casters");
        JudasLighting::PrepareShadows(renderer, scene.Settings(), BuildAuthoredLights(scene), snapshot, draw);
        draw();
        renderer.EndFrame();
        std::vector<unsigned char> image;
        renderer.CaptureFrame(320, 240, image);
        if (image.size() == 320 * 240 * 3) WriteRgbPng((root / name).string(), 320, 240, image);
        return image;
    };
    frame(true, "warm.png");
    const auto on = frame(true, "on.png");
    Check(renderer.Stats().reusedShadowPasses == 1, "unchanged authored chart is warm");
    const auto off = frame(false, "off.png");
    Check(renderer.Stats().shadowPasses == 1, "removing the last caster refreshes the chart immediately");
    Check(frame(true, "restored.png") == on, "restoring the proxy restores the original image");
    auto& render = *scene.Find(id)->render;
    render.shadowMeshAsset.clear();
    Check(frame(false, "ordinary.png") == off, "off wins with or without proxy");
    render.visible = false;
    Check(frame(false, "hidden.png") != off, "disabled caster remains visible");
    // Right of the cube, only the horizontal receiver occupies these pixels.
    int brighter = 0;
    if (on.size() == 320 * 240 * 3 && off.size() == on.size()) {
        for (int y = 0; y < 240; ++y)
            for (int x = 181; x < 320; ++x) {
                const auto i = 3 * (y * 320 + x);
                if (off[i] > on[i] + 8) ++brighter;
            }
    }
    Check(brighter > 50, "non-casting mesh receives shadow and loses it immediately after edit");
    // A real cooked multi-level caster must still bind its chart to the eye.
    // Moving that same resource outside the light must stop affecting the key.
    AssetRecord column;
    if (!M93AssetFixtures::WriteColumn(obj, error) || !load("column.judasmesh", column)) {
        Check(false, error.c_str());
        return;
    }
    Check(renderer.HasViewDependentMeshLods() && assets.ShadowMeshUsesCamera(column.id) &&
          !assets.ShadowMeshUsesCamera(mesh.id), "distinguish cooked LOD caster from fixed receiver");
    render.visible = true;
    render.meshAsset = column.id;
    frame(true, "column.png");
    frame(true, "warm-column.png");
    Check(renderer.Stats().reusedShadowPasses == 1, "stationary cooked caster reuses its chart");
    cameraX = 1;
    const auto turned = frame(true, "moved-eye.png");
    Check(renderer.Stats().shadowPasses == 1, "generic caster in the light keeps its view dependency");
    Reuse(false);
    Check(frame(true, "forced-eye.png") == turned, "moving-eye chart agrees with forced redraw");
    Reuse(true);
    scene.Find(id)->transform.position.x = 200;
    frame(true, "outside.png");
    cameraX = 2;
    const auto outside = frame(true, "outside-eye.png");
    Check(renderer.Stats().reusedShadowPasses == 1,
          "a loaded generic mesh outside the chart does not invalidate it");
    Reuse(false);
    Check(frame(true, "forced-outside.png") == outside, "off-chart reuse agrees with forced redraw");
    Reuse(true);
    scene.Find(id)->transform.position.x = 0;
    render.meshAsset = mesh.id;
    frame(true, "fixed-mesh.png");
    cameraX = 3;
    frame(true, "fixed-mesh-eye.png");
    Check(renderer.Stats().reusedShadowPasses == 1, "fixed mesh ignores unrelated resident detail tiers");
    render.shadowMeshAsset = column.id;
    frame(true, "column-proxy.png");
    cameraX = 4;
    frame(true, "column-proxy-eye.png");
    Check(renderer.Stats().shadowPasses == 1, "shadow proxy retains conservative view guard");
    assets.Invalidate(column.id);
    Check(assets.ShadowMeshUsesCamera(column.id), "unloaded mesh cannot certify fixed detail");
    const auto fallback = frame(true, "proxy-invalidated.png");
    Check(renderer.Stats().shadowPasses == 1, "changing resource generation invalidates stored depth");
    Reuse(false);
    Check(frame(true, "proxy-forced.png") == fallback, "proxy fallback agrees with forced redraw");
    Reuse(true);
}

void Native(const std::filesystem::path &output) {
    EngineHost host;
    std::string error;
    if (!host.Init("Frame-local shadow reuse", 320, 240, false, error)) {
        Check(false, error.c_str());
        return;
    }
    auto &renderer = host.GetRenderer();
    renderer.SetShadowBudget(1);
    if (!renderer.ShadowsEnabled()) {
        Check(false, "native shadow qualification requires enabled shadow maps");
        return;
    }
    Scene scene;
    scene.Settings().sunEnabled = false;
    scene.Settings().ambientColor = {.08f, .08f, .08f};
    auto &floor = scene.CreateObject("Receiving floor");
    floor.transform.position = {0, -.15f, 0};
    floor.render = SceneRenderComponent{};
    floor.render->halfExtents = {5, .15f, 5};
    floor.render->color = {.65f, .65f, .65f};
    auto &object = scene.CreateObject("Physical caster");
    const auto objectId = object.id;
    object.transform.position = {0, .75f, 0};
    object.render = SceneRenderComponent{};
    object.render->halfExtents = {.6f, .75f, .6f};
    object.render->color = {.6f, .2f, .1f};
    object.body = SceneBodyComponent{};
    object.body->motion = SceneBodyMotion::Dynamic;
    auto &lamp = scene.CreateObject("Shared spotlight");
    lamp.transform.position = {0, 6, 4};
    lamp.transform.rotation = glm::quat_cast(
        glm::inverse(glm::lookAt(lamp.transform.position, glm::vec3(0), glm::vec3(0, 1, 0))));
    lamp.light = SceneLightComponent{};
    lamp.light->kind = SceneLightKind::Spot;
    lamp.light->range = 30;
    lamp.light->color = {30, 30, 30};
    lamp.light->innerConeDegrees = 25;
    lamp.light->outerConeDegrees = 42;
    lamp.light->castsShadow = true;
    RuntimeWorld world;

    if (!world.Build(scene, nullptr, error)) {
        Check(false, error.c_str());
        return;
    }
    const auto views = [&]() {
        auto &players = world.Players();
        const auto first = players.Create("Left", InputMap::Defaults(), error)->id,
                   second = players.Create("Right", InputMap::Defaults(), error)->id;
        players.SetViewport(first, {0, 0, .5f, 1}, error);
        players.SetViewport(second, {.5f, 0, .5f, 1}, error);
        for (const auto id : {first, second}) {
            SceneTransform pose;
            pose.position = {id == first ? 5.f : -5.f, 4, 8};
            pose.rotation = glm::quat_cast(
                glm::inverse(glm::lookAt(pose.position, glm::vec3(0), glm::vec3(0, 1, 0))));
            players.SetView(id, pose, 60, .1f, 50, error);
        }
    };
    views();
    const auto view = glm::lookAt(glm::vec3(0, 4, 8), glm::vec3(0), glm::vec3(0, 1, 0)),
               projection = glm::perspective(glm::radians(60.f), 320.f / 240, .1f, 50.f);
    const auto frame = [&](bool reuse) {
        Reuse(reuse);
        renderer.ResetStats();
        RenderWorldFrame(renderer, 320, 240, world, view, projection, {0, 0, 0}, 1);
        std::vector<unsigned char> pixels;
        renderer.CaptureFrame(320, 240, pixels);
        return pixels;
    };
    EntityPhysicalState before, after;
    Check(world.GetEntityState(objectId, before), "native fixture owns a real physical shadow caster");
    const auto baseline = frame(false);
    const auto originalStats = renderer.Stats();
    Check(originalStats.shadowPasses == 2 && originalStats.reusedShadowPasses == 0,
          "negative control redraws the shared spotlight once per independent view");
    const auto reused = frame(true);
    const auto reusedStats = renderer.Stats();
    Check(reusedStats.shadowPasses == 1 && reusedStats.reusedShadowPasses == 1,
          "two real world views reuse exactly one identical completed spotlight chart");
    Check(!baseline.empty() && baseline == reused,
          "frame-local shadow reuse preserves exact native multi-view pixels");
    world.GetEntityState(objectId, after);
    Check(before.position == after.position && before.linearVelocity == after.linearVelocity &&
              before.rotation == after.rotation,
          "view/shadow reuse never advances or changes the physical sample");
    frame(true);
    Check(renderer.Stats().shadowPasses==0&&renderer.Stats().reusedShadowPasses==2,
          "unchanged exact casters persist across presented frames without a redraw");
    auto moved=scene.Find(objectId)->transform;moved.position.x+=1.5f;
    Check(world.SetRuntimeTransform(objectId,moved),"move physical caster through the current runtime contract");
    const auto movingFrame=frame(true);
    Check(renderer.Stats().shadowPasses==1&&renderer.Stats().reusedShadowPasses==1&&movingFrame!=baseline,
          "moving character/body invalidates its affected shadow in the same presented frame");
    world.SetRuntimeTransform(objectId,scene.Find(objectId)->transform);
    frame(true);
    auto lightSettings=*scene.Objects().back().light;
    lightSettings.intensity=2;
    Check(world.SetLight(scene.Objects().back().id,lightSettings),"change light radiance through authoritative state");
    frame(true);
    Check(renderer.Stats().shadowPasses==0,"radiance changes reuse depth while changing the consuming light immediately");
    lightSettings.intensity=1;world.SetLight(scene.Objects().back().id,lightSettings);
    lightSettings.enabled=false;world.SetLight(scene.Objects().back().id,lightSettings);
    frame(true);
    Check(renderer.Stats().shadowPasses==0&&renderer.Stats().dynamicLights==0,"destroyed/disabled illumination disappears immediately without a stale chart source");
    lightSettings.enabled=true;world.SetLight(scene.Objects().back().id,lightSettings);
    frame(true);
    lightSettings.kind=SceneLightKind::Point;world.SetLight(scene.Objects().back().id,lightSettings);
    const auto pointShadowed=frame(true);
    Check(renderer.Stats().shadowPasses==6&&renderer.Stats().reusedShadowPasses==6,"point light renders all six occlusion directions and shares them across views");
    renderer.SetShadowBudget(0);const auto pointUnshadowed=frame(true);
    Check(pointShadowed!=pointUnshadowed,"point shadow-off negative control changes real rendered pixels");
    renderer.SetShadowBudget(1);lightSettings.kind=SceneLightKind::Spot;world.SetLight(scene.Objects().back().id,lightSettings);frame(true);
    renderer.SetShadowBudget(0);
    const auto unshadowed = frame(true);
    unsigned changed = 0;
    for (std::size_t i = 0; i < baseline.size(); ++i)
        changed += baseline[i] != unshadowed[i];
    Check(
        renderer.Stats().shadowPasses == 0 && changed > 24,
        "independent shadow-off control changes actual pixels, excluding a blank/no-shadow false pass");
    renderer.SetShadowBudget(1);
    MeshData lod;
    lod.vertices = {
        {{0, 0, 0}, {0, 0, 1}, {0, 0}}, {{1, 0, 0}, {0, 0, 1}, {1, 0}}, {{0, 1, 0}, {0, 0, 1}, {0, 1}}};
    lod.indices = {0, 1, 2};
    lod.lodIndices = {0, 1, 2};
    lod.lods = {{0, 0, 3, {}}, {1, 3, 3, {}}};
    renderer.SetMeshLodMultiplier(1);
    auto lodMesh = renderer.CreateMesh(lod);
    Check(lodMesh.IsValid() && renderer.HasViewDependentMeshLods(),
          "native LOD fixture activates the renderer's actual view-dependent-mesh predicate");
    renderer.SetMeshLodMultiplier(0);
    Check(renderer.HasViewDependentMeshLods(),
          "the previous object's disabled LOD cannot hide other view-dependent casters");
    const auto guarded = frame(true);
    Check(
        renderer.Stats().shadowPasses == 1 && renderer.Stats().reusedShadowPasses == 1 &&
            guarded == baseline,
        "different eyes share the fixed box chart despite an unused resident LOD mesh");
    renderer.DestroyMesh(lodMesh);
    const auto secondSample = frame(true);
    Check(renderer.Stats().shadowPasses == 1 && renderer.Stats().reusedShadowPasses == 1 &&
              secondSample == baseline,
          "the next render sample performs a fresh real shadow pass before reusing within that sample");
    world.Destroy();
    auto &camera = scene.CreateObject("Dormant camera texture source");
    camera.renderCamera = SceneRenderCameraComponent{};
    camera.renderCamera->enabled = false;
    scene.Find(objectId)->render->textureCamera = camera.id;
    if (!world.Build(scene, nullptr, error)) {
        Check(false, error.c_str());
        return;
    }
    Check(true, "camera-backed-caster guard fixture rebuilds through the normal world path");
    views();
    frame(true);
    Check(renderer.Stats().shadowPasses == 2 && renderer.Stats().reusedShadowPasses == 0,
          "camera-backed caster textures conservatively disable frame-local content reuse");
    if (!output.empty()) {
        std::filesystem::create_directories(output);
        WriteRgbPng((output / "baseline.png").string(), 320, 240, baseline);
        WriteRgbPng((output / "reused.png").string(), 320, 240, reused);
        WriteRgbPng((output / "unshadowed.png").string(), 320, 240, unshadowed);
    }
    world.Destroy();

    // Observe the live quality settings through the same world colour and depth
    // passes that consume the resized array. Keep lamp and simulation intact.
    scene.Settings().sunEnabled = true;
    scene.Find(objectId)->render->textureCamera = kInvalidSceneObjectId;
    if (!world.Build(scene, nullptr, error)) {
        Check(false, error.c_str());
        return;
    }
    const auto defaults = renderer.Quality();
    const auto defaultPixels = frame(false);
    const auto defaultStats = renderer.Stats();
    auto quality = defaults;
    quality.softShadows = false;
    Check(renderer.SetGraphicsQuality(quality,error),"select four-tap filtering on the existing shadow maps");
    const auto fastPixels = frame(false);
    Check(fastPixels != defaultPixels && renderer.Stats().shadowBytes == defaultStats.shadowBytes,
          "filter quality changes visible shadow edges without changing depth storage");
    quality.directionalCascades = 1;
    quality.localShadowBudget = 0;
    quality.shadowResolution = 256;
    quality.shadowDistanceScale = .5f;
    Check(renderer.SetGraphicsQuality(quality,error),"rebuild smaller depth storage and invalidate cached charts");
    frame(true);
    const auto low = renderer.Stats();
    Check(defaultStats.shadowPasses == 4 && low.shadowPasses == 1 && low.reusedShadowPasses == 0 &&
          low.dynamicLights == defaultStats.dynamicLights && low.shadowBytes == 256u*256u*4u,
          "one redrawn small cascade and zero local charts retain direct lighting");
    frame(true);
    Check(renderer.Stats().reusedShadowPasses == 1,"the reconstructed depth chart can be reused");
    quality.shadowDistanceScale = 1.5f;
    Check(renderer.SetGraphicsQuality(quality,error),"extend directional shadow coverage");
    frame(true);
    Check(renderer.Stats().shadowPasses == 1 && renderer.Stats().reusedShadowPasses == 0,
          "a range change invalidates the cached light-space projection");
    const auto clock = world.SimulationTimeSeconds();
    Check(renderer.SetGraphicsQuality(defaults,error) && frame(false) == defaultPixels &&
          world.SimulationTimeSeconds() == clock,
          "restoring default quality recovers exact pixels with the same simulation clock");
    world.Destroy();
}
void OffscreenCaster(const std::filesystem::path& output) {
    EngineHost host;
    std::string error;
    if (!host.Init("Independent visibility", 320, 240, false, error)) {
        Check(false, error.c_str());
        return;
    }
    const auto root = std::filesystem::absolute(output / "visibility-assets");
    std::filesystem::create_directories(root / "Assets");
    const auto path = root / "Assets" / "building.obj";
    WriteCube(path);
    host.OpenProjectAssets(root.string(), (root / "Assets").string());
    auto& assets = host.Resources();
    assets.SetBlockingMode(false);
    AssetRecord mesh;
    if (const auto* existing = host.Assets().FindByRelativePath("Assets/building.obj"))
        mesh = *existing;
    else if (!host.Assets().Track(path.string(), mesh, error)) {
        Check(false, error.c_str());
        return;
    }
    Scene scene;
    scene.Settings().sunEnabled = true;
    scene.Settings().sunDirection = glm::normalize(glm::vec3(1, .6f, .1f));
    scene.Settings().ambientColor = {.08f, .08f, .08f};
    auto& floor = scene.CreateObject("Receiver");
    floor.transform.position = {0, -.1f, 0};
    floor.render.emplace().halfExtents = {9, .1f, 9};
    auto& building = scene.CreateObject("Offscreen caster");
    const auto id = building.id;
    building.transform.position = {4.5f, 1.5f, 0};
    building.transform.scale = {.5f, 1.5f, .75f};
    building.render.emplace().shape = SceneShape::Mesh;
    building.render->meshAsset = mesh.id;
    SceneObjectId farId = 0;
    for (int i = 0; i < 300; ++i) {
        auto& far = scene.CreateObject("Far district");
        if (!i) farId = far.id;
        far.transform.position = {1000.f + i, 0, -400.f};
        far.render.emplace();
    }
    RuntimeWorld world;
    if (!world.Build(scene, &host.Resources(), error)) {
        Check(false, error.c_str());
        return;
    }
    auto& renderer = host.GetRenderer();
    renderer.ResetStats();
    bool ready = false;
    Check(assets.HasPendingLoads() && world.PrepareStartup(renderer, 320, 240, ready, error) &&
          !ready && renderer.Stats().drawCalls == 0 && !renderer.Stats().staticCamera.inputs,
          "pending non-streaming uploads do not repeatedly submit a dense placeholder scene");
    assets.WaitForAll();
    Check(assets.TryGetMesh(mesh.id).IsValid() && world.PrepareStartup(renderer, 320, 240, ready, error) &&
          ready && renderer.Stats().staticCamera.inputs == 302 && world.SimulationTimeSeconds() == 0,
          "resident discovery still renders the district before any gameplay steps");
    assets.SetBlockingMode(true);
    glm::vec3 target(0);
    const auto frame = [&](bool hierarchy, bool cache) {
        Hierarchy(hierarchy);
        Reuse(cache);
        renderer.ResetStats();
        const auto eye = target + glm::vec3(0, 8, 0);
        RenderWorldFrame(renderer, 320, 240, world, glm::lookAt(eye, target, glm::vec3(0, 0, -1)),
                         glm::ortho(-3.2f, 3.2f, -2.4f, 2.4f, .1f, 30.f), eye, 1);
        std::vector<unsigned char> image;
        renderer.CaptureFrame(320, 240, image);
        return image;
    };
    const auto reference = frame(false, false);
    const auto linear = renderer.Stats();
    const auto lit = frame(true, true);
    const auto work = renderer.Stats();
    Check(reference == lit && linear.drawCalls == work.drawCalls && linear.triangles == work.triangles &&
          linear.staticCamera.visited == 302 && work.staticCamera.visited == 1 &&
          work.staticShadow.visited == 2 * work.shadowPasses && work.staticCasters.visited == 2 &&
          work.staticCamera.branchesRejected && work.staticShadow.branchesRejected,
          "only the receiver visits the camera path while both owners contribute to the light");
    Check(frame(true, true) == lit && renderer.Stats().reusedShadowPasses == 3,
          "stationary indexed casters reuse all exact charts");
    target.x = 1.f;
    const auto stepped = frame(true, true);
    Check(renderer.Stats().shadowPasses == 3 && renderer.Stats().staticCasters.inputs == 302,
          "an isolated projection change still records keys for the next duplicate presentation");
    Check(frame(true, true) == stepped && renderer.Stats().reusedShadowPasses == 3,
          "a duplicate presentation after a fixed-step view update immediately reuses depth");
    target.x = 2.f;
    frame(true, true);
    target.x = 3.f;
    const auto moving = frame(true, true);
    Check(renderer.Stats().shadowPasses == 3 && renderer.Stats().staticCasters.inputs == 0,
          "continued motion of all directional projections skips caster snapshot work in the dense runtime scene");
    const auto settled = frame(true, true);
    Check(settled == moving && renderer.Stats().shadowPasses == 3 && renderer.Stats().staticCasters.inputs == 302,
          "the first settled draw publishes full caster keys with the same pixels");
    Check(frame(true, true) == settled && renderer.Stats().reusedShadowPasses == 3,
          "exact chart reuse resumes after recording the settled keys");
    Check(settled == frame(false, false), "the moving and settled shadow charts match full redraw pixels");
    target.x = 0;
    Check(frame(true, true) == lit, "returning to a previous projection redraws overwritten depth");
    Check(!world.Network().Active(), "querying network status leaves an offline world");
    Check(frame(true, true) == lit && renderer.Stats().reusedShadowPasses == 3 &&
              renderer.Stats().staticCamera.visited == 1,
          "offline session allocation retains both chart reuse and indexed visibility");
    Check(world.SetRenderVisible(id, true, false), "hide the off-camera building");
    const auto clear = frame(true, true);
    std::size_t brighter = 0;
    for (std::size_t i = 0; i < clear.size(); i += 3)
        if (clear[i] > lit[i] + 8) ++brighter;
    Check(brighter > 500 && clear == frame(false, false), "only the shadow disappears, including on a cache hit candidate");
    WriteRgbPng((output / "off-camera-shadow.png").string(), 320, 240, lit);
    WriteRgbPng((output / "off-camera-clear.png").string(), 320, 240, clear);
    Check(world.SetRenderVisible(id, false, false) && world.SetRenderVisible(id, true, true) &&
          frame(true, true) == clear && frame(false, false) == clear,
          "restoring the entity gate does not reveal a hidden render component");
    Check(world.SetRenderVisible(id, false, true) && frame(true, true) == lit,
          "restoring the component brings back its indexed shadow");
    world.HideRegion({id});
    Check(frame(true, true) == clear && frame(false, false) == clear,
          "withdrawing a published region hides an indexed caster without moving it");
    world.PublishRegion({id});
    Check(frame(true, true) == lit, "republishing restores the same off-camera shadow");
    const auto otherPath = root / "Assets" / "replacement.obj";
    WriteCube(otherPath, .25f);
    AssetRecord replacement;
    if (const auto* existing = host.Assets().FindByRelativePath("Assets/replacement.obj"))
        replacement = *existing;
    else if (!host.Assets().Track(otherPath.string(), replacement, error)) {
        Check(false, error.c_str());
        return;
    }
    const auto reload = [&](float halfWidth, bool recycleSlot) {
        WriteCube(path, halfWidth);
        const auto hits = assets.Stats().hits;
        const auto old = assets.TryGetMesh(AssetId(mesh.id));
        Check(old.IsValid() && assets.Stats().hits == hits + 1,
              "a repeated mesh lookup still records the resource hit");
        assets.Invalidate(mesh.id);
        Check(!assets.TryGetMesh(mesh.id, old).IsValid() && assets.Stats().hits == hits + 1,
              "invalidating the asset immediately retires the ready handle");
        if (recycleSlot) {
            // Claim the released slot for a different ID before reloading the original.
            const auto loaded = assets.GetMesh(replacement.id, error);
            const auto other = assets.TryGetMesh(replacement.id, old);
            Check(loaded.IsValid() && loaded.id == old.id && loaded.generation != old.generation &&
                  other.id == loaded.id && other.generation == loaded.generation &&
                  !assets.TryGetMesh(mesh.id, old).IsValid(),
                  "a recycled renderer slot cannot return another asset through an old hint");
        }
        const auto loaded = assets.GetMesh(mesh.id, error);
        const auto current = assets.TryGetMesh(mesh.id, old);
        Check(loaded.IsValid() && current.id == loaded.id && current.generation == loaded.generation &&
              (old.id != current.id || old.generation != current.generation),
              "reloading the same asset ID exposes only its new mesh generation");
        return frame(true, true);
    };
    const auto enlarged = reload(5, true);
    Check(renderer.Stats().staticCamera.visited == 2 && enlarged != lit && enlarged == frame(false, false),
          "growing geometry crosses the camera edge and invalidates cached bounds and depth");
    Check(reload(1, false) == lit && renderer.Stats().staticCamera.visited == 1,
          "shrinking the mesh restores the original shadow and camera rejection");
    auto pose = scene.Find(id)->transform;
    pose.position.x = 0;
    Check(world.SetRuntimeTransform(id, pose), "teleport an indexed building into the camera");
    const auto moved = frame(true, true);
    Check(moved != lit && moved == frame(false, false), "a moved owner cannot be hidden by an obsolete leaf");
    Check(world.RequestOrigin({512, 0, 0}, error) && world.CommitOrigin(), "rebase the populated world");
    target.x = -512;
    const auto shifted = frame(true, true);
    Check(shifted == frame(false, false) && shifted != clear, "rebased bounds match a fresh linear traversal");
    renderer.SetCullingEnabled(false);
    frame(true, false);
    Check(renderer.Stats().staticCamera.visited == 302 && !renderer.Stats().staticCamera.branchesRejected,
          "disabling frustum culling also bypasses hierarchical rejection");
    renderer.SetCullingEnabled(true);
    Reuse(true);
    world.Destroy();

    // Child bounds depend on another owner's pose. Moving its invisible
    // parent must reveal it without relying on the child's placement setter.
    const auto parent = scene.CreateObject("Building parent").id;
    scene.Find(id)->parent = parent;
    target = glm::vec3(0);
    if (!world.Build(scene, &assets, error)) {
        Check(false, error.c_str());
        return;
    }
    Check(frame(true, true) == lit && renderer.Stats().staticCamera.visited == 2,
          "a parented mesh stays on the ordered fallback path alongside indexed owners");
    auto parentPose = scene.Find(parent)->transform;
    parentPose.position.x = -4.5f;
    Check(world.SetRuntimeTransform(parent, parentPose), "move the parent without moving its child directly");
    const auto followed = frame(true, true);
    Check(followed != lit && followed == frame(false, false),
          "inherited motion reveals the same mesh and shadow as a full traversal");
    SceneObject extra;
    extra.name = "Runtime building";
    extra.render.emplace();
    extra.transform.position = {1000, 1, 0};
    const auto distant = world.CreateEntity(extra, nullptr, &error);
    Check(distant && frame(true, true) == followed && renderer.Stats().staticCamera.inputs == 303,
          "a distant runtime owner joins the index without changing the view");
    extra.transform.position = {-2, 1, 0};
    Check(world.DestroyEntity(distant, &error) && world.CreateEntity(extra, nullptr, &error),
          "replace a static owner between draws without changing the collection size");
    const auto replaced = frame(true, true);
    Check(renderer.Stats().staticCamera.inputs == 303 && renderer.Stats().staticCamera.visited == 3,
          "a replacement cannot inherit the previous owner's off-screen leaf");
    Check(replaced == frame(false, false), "the replacement and its shadow match a full traversal");
    // A box the same colour as the floor can blend in under the building's
    // shadow. Give the image comparison a separate positive control in sunlight.
    extra.render->color = {.85f, .07f, .18f};
    extra.transform.position = {2, 1, 1};
    Check(world.CreateEntity(extra, nullptr, &error) != 0, "place a distinctive sunlit building");
    const auto coloured = frame(true, true);
    Check(coloured != replaced && coloured == frame(false, false),
          "the new coloured building is visible from above and matches the reference");
    world.Destroy();

    // Two simultaneous views with disjoint districts. The secondary view
    // also selects a local point light, with six independently culled faces.
    auto& camera = scene.CreateObject("Remote district camera");
    const auto cameraId = camera.id;
    camera.transform.position = {1000, 6, -400};
    camera.transform.rotation = glm::angleAxis(glm::radians(-90.f), glm::vec3(1, 0, 0));
    camera.renderCamera.emplace().farPlane = 25;
    auto& lamp = scene.CreateObject("Remote point light");
    lamp.transform.position = {999, 3, -398};
    lamp.light.emplace().range = 10;
    lamp.light->castsShadow = true;
    if (!world.Build(scene, &assets, error)) {
        Check(false, error.c_str());
        return;
    }
    const auto both = [&](bool indexed) {
        auto main = frame(indexed, indexed);
        TextureData remote;
        Check(renderer.ReadTextureForDiagnostics(world.CameraTexture(cameraId), remote) && !remote.pixels.empty(),
              "read back the remote camera texture");
        return std::make_pair(std::move(main), std::move(remote.pixels));
    };
    const auto original = both(false);
    const auto indexed = both(true);
    const auto twoViews = renderer.Stats();
    Check(indexed == original && twoViews.staticCamera.inputs == 604 &&
          twoViews.staticCamera.visited < 20 && twoViews.staticCasters.inputs == 604 &&
          twoViews.shadowPasses + twoViews.reusedShadowPasses >= 12,
          "two cameras, their sun charts and the remote point faces match full traversal");
    Check(world.SetRenderVisible(farId, true, false), "hide a building visible only from the remote view");
    const auto hidden = both(true);
    Check(hidden.first == indexed.first && hidden.second != indexed.second && hidden == both(false),
          "the remote view changes without borrowing or corrupting the main view's cache");
    Hierarchy(true);
    Reuse(true);
    world.Destroy();
}

void LargeWorldCacheContracts() {
    EngineHost host;
    std::string error;
    if(!host.Init("Large ordinary shadow scene",160,128,false,error)){
        Check(false,error.c_str());
        return;
    }
    Scene scene;
    scene.Settings().sunEnabled=true;
    scene.Settings().sunDirection=glm::normalize(glm::vec3(.4f,1,.2f));
    auto& floor=scene.CreateObject("Receiver");
    floor.transform.position={0,-.15f,0};
    floor.render.emplace().halfExtents={8,.15f,8};
    for(int i=0;i<256;++i){
        auto& object=scene.CreateObject("Static box");
        object.transform.position={float(i%16)-8,1,-30.f-float(i/16)};
        object.render.emplace();
    }
    auto& moving=scene.CreateObject("Moving caster");
    moving.body.emplace().motion=SceneBodyMotion::Dynamic;
    moving.render.emplace().halfExtents={.75f,1,.75f};
    moving.transform.position={-2,1,0};
    const auto id=moving.id;
    auto pose=moving.transform;
    RuntimeWorld world;
    if(!world.Build(scene,&host.Resources(),error)){
        Check(false,error.c_str());
        return;
    }
    const auto snapshot=JudasLighting::RuntimeShadowScene(world,1,nullptr);
    Check(snapshot.compactCasterKeys&&!snapshot.movingCasters.empty()&&
          !snapshot.casters.empty()&&snapshot.casters.front().deferredRender,
          "large non-terrain worlds defer static keys behind moving casters");
    auto& renderer=host.GetRenderer();
    const auto frame=[&](bool reuse){
        Reuse(reuse);
        renderer.ResetStats();
        const glm::vec3 eye(0,7,10);
        RenderWorldFrame(renderer,160,128,world,glm::lookAt(eye,glm::vec3(0),glm::vec3(0,1,0)),
                         glm::perspective(glm::radians(60.f),1.25f,.1f,150.f),eye,1);
        std::vector<unsigned char> pixels;
        renderer.CaptureFrame(160,128,pixels);
        return pixels;
    };
    frame(true);
    const auto before=frame(true);
    Check(renderer.Stats().reusedShadowPasses==3,"stationary large world reuses all charts");
    pose.position.x=2;
    Check(world.SetRuntimeTransform(id,pose),"move a caster in all three charts");
    const auto moved=frame(true);
    Check(renderer.Stats().shadowPasses==3&&before!=moved,"moving caster invalidates every affected chart");
    frame(true);
    const auto settled=frame(true);
    Check(renderer.Stats().reusedShadowPasses==3&&settled==moved&&settled==frame(false),
          "settled charts match uncached depth after a moving-caster miss");
    Reuse(true);
    world.Destroy();
}

void TerrainCacheContracts() {
    EngineHost host;
    std::string error;
    if (!host.Init("Terrain directional shadow-cache contracts", 160, 128, false, error)) {
        Check(false, error.c_str());
        return;
    }
    Scene scene;
    scene.Settings().sunEnabled=true;
    scene.Settings().sunDirection=glm::normalize(glm::vec3(.15f,1,.08f));
    auto terrainOwner=[&](float x) {
        auto& owner=scene.CreateObject("Runtime heightfield");
        owner.body=SceneBodyComponent{};
        owner.render=SceneRenderComponent{};
        owner.transform.position.x=x;
        return owner.id;
    };
    const auto near=terrainOwner(0), far=terrainOwner(85);
    auto& body=scene.CreateObject("Moving caster");
    body.body=SceneBodyComponent{};
    body.body->motion=SceneBodyMotion::Dynamic;
    body.render=SceneRenderComponent{};
    body.transform.position={80,2,0};
    const auto bodyId=body.id;
    const auto bodyPose=body.transform;
    RuntimeWorld world;
    auto makeTerrain=[&](SceneObjectId owner) {
        return world.LiveTerrain().CreateLandscape(owner,TerrainV2::Create(17,17,.5f),error) &&
               world.LiveTerrain().Wait(owner,error);
    };
    if (!world.Build(scene,&host.Resources(),error) || !makeTerrain(near)) {
        Check(false,error.c_str());
        return;
    }
    const auto projection=glm::perspective(glm::radians(60.f),160.f/128,.1f,150.f);
    auto eye=glm::vec3(0,9,10);
    auto frame=[&](bool reuse) {
        Reuse(reuse);
        auto& renderer=host.GetRenderer();
        renderer.ResetStats();
        const auto view=glm::lookAt(eye,eye+glm::vec3(0,-.6f,-1),glm::vec3(0,1,0));
        RenderWorldFrame(renderer,160,128,world,view,projection,eye,1);
        std::vector<unsigned char> pixels;
        renderer.CaptureFrame(160,128,pixels);
        return pixels;
    };
    const auto reused=[&](unsigned redraws) {
        const auto& stats=host.GetRenderer().Stats();
        return stats.shadowPasses==redraws && stats.reusedShadowPasses==3-redraws;
    };
    frame(true);
    auto single=frame(true);
    Check(reused(0) && !single.empty() && frame(false)==single,
          "one stationary terrain reuses three charts with exact pixels");
    Check(makeTerrain(far),"publish a second terrain in the far cascade");
    frame(true);
    const auto both=frame(true);
    Check(reused(0),"two unchanged landscapes reuse all directional depth");

    TerrainV2::SurfaceBrush sculpt;
    sculpt.kind=TerrainV2::SurfaceBrush::Kind::Raise;
    sculpt.radius=1.8f;
    sculpt.strength=1.f;
    Check(world.LiveTerrain().Surface(far,{85,0,0},sculpt,error) && world.LiveTerrain().Wait(far,error),
          "publish a height edit on the remote landscape");
    const auto edited=frame(true);
    Check(reused(1),"remote terrain edit redraws only its intersecting cascade");
    frame(true);
    Check(reused(0),"terrain page allocation on edit cannot invalidate unrelated depth");
    Check(frame(false)==edited,"height edit cache matches a forced redraw exactly");
    frame(true);

    auto paint=sculpt;
    paint.kind=TerrainV2::SurfaceBrush::Kind::Paint;
    paint.layer=1;
    Check(world.LiveTerrain().Surface(far,{85,0,0},paint,error) && world.LiveTerrain().Wait(far,error),
          "publish a terrain material edit");
    frame(true);
    Check(reused(1),"remote terrain paint preserves the other two depth charts");
    const auto painted=frame(true);
    Check(reused(0) && frame(false)==painted,"settled paint and cached depth match a full redraw");

    auto appearance=world.Settings();
    const auto originalDirection=appearance.sunDirection;
    for(unsigned index=1;index<=3;++index) {
        appearance.sunDirection=glm::normalize(originalDirection+glm::vec3(index*.0005f,0,0));
        Check(world.SetAppearance(appearance),"advance the sun over static terrain");
        const auto rotating=frame(true);
        Check(reused(3) && frame(false)==rotating,
              "a rotating sun over static terrain redraws all exact projections");
    }
    frame(true);
    auto moved=bodyPose;
    moved.position={5,2,0};
    Check(world.SetRuntimeTransform(bodyId,moved),"move a caster from the far into the near cascade");
    const auto entered=frame(true);
    Check(reused(3) && entered!=both && frame(false)==entered,
          "caster entering nested cascades redraws each affected chart without changing pixels");
    frame(true);
    for(unsigned index=1;index<=4;++index) {
        appearance.sunDirection=glm::normalize(originalDirection+glm::vec3(.002f+index*.0004f,0,0));
        Check(world.SetAppearance(appearance),"publish current continuous sunlight direction");
        moved.position.x+=.12f;
        world.SetRuntimeTransform(bodyId,moved);
        const auto rotating=frame(true);
        Check(reused(3) && frame(false)==rotating,
              "continuous sun and caster motion use the exact current projection");
    }
    frame(true);
    frame(true);
    frame(true);
    Check(reused(0),"sun and caster stopped on an exact projection become cacheable");
    eye.x+=1;
    const auto walked=frame(true);
    Check(reused(3) && frame(false)==walked,"camera travel redraws the changed stabilized charts");

    frame(true);
    world.LiveTerrain().Remove(far);
    frame(true);
    Check(reused(1),"retiring remote terrain leaves two exact charts reusable");
    Check(makeTerrain(far),"republish a terrain with the same entity identity");
    frame(true);
    Check(reused(1),"replacement cannot inherit the previous terrain generation");
#if !defined(__ANDROID__) && !defined(__EMSCRIPTEN__)
    const auto before=frame(false);
    const bool startedOnVulkan=host.GetWindow().UsesVulkan();
    const auto clock=world.SimulationTimeSeconds();
    for(const bool useVulkan:startedOnVulkan?std::vector<bool>{false,true}:std::vector<bool>{false}) {
        WorldGraphicsState state;
        if(!world.CaptureGraphicsState(state,error) ||
           !world.ReleaseWorldGraphics(host.GetRenderer(),error) ||
           !host.Resources().DetachGraphics(error) ||
           !host.RebuildDesktopGraphics("Recreated terrain shadow charts",160,128,false,useVulkan,error) ||
           !world.RestoreGraphicsState(state,host.GraphicsCaps(),error)) {
            Check(false,error.c_str());
            return;
        }
        const auto first=frame(true);
        Check(reused(3),"new graphics context redraws every directional chart");
        const auto second=frame(true);
        Check(reused(0) && first==second && frame(false)==second,
              "recreated shadow charts reuse exact depth on the active backend");
        if(useVulkan==startedOnVulkan)
            Check(before==second,"returning to the original backend restores the exact terrain image");
        Check(clock==world.SimulationTimeSeconds(),"graphics reconstruction leaves the fixed clock untouched");
    }
#endif
    Check(glGetError()==GL_NO_ERROR,"terrain shadow-cache controls finish without graphics errors");
    world.Destroy();
}
} // namespace
int main(int argc, char **argv) {
    Pure();
    if(argc>1&&std::strcmp(argv[1],"--emitter-probe")==0){EmitterContracts(argc>2?argv[2]:".cache/emitter-probe");return failures?1:0;}
    if (argc < 2 || std::strcmp(argv[1], "--pure") != 0) {
        const auto output = argc > 1 ? std::filesystem::path(argv[1]) : std::filesystem::path(".cache/shadow-reuse");
        EmitterContracts(output / "emitters");
        AuthoredMeshSwitch(output / "mesh-switch");
        Native(output);
        OffscreenCaster(output);
        LargeWorldCacheContracts();
        TerrainCacheContracts();
    }
    std::printf("Shadow pass cache: %u checks, %u failures\n", checks, failures);
    return failures ? 1 : 0;
}
