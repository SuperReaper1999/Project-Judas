#include "ResourceManager.h"
#include "RuntimeWorld.h"
#include "SaveArchive.h"
#include "ScriptSystem.h"
#include "terrain/TerrainAsset.h"
#include "terrain/TerrainBrush.h"
#include "terrain/TerrainPersistence.h"
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>

namespace {
namespace fs = std::filesystem;
unsigned checks = 0;
void Check(bool ok, const std::string &message) {
    ++checks;
    if (!ok)
        throw std::runtime_error(message);
}
void Write(const fs::path &path, const std::string &bytes) {
    std::ofstream file(path, std::ios::binary);
    if (!file.write(bytes.data(), bytes.size()))
        throw std::runtime_error("fixture write failed");
}
std::string Read(const fs::path &path) {
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), {}};
}
struct Snapshot {
    std::string id, digest, metadata;
    TerrainV2::RasterChanges raster;
    explicit Snapshot(const std::string &bytes) {
        Check(bytes.compare(0, 8, TerrainV2::RasterReferenceMagic) == 0,
              "changed raster uses its explicit versioned reference format");
        SaveArchive archive(bytes.substr(8));
        archive(id, digest, metadata, raster);
        archive.Finish();
    }
    std::string Encode() {
        SaveArchive archive;
        archive(id, digest, metadata, raster);
        return std::string(TerrainV2::RasterReferenceMagic) + archive.bytes;
    }
};
} // namespace
int main(int argc, char **argv) {
    try {
        const bool cold = argc == 3 && std::string(argv[1]) == "--read";
        const fs::path root =
            argc == 3
                ? fs::path(argv[2])
                : fs::temp_directory_path() /
                      ("terrain-v2-surface-" +
                       std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        std::string error;
        if (!cold) {
            Check(!fs::exists(root), "fixture must be fresh");
            fs::create_directories(root / "Assets");
            auto source = TerrainV2::Create(33, 33, .5f);
            std::fill(source.heights.begin(), source.heights.end(), 3);
            std::vector<uint8_t> native;
            Check(TerrainV2::EncodeAsset(source, native, error), "encode native base");
            Write(root / "Assets/ground.judasterrain", {native.begin(), native.end()});
        }
        AssetDatabase assets;
        assets.Scan(root.string(), (root / "Assets").string());
        AssetRecord asset;
        if (cold) {
            const auto *registered = assets.FindByRelativePath("Assets/ground.judasterrain");
            Check(registered && !registered->missing, "cold scan resolves existing native identity");
            asset = *registered;
        } else
            Check(assets.Track((root / "Assets/ground.judasterrain").string(), asset, error),
                  "register ordinary native base: " + error);
        JobSystem jobs(2);
        ResourceManager resources(nullptr, &assets, &jobs);
        Scene scene;
        auto &owner = scene.CreateObject("Editable landscape");
        owner.body = SceneBodyComponent{};
        owner.landscape = SceneLandscapeSettings{asset.id};
        owner.transform.position = {30, -2, 10};
        owner.transform.rotation = glm::angleAxis(.31f, glm::normalize(glm::vec3(1, 0, 2)));
        const auto pose = owner.transform;
        auto point = [&](glm::vec3 p) { return pose.position + pose.rotation * p; };
        RuntimeWorld world;

        Check(world.Build(scene, &resources, error), "build native landscape: " + error);
        auto hitHeight = [&](float x, float z) {
            auto hit =
                world.Physics().Raycast(point({x, 8, z}), pose.rotation * glm::vec3(0, -1, 0), 16);
            Check(hit.hit && world.EntityIdOfBody(hit.body) == 1,
                  "real collision resolves terrain");
            return (glm::conjugate(pose.rotation) * (hit.point - pose.position)).y;
        };
        auto wait = [&] {
            Check(world.LiveTerrain().Wait(1, error), "publish complete source: " + error);
        };
        if (cold) {
            Check(world.LiveTerrain().Restore(1, Read(root / "terrain.state"), error),
                  "separate process resolves native base and raster overrides: " + error);
            Check(std::abs(hitHeight(0, 0) - 4) < .001f, "cold sculpt survives");
            Check(hitHeight(3, 0) < 2.2f, "cold excavation survives alongside raster edits");
            std::string bytes;
            Check(world.CaptureRuntimeTerrain(1, bytes, error), "recapture cold native terrain");
            Snapshot state(bytes);
            Check(state.raster.at(16 * 33 + 16).weights == glm::vec4(0, 0, 1, 0),
                  "cold material weights survive exactly");
        } else {
            TerrainV2::SurfaceBrush brush;
            brush.radius = 2;
            brush.strength = 1;
            Check(world.LiveTerrain().Surface(1, point({0, 3, 0}), brush, error),
                  "queue source-local raise from a rotated world point");
            Check(world.LiveTerrain().Status(1)->pendingChunks == 4,
                  "a corner brush rebuilds all four adjacent chunks");
            Check(std::abs(hitHeight(0, 0) - 3) < .001f,
                  "old physical support remains until the complete revision publishes");
            std::string blocked;
            Check(!world.CaptureRuntimeTerrain(1, blocked, error), "pending changes defer saves");
            Check(!world.LiveTerrain().Surface(1, point({0, 3, 0}), brush, error),
                  "busy owner rejects a second native edit");
            wait();
            Check(std::abs(hitHeight(0, 0) - 4) < .001f, "sculpt changes real collision");
            const auto bodies = world.OwnedCollisionBodies(1);
            brush.kind = TerrainV2::SurfaceBrush::Kind::Paint;
            brush.layer = 2;
            Check(world.LiveTerrain().Surface(1, point({0, 3, 0}), brush, error),
                  "queue material-only change");
            Check(world.LiveTerrain().Status(1)->pendingChunks == 0,
                  "painting schedules no collision extraction");
            wait();
            const auto paintedBodies = world.OwnedCollisionBodies(1);
            Check(bodies.size() == paintedBodies.size() &&
                      std::equal(bodies.begin(), bodies.end(), paintedBodies.begin(),
                                 [](auto a, auto b) { return a.id == b.id; }),
                  "painting retains every real collider identity");
            std::string bytes;
            Check(world.CaptureRuntimeTerrain(1, bytes, error), "capture exact sparse overrides");
            Snapshot snapshot(bytes);
            Check(snapshot.raster.size() < 100 && bytes.size() < 8192,
                  "local dabs save bounded changed samples, not the full terrain");
            const auto center = snapshot.raster.at(16 * 33 + 16);
            Check(center.height == 4 && center.weights == glm::vec4(0, 0, 1, 0),
                  "height and paint on the same sample accumulate without duplication");
            snapshot.raster[999999] = center;
            Check(!world.LiveTerrain().Restore(1, snapshot.Encode(), error),
                  "out-of-bounds saved raster index is rejected");
            snapshot.raster.erase(999999);
            snapshot.raster.begin()->second.weights = {-1, 2, 0, 0};
            Check(!world.LiveTerrain().Restore(1, snapshot.Encode(), error),
                  "corrupt material weights are rejected before publication");
            Check(std::abs(hitHeight(0, 0) - 4) < .001f, "failed restores retain old collision");
            auto invalid = brush;
            invalid.radius = .01f;
            Check(!world.LiveTerrain().Surface(1, point({0, 3, 0}), invalid, error),
                  "subsample brush fails explicitly");
            Check(!world.LiveTerrain().Surface(1, {1e30f, 0, 0}, brush, error),
                  "far finite input is rejected before integer indexing");
            Check(world.LiveTerrain().Brush(1, point({3, 3, 0}),
                                            {TerrainV2::Edit::Kind::Remove, {}, 1.25f}, error),
                  "excavate after surface edits");
            wait();
            Check(hitHeight(3, 0) < 2.2f, "real excavation coexists with sculpted samples");
            Check(world.CaptureRuntimeTerrain(1, bytes, error), "save combined native terrain");
            Write(root / "terrain.state", bytes);
            RuntimeWorld second;

            Check(second.Build(scene, &resources, error) &&
                      second.LiveTerrain().Restore(1, bytes, error),
                  "independent world restores combined native terrain");
            std::string recaptured;
            Check(second.CaptureRuntimeTerrain(1, recaptured, error) && recaptured == bytes,
                  "native reference/raster/journal recapture is byte identical");
            // Use the real public wrapper and native binding, including busy and
            // invalid-value behaviour. No central scripting dispatcher edit.
            Write(root / "Assets/surface.js", R"JS(import {world} from 'judas';
export default class {
 constructor(){this.state={};}
 fixedUpdate(){
  const terrain=world.entity('1').terrain;
  let rejected=false;
  try{terrain.surfaceBrush({x:0,y:0,z:0},{kind:'paint',radius:2,layer:2.5});}
  catch(e){rejected=e instanceof TypeError;}
  if(!rejected)throw new Error('invalid layer accepted');
  if(!terrain.surfaceBrush({x:0,y:0,z:0},{kind:'raise',radius:2,strength:1}))throw new Error('raise blocked');
  if(terrain.surfaceBrush({x:0,y:0,z:0},{kind:'lower',radius:2,strength:1}))throw new Error('busy accepted');
  this.state.passed=true;
 }
})JS");
            assets.Scan(root.string(), (root / "Assets").string());
            AssetRecord script;
            Check(assets.Track((root / "Assets/surface.js").string(), script, error),
                  "track public script");
            Scene scripted;
            auto &entry = scripted.CreateObject("Scripted terrain");
            entry.body = SceneBodyComponent{};
            entry.landscape = SceneLandscapeSettings{asset.id};
            entry.scripts.push_back({1, script.id, true, "{}"});
            RuntimeWorld live;

            Check(live.Build(scripted, &resources, error),
                  "ordinary scene initializes terrain before script");
            InputSystem input;
            live.UpdateScripts(&input, .016f);
            live.FixedScripts(&input, .016f);
            Check(
                live.Scripts() && live.Scripts()->Diagnostics().empty() &&
                    live.Scripts()->Capture().at(0).json.find("\"passed\":true") !=
                        std::string::npos,
                "real JudasJS validates fields, applies surface changes and reports backpressure");
            Check(live.LiveTerrain().Wait(1, error), "finish scripted sculpt");
            auto actual = live.Physics().Raycast({0, 8, 0}, {0, -1, 0}, 16);
            Check(actual.hit && std::abs(actual.point.y - 4) < .001f,
                  "script changed actual support");
            for(bool alongX:{true,false}){
                Scene pair;
                for(int side:{-1,1}){
                    auto& tile=pair.CreateObject("Surface tile");
                    tile.transform.position=alongX?glm::vec3(8*side,0,0):glm::vec3(0,0,8*side);
                    tile.body=SceneBodyComponent{};
                    tile.landscape=SceneLandscapeSettings{asset.id};
                    tile.navigationSurface=NavigationSurfaceSettings{};
                    tile.navigationSurface->halfExtents={9,8,9};
                    tile.navigationSurface->minRegion=0;
                    tile.navigationSurface->tileSize=16;tile.navigationSurface->cellSize=.1f;
                }
                RuntimeWorld joined;
                Check(joined.Build(pair,&resources,error),"paired terrain initializes");
                auto& liveTiles=joined.LiveTerrain();
                auto ray=[&](float x){
                    auto hit=joined.Physics().Raycast(alongX?glm::vec3(x,9,0):glm::vec3(0,9,x),{0,-1,0},20);
                    Check(hit.hit,"terrain support never disappears");
                    return hit.point.y;
                };
                auto snapshot=[&](unsigned id){
                    std::string bytes;
                    Check(joined.CaptureRuntimeTerrain(id,bytes,error),"paired snapshot");
                    return Snapshot(bytes);
                };
                TerrainV2::SurfaceBrush dab;
                using Kind=TerrainV2::SurfaceBrush::Kind;
                dab.neighbour=2;dab.radius=5;dab.strength=1;
                const auto revision=joined.Navigation().Revision();
                Check(liveTiles.Surface(1,{0,3,0},dab,error),"paired raise: "+error);
                Check(!liveTiles.ReadyToSave() && liveTiles.Status(1)->busy && liveTiles.Status(2)->busy &&
                      !liveTiles.Surface(1,{0,3,0},dab,error) && std::abs(ray(0)-3)<.001 &&
                      joined.Navigation().Revision()==revision,"old support and navigation while both jobs pending");
                Check(liveTiles.Wait(2,error) && liveTiles.ReadyToSave() && std::abs(ray(0)-4)<.001 &&
                      std::abs(ray(-.5f)-ray(.5f))<.001,"waiting on second publishes both");
                Check(joined.Navigation().Revision()==revision+2 && joined.Navigation().Statistics().surfaces==2,
                      "two live navigation surfaces republished together");
                for(float dist:{-2.5f,2.5f}){
                    auto p=alongX?glm::vec3(dist,ray(dist),0):glm::vec3(0,ray(dist),dist);
                    const auto loc=joined.Navigation().Sample(p,.45f);
                    Check(loc && loc->surface==(dist<0?1:2) && std::abs(loc->position.y-p.y)<.1f,"navigation follows changed support on each side");
                }
                const auto seamA=alongX?16*33+32:32*33+16,seamB=alongX?16*33:16;
                for(Kind kind:{Kind::Lower,Kind::Flatten,Kind::Smooth,Kind::Paint}){
                    dab.neighbour=1;dab.kind=kind;dab.strength=kind==Kind::Lower?.25f:1;
                    dab.height=3.25f;dab.layer=2;
                    const auto old=ray(0);
                    const auto rev=joined.Navigation().Revision();
                    Check(liveTiles.Surface(2,{0,3,0},dab,error),"reverse pair order accepted");
                    Check(liveTiles.Wait(1,error) && liveTiles.ReadyToSave(),"paired job complete: "+error);
                    const auto a=snapshot(1),b=snapshot(2);
                    const auto &sa=a.raster.at(seamA),&sb=b.raster.at(seamB);
                    Check(sa.height==sb.height && sa.weights==sb.weights &&
                          std::abs(ray(0)-sa.height)<.001,"identical seam height and weights");
                    if(kind==Kind::Paint)
                        Check(sa.weights==glm::vec4(0,0,1,0) && old==ray(0) &&
                              rev==joined.Navigation().Revision(),"paint leaves support and navigation untouched");
                    else Check(old!=ray(0),"shape changes seam collision");
                }
                dab.neighbour=2;
                Check(!liveTiles.Surface(1,pair.Objects()[0].transform.position,dab,error) &&
                      liveTiles.ReadyToSave(),"one-sided dab rejected without mutation");
                dab.neighbour=0;dab.kind=Kind::Raise;
                Check(liveTiles.Surface(2,{0,3,0},dab,error),"ordinary single owner remains independent");
                dab.neighbour=2;
                Check(!liveTiles.Surface(1,{0,3,0},dab,error) && !liveTiles.Status(1)->busy &&
                      liveTiles.Wait(2,error),"busy second cannot queue first");
                Check(!liveTiles.Surface(1,{0,3,0},dab,error) && liveTiles.ReadyToSave(),
                      "mismatched seam rejected");
            }
            // Four real collision owners, two outside the footprint. Navigation
            // is per owner, and no link is manufactured by the edit itself.
            {
                Scene block;
                for (glm::vec3 position : {glm::vec3(-8, 0, -8), glm::vec3(8, 0, -8),
                                           glm::vec3(-8, 0, 8), glm::vec3(8, 0, 8),
                                           glm::vec3(24, 0, 8), glm::vec3(8, 40, 8)}) {
                    auto &tile = block.CreateObject("Connected surface");
                    tile.transform.position = position;
                    tile.body = SceneBodyComponent{};
                    tile.landscape = SceneLandscapeSettings{asset.id};
                    if (tile.id <= 4) {
                        tile.navigationSurface = NavigationSurfaceSettings{};
                        tile.navigationSurface->halfExtents = {9, 8, 9};
                        tile.navigationSurface->minRegion = 0;
                        tile.navigationSurface->tileSize = 16;
                        tile.navigationSurface->cellSize = .1f;
                    }
                }
                RuntimeWorld place;
                Check(place.Build(block, &resources, error), "six surfaces build");
                auto &tiles = place.LiveTerrain();
                auto capture = [&](unsigned id) {
                    std::string bytes;
                    Check(tiles.Capture(id, bytes, error), "capture connected surface");
                    return bytes;
                };
                auto ray = [&](float x, float z) {
                    const auto contact = place.Physics().Raycast({x, 8, z}, {0, -1, 0}, 16);
                    Check(contact.hit, "support remains during group preparation");
                    return contact.point.y;
                };
                const auto outOfRange = capture(5), stacked = capture(6);
                const auto outsideRevision = tiles.Status(5)->revision;
                const auto baseRevision = tiles.Status(1)->revision;
                const glm::vec3 centre(0, 3, 0);
                TerrainV2::SurfaceBrush dab;
                using Kind = TerrainV2::SurfaceBrush::Kind;
                dab.connected = true;
                dab.radius = 5;
                dab.strength = 1;
                auto solo = dab;
                solo.connected = false;
                solo.radius = 1;
                Check(tiles.Surface(4, {2, 3, 2}, solo, error), "unrelated pending edit on far participant");
                bool busy = false;
                Check(!tiles.Surface(1, centre, dab, error, &busy) && busy && !tiles.Status(1)->busy &&
                      tiles.Wait(4, error), "busy fourth owner applies backpressure without queuing first");
                // Only the fourth tile has non-flat samples. Waiting on the hit
                // owner still waits for the group without dirtying flat owners.
                dab.kind = Kind::Flatten;
                dab.height = 3;
                Check(tiles.Surface(1, centre, dab, error) && tiles.Status(1)->busy &&
                      !tiles.ReadyToSave() && tiles.Wait(1, error) && tiles.ReadyToSave() &&
                      tiles.Status(1)->revision == baseRevision && ray(2, 2) < 4,
                      "read-only participants reserve the seam but keep their revisions");
                auto reference = TerrainV2::Create(65, 65, .5f);
                std::fill(reference.heights.begin(), reference.heights.end(), 3);
                // Compare all samples, including the corner, to one uninterrupted
                // native lattice. Establish the same interior-only control first.
                std::vector<TerrainV2::ChunkKey> unused;
                auto smooth = dab;
                smooth.kind = Kind::Smooth;
                Check(!TerrainV2::ApplySurfaceBrush(reference, centre, dab, unused, error) &&
                      !TerrainV2::ApplySurfaceBrush(reference, centre, smooth, unused, error),
                      "flatten and smooth do not add float noise to uniform ground");
                Check(TerrainV2::ApplySurfaceBrush(reference, {2, 3, 2}, solo, unused, error) &&
                      TerrainV2::ApplySurfaceBrush(reference, centre, dab, unused, error),
                      "single lattice control");
                for (auto kind : {Kind::Raise, Kind::Lower, Kind::Flatten, Kind::Smooth, Kind::Paint}) {
                    dab.kind = kind;
                    dab.strength = kind == Kind::Lower ? .25f : 1;
                    dab.height = 3.25f;
                    dab.layer = 2;
                    const auto before = ray(0, 0);
                    const auto nav = place.Navigation().Revision();
                    const auto id = kind == Kind::Raise ? 1u : 4u;
                    Check(tiles.Surface(id, centre, dab, error), "discover four-way corner from either seed");
                    for (unsigned tile = 1; tile <= 4; ++tile)
                        Check(tiles.Status(tile)->busy, "all four take part");
                    Check(!tiles.ReadyToSave() && ray(0, 0) == before &&
                          place.Navigation().Revision() == nav, "old collision and navigation stay published");
                    Check(tiles.Wait(2, error) && tiles.ReadyToSave(), "any participant publishes group");
                    Check(TerrainV2::ApplySurfaceBrush(reference, centre, dab, unused, error),
                          "apply single lattice reference");
                    Check(place.Navigation().Revision() == nav + (kind == Kind::Paint ? 0 : 4),
                          "all four live routes update only for geometric edits");
                    for (unsigned tile = 1; tile <= 4; ++tile) {
                        const Snapshot state(capture(tile));
                        bool exact = true;
                        for (unsigned z = 0; z <= 32; ++z)
                            for (unsigned x = 0; x <= 32; ++x) {
                                const auto sample = state.raster.find(z * 33 + x);
                                const auto value = sample == state.raster.end()
                                    ? TerrainV2::RasterSample{3, glm::vec4(1, 0, 0, 0)} : sample->second;
                                const auto position = (z + (tile > 2 ? 32 : 0)) * 65 +
                                                      x + (tile % 2 == 0 ? 32 : 0);
                                exact &= value.height == reference.heights[position] &&
                                         value.weights == reference.weights[position];
                            }
                        Check(exact, "corner heights and layer weights match one lattice bit for bit");
                    }
                    Check(std::abs(ray(0, 0) - reference.heights[32 * 65 + 32]) < .001f &&
                          capture(5) == outOfRange && capture(6) == stacked &&
                          tiles.Status(5)->revision == outsideRevision,
                          "real collision follows the brush, other elevations and adjacent owner stay intact");
                }
                dab.kind = Kind::Raise;
                const auto a = capture(1), b = capture(2), c = capture(3), d = capture(4);
                auto intact = [&] {
                    return tiles.ReadyToSave() && capture(1) == a && capture(2) == b &&
                           capture(3) == c && capture(4) == d;
                };
                Check(!tiles.Surface(1, {1, 3, 1}, dab, error) && intact(), "wrong hit owner rejected");
                auto pose4 = place.RuntimeDefinition(4)->transform;
                auto move = pose4;
                move.position.x -= .5f;
                Check(tiles.Surface(1, centre, dab, error) && place.SetRuntimeTransform(4, move) &&
                      !tiles.Wait(3, error) && intact(), "movement before publication cancels all changes");
                Check(!tiles.Surface(1, centre, dab, error) && intact() &&
                      place.SetRuntimeTransform(4, pose4), "misaligned overlap rejects the whole dab");
                Check(tiles.Surface(4, centre, solo, error) && tiles.Wait(4, error),
                      "establish deliberately mismatched seam");
                const auto mismatched = capture(4);
                Check(!tiles.Surface(1, centre, dab, error) && tiles.ReadyToSave() &&
                      capture(1) == a && capture(2) == b && capture(3) == c &&
                      capture(4) == mismatched && tiles.Restore(4, d, error), "reject differing shared sample");
                Check(tiles.Surface(1, centre, dab, error), "queue removal control");
                tiles.Remove(4);
                Check(tiles.ReadyToSave() && capture(1) == a && capture(2) == b && capture(3) == c &&
                      !tiles.Surface(1, centre, dab, error) && !tiles.Status(1)->busy,
                      "removal aborts pending group and the missing diagonal blocks another attempt");
            }
            for (bool budget : {false, true}) {
                Scene area;
                const unsigned count = budget ? 4 : 5;
                for (unsigned i = 0; i < count; ++i) {
                    auto &tile = area.CreateObject("Procedural test");
                    tile.body = SceneBodyComponent{};
                    tile.transform.position = budget ?
                        glm::vec3(i % 2 ? 40 : -40, 0, i > 1 ? 40 : -40) :
                        glm::vec3((int(i) - 2) * 8, 0, 0);
                }
                RuntimeWorld chain;
                Check(chain.Build(area, &resources, error), "procedural test owners");
                auto &tiles = chain.LiveTerrain();
                for (unsigned id = 1; id <= count; ++id) {
                    auto ground = budget ? TerrainV2::Create(161, 161, .5f) : TerrainV2::Create(17, 97, .5f);
                    Check(tiles.CreateLandscape(id, std::move(ground), error) && tiles.Wait(id, error),
                          "publish procedural tile");
                }
                TerrainV2::SurfaceBrush dab;
                dab.connected = true;
                dab.radius = budget ? 74 : 14;
                dab.strength = 1;
                if (budget) {
                    Check(!tiles.Surface(1, glm::vec3(0), dab, error) && error.find("65536") != std::string::npos &&
                          tiles.ReadyToSave(), "cross-owner sample limit rejects before publication");
                    for (unsigned id = 1; id <= count; ++id)
                        Check(tiles.Status(id)->revision == 1, "sample overflow leaves every owner intact");
                } else {
                    Check(tiles.Surface(3, glm::vec3(0), dab, error) && tiles.Wait(5, error) && tiles.ReadyToSave(),
                          "one footprint spans five linked tiles without a list");
                    for (int i = 0; i < 5; ++i) {
                        const float x = i == 0 ? -13.f : i == 4 ? 13.f : float((i - 2) * 8);
                        const auto hit = chain.Physics().Raycast({x, 5, 0}, {0, -1, 0}, 10);
                        const float f = 1 - std::abs(x) / dab.radius;
                        Check(hit.hit && chain.EntityIdOfBody(hit.body) == unsigned(i + 1) &&
                              std::abs(hit.point.y - f * f * (3 - 2 * f)) < .001f &&
                              tiles.Status(i + 1)->revision == 2, "chain contact follows one falloff");
                    }
                }
            }
            auto large = TerrainV2::Create(257, 257, .5f);
            std::vector<uint8_t> encoded;
            Check(TerrainV2::EncodeAsset(large, encoded, error), "encode save-budget fixture");
            Write(root / "Assets/large.judasterrain", {encoded.begin(), encoded.end()});
            AssetRecord largeAsset;
            Check(assets.Track((root / "Assets/large.judasterrain").string(), largeAsset, error),
                  "track independent large source");
            Scene limited;
            auto &limitedOwner = limited.CreateObject("Persistent edit budget");
            limitedOwner.body = SceneBodyComponent{};
            limitedOwner.landscape = SceneLandscapeSettings{largeAsset.id};
            {
                Scene pair=limited;
                auto& neighbour=pair.CreateObject("Second persistent edit budget");
                neighbour.transform.position.x=128;
                neighbour.body=SceneBodyComponent{};
                neighbour.landscape=SceneLandscapeSettings{largeAsset.id};
                RuntimeWorld combined;
                Check(combined.Build(pair,&resources,error),"two budget tiles build");
                TerrainV2::SurfaceBrush broad;
                broad.radius=128;broad.neighbour=2;
                Check(!combined.LiveTerrain().Surface(1,{64,0,0},broad,error) &&
                      error.find("65536")!=std::string::npos && combined.LiveTerrain().ReadyToSave(),
                      "combined edit budget rejects both tiles");
            }
            RuntimeWorld budgetWorld;

            Check(budgetWorld.Build(limited, &resources, error), "build actual large source");
            TerrainV2::SurfaceBrush wide;
            wide.radius = 128;
            wide.strength = 1;
            Check(!budgetWorld.LiveTerrain().Surface(1, {0, 0, 0}, wide, error) &&
                      error.find("65536") != std::string::npos,
                  "an edit beyond the persistence budget is rejected before queuing work");
            std::string unchanged;
            Check(!budgetWorld.LiveTerrain().Status(1)->busy &&
                      budgetWorld.CaptureRuntimeTerrain(1, unchanged, error) &&
                      unchanged.compare(0, 8, TerrainV2::ReferenceMagic) == 0,
                  "rejected wide edit retains the original saveable native base");
            TerrainV2::SurfaceBrush local;
            local.radius = 2;
            local.strength = 1;
            Check(budgetWorld.LiveTerrain().Surface(1, {-32, 0, -32}, local, error) &&
                      budgetWorld.LiveTerrain().Wait(1, error),
                  "sculpt across both native page boundaries");
            local.kind = TerrainV2::SurfaceBrush::Kind::Paint;
            local.layer = 2;
            Check(budgetWorld.LiveTerrain().Surface(1, {32, 0, 32}, local, error) &&
                      budgetWorld.LiveTerrain().Wait(1, error),
                  "paint another native page group");
            std::string mixed;
            Check(budgetWorld.CaptureRuntimeTerrain(1, mixed, error), "capture multipage overrides");
            Snapshot paintOnly(mixed);
            for (auto it = paintOnly.raster.begin(); it != paintOnly.raster.end();)
                if (it->second.height != 0)
                    it = paintOnly.raster.erase(it);
                else
                    ++it;
            TerrainV2::AssetPages index;
            Check(index.Open((root / "Assets/large.judasterrain").string(), error),
                  "read native page identity for corruption control");
            const auto offset = index.Index().pages.at(6).offset;
            // Close the reader before modifying our disposable file (Windows
            // must not depend on POSIX unlink/open-file behaviour).
            index = TerrainV2::AssetPages{};
            const auto nativePath = root / "Assets/large.judasterrain";
            auto originalBytes = Read(nativePath);
            auto damaged = originalBytes;
            damaged.at(size_t(offset)) ^= 1;
            Write(nativePath, damaged);
            Check(!budgetWorld.LiveTerrain().Restore(1, paintOnly.Encode(), error) &&
                      !budgetWorld.LiveTerrain().Status(1)->busy,
                  "selective base-page restoration still rejects a corrupt needed page");
            Write(nativePath, originalBytes);
            Check(budgetWorld.LiveTerrain().Restore(1, paintOnly.Encode(), error),
                  "reverted overrides read original pages while retaining independent paint");
            auto reverted = budgetWorld.Physics().Raycast({-32, 5, -32}, {0, -1, 0}, 10);
            Check(reverted.hit && std::abs(reverted.point.y) < .001f,
                  "restoring original height updates real collision at a page corner");
            std::string retainedPaint;
            Check(budgetWorld.CaptureRuntimeTerrain(1, retainedPaint, error), "capture retained paint");
            Snapshot painted(retainedPaint);
            Check(painted.raster.at(192 * 257 + 192).weights == glm::vec4(0, 0, 1, 0),
                  "unrelated page overrides remain exact");
            const auto beforePaintRestore = budgetWorld.OwnedCollisionBodies(1);
            Check(budgetWorld.LiveTerrain().Restore(1, unchanged, error, true) &&
                      budgetWorld.LiveTerrain().Status(1)->pendingChunks == 0,
                  "material-only restoration queues no collision extraction");
            Check(budgetWorld.LiveTerrain().Wait(1, error), "publish material-only restoration");
            const auto afterPaintRestore = budgetWorld.OwnedCollisionBodies(1);
            Check(beforePaintRestore.size() == afterPaintRestore.size() &&
                      std::equal(beforePaintRestore.begin(), beforePaintRestore.end(),
                                 afterPaintRestore.begin(), [](auto a, auto b) { return a.id == b.id; }),
                  "material-only restore preserves all existing collider identities");
            Check(budgetWorld.CaptureRuntimeTerrain(1, retainedPaint, error) && retainedPaint == unchanged,
                  "all overrides can be removed without changing the immutable base");
        }
        world.Destroy();
        resources.Shutdown();
        if (argc == 1)
            fs::remove_all(root);
        std::cout << "SUMMARY " << checks << " checks 0 failures\n";
        return 0;
    } catch (const std::exception &e) {
        std::cerr << "FAIL " << e.what() << " after " << checks << " checks\n";
        return 1;
    }
}
