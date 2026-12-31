#include "JobSystem.h"
#include "SaveArchive.h"
#include "fluid/GameWaterSurface.h"
#include "fluid/GameWater.h"
#include "fluid/DisplacementSearch.h"
#include <chrono>
#include <cmath>
#include <filesystem>
#include <iostream>

namespace {
int checks = 0, failures = 0;
void Check(bool ok, const char *what) {
    ++checks;
    if (!ok) {
        ++failures;
        std::cerr << "FAIL " << what << '\n';
    }
}
std::string State(JudasWater::Grid grid) {
    SaveArchive a;
    grid.Persist(a);
    return a.bytes;
}
void CheckDisplacementOrder() {
    using namespace JudasWater;
    // Exhaust every available-cell mask on a small grid. Use deliberately
    // non-numeric incident order and both static and moving face barriers.
    std::vector<Face> faces;
    std::vector<std::vector<int>> incident(9);
    for (int a = 8; a >= 0; --a)
        for (int b : {a + 3, a + 1}) {
            if (b >= 9 || (b == a + 1 && a % 3 == 2))
                continue;
            incident[a].push_back(int(faces.size()));
            incident[b].push_back(int(faces.size()));
            faces.push_back({a, b});
        }
    std::vector<float> openings(faces.size(), 1);
    std::vector<int> path;
    bool equivalent = true, sealed = true, sparse = true;
    for (int layout = 0; layout < 3; ++layout) {
        for (std::size_t f = 0; f < faces.size(); ++f) {
            openings[f] = layout == 1 && f % 4 == 0 ? 0 : 1;
            faces[f].open = layout == 2 && faces[f].a % 3 == 1 && faces[f].b % 3 == 2 ? 0 : 1;
        }
        for (int mask = 0; mask < 512; ++mask) {
            std::vector<Cell> cells(9);
            for (int i = 0; i < 9; ++i) {
                cells[i].staticCapacity = cells[i].capacity = layout == 1 && i == 4 ? 0 : 1;
                cells[i].water = mask & (1 << i) ? 0 : cells[i].capacity;
            }
            Detail::DisplacementSearch search;
            sparse &= search.Nearest(0, cells, faces, openings, incident, path) < 0;
            for (int root : {4, 8, 0, 1, 5, 3, 7, 6, 2}) {
                bool seen[9]{};
                seen[root] = true;
                std::vector<int> queue{root};
                int expected = -1;
                for (std::size_t k = 0; k < queue.size(); ++k) {
                    int i = queue[k];
                    if (cells[i].water < cells[i].capacity) {
                        expected = i;
                        break;
                    }
                    for (int f : incident[i]) {
                        int j = faces[f].a == i ? faces[f].b : faces[f].a;
                        if (!seen[j] && openings[f] > 0 && faces[f].open > 0 && cells[j].staticCapacity > 0) {
                            seen[j] = true;
                            queue.push_back(j);
                        }
                    }
                }
                search.RecordWalk(512);
                int actual = search.Nearest(root, cells, faces, openings, incident, path);
                if (expected < 0)
                    sealed &= actual < 0;
                else {
                    equivalent &= actual == expected;
                    cells[expected].water = cells[expected].capacity;
                }
            }
        }
    }
    Check(sparse, "sparse pass stays FIFO");
    Check(sealed, "sealed pockets never select an unreachable receiver");
    Check(equivalent, "nearest capacity and incident order match FIFO as recipients fill");
}

bool MatchesStream(const MeshData& expanded, const MeshData& draw) {
    const auto count=draw.indices.empty()?draw.vertices.size():draw.indices.size();
    if (count!=expanded.vertices.size()) return false;
    for (std::size_t i=0;i<count;++i) {
        const auto index=draw.indices.empty()?i:draw.indices[i];
        if (index>=draw.vertices.size()) return false;
        const auto& a=expanded.vertices[i];
        const auto& b=draw.vertices[index];
        if (a.position!=b.position || a.normal!=b.normal || a.uv!=b.uv ||
            a.uv1!=b.uv1 || a.tangent!=b.tangent) return false;
    }
    return true;
}

void CheckPoolStream() {
    using namespace JudasWater;
    SurfaceField field;
    field.cells={8,1,8};
    field.intervals.assign(64,glm::vec4(0,.5f,1,0));
    field.flow.assign(64,glm::vec2(.2f,.3f));
    for (unsigned n : {1u,2u,4u,6u}) {
        const auto expanded=BuildPoolSurface(field,n);
        const auto draw=BuildPoolRenderSurface(field,n,nullptr);
        const auto expected=64*n*n*6+32*n*6;
        const auto saved=36*(6*n*n-(n+1)*(n+1));
        Check(draw.vertices.size()==expected-saved && draw.indices.size()==expected &&
              MatchesStream(expanded,draw), "pool interiors reuse samples, borders retain exact triangle stream");
        if(n==4) {
            const auto before=expanded.vertices.size()*sizeof(MeshVertex);
            const auto after=draw.vertices.size()*sizeof(MeshVertex)+draw.indices.size()*sizeof(std::uint32_t);
            std::cout << "8x8 pool, 4 subdivisions: " << expanded.vertices.size() << " -> "
                      << draw.vertices.size() << " vertices + " << draw.indices.size() << " indices, "
                      << before << " -> " << after << " bytes\n";
            Check(after<before, "fine pool upload shrinks including indices");
        }
    }
    field.intervals.assign(64,glm::vec4(0,0,0,1));
    const auto empty=BuildPoolRenderSurface(field,4,nullptr);
    Check(empty.vertices.empty() && empty.indices.empty(),"dry field emits neither stream");
    field.intervals[20]={0,.4f,1,0};
    const auto isolated=BuildPoolRenderSurface(field,4,nullptr);
    Check(isolated.indices.empty() && !isolated.vertices.empty() &&
          MatchesStream(BuildPoolSurface(field),isolated),"isolated clipped water remains an array draw");
}

void CheckJoinedWaterWork() {
    using namespace JudasWater;
    JobSystem jobs(3);
    Settings settings;
    settings.cells = {39, 9, 31}; // partial final cell, face and surface batches
    settings.cellSize = .2f;
    Grid serial;
    std::string error;
    if (!serial.Initialize(settings, error)) {
        Check(false, error.c_str());
        return;
    }
    serial.FillLocal([](glm::vec3 p) {
        return (p.y < .85f && p.x > .4f) || (p.x > 4 && p.z > 4 && p.y > 1.3f && p.y < 1.5f);
    });
    std::vector<glm::vec3> gravity;
    for (int i = 0; i < int(serial.Cells().size()); ++i) {
        const auto p = serial.Center(i);
        gravity.push_back({.05f * (4 - p.x), -9.81f, .05f * (3 - p.z)});
    }
    Check(serial.SetGravityField(gravity, error), "per-cell gravity for threaded water");
    Grid joined = serial;
    auto surface = [&](const Grid &grid, unsigned lod) {
        auto field = BuildSurfaceField(grid);
        const auto expected = BuildPoolSurface(field, lod);
        const auto before = jobs.Stats().submitted;
        const auto actual = BuildPoolSurface(field, lod, &jobs);
        Check((jobs.Stats().submitted > before) == (lod >= 3 && !jobs.IsShutDown()),
              "only dense fine surfaces submit sample batches to a live pool");
        bool same = expected.vertices.size() == actual.vertices.size() && !expected.vertices.empty();
        for (std::size_t i = 0; same && i < expected.vertices.size(); ++i) {
            const auto &a = expected.vertices[i], &b = actual.vertices[i];
            same = a.position == b.position && a.normal == b.normal && a.uv == b.uv &&
                   a.uv1 == b.uv1 && a.tangent == b.tangent;
        }
        Check(same, "ordered surface geometry, normals, flow and layer references match");
        const auto draw=BuildPoolRenderSurface(field,lod,&jobs);
        Check(!draw.indices.empty() && MatchesStream(expected,draw),
              "indexed multi-layer shore matches ordered triangles with live and stopped workers");
    };
    surface(serial, 4);
    surface(serial, 1);
    for (int tick = 0; tick < 8; ++tick) {
        if (tick == 4) {
            SaveArchive saved(State(joined));
            joined = Grid{};
            joined.Persist(saved);
            saved.Finish();
            Check(joined.SetGravityField(gravity, error), "restore derived gravity after load");
        }
        if (tick == 6)
            jobs.Shutdown();
        const auto before = jobs.Stats().submitted;
        const double amount = tick % 2 ? -.002 : .002;
        const glm::vec3 point(2, 1, 2);
        const double accepted = serial.ChangeWater(point, .6f, amount);
        Check(accepted != 0 && joined.ChangeWater(point, .6f, amount, &jobs) == accepted,
              "joined source and drain receipts match");
        if (!serial.Step(1.f / 60, error) || !joined.Step(1.f / 60, error, &jobs)) {
            Check(false, error.c_str());
            return;
        }
        const auto &a = serial.Stats(), &b = joined.Stats();
        Check(State(serial) == State(joined) && a.iterations == b.iterations &&
                  a.pressureResidual == b.pressureResidual && a.substeps == b.substeps &&
                  a.water == b.water && a.kineticEnergy == b.kineticEnergy &&
                  a.totalAirMass == b.totalAirMass,
              "joined grid state and diagnostics stay exact before and after restore");
        Check((jobs.Stats().submitted > before) == (tick < 6), "live and stopped pool paths");
        if (tick == 3 || tick == 7)
            surface(joined, 4);
    }
}
} // namespace
int main() {
    CheckPoolStream();
    CheckDisplacementOrder();
    CheckJoinedWaterWork();
    using namespace JudasWater;
    Grid grid;
    Settings settings;
    std::string error;
    {
        // A partial cell on the beach with a little water settling into
        // it from above. A trace left in the top cell must not act as
        // a continuously falling full column after the water settles.
        Settings shore;
        shore.cells={4,2,4};
        shore.cellSize=.4f;
        Grid shallows;
        Check(shallows.Initialize(shore,error),"shallow shelf initializes");
        shallows.Fill([](glm::vec3 p){return p.y<.2f || (p.y>.4f && p.y<.6f && p.x<.2f);});
        double amount=shallows.Quantity(), peak=0;
        for(int tick=0;tick<600;++tick){
            if(!shallows.Step(1.f/60,error)){Check(false,error.c_str());break;}
            peak=std::max(peak,shallows.Stats().maximumSpeed);
        }
        std::cout<<"shallow peak="<<peak<<" end="<<shallows.Stats().maximumSpeed
                 <<" sample="<<shallows.Velocity({.2f,.16f,.2f}).y<<" residue="<<shallows.Cells()[4].water<<'\n';
        // Free fall from the full height of this domain is <4 m/s.
        Check(peak<4 && shallows.Stats().maximumSpeed<.3 && std::abs(shallows.Quantity()-amount)<1e-9,
              "no runaway vertical current on a shallow shelf");
        Grid tide;
        shore.cells={20,7,4};
        Check(tide.Initialize(shore,error),"tidal boundary initializes");
        tide.Fill([](glm::vec3 p){return p.y<1.4f;});
        amount=tide.Quantity();
        peak=0;
        for(int tick=0;tick<420;++tick){
            tide.ExchangeSea(2,2.72f,1.f/60);
            if(!tide.Step(1.f/60,error)){Check(false,error.c_str());break;}
            peak=std::max(peak,tide.Stats().maximumSpeed);
        }
        std::cout<<"tidal peak="<<peak<<" end="<<tide.Stats().maximumSpeed<<'\n';
        // A step input admits a brief surge. The 2.8 m grid has no
        // vertical inflow at its top, even when forced by a sea edge.
        Check(peak<10 && tide.Quantity()>amount &&
              std::abs(tide.Quantity()-amount-tide.AddedQuantity()+tide.RemovedQuantity())<1e-8,
              "upper sea inflow cannot accelerate vertically from outside the grid");
    }
    {
        // A finite wave-maker uses the same integrated force as driveWave.
        // This tests solver transport and its buoyancy witness, not render waves.
        Settings chart;
        chart.cells = {16, 6, 4}; chart.cellSize = .5f;
        Grid wave;
        Check(wave.Initialize(chart, error), "wave tank initializes");
        wave.Fill([](glm::vec3 p) { return p.y < 1.5f; });
        const double quantity = wave.Quantity();
        float maxima[3] = {-1, -1, -1};
        int peak[3] = {-1, -1, -1};
        float minImmersion = 1, maxImmersion = 0;
        bool bounded = true, same = true;
        Grid restoredWave;
        SolidBox witness;
        witness.center = {5.75f, 1.5f, 1.25f}; witness.half = {.2f, .2f, .2f};
        constexpr double pi = 3.14159265358979323846;
        for (int i = 0; i < 120; ++i) {
            if (i < 60) {
                const double half = pi / 60;
                const float momentum = float(15000. / 60 * std::sin(2 * pi * i / 60 + half) *
                                             std::sin(half) / half);
                wave.AddImpulse({.75f, 1, 1}, {momentum, 0, 0}, .8f);
                if (i > 29) restoredWave.AddImpulse({.75f, 1, 1}, {momentum, 0, 0}, .8f);
            }
            if (!wave.Step(1.f / 60, error)) { Check(false, error.c_str()); break; }
            if (i == 29) {
                SaveArchive archive(State(wave));
                restoredWave.Persist(archive);
                archive.Finish();
            } else if (i > 29) {
                same &= restoredWave.Step(1.f / 60, error);
                same &= State(wave) == State(restoredWave);
            }
            for (int j = 0; j < 3; ++j) {
                float h = 0;
                if (wave.Surface(3 + 4*j, 2, h) && h > maxima[j]) { maxima[j] = h; peak[j] = i; }
            }
            glm::vec3 center;
            const float immersion = wave.ImmersedBox(witness, center);
            minImmersion = std::min(minImmersion, immersion);
            maxImmersion = std::max(maxImmersion, immersion);
            for (const auto &cell : wave.Cells())
                bounded &= cell.water >= -1e-10 && cell.water <= cell.capacity + 1e-10;
        }
        Check(maxima[0] > 1.53f && maxima[2] > 1.51f && peak[0] < peak[1] && peak[1] < peak[2],
              "crest travels from driven to distant columns");
        Check(same, "restored moving grid continues deterministically with the same drive phase");
        Check(maxImmersion - minImmersion > .0002f, "travelling water changes a body's immersed-volume witness");
        Check(bounded && std::abs(wave.Quantity() - quantity) < 1e-7 &&
                  wave.AddedQuantity() == 0 && wave.RemovedQuantity() == 0,
              "wave transport preserves bounded closed inventory without source receipts");
    }
    {
        Settings tank;
        tank.cells={5,5,4};tank.cellSize=1;
        auto make=[&](float x,float level,bool wall=false){
            Grid g;
            tank.origin={x,0,0};
            Check(g.Initialize(tank,error),"initialize independent tank");
            g.BakeStatic([=](glm::vec3 p){return wall && p.x<5.5f;});
            g.Fill([=](glm::vec3 p){return p.y<level;});
            Check(g.Step(1.f/60,error),"initialize pressure and air");
            return g;
        };
        auto left=make(0,3),right=make(5,1);
        auto full=make(5,5),wall=make(5,1,true),offset=make(5.05f,1);
        const auto before=State(left);
        Check(!left.MatchesPositiveX(offset) && left.ExchangePositiveX(offset,.01f)==0,"reject face gap");
        Check(left.ExchangePositiveX(wall,.01f)==0 && State(left)==before,"blocked receiver never debits donor");
        auto filled=make(0,5);
        Check(filled.ExchangePositiveX(full,.01f)==0,"full pair accepts no water");
        Check(left.ExchangePositiveX(right,0)==0 && left.ExchangePositiveX(right,.2f)==0,"invalid step is inert");
        const double q=left.ExchangePositiveX(right,1.f/60);
        Check(q>0 && q<=8*.45 && std::abs(left.Quantity()+q-60)<1e-7 &&
              std::abs(right.Quantity()-q-20)<1e-7,"one signed transfer bounded by available layer");
        Check(left.NetTransfer()==-right.NetTransfer() && right.NetTransfer()==q &&
              !left.RemovedQuantity() && !right.AddedQuantity(),"no external source ledger changes");
        bool jet=false;
        for(const auto& f:right.Faces())jet|=f.axis==0 && f.velocity>.01f;
        Check(jet,"receiver inherits directed inflow");
        bool reversed=false;
        for(int i=0;i<840;++i){
            if(i==700)right.AddImpulse({6.5f,1.5f,2},{-95000,0,0},1.9f);
            if(!left.Step(1.f/60,error) || !right.Step(1.f/60,error)){
                Check(false,error.c_str());break;
            }
            const double flow=left.ExchangePositiveX(right,1.f/60);
            reversed|=flow<-.00001;
            if(std::abs(left.Quantity()+right.Quantity()-80)>1e-7){
                Check(false,"closed inventory drift");break;
            }
        }
        Check(reversed,"return wave drives reverse flow in the same pair");
        Check(left.Quantity()<59 && right.Quantity()>21,"head redistributes water beyond the seam cells");
    }
    {
        auto tank=[&](int x,int z,float fill,bool plug=false){
            Settings chart;
            chart.cells={4,4,4};chart.cellSize=1;chart.origin={x*4.f,0,z*4.f};
            Grid g;
            Check(g.Initialize(chart,error),"network tank initializes");
            g.BakeStatic([=](glm::vec3 p){return plug && p.z<4.75f;});
            g.Fill([=](glm::vec3 p){return p.y<fill;});
            Check(g.Step(1.f/60,error),"network pressure and atmosphere initialize");
            return g;
        };
        auto centre=tank(0,0,3),west=tank(-1,0,0),east=tank(1,0,0),north=tank(0,1,0);
        auto c=centre,w=west,e=east,n=north;
        Grid::ExchangeNetwork({{&west,&centre,0},{&centre,&north,2},{&centre,&east,0}},.1f);
        Grid::ExchangeNetwork({{&c,&e,0},{&w,&c,0},{&c,&n,2}},.1f);
        Check(State(c)==State(centre) && State(w)==State(west) && State(e)==State(east) && State(n)==State(north),
              "reordering links cannot change a shared donor or its momentum");
        Check(std::abs(centre.Cells()[centre.Index(3,0,3)].water-.1)<1e-6 &&
              std::abs(centre.Quantity()+west.Quantity()+east.Quantity()+north.Quantity()-48)<1e-7 &&
              std::abs(east.Quantity()-5.4)<1e-6 && east.Quantity()==west.Quantity() &&
              std::abs(north.Quantity()-5.4)<1e-6,"three receivers share original donor inventory at the flux cap");
        auto dry=tank(0,0,0),high=tank(1,0,4),up=tank(0,1,4);
        Grid::ExchangeNetwork({{&dry,&up,2},{&dry,&high,0}},.1f);
        Check(std::abs(dry.Cells()[dry.Index(3,0,3)].water-.9)<1e-6 &&
              std::abs(dry.Quantity()+up.Quantity()+high.Quantity()-128)<1e-7,
              "two reverse inflows cannot overfill their shared corner");
        auto blocked=tank(0,1,0,true),donor=tank(0,0,4),full=tank(1,0,4),open=tank(-1,0,0);
        Grid::ExchangeNetwork({{&donor,&blocked,2},{&donor,&full,0},{&open,&donor,0}},.1f);
        Check(blocked.Quantity()==0 && full.Quantity()==64 && open.Quantity()>0 &&
              std::abs(open.Quantity()+donor.Quantity()-64)<1e-7,
              "blocked Z and full X receivers do not consume the open branch budget");
        auto middle=tank(0,0,0),end=tank(1,0,0),source=tank(-1,0,3);
        Grid::ExchangeNetwork({{&source,&middle,0},{&middle,&end,0}},.1f);
        Check(middle.Quantity()>0 && end.Quantity()==0,"water cannot skip through a chain");
    }
    for(int edge=0;edge<4;++edge){
        Grid sea;
        Settings chart;
        chart.cells={4,4,4};chart.cellSize=1;
        Check(sea.Initialize(chart,error),"coastal grid initializes");
        sea.Fill([](glm::vec3){return false;});
        sea.ExchangeSea(edge,1,.1f);
        Check(sea.AddedQuantity()>0 && std::abs(sea.Quantity()-sea.AddedQuantity())<1e-9,
              "reservoir credits admitted water");
        for(int z=0;z<4;++z)for(int x=0;x<4;++x){
            bool boundary=edge==0?z==0:edge==1?z==3:edge==2?x==0:x==3;
            Check((sea.Cells()[x+16*z].water>0)==boundary,"only the authored sea face exchanges");
        }
        sea.ExchangeSea(edge,0,.1f);
        Check(sea.RemovedQuantity()>0 && std::abs(sea.Quantity()+sea.RemovedQuantity()-sea.AddedQuantity())<1e-9,
              "reservoir records outflow");
    }
    for(bool lid:{false,true}){
        Grid sea;
        Settings chart;
        chart.cells={4,4,4};chart.cellSize=2;
        Check(sea.Initialize(chart,error),"coast initializes for small deficit");
        if(lid)sea.BakeStatic([](glm::vec3 p){return p.y>=4;});
        sea.Fill([](glm::vec3 p){return p.y<4;});
        Check(sea.ChangeWater({1,3,1},.8f,-.25)==-.25,"small surface drain");
        sea.ExchangeSea(0,4,1.f/60);
        Check(lid?sea.AddedQuantity()==0:sea.AddedQuantity()>0,"small intake requires open upward face");
    }
    {
        // A sealed headspace remains a pressure reservoir under ordinary
        // compression. Only sub-resolution free-surface voids use traction.
        Settings chart;
        chart.cells={6,6,6};chart.cellSize=.5f;
        Grid closed;
        Check(closed.Initialize(chart,error),"sealed coast control");
        closed.BakeStatic([](glm::vec3 p){return p.y>=2.5f;});
        closed.Fill([](glm::vec3 p){return p.y<1;});
        Check(closed.Step(1.f/60,error),"sealed headspace");
        const double air=closed.Stats().totalAirMass;
        SolidBox block;
        block.id=44;block.half=glm::vec3(.25f);block.center={1.25f,1.75f,1.25f};
        closed.SetSolids({block});
        Check(closed.Step(1.f/60,error),"displace sealed air");
        bool compressed=false;
        for(auto& pocket:closed.Air())
            compressed|=!pocket.atmosphere && !pocket.unresolved && pocket.pressure>500;
        Check(compressed && std::abs(closed.Stats().totalAirMass-air)<1e-8,
              "resolved trapped air compresses without losing mass");
    }
    float unusedHeight = 123;
    Check(!grid.Surface(0, 0, unusedHeight) && grid.Velocity({}) == glm::vec3(0) &&
              grid.NearbyMass({}, 1) == 0,
          "an uninitialized region has no queryable water");
    auto invalid = settings;
    invalid.cells = {2147483647, 2147483647, 2147483647};
    Check(!grid.Initialize(invalid, error),
          "oversized dimensions reject before integer multiplication");
    invalid = settings;
    invalid.gravity = {0, 0, -9.81f};
    Check(!grid.Initialize(invalid, error),
          "unsupported gravity/chart combinations give an explicit diagnostic");
    settings.cells = {8, 8, 8};
    settings.cellSize = .25f;
    Check(grid.Initialize(settings, error), "bounded grid initializes");
    Check(!grid.Surface(-1, 0, unusedHeight) && !grid.Surface(settings.cells.x, 0, unusedHeight),
          "out-of-region surface queries do not access a cell");
    grid.BakeStatic({});
    const double initial = grid.FillBox({0, 0, 0}, {2, .75f, 2});
    bool completed = true;
    for (int i = 0; i < 120; ++i)
        if (!grid.Step(1.f / 60, error)) {
            completed = false;
            break;
        }
    Check(completed, "filled pool advances two seconds");
    Check(std::abs(grid.Stats().water - initial) < 1e-6,
          "paired transport conserves the global water inventory");
    Check(grid.Stats().rmsSpeed < .02,
          "quiet pool stays quiet without damping or a velocity clamp");
    const auto bytes = State(grid);
    Grid restored;
    SaveArchive read(bytes);
    restored.Persist(read);
    read.Finish();
    Check(State(restored) == bytes, "all fluid and reservoir state roundtrips exactly");
    bool same = true;
    for (int i = 0; i < 20; ++i) {
        if (!grid.Step(1.f / 60, error) || !restored.Step(1.f / 60, error)) {
            same = false;
            break;
        }
        same &= State(grid) == State(restored);
    }
    Check(same, "cold reconstructed fluid state continues deterministically");
    auto rotatedSettings = settings;
    rotatedSettings.rotation = glm::angleAxis(.83f, glm::normalize(glm::vec3(1, -2, 3)));
    rotatedSettings.gravity = rotatedSettings.rotation * rotatedSettings.gravity;
    Grid rotated;
    rotated.Initialize(rotatedSettings, error);
    rotated.BakeStatic({});
    rotated.Fill([&](glm::vec3 p) { return rotated.ToLocal(p).y < .75f; });
    rotated.Step(1.f / 60, error);
    auto rotatedBytes = State(rotated);
    Grid rotatedRead;
    SaveArchive rotatedArchive(rotatedBytes);
    rotatedRead.Persist(rotatedArchive);
    rotatedArchive.Finish();
    Check(State(rotatedRead) == rotatedBytes,
          "saved chart rotations retain their exact accepted bits");
    const auto dir = std::filesystem::temp_directory_path() /
                     ("judas-game-water-" +
                      std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directory(dir);
    Check(grid.Save((dir / "grid").string(), error),
          "normal engine SaveStorage writes water state");
    Grid cold;
    Check(cold.Load((dir / "grid").string(), error), "normal engine SaveStorage reads water state");
    Check(State(cold) == State(grid),
          "file load preserves exact water arrays and reservoir identities");
    const auto before = State(cold);
    Check(!cold.Load((dir / "missing").string(), error) && State(cold) == before,
          "failed load preserves the published grid");
    std::filesystem::remove_all(dir);
    Grid wall;
    wall.Initialize(settings, error);
    wall.BakeStatic([](glm::vec3 p) { return std::abs(p.x - .87f) < .04f; });
    const auto left = wall.FillBox({0, 0, 0}, {.75f, .75f, 2});
    completed = true;
    for (int i = 0; i < 120; ++i)
        if (!wall.Step(1.f / 60, error)) {
            completed = false;
            break;
        }
    double right = 0;
    for (int i = 0; i < int(wall.Cells().size()); ++i)
        if (wall.Center(i).x > 1)
            right += wall.Cells()[i].water;
    Check(completed && right < 1e-6,
          "an unresolved internal wall cannot become an invented connection");
    Check(wall.Stats().sealedAmbiguousCells > 0,
          "ambiguous static cuts are reported and conservatively sealed");
    Check(std::abs(wall.Stats().water - left) < 1e-6,
          "conservative static voxelization preserves authored water");
    Grid tank;
    tank.Initialize(settings, error);
    tank.BakeStatic([](glm::vec3 p) { return std::abs(p.x - 1.f) <= .04f; });
    tank.FillBox({1.04f, 0, 0}, {2, 1, 2});
    tank.Step(1.f / 60, error);
    glm::vec3 center(0);
    SolidBox dry;
    dry.center = {.85f, .4f, 1};
    dry.half = glm::vec3(.1f);
    Check(tank.ImmersedBox(dry, center) == 0, "water cannot buoy a dry body through a static wall");
    dry.center = {-1, .4f, 1};
    Check(grid.ImmersedBox(dry, center) == 0, "water cannot buoy a body outside its finite region");
    Grid full;
    full.Initialize(settings, error);
    full.BakeStatic({});
    const auto fullQuantity = full.FillBox({0, 0, 0}, {2, 2, 2});
    SolidBox insert;
    insert.id = 7;
    insert.center = {1, 1, 1};
    insert.half = glm::vec3(.4f);
    full.SetSolids({insert});
    Check(full.Step(1.f / 60, error), "a body can displace a completely filled region");
    Check(full.Stats().storedDisplacement > .1 &&
              std::abs(full.Stats().water - fullQuantity) < 1e-6,
          "unfittable water remains in explicit storage instead of being deleted");
    full.SetSolids({});
    Check(full.Step(1.f / 60, error) && full.Stats().storedDisplacement < 1e-8 &&
              std::abs(full.Stats().water - fullQuantity) < 1e-6,
          "stored water returns when a moving solid releases capacity");
    const auto beforeInvalidStep = State(full);
    Check(!full.Step(0, error) && State(full) == beforeInvalidStep,
          "invalid intervals reject before mutating physical state");
    Grid sources;
    sources.Initialize(settings, error);
    sources.BakeStatic({});
    const auto initialSources = sources.FillBox({0, 0, 0}, {2, .75f, 2});
    const auto added = sources.ChangeWater({1, 1, 1}, .5f, .02);
    const auto removed = sources.ChangeWater({1, 1, 1}, .5f, -.01);
    Check(std::abs(added - .02) < 1e-10 && std::abs(removed + .01) < 1e-10 &&
              std::abs(sources.Quantity() - (initialSources + added + removed)) < 1e-10,
          "volume sources return accepted signed receipts and preserve their "
          "ledger");
    const auto sourceBytes = State(sources);
    Grid sourceRead;
    SaveArchive readSources(sourceBytes);
    sourceRead.Persist(readSources);
    readSources.Finish();
    Check(State(sourceRead) == sourceBytes && sourceRead.AddedQuantity() == added &&
              sourceRead.RemovedQuantity() == -removed,
          "cold state retains source and drain accounting");
    Check(full.ChangeWater({1, 1, 1}, 1, .1) == 0 &&
              std::abs(full.Quantity() - fullQuantity) < 1e-8,
          "a full receiver applies source backpressure without inventing or "
          "losing water");
    Check(sources.NearbyMass({1e12f, 0, 0}, .5f) == 0 &&
              sources.Velocity({1e12f, 0, 0}) == glm::vec3(0),
          "distant finite queries reject before narrowing coordinates to integer "
          "cells");
    std::cout << checks << " checks, " << failures << " failures\n";
    return failures ? 1 : 0;
}
