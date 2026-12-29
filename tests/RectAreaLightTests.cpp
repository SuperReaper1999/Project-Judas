// Standalone EngineHost fixture. Optional arguments: height (720 or 1080)
// and an output directory for lossless captures.
#include "EngineHost.h"
#include "GraphicsApi.h"
#include "ScreenshotWriter.h"
#include "RuntimeWorld.h"
#include "SceneFingerprint.h"
#include "SceneSerialization.h"
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <filesystem>
#include <limits>

namespace {
unsigned failures = 0;
void Check(bool value, const char* name) {
    std::printf("%s %s\n", value ? "PASS" : "FAIL", name);
    failures += !value;
}

void Validate() {
    JudasRender::RectFrame frame{};
    RectAreaLight light;
    light.direction = {0, 0, -4};
    light.widthAxis = {2, 0, 3};
    Check(PrepareRectAreaLight(light, frame) && frame.normal.z == -1 && frame.right.x == 1,
          "frame normalizes and orthogonalizes authored axes");
    auto rejects = [&](auto edit) {
        auto bad = light;
        edit(bad);
        return !PrepareRectAreaLight(bad, frame);
    };
    Check(rejects([](auto& l){l.direction = glm::vec3(0);}) &&
          rejects([](auto& l){l.widthAxis = l.direction;}) &&
          rejects([](auto& l){l.widthAxis = {0, 1.e-6f, 1};}), "degenerate frames rejected");
    Check(rejects([](auto& l){l.size.x = 0;}) && rejects([](auto& l){l.size.y = -1;}) &&
          rejects([](auto& l){l.size.x = 1.e9f;}) && rejects([](auto& l){l.radiance.y = -.1f;}),
          "invalid extents and negative radiance rejected");
    const auto nan = std::numeric_limits<float>::quiet_NaN();
    const auto inf = std::numeric_limits<float>::infinity();
    Check(rejects([&](auto& l){l.direction.x = nan;}) && rejects([&](auto& l){l.centre.z = inf;}) &&
          rejects([&](auto& l){l.widthAxis.y = inf;}) && rejects([&](auto& l){l.size.x = nan;}) &&
          rejects([&](auto& l){l.radiance.x = nan;}), "nonfinite fields rejected");
}

void SceneContract() {
    Scene scene, loaded;
    std::string oldText, oldHash, text, hash, error;
    Check(SaveSceneToString(scene, oldText) && oldText.find("rect-") == std::string::npos &&
          ComputeSceneFingerprint(scene, oldHash, error), "legacy scene omits optional record");
    auto& light = scene.Settings().rectAreaLight.emplace();
    light.centre = {21, 3, -2};
    light.direction = {0, -1, 0};
    light.widthAxis = {0, 0, 1};
    light.size = {3, 2};
    light.radiance = {1, 2, 3};
    Check(SaveSceneToString(scene, text) && LoadSceneFromString(text, loaded, error) &&
          ScenesEqual(scene, loaded) && ComputeSceneFingerprint(loaded, hash, error) &&
          hash != oldHash, "full rectangular scene record round trips and changes identity");
    auto rejects = [&](std::string from, std::string to) {
        auto bad = text;
        auto start = bad.find(from);
        if (start == std::string::npos) return false;
        bad.replace(start, from.size(), to);
        return !LoadSceneFromString(bad, loaded, error) && !error.empty() && ScenesEqual(scene, loaded);
    };
    Check(rejects("rect-width 3", "rect-width -3") && rejects("rect-height 2", "rect-height 0") &&
          rejects("rect-width 3", "") && rejects("rect-width 3", "rect-width 3\nrect-width 4") &&
          rejects("rect-radiance 1 2 3", "rect-radiance 1 -2 3") &&
          rejects("rect-width-axis 0 0 1", "rect-width-axis 0 1 0") &&
          rejects("rect-direction 0 -1 0", "rect-direction 0 nan 0") &&
          rejects("rect-height 2", "rect-height 2\nrect-shadows true") &&
          rejects("rect-height 2", "rect-height 2\nrect-indirect true"),
          "invalid, partial, duplicate and unsupported settings fail atomically");

    std::string changed;
    light.size.y = 3;
    Check(!ScenesEqual(scene, loaded) && ComputeSceneFingerprint(scene, changed, error) &&
          changed != hash, "extent edit changes history and fingerprint");
    light.size.y = -1;
    changed = "sentinel";
    RuntimeWorld world;
    Check(!SaveSceneToString(scene, changed) && changed == "sentinel" &&
          !ComputeSceneFingerprint(scene, changed, error) && !world.Build(scene, nullptr, error),
          "invalid typed settings rejected by writer, fingerprint and runtime");
    const glm::vec3 delta{512, -512, 512};
    Check(world.Build(loaded, nullptr, error) && world.RequestOrigin(glm::dvec3(delta), error) &&
          world.CommitOrigin() && world.Settings().rectAreaLight &&
          world.Settings().rectAreaLight->centre + delta == light.centre,
          "chart shift preserves the panel's absolute position");
    Check(LoadSceneFromString(oldText, loaded, error) && !loaded.Settings().rectAreaLight &&
          ComputeSceneFingerprint(loaded, changed, error) && changed == oldHash,
          "reopening an ordinary scene clears the emitter and restores identity");
}

// Dense area integral independent of the shader's solid-angle formula.
// Facing white dielectric at normal view, unit roughness, unit radiance.
double Reference(double width, double height, double z) {
    constexpr int count = 256;
    double sum = 0;
    for (int i = 0; i < count; ++i) for (int j = 0; j < count; ++j) {
        const double x = width * ((i + .5) / count - .5);
        const double y = height * ((j + .5) / count - .5);
        const double d2 = x*x + y*y + z*z, c = z/std::sqrt(d2);
        const double f = .04 + .96*std::pow(1 - std::sqrt((1+c)/2), 5);
        sum += (1-f + .5*f/(1+c))*c*c/d2;
    }
    const double linear = sum*width*height/(count*count*3.141592653589793);
    const double mapped = linear/(1+linear);
    return 255*(mapped < .0031308 ? 12.92*mapped : 1.055*std::pow(mapped, 1/2.4)-.055);
}

struct Samples { int centre, horizontal, vertical; };
} // namespace

int main(int argc, char** argv) {
    Validate();
    SceneContract();
    const int h = argc > 1 ? std::atoi(argv[1]) : 720;
    if (h != 720 && h != 1080) return 2;
    const int w = h*16/9;
    EngineHost host;
    std::string error;
    if (!host.Init("Rectangular PBR", w, h, false, error)) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 1;
    }
    auto& r = host.GetRenderer();
    std::printf("backend=%s %dx%d\n", host.GetWindow().UsesVulkan() ? "Vulkan" : "OpenGL", w, h);
    Check(host.GetWindow().UsesVulkan() == JudasVulkan::Requested(), "requested backend active");
    if (argc > 2) std::filesystem::create_directories(argv[2]);
    auto render = [&](const char* name, const RectAreaLight* light, float rough = 1,
                      float metal = 0, bool valid = true, bool sun = false, const DynamicLight* local = nullptr) {
        MaterialDefinition material;
        material.roughness = rough;
        material.metallic = metal;
        auto handle = r.CreateMaterial(material);
        Check(handle.IsValid(), "PBR receiver created");
        r.SetSceneAppearance(true, 1, {}, 1, {1,0,0,0}, false, {0,0,0});
        r.BeginFrame(w, h);
        CameraLens lens;
        lens.projection = CameraProjectionKind::Orthographic;
        lens.height = 6;
        r.SetCameraFrame(BuildCameraFrame({0,0,10}, {1,0,0,0}, 60, .1f, 100, lens, w, h));
        r.SetLighting({0,0,1}, glm::vec3(sun ? .3f : 0.f), glm::vec3(0));
        r.SetDynamicLights(local ? std::vector<DynamicLight>{*local} : std::vector<DynamicLight>{});
        Check(r.SetRectAreaLight(light) == valid, "publication status");
        r.SetMaterialBindings({{handle, {}}});
        r.DrawBox({0,0,-.1f}, {1,0,0,0}, {5,2.9f,.1f}, {1,1,1}, 1);
        r.EndFrame();
        std::vector<unsigned char> pixels;
        r.CaptureFrame(w, h, pixels);
        if (std::string(name) == "far") {
            // At this height several cell rays nearly coincide with the view
            // direction. An out-of-domain Fresnel pow can leave black specks.
            bool lit = true;
            for (int y = h/4; y < 3*h/4; ++y)
                for (int x = w/4; x < 3*w/4; ++x)
                    lit &= pixels.at((y*w+x)*3) > 0;
            Check(lit, "no black holes inside the lit receiver");
        }
        if (argc > 2) {
            const auto path = std::filesystem::path(argv[2]) / (std::string(name) + ".png");
            Check(WriteRgbPng(path.string(), w, h, pixels), "capture written");
        }
        host.GetWindow().SwapBuffers();
        r.SetMaterialBindings({});
        r.DestroyMaterial(handle);
        Check(glGetError() == GL_NO_ERROR, "graphics status");
        auto pixel = [&](int x, int y) {return int(pixels.at(((h/2+y)*w+w/2+x)*3));};
        Samples s{pixel(0,0), pixel(h/4,0), pixel(0,h/4)};
        std::printf("%s centre=%d horizontal=%d vertical=%d\n", name, s.centre, s.horizontal, s.vertical);
        return s;
    };

    RectAreaLight light;
    light.size = {3, .8f};
    light.centre.z = 1.5f;
    const auto wide = render("wide", &light);
    Check(std::abs(wide.centre - Reference(3,.8,1.5)) < 4, "centre agrees with independent area integral");
    auto changed = light;
    changed.size.y = -1;
    const auto invalid = render("invalid", &changed, 1, 0, false);
    changed = light;
    changed.direction.z = 1;
    const auto back = render("back", &changed);
    const auto off = render("off", nullptr);
    Check(off.centre == 0 && invalid.centre == 0 && back.centre == 0, "invalid, reversed and cleared emit no light");
    changed = light;
    changed.widthAxis = {0,1,0};
    const auto tall = render("tall", &changed);
    Check(wide.horizontal > wide.vertical + 10 && tall.vertical > tall.horizontal + 10 &&
          std::abs(wide.horizontal - tall.vertical) <= 2, "roll rotates the finite footprint");
    changed = light;
    changed.size.x = .8f;
    const auto small = render("small", &changed);
    Check(small.centre + 15 < wide.centre, "smaller area emits less at fixed radiance");
    changed = light;
    changed.centre.z = 4;
    const auto far = render("far", &changed);
    Check(far.centre + 20 < wide.centre && std::abs(far.centre - Reference(3,.8,4)) < 4,
          "falloff agrees with independent area integral");
    const auto glossy = render("glossy", &light, .55f, 1);
    const auto rough = render("rough", &light, 1, 1);
    Check(glossy.centre > rough.centre + 20, "metal roughness changes reflected radiance");
    const auto mixed = render("mixed", &light, 1, 0, true, true);
    Check(mixed.centre > wide.centre + 5, "directional light remains additive");
    DynamicLight local;
    local.position = {0,0,1.5f};
    const auto point = render("point", &light, 1, 0, true, false, &local);
    local.kind = LightKind::Spot;
    const auto spot = render("spot", &light, 1, 0, true, false, &local);
    Check(point.centre > wide.centre + 5 && spot.centre > wide.centre + 5 &&
          point.horizontal > spot.horizontal + 3, "point and spot remain additive with distinct cones");
    const auto cleared = render("cleared", nullptr);
    Check(cleared.centre == off.centre && cleared.horizontal == off.horizontal, "clear drops live emitter");
    std::printf("Rectangular PBR failures=%u\n", failures);
    return failures ? 1 : 0;
}
