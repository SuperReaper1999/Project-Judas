// Production submission controls: independent compositing answers and matched
// public batch/immediate paths. No renderer implementation is copied here.
#include "EngineHost.h"
#include "GraphicsApi.h"
#include "ScreenshotWriter.h"
#include "SkeletalAnimation.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <glm/gtc/matrix_transform.hpp>
#include <initializer_list>
#include <string>
#include <limits>
#include <vector>

namespace {
constexpr int Width = 640, Height = 360;
unsigned checks = 0, failures = 0;
using Pixels = std::vector<unsigned char>;
void Check(bool value, const char *message) {
    ++checks;
    failures += !value;
    std::printf("%s %s\n", value ? "PASS" : "FAIL", message);
    std::fflush(stdout);
}
glm::vec3 Pixel(const Pixels &image, int x = Width / 2, int y = Height / 2, int width = Width) {
    const auto offset = std::size_t(y * width + x) * 3;
    if (offset + 2 >= image.size())
        return {-1000, -1000, -1000};
    return {image[offset], image[offset + 1], image[offset + 2]};
}
double MeanDifference(const Pixels &a, const Pixels &b) {
    if (a.size() != b.size() || a.empty())
        return 1000;
    double sum = 0;
    for (std::size_t i = 0; i < a.size(); ++i)
        sum += std::abs(int(a[i]) - int(b[i]));
    return sum / double(a.size());
}
bool Near(glm::vec3 actual, glm::vec3 expected, float tolerance = 2) {
    return glm::all(glm::lessThanEqual(glm::abs(actual - expected), glm::vec3(tolerance)));
}
Pixels Capture(Renderer &r, int width = Width, int height = Height) {
    Pixels result;
    r.CaptureFrame(width, height, result);
    return result;
}
void Begin(Renderer &r, int width = Width, int height = Height, bool linear = false) {
    r.ResetStats();
    r.SetMaterialBindings({});
    r.SetSceneAppearance(linear, 1, {}, 1, {1, 0, 0, 0}, false, {0, 0, 0});
    r.ClearWeather();
    r.SetRenderLayer(0);
    r.SetRenderMask(kAllCategories);
    r.BeginFrame(width, height);
    CameraLens lens;
    lens.projection = CameraProjectionKind::Orthographic;
    lens.height = 6;
    r.SetCameraFrame(BuildCameraFrame({0, 0, 10}, {1, 0, 0, 0}, 60, .1f, 100, lens, width, height));
    r.SetDynamicLights({});
    r.SetLighting({0, 1, 0}, {0, 0, 0}, {1, 1, 1});
}
Pixels SpritePair(Renderer &r, TextureHandle texture, bool reversed, bool wrongOrder = false) {
    Begin(r);
    SpriteSettings bottom, top;
    bottom.size = {3, 3};
    top.size = {2, 2};
    top.order = wrongOrder ? -1 : 1;
    const auto red = [&] {
        r.QueueSprite(bottom, {0, 0, 0}, {1, 0, 0, 0}, {1, 1, 1}, texture, {1, 0, 0, 1}, 1);
    };
    const auto blue = [&] {
        r.QueueSprite(top, {0, 0, 0}, {1, 0, 0, 0}, {1, 1, 1}, texture, {0, 0, 1, .5f}, 2);
    };
    if (reversed) {
        blue();
        red();
    } else {
        red();
        blue();
    }
    r.FlushSprites();
    r.EndFrame();
    return Capture(r);
}
#if defined(JUDAS_VULKAN)
void CheckBurstPreparation(Renderer &r, TextureHandle texture) {
    if (!JudasVulkan::Active()) return;
    VisualBounds bounds;
    bounds.Include({-1, -1, -1});
    bounds.Include({1, 1, 1});
    for (bool linear : {false, true}) {
        Begin(r, Width, Height, linear);
        const auto before = JudasVulkan::Stats();
        r.SetRenderMask(0);
        r.DrawParticles({}, {}, texture);
        Check(JudasVulkan::Stats().pipelinesCreated == before.pipelinesCreated,
              "a masked empty emitter does not prepare a pipeline");
        r.SetRenderMask(kAllCategories);
        r.DrawParticles({}, {}, texture);
        const auto prepared = JudasVulkan::Stats();
        r.DrawParticles({}, {}, texture);
        Check(r.Stats().drawCalls == 0 && r.Stats().particlesSubmitted == 0 &&
                  r.Stats().particleEmittersConsidered == 0 && r.Stats().uploadedBytes == 0 &&
                  JudasVulkan::Stats().draws == before.draws,
              "empty emitters add no draws, uploads or visible particles");
        Check(prepared.pipelinesCreated == before.pipelinesCreated + 1 &&
                  JudasVulkan::Stats().pipelinesCreated == prepared.pipelinesCreated,
              "only the first empty emitter prepares the Vulkan pipeline per target format");
        r.DrawParticles({{{0, 0, 0}, 1, {1, 0, 0, 1}}}, bounds, texture);
        const auto burst = JudasVulkan::Stats();
        Check(burst.pipelinesCreated == prepared.pipelinesCreated &&
                  burst.draws == prepared.draws + 1 && r.Stats().particlesSubmitted == 1,
              "the first real billboard burst reuses the prepared Vulkan pipeline");
        r.EndFrame();
    }
}
#endif
Pixels Particles(Renderer &r, TextureHandle texture, bool reversed, bool swappedDepth = false) {
    Begin(r);
    ParticleBillboard red{{0, 0, 0}, 3, {1, 0, 0, 1}}, blue{{0, 0, 1}, 2, {0, 0, 1, .5f}};
    if (swappedDepth)
        std::swap(red.position.z, blue.position.z);
    VisualBounds bounds;
    bounds.Include({-2, -2, -1});
    bounds.Include({2, 2, 2});
    const std::vector<ParticleBillboard> input = reversed ? std::vector<ParticleBillboard>{blue, red}
                                                          : std::vector<ParticleBillboard>{red, blue};
    r.DrawParticles(input, bounds, texture);
    r.EndFrame();
    return Capture(r);
}
Pixels Materials(Renderer &r, const std::vector<MaterialHandle> &materials, bool batching) {
    r.SetBatchingEnabled(batching);
    Begin(r);
    r.SetSceneAppearance(true, 1, {}, 1, {1, 0, 0, 0}, false, {.025f, .03f, .04f});
    r.SetCamera(glm::lookAt(glm::vec3(7, 6, 11), glm::vec3(0, 0, 0), {0, 1, 0}),
                glm::perspective(glm::radians(55.f), float(Width) / Height, .1f, 100.f));
    r.SetLighting(glm::normalize(glm::vec3(.4f, 1, .2f)), {.8f, .7f, .6f}, {.14f, .17f, .2f});
    r.BeginMeshBatch();
    for (unsigned i = 0; i < 64; ++i) {
        MaterialBinding binding;
        binding.handle = materials[i % materials.size()];
        binding.overrides.roughness = .15f + float(i % 6) * .13f;
        r.SetMaterialBindings({binding});
        r.DrawBox({float(int(i % 8) - 4), 0, float(int(i / 8) - 4)},
                  glm::angleAxis(float(i % 5) * .23f, glm::vec3(0, 1, 0)),
                  {i % 3 ? .35f : -.35f, .3f + float(i % 5) * .04f, .35f},
                  {.7f + float(i % 3) * .1f, .8f, .9f});
    }
    r.EndMeshBatch();
    r.FlushMaterialBlends();
    r.EndFrame();
    return Capture(r);
}
MeshData Triangle() {
    MeshData data;
    data.vertices = {{{-1, -1, 0}, {0, 0, 1}, {0, 0}},
                     {{1, -1, 0}, {0, 0, 1}, {1, 0}},
                     {{0, 1, 0}, {0, 0, 1}, {.5f, 1}}};
    return data;
}

void CheckMeshCoverage(Renderer &r) {
    const auto mesh = r.CreateMesh(Triangle());
    const char *policy = std::getenv("JUDAS_SOLID_MESH");
    const bool specialised = r.Capabilities().modernTier && (!policy || std::string(policy) != "0");
    const auto draw = [&](MaterialBinding binding, float secondTint, glm::vec3 ambient,
                          bool batch = true) {
        Begin(r);
        r.SetLighting({0, 1, 0}, {}, ambient);
        r.SetMaterialBindings({binding});
        if (batch) r.BeginMeshBatch();
        for (float alpha : {1.f, secondTint})
            r.DrawMesh(mesh, {}, {1, 0, 0, 0}, {1, 1, 1}, {}, {1, 1, 1}, alpha);
        if (batch) r.EndMeshBatch();
        r.FlushMaterialBlends();
        r.EndFrame();
        return Capture(r);
    };
    r.SetBatchingEnabled(true);
    const glm::vec3 red{1, 0, 0}, blue{0, 0, 1};
    const auto reference = draw({}, 1, red, false);
    const auto solid = draw({}, 1, red);
    Check(Near(Pixel(reference), {255, 0, 0}) && reference == solid &&
              r.Stats().solidDraws == unsigned(specialised) && r.Stats().instancedDraws == 1,
          "fully covered instances match the general program with current lighting");
    const auto tinted = draw({}, .75f, blue);
    Check(r.Stats().solidDraws == 0 && r.Stats().instancedDraws == 1 &&
              Near(Pixel(tinted), {0, 0, 255}),
          "one fading instance keeps its whole batch on the general program");
    MaterialBinding binding;
    binding.overrides.baseColor = glm::vec4(1, 1, 1, .25f);
    draw(binding, 1, red);
    Check(r.Stats().solidDraws == 0, "material opacity overrides retain the general program");
    binding.overrides.alpha = MaterialAlpha::Mask;
    const auto hole = draw(binding, 1, red);
    Check(r.Stats().solidDraws == 0 && Near(Pixel(hole), {0, 0, 0}),
          "cutout override discards pixels after an opaque draw");
    // As in a tree with a solid trunk and masked canopy, the first
    // primitive alone is insufficient to classify the mesh.
    auto tree = Triangle();
    tree.indices = {0, 1, 2, 0, 1, 2};
    tree.primitives = {{0, 3}, {3, 3}};
    const auto mixed = r.CreateMesh(tree);
    Begin(r);
    r.SetMaterialBindings({{}, binding});
    r.BeginMeshBatch();
    r.DrawMesh(mixed, {}, {1, 0, 0, 0}, {1, 1, 1}, {}, red);
    r.EndMeshBatch();
    r.EndFrame();
    Check(mixed.IsValid() && r.Stats().solidDraws == 0 && r.Stats().drawCalls >= 2 &&
              Near(Pixel(Capture(r)), {255, 0, 0}),
          "a masked second primitive keeps the entire mesh on the general path");
    r.DestroyMesh(mixed);
    binding.overrides.alpha = MaterialAlpha::Blend;
    draw(binding, 1, blue);
    Check(r.Stats().solidDraws == 0, "sorted blends never use the solid program");
    binding = {};
    binding.hairShading = true;
    draw(binding, 1, red);
    Check(r.Stats().solidDraws == 0, "hair retains its original fragment program");
    const auto next = draw({}, 1, blue);
    Check(r.Stats().solidDraws == unsigned(specialised) && Near(Pixel(next), {0, 0, 255}),
          "a later opaque draw sees the updated lighting after a program switch");
    r.SetMaterialBindings({});
    r.DestroyMesh(mesh);
}

void CheckDistantGroups(Renderer &r, TextureHandle white) {
    const auto enabled = [](const char* name) {
        const auto* setting = std::getenv(name);
        return !setting || std::string(setting) != "0";
    };
    const auto* native = std::getenv("JUDAS_VULKAN_NATIVE_MESH");
    const bool grouped = r.Capabilities().modernTier && enabled("JUDAS_DISTANT_GROUPS") &&
        enabled("JUDAS_RENDER_BATCHING") && (!JudasVulkan::Active() ||
        (JudasVulkan::IndexedIndirectLimit() >= 4 && (!native || std::string(native) != "1")));
    auto triangle = Triangle();
    triangle.indices = {0, 1, 2};
    auto square = triangle;
    square.vertices[2].position.x = 1;
    square.vertices.push_back({{-1, 1, 0}, {0, 0, 1}, {0, 1}});
    square.indices = {0, 1, 2, 0, 2, 3};
    square.primitives.emplace_back(0, 6);
    std::array<MeshHandle, 4> mesh{r.CreateMesh(triangle), r.CreateMesh(square),
                                   r.CreateMesh(triangle), r.CreateMesh(square)};
    const glm::vec3 colours[] = {{1,0,0}, {0,1,0}, {0,0,1}, {1,1,0}};
    const auto frame = [&](float distance, bool batch, int barrier = 0) {
        Begin(r);
        r.SetCameraFrame(BuildCameraFrame({0,0,distance-20}, {1,0,0,0}, 60, .1f, 100, {}, Width, Height));
        if (batch) r.BeginMeshBatch();
        for (int i = 0; i < 4; ++i) {
            const float size = distance / 20;
            glm::vec3 scale{size, size, 1};
            if (barrier == 1 && i == 1) scale.x = -size;
            if (barrier == 5 && i == 1) scale = {5, 5, 1};
            MaterialBinding binding;
            binding.overrides.baseColor = glm::vec4(.25f, .5f, .75f, 1);
            r.DrawMeshBound(mesh[i], {(i * 4 - 6) * size, 0, -20}, {1,0,0,0}, scale,
                barrier == 2 && i == 1 ? white : TextureHandle{}, colours[i],
                barrier == 3 && i == 1 ? .75f : 1.f, nullptr, nullptr,
                barrier == 4 && i == 1 ? std::vector<MaterialBinding>{binding} : std::vector<MaterialBinding>{});
        }
        if (batch) r.EndMeshBatch();
        r.EndFrame();
        return Capture(r);
    };
    r.SetBatchingEnabled(true);
    const auto ordinary = frame(20, false);
    GLuint sentinel = 0;
    if (r.Capabilities().modernTier) {
        glGenBuffers(1, &sentinel);
        glBindBuffer(GL_DRAW_INDIRECT_BUFFER, sentinel);
    }
    const auto distant = frame(20, true);
    const auto stats = r.Stats();
    if (sentinel) {
        GLint binding = 0;
        glGetIntegerv(GL_DRAW_INDIRECT_BUFFER_BINDING, &binding);
        Check(GLuint(binding) == sentinel, "grouped submission restores the caller's indirect binding");
        glBindBuffer(GL_DRAW_INDIRECT_BUFFER, 0);
        glDeleteBuffers(1, &sentinel);
    }
    Check(stats.distantGroups == unsigned(grouped) && stats.distantCommands == (grouped ? 4u : 0u) &&
              stats.distantTriangles == (grouped ? 6u : 0u) && stats.drawCalls == (grouped ? 1u : 4u) &&
              stats.instances == 4 && stats.triangles == 6 && distant == ordinary,
          "distinct indexed ranges preserve every pixel, transform, tint and triangle");
    bool expected = true;
    for (int i = 0; i < 4; ++i)
        expected &= Near(Pixel(distant, 226+i*62, 180), colours[i]*255.f);
    Check(expected, "independent colour probes see all four distant objects in order");
    const auto near = frame(2, true);
    Check(r.Stats().distantCommands == 0 && r.Stats().drawCalls == 4 && near == frame(2, false),
          "near props take the ordinary path even at the same projected size");
    const char* barriers[] = {"mirrored winding", "texture handle", "fade", "material override", "large footprint"};
    for (int barrier : {1,2,3,4,5}) {
        const auto reference = frame(20, false, barrier);
        const auto result = frame(20, true, barrier);
        Check(r.Stats().distantCommands == (grouped ? 2u : 0u) && result == reference,
              (std::string("adjacent groups stop at a different ") + barriers[barrier-1]).c_str());
    }
    Begin(r);
    r.SetCameraFrame(BuildCameraFrame({0,0,20}, {1,0,0,0}, 60, .1f, 100, {}, Width, Height));
    r.BeginMeshBatch();
    for (int i = 0; i < 4; ++i)
        r.DrawMesh(mesh[i], {}, {1,0,0,0}, {1,1,1}, {}, colours[i]);
    r.EndMeshBatch();
    r.EndFrame();
    Check(r.Stats().distantCommands == (grouped ? 4u : 0u) && Near(Pixel(Capture(r)), {255,0,0}),
          "the first coplanar object still wins inside an indirect run");
    const auto original = mesh[1];
    mesh[1] = r.CloneImmutableMesh(original);
    r.DestroyMesh(original);
    MeshData read;
    Check(!r.ReadMeshForDiagnostics(original, read) && r.ReadMeshForDiagnostics(mesh[1], read) &&
              read.indices == square.indices && read.vertices.size() == 4 &&
              read.vertices[3].position == square.vertices[3].position && frame(20, true) == distant,
          "an immutable clone retains exactly its own slice after its original is destroyed");
    if (r.ShadowsEnabled()) {
        Begin(r);
        const auto caster = [&] {
            r.BeginMeshBatch();
            r.DrawMesh(mesh[1], {50,0,0}, {1,0,0,0}, {1,1,1}, {}, {1,1,1});
            r.DrawMesh(mesh[2], {52,0,0}, {1,0,0,0}, {1,1,1}, {}, {1,1,1});
            r.EndMeshBatch();
        };
        caster();
        const bool outside = !r.Stats().drawCalls;
        r.BeginShadowPass(0, glm::ortho(-3.f,3.f,-3.f,3.f,.1f,100.f) *
            glm::lookAt(glm::vec3(50,0,10),glm::vec3(50,0,0),glm::vec3(0,1,0)));
        const auto beforeUploads = r.Stats().uploadCalls;
        caster();
        if (!JudasVulkan::Active())
            Check(r.Stats().uploadCalls == beforeUploads,
                  "single shadow casters use model uniforms without instance uploads");
        GLint viewport[4];
        glGetIntegerv(GL_VIEWPORT, viewport);
        float depth = 1;
        glReadPixels(viewport[2]/2, viewport[3]/2, 1, 1, GL_DEPTH_COMPONENT, GL_FLOAT, &depth);
        r.EndShadowPass();
        r.EndFrame();
        Check(outside && depth < .9f && r.Stats().drawCalls == 2 && r.Stats().distantGroups == 0,
              "off-camera page slices still write independent light-view depth");
        if (!JudasVulkan::Active()) {
            const auto renderDepth = [&](bool batch, bool mirror) {
                Begin(r);
                r.BeginShadowPass(0, glm::ortho(-5.f,5.f,-2.f,2.f,.1f,100.f) *
                    glm::lookAt(glm::vec3(50,0,10),glm::vec3(50,0,0),glm::vec3(0,1,0)));
                if (batch) r.BeginMeshBatch();
                for (int i=0;i<4;++i)
                    r.DrawMesh(mesh[i], {47.f+2*i,0,float(i)}, {1,0,0,0},
                               {mirror && i==1 ? -1.f : 1.f,1,1}, {}, {1,1,1});
                if (batch) r.EndMeshBatch();
                glGetIntegerv(GL_VIEWPORT,viewport);
                std::vector<float> row(viewport[2]);
                glReadPixels(0,viewport[3]/2,viewport[2],1,GL_DEPTH_COMPONENT,GL_FLOAT,row.data());
                r.EndShadowPass();
                r.EndFrame();
                return row;
            };
            for (bool mirror : {false,true}) {
                const auto reference=renderDepth(false,mirror);
                const auto observed=renderDepth(true,mirror);
                bool covered=true;
                for (unsigned i=1;i<=4;++i) covered &= reference[reference.size()*i/5]<.9f;
                Check(covered && observed==reference && r.Stats().triangles==6 &&
                      r.Stats().drawCalls==(grouped && !mirror ? 1u : 4u) &&
                      !r.Stats().distantCommands,
                      "shadow page depth matches four separate transforms and respects winding boundaries");
            }
        }
    }
    auto changed = triangle.vertices;
    changed[2].position.y = -.5f;
    const bool updated = r.UpdateMeshVertices(mesh[2], changed);
    const auto edited = frame(20, true);
    Check(updated && r.Stats().distantCommands == (grouped ? 2u : 0u) &&
              edited != distant && edited == frame(20, false) &&
              r.ReadMeshForDiagnostics(mesh[2], read) && read.indices == triangle.indices &&
              read.vertices[2].position == changed[2].position &&
              r.ReadMeshForDiagnostics(mesh[3], read) && read.indices == square.indices &&
              read.vertices[2].position == square.vertices[2].position,
          "editing vertices detaches only that stream and leaves neighbouring geometry intact");
    for (auto handle : mesh) r.DestroyMesh(handle);
}

void CheckDepthSelection(Renderer &r) {
    const auto mesh = r.CreateMesh(Triangle());
    const auto* filter = std::getenv("JUDAS_FILTER_SINGLE_DEPTH");
    const bool filtered = !filter || std::string(filter) != "0";
    const bool modern = r.Capabilities().modernTier;
    // The same large object covers 180 x 180 or 90 x 90 pixels.
    for (int scenario : {0, 1, 2}) {
        const bool mixed = scenario != 0;
        const int divisor = scenario == 2 ? 2 : 1;
        const int width = Width / divisor, height = Height / divisor;
        Begin(r, width, height);
        r.SetBatchingEnabled(true);
        r.BeginMeshBatch();
        // 256 cheap instances activate the dense prepass. A material key
        // separates small draws even when they share the same source mesh.
        for (int i = 0; i < 256; ++i) {
            MaterialBinding binding;
            const int key = mixed && i == 255 ? 254 : i;
            binding.overrides.roughness = .25f + float(key) * .001f;
            r.SetMaterialBindings({binding});
            const float size = mixed && i == 253 ? 1.5f : .1f;
            const glm::vec3 tint = i ? glm::vec3(0, 0, 1) : glm::vec3(1, 0, 0);
            r.DrawMesh(mesh, {}, {1, 0, 0, 0}, {size, size, 1}, {}, tint, 1);
        }
        r.EndMeshBatch();
        r.EndFrame();
        const auto &stats = r.Stats();
        const unsigned singles = mixed ? 254 : 256;
        const unsigned retained = !modern ? 0 : filtered ? unsigned(mixed && divisor == 1) : singles;
        const unsigned repeated = modern && mixed ? 1 : 0;
        Check(stats.singleDepthDraws == retained && stats.depthDraws == retained + repeated &&
                  stats.depthTriangles == retained + repeated * 2,
              "dense prepass uses projected pixels for singletons and keeps repeated batches");
        Check(stats.instancedDraws == stats.depthDraws + singles + unsigned(mixed) &&
                  stats.triangles == stats.depthTriangles + 256 &&
                  Near(Pixel(Capture(r, width, height), width / 2, height / 2, width), {255, 0, 0}),
              "every colour instance remains and the first coplanar surface still wins");
    }
    r.SetMaterialBindings({});
    r.DestroyMesh(mesh);
}

void CheckCoplanarMaterials(Renderer &r, const std::filesystem::path &out) {
    MaterialDefinition opaque;
    opaque.model = MaterialModel::Unlit;
    opaque.baseColor = {1, 0, 0, 1};
    auto masked = opaque;
    masked.baseColor = {0, 1, 0, 1};
    masked.alpha = MaterialAlpha::Mask;
    masked.alphaCutoff = .5f;
    const auto red = r.CreateMaterial(opaque);
    const auto green = r.CreateMaterial(masked);
    const auto mesh = r.CreateMesh(Triangle());
    Check(red.IsValid() && green.IsValid() && mesh.IsValid(), "coplanar material fixtures upload");
    const auto render = [&](std::initializer_list<MaterialHandle> materials, const char *name,
                            float maskDepth = 0, float maskAlpha = 1) {
        r.SetBatchingEnabled(true);
        Begin(r);
        r.SetSceneAppearance(true, 1, {}, 1, {1, 0, 0, 0}, false, {0, 0, 0});
        r.BeginMeshBatch();
        for (const auto material : materials) {
            const bool maskDraw = material.id == green.id;
            r.SetMaterialBindings({{material, {}}});
            r.DrawMesh(mesh, {0, 0, maskDraw ? maskDepth : 0}, {1, 0, 0, 0}, {1, 1, 1},
                       {}, {1, 1, 1}, maskDraw ? maskAlpha : 1);
        }
        r.EndMeshBatch();
        r.FlushMaterialBlends();
        r.EndFrame();
        auto pixels = Capture(r);
        WriteRgbPng((out / (std::string("coplanar-") + name + ".png")).string(), Width, Height, pixels);
        return pixels;
    };
    const auto opaqueOnly = render({red}, "opaque-only");
    const auto maskedOnly = render({green}, "mask-only");
    Check(Pixel(opaqueOnly).r > 150 && Pixel(opaqueOnly).g < 2 &&
              Pixel(maskedOnly).g > 150 && Pixel(maskedOnly).r < 2,
          "isolated opaque and alpha-masked controls render distinct surfaces");
    Check(render({red, green}, "opaque-then-mask") == maskedOnly,
          "coplanar alpha-masked surface retains precedence when opaque is submitted first");
    Check(render({green, red}, "mask-then-opaque") == maskedOnly,
          "coplanar alpha-masked surface retains precedence in reverse submission order");
    Check(Near(Pixel(render({red, green}, "closer-mask", .01f)), Pixel(maskedOnly)),
          "closer alpha-masked surface wins the depth test");
    Check(render({red, green}, "cutout-mask", 0, .25f) == opaqueOnly,
          "alpha-masked surface below its cutoff leaves the coplanar opaque surface visible");
    opaque.baseColor = {0, 0, 1, 1};
    const auto blue = r.CreateMaterial(opaque);
    opaque.doubleSided = !opaque.doubleSided;
    const auto twoSidedVariant = r.CreateMaterial(opaque);
    for (auto second : {blue, twoSidedVariant}) {
      for (bool redFirst : {true, false}) {
        Begin(r);
        r.SetSceneAppearance(true, 1, {}, 1, {1, 0, 0, 0}, false, {0, 0, 0});
        r.BeginMeshBatch();
        for (auto material : {redFirst ? red : second, redFirst ? second : red}) {
            r.SetMaterialBindings({{material, {}}});
            for (int i = 0; i < 128; ++i)
                r.DrawMesh(mesh, {}, {1, 0, 0, 0}, {1, 1, 1}, {}, {1, 1, 1}, 1);
        }
        r.EndMeshBatch();
        const bool joined = second.id == blue.id && !JudasVulkan::Active();
        const unsigned depth = r.Capabilities().modernTier ? (joined ? 1u : 2u) : 0u;
        Check(r.Stats().instancedDraws == 2 + depth &&
                  r.Stats().singleDepthDraws == 0 &&
                  r.Stats().depthDraws == depth &&
                  r.Stats().depthTriangles == (r.Capabilities().modernTier ? 256u : 0u),
              "modern GL joins compatible depth batches only and retains both colour draws");
        r.EndFrame();
        const auto pixel = Pixel(Capture(r));
        Check(redFirst ? pixel.r > 150 && pixel.b < 2 : pixel.b > 150 && pixel.r < 2,
              "dense coplanar batches preserve the first surface in either order");
    }
    }
    MaterialDefinition finish;
    finish.baseColor = {1, .05f, .1f, 1};
    const auto warm = r.CreateMaterial(finish);
    finish.baseColor = {.1f, .05f, 1, 1};
    finish.metallic = .45f;
    finish.roughness = .25f;
    const auto cool = r.CreateMaterial(finish);
    const auto surfaces = [&](bool split) {
        Begin(r);
        r.SetLighting({0, 0, 1}, {.4f, .4f, .4f}, {.3f, .3f, .3f});
        r.BeginMeshBatch();
        for (auto handle : {warm, cool}) {
            MaterialBinding binding{handle, {}};
            if (split) binding.overrides.normalStrength = 1.f;
            r.SetMaterialBindings({binding});
            for (float y : {-.45f, .45f})
                r.DrawMesh(mesh, {handle.id == warm.id ? -.5f : .5f, y, 0},
                           {1, 0, 0, 0}, {.4f, .4f, 1}, {}, {1, 1, 1}, 1);
        }
        r.EndMeshBatch();
        r.EndFrame();
        return Capture(r);
    };
    const auto separate = surfaces(true);
    Check(r.Stats().instancedDraws == 2, "material overrides keep separate PBR draws");
    const auto shared = surfaces(false);
    const auto *policy = std::getenv("JUDAS_SOLID_MESH");
    const bool merge = r.Capabilities().modernTier && !JudasVulkan::Active() &&
                       (!policy || std::string(policy) != "0");
    Check(shared == separate && r.Stats().instancedDraws == (merge ? 1u : 2u),
          "per-instance PBR factors preserve the separate draw image");
    Check(surfaces(true) == separate, "surface factors do not leak into subsequent draws");
    r.DestroyMaterial(warm);
    r.DestroyMaterial(cool);
    r.DestroyMaterial(twoSidedVariant);
    r.DestroyMaterial(blue);
    r.SetMaterialBindings({});
    r.DestroyMesh(mesh);
    r.DestroyMaterial(red);
    r.DestroyMaterial(green);
}
} // namespace

int main(int argc, char **argv) {
    const auto out = std::filesystem::absolute(argc > 1 ? argv[1] : ".cache/renderer-v2-submission");
    std::filesystem::create_directories(out);
    EngineHost host;
    std::string error;
    if (!host.Init("Renderer V2 submission controls", Width, Height, false, error)) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 1;
    }
    GraphicsSetSwapInterval(0);
    auto &r = host.GetRenderer();
    TextureData white;
    white.width = white.height = 1;
    white.pixels = {255, 255, 255, 255};
    const auto texture = r.CreateTexture(white);
    Check(texture.IsValid(), "ordinary shared texture is created through the renderer owner");
    const auto ordered = SpritePair(r, texture, false);
    const auto reversed = SpritePair(r, texture, true);
    const auto wrong = SpritePair(r, texture, false, true);
    Check(Near(Pixel(ordered), {127.5f, 0, 127.5f}),
          "sprite ordering reproduces independently known opaque-red / half-blue compositing");
    Check(MeanDifference(ordered, reversed) == 0,
          "insertion permutation preserves explicit sprite layer/order/identity compositing");
    Check(Near(Pixel(wrong), {255, 0, 0}) && glm::length(Pixel(wrong) - Pixel(ordered)) > 100,
          "negative order control changes real pixels rather than merely reported draw counts");
    WriteRgbPng((out / "sprites.png").string(), Width, Height, ordered);

#if defined(JUDAS_VULKAN)
    CheckBurstPreparation(r, texture);
#endif
    const auto particles = Particles(r, texture, false);
    const auto particlesReversed = Particles(r, texture, true);
    const auto wrongDepth = Particles(r, texture, false, true);
    Check(Near(Pixel(particles), {127.5f, 0, 127.5f}),
          "generic particle presentation reproduces the same independent alpha-compositing answer");
    Check(MeanDifference(particles, particlesReversed) == 0,
          "particle input permutation retains actual camera-depth ordering");
    Check(Near(Pixel(wrongDepth), {255, 0, 0}) &&
              glm::length(Pixel(wrongDepth) - Pixel(particles)) > 100,
          "negative particle-depth control produces the independently different front-most result");
    Check(r.Stats().particlesSubmitted == 2, "particle control exercises two real presented particles");
    WriteRgbPng((out / "particles.png").string(), Width, Height, particles);

    {
        unsigned created=0,destroyed=0;
        r.SetResourceTrace([&](const ResourceTraceEvent& event){
            created+=event.point==ResourceTracePoint::TextureCreated;
            destroyed+=event.point==ResourceTracePoint::TextureDestroyed;
        });
        MaterialDefinition image;image.model=MaterialModel::PBR;
        image.maps[0].embedded=white;image.maps[0].embedded.pixels={13,57,93,251};
        auto first=r.CreateMaterial(image),second=r.CreateMaterial(image);
        std::printf("IMAGE_LEASE_COUNTS initial %u %u valid %d %d\n",created,destroyed,first.IsValid(),second.IsValid());
        Check(first.IsValid()&&second.IsValid()&&created==1,"identical immutable material images share one GPU allocation");
        r.DestroyMaterial(first);
        Check(destroyed==0,"releasing one material retains the other image owner");
        auto different=image;different.maps[0].embedded.pixels[0]=127;
        auto third=r.CreateMaterial(different);
        auto linear=image;linear.model=MaterialModel::Legacy;
        auto fourth=r.CreateMaterial(linear);
        std::printf("IMAGE_LEASE_COUNTS distinct %u %u\n",created,destroyed);
        Check(created==3,"different image content and colour space retain independent GPU storage");
        r.DestroyMaterial(second);r.DestroyMaterial(third);r.DestroyMaterial(fourth);
        std::printf("IMAGE_LEASE_COUNTS released %u %u\n",created,destroyed);
        Check(destroyed==3,"last material owners release all immutable image storage");
        auto meshData=Triangle();meshData.materials={image};
        auto mesh=r.CreateMesh(meshData);
        auto uploads=created;
        Check(r.UploadMeshMap(mesh,meshData,0,0)&&created==uploads,"reuploading an owned map reuses storage without leaking its lease");
        auto peer=r.CreateMaterial(image);
        auto instance=r.CloneImmutableMesh(mesh);
        Check(instance.IsValid()&&!r.UpdateMeshVertices(mesh,meshData.vertices)&&!r.UpdateMeshVertices(instance,meshData.vertices),"shared immutable geometry refuses dynamic writes through either owner");
        r.DestroyMesh(mesh);
        Begin(r);r.DrawMesh(instance,{0,0,0},{1,0,0,0},{1,1,1},{},{1,1,1},1);r.EndFrame();
        Check(r.Stats().drawCalls==1,"immutable geometry remains drawable after its original owner retires");
        r.DestroyMesh(instance);
        Check(destroyed+1==created,"mesh retirement preserves a surviving material image lease");
        r.DestroyMaterial(peer);
        Check(created==destroyed,"mesh and direct material image lifecycles balance exactly");
        r.SetResourceTrace({});
    }

    // A neutral metallic/roughness texture forces the general shader without
    // changing the two factors. Compare both paths with colour, emission,
    // normal and occlusion maps, including mirrored and nonuniform instances.
    {
        MaterialDefinition plain;
        plain.model = MaterialModel::PBR;
        plain.metallic = .37f;
        plain.emissive = {.03f, .01f, .02f};
        plain.emissiveIntensity = .5f;
        const auto pixel = [&](unsigned index, unsigned char red, unsigned char green, unsigned char blue) {
            auto& image = plain.maps[index].embedded;
            image.width = image.height = 1;
            image.pixels = {red, green, blue, 255};
        };
        pixel(0, 198, 133, 111);
        pixel(2, 142, 120, 251);
        pixel(3, 165, 165, 165);
        const auto simple = r.CreateMaterial(plain);
        pixel(1, 255, 255, 255);
        const auto mapped = r.CreateMaterial(plain);
        pixel(1, 255, 64, 0);
        const auto changed = r.CreateMaterial(plain);
        const auto reference = Materials(r, {mapped}, true);
        Check(simple.IsValid() && mapped.IsValid() && changed.IsValid() &&
                  MeanDifference(reference, Materials(r, {changed}, true)) > .01,
              "non-neutral metallic/roughness map changes visible PBR pixels");
        Check(MeanDifference(reference, Materials(r, {simple}, true)) < .01,
              "opaque PBR matches equivalent neutral mapped material");
        r.SetMaterialBindings({});
        for(auto material : {simple, mapped, changed})
            r.DestroyMaterial(material);
    }

    std::vector<MaterialHandle> materials;
    for (unsigned i = 0; i < 8; ++i) {
        MaterialDefinition material;
        material.model = MaterialModel::PBR;
        material.baseColor = {.2f + float(i % 4) * .2f, .35f, .75f - float(i % 3) * .2f, 1};
        material.metallic = float(i % 3) * .3f;
        material.maps[2].embedded.width = material.maps[2].embedded.height = 2;
        material.maps[2].embedded.pixels = {136, 128, 254, 255, 120, 128, 254, 255,
                                            128, 136, 254, 255, 128, 120, 254, 255};
        materials.push_back(r.CreateMaterial(material));
    }
    const auto immediate = Materials(r, materials, false);
    const auto immediateDraws = r.Stats().drawCalls;
    const auto batched = Materials(r, materials, true);
    Check(MeanDifference(immediate, batched) < .02,
          "mixed normal-mapped PBR material overrides, mirrored and nonuniform transforms retain "
          "matched pixels");
    Check(r.Stats().instances == 64 && r.Stats().instancedDraws > 0 &&
              r.Stats().drawCalls < immediateDraws,
          "mixed-material control exercises actual bounded instanced submission with all 64 instances");
    WriteRgbPng((out / "mixed.png").string(), Width, Height, batched);
    CheckMeshCoverage(r);
    CheckDistantGroups(r, texture);
    CheckDepthSelection(r);
    CheckCoplanarMaterials(r, out);
    r.SetMaterialBindings({});
    for (auto material : materials)
        r.DestroyMaterial(material);

    auto old = r.CreateMesh(Triangle());
    r.DestroyMesh(old);
    const auto replacement = r.CreateMesh(Triangle());
    Begin(r);
    r.BeginMeshBatch();
    r.DrawMesh(old, {0, 0, 0}, {1, 0, 0, 0}, {1, 1, 1}, {}, {1, 0, 0}, 1);
    r.EndMeshBatch();
    r.EndFrame();
    Check(r.Stats().drawCalls == 0 && Near(Pixel(Capture(r)), {0, 0, 0}),
          "destroyed mesh generation cannot alias replacement resources through a queued draw");
    Begin(r);
    r.BeginMeshBatch();
    r.DrawMesh(replacement, {0, 0, 0}, {1, 0, 0, 0}, {1, 1, 1}, {}, {1, 0, 0}, 1);
    r.EndMeshBatch();
    r.EndFrame();
    Check(r.Stats().drawCalls > 0 && Pixel(Capture(r)).x > 200,
          "replacement mesh positive control draws using its new live generation");
    r.DestroyMesh(replacement);
    {
        auto data=Triangle();data.indices={0,1,2};data.primitives={{0,3,-1}};
        auto skeleton=std::make_shared<SkeletalAsset>();auto& s=skeleton->skeleton;
        s.names={"first","second"};s.parents={-1,-1};s.order={0,1};s.rest.local.resize(2);s.skinNodes={0,1};s.inverseBind.assign(2,glm::mat4(1));
        data.skeletal=skeleton;data.skinVertices.resize(data.vertices.size());
        for(auto& v:data.skinVertices){v.joints=glm::uvec4(0);v.weights={1,0,0,0};v.joints1=glm::uvec4(0);v.weights1=glm::vec4(0);}
        const auto handle=r.CreateMesh(data);Check(handle.IsValid(),"original detailed-skin topology fixture uploads");
        std::vector<glm::mat4> palette={glm::mat4(1),glm::translate(glm::mat4(1),glm::vec3(4,0,0))};
        auto draw=[&](){Begin(r);r.DrawMesh(handle,{0,0,0},{1,0,0,0},{1,1,1},{},{1,0,0},1,&palette);r.EndFrame();return Capture(r);};
        Check(Pixel(draw()).x>200,"original physical section palette renders at the authored location");
        for(auto& v:data.skinVertices)v.joints=glm::uvec4(1);
        Check(r.UpdateMeshSkinTopology(handle,data.indices,data.skinVertices,data.primitives),"physical tearing updates skin weights without replacing the mesh handle or materials");
        Check(Near(Pixel(draw()),{0,0,0}),"actual GPU pixels follow updated section weights instead of stale pre-fracture bindings");
        auto invalid=data.skinVertices;invalid[0].joints.x=99;
        Check(!r.UpdateMeshSkinTopology(handle,data.indices,invalid,data.primitives)&&Near(Pixel(draw()),{0,0,0}),"invalid topology update rejects transactionally and preserves the previous GPU state");
        Check(r.UpdateMeshSkinTopology(handle,{}, {},{}),"complete physical removal can publish an empty indexed skin without resurrecting nonindexed triangles");
        Check(Near(Pixel(draw()),{0,0,0}),"fully removed physical exterior produces no stale GPU geometry");
        Check(r.UpdateMeshSkinTopology(handle,data.indices,data.skinVertices,data.primitives),"cold-restored visible topology can reuse the same resident exterior");
        r.DestroyMesh(handle);
        Check(!r.UpdateMeshSkinTopology(handle,data.indices,data.skinVertices,data.primitives),"retired skin handles cannot modify later mesh generations");
    }

    {
        auto data=Triangle();data.indices={0,1,2};data.primitives={{0,3,-1}};
        auto skeleton=std::make_shared<SkeletalAsset>();auto& sk=skeleton->skeleton;
        sk.names={"owner","neighbour"};sk.parents={-1,-1};sk.order={0,1};sk.rest.local.resize(2);sk.skinNodes={0,1};sk.inverseBind.assign(2,glm::mat4(1));
        data.skeletal=skeleton;data.skinVertices.resize(data.vertices.size());
        for(auto& v:data.skinVertices){v.joints={0,1,0,0};v.weights={.5f,.5f,0,0};v.joints1=glm::uvec4(0);v.weights1=glm::vec4(0);}
        const auto handle=r.CreateMesh(data);
        std::vector<glm::mat4> palette={glm::mat4(1),glm::translate(glm::mat4(1),glm::vec3(8,0,0))};
        auto draw=[&](){Begin(r);r.DrawMesh(handle,{0,0,0},{1,0,0,0},{1,1,1},{},{1,0,0},1,&palette);r.EndFrame();return Capture(r);};
        Check(r.UpdateMeshStructuralSections(handle,{0,0})&&Near(Pixel(draw()),{0,0,0}),"connected resident influences retain the physical blend");
        auto independent=r.CloneImmutableMesh(handle);
        Check(r.UpdateMeshStructuralSections(independent,{0,1}),"immutable geometry clone accepts independent fracture ownership");
        Begin(r);r.DrawMesh(independent,{0,0,0},{1,0,0,0},{1,1,1},{},{1,0,0},1,&palette);r.EndFrame();
        Check(Pixel(Capture(r)).x>200&&Near(Pixel(draw()),{0,0,0}),"fracturing one geometry instance leaves its intact sibling pixels unchanged");
        r.DestroyMesh(independent);
        Check(r.UpdateMeshStructuralSections(handle,{0,1})&&Pixel(draw()).x>200,"separation updates actual pixels immediately without a vertex/index upload");
        Check(!r.UpdateMeshStructuralSections(handle,{0,2})&&Pixel(draw()).x>200,"invalid section IDs reject transactionally");
        Check(!r.UpdateMeshStructuralSections(handle,{0})&&Pixel(draw()).x>200,"wrong section count preserves published ownership");
        Check(r.UpdateMeshStructuralSections(handle,{-1,1})&&Near(Pixel(draw()),{0,0,0}),"removed physical owner clips its complete triangle immediately");
        Check(r.Stats().drawCalls==0,"fully removed material groups submit no invisible structural triangles");
        Check(r.UpdateMeshStructuralSections(handle,{-1,-1})&&Near(Pixel(draw()),{0,0,0})&&r.Stats().drawCalls==0,"fully removed structural meshes do no draw work while retaining restorable geometry");
        Check(r.UpdateMeshStructuralSections(handle,{0,1})&&Pixel(draw()).x>200,"cold-restored resident ownership reveals the original geometry again");
#if !defined(__ANDROID__) && !defined(__EMSCRIPTEN__)
        auto depth=[&](){r.BeginShadowPass(0,glm::ortho(-3.f,3.f,-3.f,3.f,.1f,100.f)*glm::lookAt(glm::vec3(0,0,10),glm::vec3(0),glm::vec3(0,1,0)));r.DrawMesh(handle,{0,0,0},{1,0,0,0},{1,1,1},{},{1,0,0},1,&palette);GLint viewport[4];glGetIntegerv(GL_VIEWPORT,viewport);float value=1;glReadPixels(viewport[2]/2,viewport[3]/2,1,1,GL_DEPTH_COMPONENT,GL_FLOAT,&value);r.EndShadowPass();return value;};
        Check(depth()<.9f,"resident separated owner casts the current shadow silhouette");
        Check(r.UpdateMeshStructuralSections(handle,{-1,1})&&depth()>.999f,"removed owner stops casting shadow in the same publication");
#endif
        r.DestroyMesh(handle);
        Check(!r.UpdateMeshStructuralSections(handle,{0,1}),"retired handles cannot publish section state into reused meshes");
    }

    {
        auto data=Triangle();data.indices={0,1,2};data.primitives={{0,3,-1}};
        auto skeleton=std::make_shared<SkeletalAsset>();auto& sk=skeleton->skeleton;
        for(unsigned i=0;i<256;++i){sk.names.push_back(std::to_string(i));sk.parents.push_back(-1);sk.order.push_back(i);sk.skinNodes.push_back(i);sk.rest.local.emplace_back();sk.inverseBind.emplace_back(1);}
        data.skeletal=skeleton;data.skinVertices.resize(3);
        for(auto& v:data.skinVertices){v.joints=glm::uvec4(255);v.weights={1,0,0,0};v.joints1={255,0,0,0};v.weights1=glm::vec4(0);}
        auto handle=r.CreateMesh(data);std::vector<int> state(256,0);std::vector<glm::mat4> pose(256,glm::mat4(1));
        auto draw=[&](){Begin(r);r.DrawMesh(handle,{0,0,0},{1,0,0,0},{1,1,1},{},{1,0,0},1,&pose);r.EndFrame();return Capture(r);};
        Check(r.UpdateMeshStructuralSections(handle,state)&&Pixel(draw()).x>200,"portable packed ownership reaches physical section255");
        state[255]=-1;Check(r.UpdateMeshStructuralSections(handle,state)&&Near(Pixel(draw()),{0,0,0}),"last packed section removal reaches the actual GPU vertex path");
        r.DestroyMesh(handle);
        data.skinVertices[0].joints1.x=0;handle=r.CreateMesh(data);
        Check(!r.UpdateMeshStructuralSections(handle,state),"mixed owners within one physical face cannot publish a partial clipping convention");
        r.DestroyMesh(handle);
    }

    {
        auto data=Triangle();const auto face=data.vertices;data.vertices.insert(data.vertices.end(),face.begin(),face.end());data.indices={0,1,2,3,4,5};data.primitives={{0,6,-1}};
        auto skeleton=std::make_shared<SkeletalAsset>();auto& sk=skeleton->skeleton;sk.names={"first","second"};sk.parents={-1,-1};sk.order={0,1};sk.rest.local.resize(2);sk.skinNodes={0,1};sk.inverseBind.assign(2,glm::mat4(1));
        data.skeletal=skeleton;data.skinVertices.resize(6);
        for(unsigned i=0;i<6;++i){auto& v=data.skinVertices[i];const unsigned owner=i/3;v.joints=glm::uvec4(owner);v.weights={1,0,0,0};v.joints1={owner,0,0,0};v.weights1=glm::vec4(0);}
        auto handle=r.CreateMesh(data);std::vector<glm::mat4> pose={glm::mat4(1),glm::translate(glm::mat4(1),glm::vec3(8,0,0))};
        auto draw=[&](){Begin(r);r.DrawMesh(handle,{0,0,0},{1,0,0,0},{1,1,1},{},{1,0,0},1,&pose);r.EndFrame();return Capture(r);};
        Check(r.UpdateMeshStructuralSections(handle,{0,1})&&Pixel(draw()).x>200,"mixed-owner material retains its live near triangle");
        Check(r.UpdateMeshStructuralSections(handle,{-1,1})&&Near(Pixel(draw()),{0,0,0})&&r.Stats().drawCalls==1,"actual vertex shader removes one owner while another keeps the material submitted");
        Check(r.UpdateMeshStructuralSections(handle,{0,-1})&&Pixel(draw()).x>200,"mixed-owner restoration preserves the surviving geometry without rebuilding indices");
#if !defined(__ANDROID__) && !defined(__EMSCRIPTEN__)
        auto depth=[&](){r.BeginShadowPass(0,glm::ortho(-3.f,3.f,-3.f,3.f,.1f,100.f)*glm::lookAt(glm::vec3(0,0,10),glm::vec3(0),glm::vec3(0,1,0)));r.DrawMesh(handle,{0,0,0},{1,0,0,0},{1,1,1},{},{1,0,0},1,&pose);GLint vp[4];glGetIntegerv(GL_VIEWPORT,vp);float value=1;glReadPixels(vp[2]/2,vp[3]/2,1,1,GL_DEPTH_COMPONENT,GL_FLOAT,&value);r.EndShadowPass();return value;};
        Check(depth()<.9f,"mixed-owner material casts its live near shadow");
        Check(r.UpdateMeshStructuralSections(handle,{-1,1})&&depth()>.999f,"actual shadow vertex shader removes only the failed owner inside a surviving draw");
#endif
        r.DestroyMesh(handle);
    }

    const auto target = r.CreateRenderTarget(320, 180, error);
    Check(target.IsValid(), "independent secondary render target is created");
    Begin(r);
    SpriteSettings sprite;
    sprite.size = {2, 2};
    r.QueueSprite(sprite, {0, 0, 0}, {1, 0, 0, 0}, {1, 1, 1}, texture, {1, 0, 0, 1}, 1);
    r.FlushSprites();
    Check(r.BeginRenderTarget(target), "secondary view begins after primary sprite submission");
    CameraLens lens;
    lens.projection = CameraProjectionKind::Orthographic;
    lens.height = 6;
    r.SetCameraFrame(BuildCameraFrame({0, 0, 10}, {1, 0, 0, 0}, 60, .1f, 100, lens, 320, 180));
    r.QueueSprite(sprite, {0, 0, 0}, {1, 0, 0, 0}, {1, 1, 1}, texture, {0, 1, 0, 1}, 2);
    r.FlushSprites();
    const auto secondary = Capture(r, 320, 180);
    r.EndRenderTarget();
    r.EndFrame();
    Check(Near(Pixel(Capture(r)), {255, 0, 0}) && Near(Pixel(secondary, 160, 90, 320), {0, 255, 0}),
          "sprite queues and colour state remain isolated across actual primary and secondary targets");
    Begin(r);
    const auto validView=r.ViewMatrix(),validProjection=r.ProjectionMatrix();
    r.SetCamera(glm::mat4(0),validProjection);
    auto invalidProjection=validProjection;invalidProjection[0][0]=std::numeric_limits<float>::quiet_NaN();
    r.SetCamera(validView,invalidProjection);
    r.QueueSprite(sprite,{0,0,0},{1,0,0,0},{1,1,1},texture,{0,0,1,1},3);
    r.FlushSprites();r.EndFrame();
    Check(r.ViewMatrix()==validView&&r.ProjectionMatrix()==validProjection&&Near(Pixel(Capture(r)),{0,0,255}),
          "rejected camera input preserves coherent public matrices, culling and actual GPU pixels");
    Check(r.BeginRenderTarget(target),"target scope remains available for shadow failure controls");
    const auto beforeInvalidShadow=r.RenderTargetDiagnostics();
    r.BeginShadowPass(kShadowMapCount,glm::mat4(1));r.EndShadowPass();
    auto invalidShadow=glm::mat4(1);invalidShadow[0][0]=std::numeric_limits<float>::quiet_NaN();
    r.BeginShadowPass(0,invalidShadow);r.EndShadowPass();
    const auto afterInvalidShadow=r.RenderTargetDiagnostics();
    Check(beforeInvalidShadow.viewport==afterInvalidShadow.viewport&&!afterInvalidShadow.defaultFramebuffer&&afterInvalidShadow.passActive,
          "invalid shadow scopes cannot reset an active target framebuffer or viewport");
    r.EndRenderTarget();
    r.DestroyRenderTarget(target);
    r.DestroyTexture(texture);
    Check(glGetError() == GL_NO_ERROR,
          "no graphics errors after submission, generation reuse and target retirement");
    std::printf("Renderer V2 submission: %u checks, %u failures\n", checks, failures);
    return failures ? 1 : 0;
}
