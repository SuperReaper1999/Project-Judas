// Optional integration mode of judas_asset_pipeline_tests. Use a fresh root.
#include "GraphicsApi.h"
#include <chrono>
#include <cstdlib>
#include <thread>

static int CheckColourResidency(const std::filesystem::path& root, int height) {
  const int width = height * 16 / 9;
  const auto dir = root / "Assets";
  if (!std::filesystem::create_directories(dir)) {
    puts("Expected a fresh output directory");
    return 1;
  }
  std::string error;
  size_t created = 0, destroyed = 0;
  EngineHost host;
  auto trace = [&](const ResourceTraceEvent& event) {
    if (event.point == ResourceTracePoint::TextureCreated) created += event.bytes;
    if (event.point == ResourceTracePoint::TextureDestroyed) destroyed += event.bytes;
  };
  if (!host.Init("Cooked colour residency", width, height, false, error, trace)) {
    puts(error.c_str());
    return 1;
  }
  printf("backend=%s target=%dx%d\n", host.GetWindow().UsesVulkan() ? "Vulkan" : "GL", width, height);
  host.OpenProjectAssets(root.string(), dir.string());
  auto& resources = host.Resources();
  auto& renderer = host.GetRenderer();
  printf("device=%s profile=%s\n", renderer.Capabilities().renderer.c_str(),
         renderer.Capabilities().profile.c_str());
  resources.SetBlockingMode(true);
  TextureData source;
  source.width = 127;
  source.height = 65;
  Bytes rgb;
  for (int y = 0; y < source.height; ++y)
    for (int x = 0; x < source.width; ++x) {
      const uint8_t c = (x + y) % 2 ? 255 : 0;
      source.pixels.insert(source.pixels.end(), {c, 75, 160, 255});
      rgb.insert(rgb.end(), {c, 75, 160});
    }
  AssetCookSettings settings;
  settings.textureMode = 1;
  Bytes encoded;
  AssetRecord colour, raw, surface;
  const auto file = dir / "pattern.judastex";
  const auto mat = dir / "surface.judasmat";
  const auto png = dir / "pattern.png";
  if (!CookTextureAsset(source, settings, "checker", encoded, error)) return 1;
  Write(file, encoded);
  MaterialDefinition definition;
  definition.model = MaterialModel::Unlit;
  if (!host.Assets().Track(file.string(), colour, error) ||
      !WriteRgbPng(png.string(), source.width, source.height, rgb) ||
      !host.Assets().Track(png.string(), raw, error)) return 1;
  definition.maps[0].asset = colour.id;
  if (!SaveMaterial(mat.string(), definition, error) ||
      !host.Assets().Track(mat.string(), surface, error)) return 1;
  const auto& id = surface.id;
  const auto target = renderer.CreateRenderTarget(width, height, error, true);
  if (!target.IsValid()) return 1;
  renderer.SetSceneAppearance(true, 1, {}, 1, {1,0,0,0}, false);
  SceneRenderComponent render;
  render.materials.resize(1);
  render.materials[0].asset = id;
  auto capture = [&](MaterialHandle handle) {
    Bytes image;
    if (!handle.IsValid() || !renderer.BeginRenderTarget(target)) return image;
    renderer.SetCamera(glm::lookAt(glm::vec3(0,0,3), glm::vec3(0), glm::vec3(0,1,0)),
                       glm::perspective(glm::radians(60.f), float(width)/height, .1f, 20.f));
    renderer.SetLighting({0,1,0}, {1,1,1}, {.4f,.4f,.4f});
    const auto bindings = BuildRenderMaterialBindings(&resources, render);
    Check(bindings.size() == 1 && bindings.front().explicitAsset &&
          bindings.front().handle.id == handle.id && bindings.front().handle.generation == handle.generation,
          "ordinary scene binding resolves the admitted material");
    renderer.SetMaterialBindings(bindings);
    renderer.DrawBox({0,0,0}, {1,0,0,0}, {2,1,.1f}, {1,1,1});
    renderer.EndFrame();
    renderer.CaptureFrame(width, height, image);
    renderer.SetMaterialBindings({});
    renderer.EndRenderTarget();
    return image;
  };
  auto payload = [](int w, int h, bool bc = false) -> size_t {
    size_t bytes = 0;
    for (;;) {
      bytes += bc ? ((w+3)/4)*((h+3)/4)*8 : w*h*4;
      if (w == 1 && h == 1) return bytes;
      w = std::max(1, w/2);
      h = std::max(1, h/2);
    }
  };
  const auto full = payload(127,65), small = payload(31,16);
  auto load = [&](size_t expected) {
    created = 0;
    const auto state = resources.RequestMaterial(id);
    auto handle = resources.TryGetMaterial(id);
    Check(state == ResourceState::Ready && handle.IsValid() && created == expected &&
          resources.BytesOf(id) == sizeof(MaterialDefinition) + expected &&
          renderer.MaterialResidentBytes(handle) == expected &&
          resources.Stats().gpuBytesResident == expected, "renderer and manager charge selected chain");
    printf("uploaded=%zu expected=%zu error=%s\n", created, expected, resources.ErrorOf(id).c_str());
    return handle;
  };
  auto release = [&](MaterialHandle handle) {
    const auto resident = renderer.MaterialResidentBytes(handle);
    destroyed = 0;
    resources.Release(id);
    Check(resident && destroyed == resident && !renderer.MaterialResidentBytes(handle) &&
          !resources.Stats().gpuBytesResident, "release retires exact payload and invalidates stale handle");
  };
  // The test matrix starts with 32, unset or malformed input.
  const auto* cap = std::getenv("JUDAS_COOKED_COLOUR_MAX_EDGE");
  if (!cap || std::string(cap) != "32") {
    release(load(full));
    resources.SetCookedColourMaxEdge(32);
  }
  auto initial = load(small);
  const auto reduced = capture(initial);
  resources.SetCookedColourMaxEdge(0);
  Check(renderer.MaterialResidentBytes(resources.TryGetMaterial(id)) == small, "cache survives policy change");
  release(initial);
  auto high = load(full);
  const auto detailed = capture(high);
  release(high);
  resources.SetCookedColourMaxEdge(1);
  auto tail = load(4);
  auto last = capture(tail);
  release(tail);
  resources.SetCookedColourMaxEdge(4096);
  auto restored = load(full);
  const auto repeat = capture(restored);
  release(restored);
  const auto size = size_t(width) * height * 3;
  Check(reduced.size() == size && detailed.size() == size && last.size() == size &&
        Rms(reduced, detailed) > 5 && Rms(last, reduced) < 2 && repeat == detailed,
        "rendered detail changes, one-level sampler works and full quality returns exactly");
  printf("detail RMS=%.3f tail RMS=%.3f\n", Rms(reduced,detailed), Rms(last,reduced));
  if (detailed.size() == size && reduced.size() == size) {
    Check(WriteRgbPng((root/"full.png").string(),width,height,detailed) &&
          WriteRgbPng((root/"reduced.png").string(),width,height,reduced), "write rendered evidence");
  }

  const auto slots = renderer.ResourceSlotCount();
  bool bounded = true;
  for (int i = 0; i < 24; ++i) {
    resources.SetCookedColourMaxEdge(i % 2 ? 0 : 32);
    created = destroyed = 0;
    resources.RequestMaterial(id);
    resources.Release(id);
    bounded &= created == (i % 2 ? full : small) && destroyed == created &&
               renderer.ResourceSlotCount() == slots && !resources.Stats().gpuBytesResident;
  }
  Check(bounded, "24 alternating reloads keep handle storage and charged bytes bounded");

  resources.SetBlockingMode(false);
  resources.SetCookedColourMaxEdge(32);
  resources.RequestMaterial(id);
  resources.SetCookedColourMaxEdge(0);
  for (int i = 0; i < 2000 && resources.StateOf(id) != ResourceState::CpuReady; ++i) {
    resources.Pump(0);
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  Check(resources.StateOf(id) == ResourceState::CpuReady && resources.Stats().preparedBytes == small &&
        !resources.TryGetMaterial(id).IsValid() && !resources.Stats().gpuBytesResident,
        "pending load snapshots policy and cannot be sampled before upload");
  resources.SetBudgetBytes(small + sizeof(MaterialDefinition));
  resources.Pump();
  auto pending = resources.TryGetMaterial(id);
  Check(renderer.MaterialResidentBytes(pending) == small && !resources.Stats().preparedBytes,
        "exact budget admits pending upload");
  resources.SetBudgetBytes(small + sizeof(MaterialDefinition) - 1);
  resources.Pump();
  Check(resources.StateOf(id) == ResourceState::Unloaded && !renderer.MaterialResidentBytes(pending),
        "one byte below budget evicts unreferenced material");
  resources.SetBudgetBytes(1024*1024);
  resources.SetBlockingMode(true);
  resources.SetCookedColourMaxEdge(32);
  definition.maps[0].asset = raw.id;
  definition.maps[4].asset = colour.id;
  definition.maps[1].asset = colour.id;
  Check(SaveMaterial(mat.string(), definition, error), "author PNG, emissive and linear maps");
  release(load(full + small + full));
  definition.maps = {};
  definition.maps[0].asset = colour.id;
  Check(SaveMaterial(mat.string(), definition, error), "restore base colour");
  settings.textureMode = 0;
  Check(CookTextureAsset(source, settings, "blocks", encoded, error), "cook BC1");
  Write(file, encoded);
  renderer.SetBlockCompressionEnabled(false);
  auto expanded = load(small);
  Check(Rms(capture(expanded), reduced) < 8, "expanded BC colour matches selected lossless mip");
  release(expanded);
  renderer.SetBlockCompressionEnabled(true);
  resources.RequestMaterial(id);
  auto blocks = resources.TryGetMaterial(id);
  const auto blockBytes = renderer.MaterialResidentBytes(blocks);
  printf("BC enabled payload=%zu compressed=%zu fallback=%zu\n", blockBytes, payload(31,16,true), small);
  Check((blockBytes == payload(31,16,true) || blockBytes == small) &&
        resources.BytesOf(id) == sizeof(MaterialDefinition) + blockBytes &&
        Rms(capture(blocks), reduced) < 8, "BC or device fallback is sampled and charged");
  release(blocks);
  encoded.resize(encoded.size()/2);
  Write(file, encoded);
  created = 0;
  Check(resources.RequestMaterial(id) == ResourceState::Failed && !resources.ErrorOf(id).empty() &&
        !resources.TryGetMaterial(id).IsValid() && !created, "truncated cook publishes nothing");
  resources.Release(id);
  definition.maps[0].asset = "57575757575757575757575757575701";
  Check(SaveMaterial(mat.string(), definition, error) &&
        resources.RequestMaterial(id) == ResourceState::Failed && !resources.ErrorOf(id).empty() &&
        !resources.TryGetMaterial(id).IsValid() && !created, "missing texture publishes nothing");
  if (!host.GetWindow().UsesVulkan())
    Check(glGetError() == GL_NO_ERROR, "no GL error after draw, reload and release");
  renderer.DestroyRenderTarget(target);
  printf("checks=%u failures=%u\n", checks, failures);
  return failures ? 1 : 0;
}
