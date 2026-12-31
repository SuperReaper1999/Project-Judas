#include "EngineHost.h"
#include "InteractivePlay.h"
#include "PerformanceProfiler.h"
#include "Project.h"
#include "RuntimeWorld.h"
#include "SceneSerialization.h"
#include "ScreenshotWriter.h"
#include "ScriptSystem.h"
#include "WorldPresentation.h"
#include "WorldGraphicsState.h"
#include "fluid/GameWaterRuntime.h"
#include "fluid/GameWaterSurface.h"
#include "WaterVisualGpuControls.h"
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <numeric>

namespace {
int checks=0,failures=0;
void Check(bool result,const std::string& message){++checks;failures+=!result;std::cout<<(result?"PASS ":"FAIL ")<<message<<'\n';}
using Clock=std::chrono::steady_clock;
void Measure(std::vector<double> values,const std::string& label){
    std::sort(values.begin(),values.end());if(values.empty())return;
    std::cout<<"MEASURE "<<label<<" n="<<values.size()<<" median="<<values[values.size()/2]
             <<" p95="<<values[std::size_t(std::ceil(values.size()*.95))-1]<<" worst="<<values.back()<<" ms\n";
}
#if defined(__linux__) && !defined(__ANDROID__)
void CheckGraphicsRecreation(EngineHost& host, const Project& project,
                             const std::filesystem::path& root) {
    std::string error;
    Scene scene;
    RuntimeWorld world;
    world.ConfigureProject(project.Settings());
    auto& assets = host.Resources();
    if (!LoadSceneFromFile((root/"Scenes/pool.judas").string(),scene,error) ||
        !world.Build(scene,&assets,error)) {
        Check(false,"build advanced water transition fixture: "+error);
        return;
    }
    assets.WaitForAll();
    auto& water = *world.GridWater();
    const auto id = water.Owners().front();
    const auto& grid = *water.Find(id);
    const auto& config = grid.Configuration();
    const auto origin = grid.ToWorld({config.cells.x*.5f*config.cellSize,0,
                                      config.cells.z*.5f*config.cellSize});
    const float level = world.RuntimeDefinition(id)->fluidVolume->fillHeight;
    const auto eye = origin+config.rotation*glm::vec3(-3,level+2,5.8f);
    const auto target = origin+config.rotation*glm::vec3(-1,level-.4f,0);
    const auto view = glm::lookAt(eye,target,config.rotation*glm::vec3(0,1,0));
    constexpr int width = 1280, height = 800;
    const auto projection = glm::perspective(glm::radians(70.f),1.6f,.05f,300.f);
    auto pixels = [&](bool showWater, WorldRenderPurpose purpose=WorldRenderPurpose::Observer) {
        world.SetRenderVisible(id,true,showWater);
        auto& renderer = host.GetRenderer();
        RenderWorldFrame(renderer,width,height,world,view,projection,eye,1,0,purpose);
        std::vector<unsigned char> result;
        renderer.CaptureFrame(width,height,result);
        return result;
    };
    auto visibleWater = [&](const char* point) {
        const auto dry = pixels(false);
        auto wet = pixels(true);
        Check(wet.size() == 3*width*height && dry.size() == wet.size() && wet != dry,
              std::string("advanced water surface contributes visible pixels ")+point);
        return wet;
    };
    const auto startBackend = host.GetWindow().UsesVulkan();
    const auto initialQuantity = grid.Quantity();
    const auto initialTime = world.SimulationTimeSeconds();
    const auto initial = visibleWater("before graphics recreation");
    {
        auto& renderer=host.GetRenderer();
        const auto original=renderer.Quality();
        renderer.ResetStats();
        pixels(true);
        const auto authoredTriangles=renderer.Stats().triangles;
        auto reflections=original;
        reflections.waterReflectionSteps=0;
        Check(renderer.SetGraphicsQuality(reflections,error),"select sky-only reflection fallback");
        const auto skyOnly=pixels(true);
        Check(skyOnly!=initial&&skyOnly!=pixels(false)&&grid.Quantity()==initialQuantity,
              "reflection trace changes rendered pixels while water and physical quantity remain");
        auto coarse=original;
        coarse.waterSurfaceLodBias=1;
        Check(renderer.SetGraphicsQuality(coarse,error),"apply coarser Advanced Water surface tessellation");
        renderer.ResetStats();
        const auto coarseImage=pixels(true);
        const auto coarseTriangles=renderer.Stats().triangles;
        Check(coarseTriangles<authoredTriangles&&coarseImage!=initial,
              "water visual bias reduces actual submitted triangles and changes surface pixels");
        std::cout<<"MEASURE water surface preset triangles authored="<<authoredTriangles
                 <<" coarse="<<coarseTriangles<<'\n';
        Check(coarseImage!=pixels(false)&&grid.Quantity()==initialQuantity&&world.SimulationTimeSeconds()==initialTime,
              "coarser water stays visible and retains physical quantity and time");
        coarse.renderScale=.5f;
        Check(renderer.SetGraphicsQuality(coarse,error,{width,height}),"allocate half-resolution water and scene target");
        const auto dryScaled=pixels(false,WorldRenderPurpose::Runtime);
        const auto wetScaled=pixels(true,WorldRenderPurpose::Runtime);
        Check(renderer.MainViewSize()==glm::ivec2(width/2,height/2)&&wetScaled!=dryScaled,
              "water optics and transparent surface remain visible through scaled scene composition");
        Check(renderer.SetGraphicsQuality(original,error)&&pixels(true)==initial,
              "resetting water bias recovers the authored image");
    }
    std::vector<bool> backends{startBackend};
    if (startBackend) backends = {false,true};
    for (const bool useVulkan : backends) {
        WorldGraphicsState state;
        if (!world.CaptureGraphicsState(state,error) ||
            !world.ReleaseWorldGraphics(host.GetRenderer(),error) || !assets.DetachGraphics(error) ||
            !host.RebuildDesktopGraphics("Advanced water graphics recreation",width,height,false,useVulkan,error) ||
            !world.RestoreGraphicsState(state,host.GraphicsCaps(),error)) {
            Check(false,"recreate advanced water graphics: "+error);
            return;
        }
        assets.WaitForAll();
        const std::string backend = useVulkan ? "Vulkan" : "OpenGL";
        const auto restored = visibleWater(useVulkan ? "after restoration on Vulkan" : "after restoration on OpenGL");
        if (useVulkan == startBackend)
            Check(restored==initial,"graphics recreation restores the same advanced water image on "+backend);
        Check(grid.Quantity()==initialQuantity && world.SimulationTimeSeconds()==initialTime,
              "graphics restoration preserves water quantity and simulation clock on "+backend);
    }
}
#endif
}
int main(int argc,char** argv){

    const std::filesystem::path out=std::filesystem::absolute(argc>1?argv[1]:".cache/water-visual-check");
    const bool measured=argc>2&&std::string(argv[2])=="--measure";
    std::filesystem::create_directories(out);
    // Numerical controls are independent of screenshots or the new shaders.
    JudasWater::Settings config;config.cells={8,8,8};config.cellSize=.4f;config.origin={-1.6f,0,-1.6f};
    JudasWater::Grid grid;std::string error;Check(grid.Initialize(config,error),"initialize physical reference pool");
    grid.FillBox({-2,0,-2},{2,1.6f,2});
    const auto quantity=grid.Quantity();const auto field=JudasWater::BuildSurfaceField(grid);
    const auto a=field.At(.8f,1.2f,1.6f),b=field.At(.80001f,1.2f,1.6f);
    Check(std::abs(a.height-1.6f)<1e-5f&&glm::length(a.gradient)<1e-5f,"continuous reconstruction reproduces a level pool");
    Check(std::abs(a.height-b.height)<1e-5f,"no height seam at a render patch boundary");
    const auto fine=JudasWater::BuildPoolSurface(field,4),coarse=JudasWater::BuildPoolSurface(field,1);
    Check(fine.vertices.size()>coarse.vertices.size()*8,"visual refinement is independent of simulation resolution");
    Check(std::all_of(fine.vertices.begin(),fine.vertices.end(),[](const auto& v){return std::isfinite(v.position.y)&&std::isfinite(v.normal.x)&&std::isfinite(v.normal.y)&&(v.tangent.z>.5f||v.normal.y>.999f);}),"quiet pool has smooth shared upward normals and finite outline faces");
    Check(grid.Quantity()==quantity,"reconstruction leaves physical water quantity unchanged");
    // The shader samples the first row of a run, even when the impulse
    // and the visible crest are several cells above the stationary bed.
    {
        auto driven=grid;
        driven.AddImpulse({-.2f,1.4f,-.2f},{80,0,0},.31f);
        Check(driven.Step(.001f,error),"wave-front reference step");
        const auto wave=JudasWater::BuildSurfaceField(driven);
        int tip=0;
        while(tip+1<8 && wave.intervals[wave.Index(3,tip+1,3)].z>0)++tip;
        const auto current=driven.Velocity({-.2f,(tip+.5f)*.4f,-.2f});
        const auto bed=driven.Velocity({-.2f,.2f,-.2f});
        const int bottom=wave.Index(3,0,3);
        Check(tip>=3 && glm::length(current-bed)>.001f &&
              std::abs(wave.intervals[bottom].w-glm::length(current))<1.e-5f &&
              glm::length(wave.flow[bottom]-glm::vec2(current.x,current.z))<1.e-5f,
              "surface speed and direction follow the driven crest, including at the run's first row");
    }
    // Compare patch-local layer reuse with independent point queries. Exercise
    // fractional coordinates, clamped edges and sloping reference heights.
    auto slope=field;
    for(int z=0;z<slope.cells.z;++z)for(int x=0;x<slope.cells.x;++x)
        for(int y=0;y<slope.cells.y;++y) {
            const int i=slope.Index(x,y,z);
            if(slope.intervals[i].z>0) slope.intervals[i].y-=.02f*(x+z);
            slope.flow[i]={.1f*x,.2f*z};
        }
    for(unsigned level=1;level<=6;++level) {
        const auto surface=JudasWater::BuildPoolSurface(slope,level);
        std::size_t top=0;
        bool match=true;
        for(const auto& v:surface.vertices)if(v.tangent.z<.5f) {
            const auto s=slope.At(v.uv.x,v.uv.y,v.tangent.w,v.tangent.y);
            ++top;
            match=match&&std::abs(v.position.y-s.height)<1e-5f&&glm::length(v.uv1-s.velocity)<1e-5f
                &&glm::length(v.normal-glm::normalize(glm::vec3(-s.gradient.x,1,-s.gradient.y)))<1e-5f;
        }
        Check(match&&top==64*level*level*6,"patch samples match direct height, normal and flow at subdivision "+std::to_string(level));
    }
    JudasWater::SolidBox body;body.center={0,1,0};body.kind=JudasWater::SolidBox::Kind::Capsule;body.radius=.3f;body.halfHeight=.6f;body.half={.3f,.9f,.3f};
    grid.SetSolids({body});grid.Step(1.f/60,error);
    const auto afterMotion=grid.Quantity();
    const auto carved=JudasWater::BuildSurfaceField(grid);
    const auto near=carved.At(1.6f,1.6f,1.6f);
    Check(near.coverage>.9f&&near.height>1.5f,"moving-solid exclusion does not punch a render hole around a swimmer");
    Check(grid.Quantity()==afterMotion,"optical continuation does not manufacture physical water");
    const auto displacedSurface=JudasWater::BuildPoolSurface(carved);
    const float extent=config.cells.x*config.cellSize;
    Check(std::none_of(displacedSurface.vertices.begin(),displacedSurface.vertices.end(),[&](const auto& v){
        return v.tangent.z>.5f&&v.uv.x>.001f&&v.uv.y>.001f&&v.uv.x<extent-.001f&&v.uv.y<extent-.001f;
    }),"displacement waves do not create internal closing faces in a fully wet pool footprint");
    JudasWater::Settings broad=config;broad.cells={12,8,12};broad.origin={-2.4f,0,-2.4f};
    JudasWater::Grid held;held.Initialize(broad,error);held.FillBox({-3,0,-3},{3,1.6f,3});
    JudasWater::SolidBox parcel;parcel.center={0,.8f,-.6f};parcel.half={.85f,.8f,.65f};
    body.center={0,1,.6f};
    held.SetSolids({body,parcel});held.Step(1.f/60,error);
    const auto heldQuantity=held.Quantity();const auto heldField=JudasWater::BuildSurfaceField(held);
    const auto covered=heldField.intervals[heldField.Index(6,2,4)];
    Check(covered.z>0&&covered.y>1.5f,
          "multi-cell held-body interior continues the optical medium from connected wet witnesses");
    bool entry=true;
    for(int i=0;i<45;++i){
        body.center={0,2.3f-i*.04f,.6f};held.SetSolids({body,parcel});held.Step(1.f/60,error);
        const auto optical=JudasWater::BuildSurfaceField(held);
        const float eye=body.center.y+.65f; // Actual Workshop camera height.
        if(eye<1.58f){const auto interval=optical.intervals[optical.Index(6,int(eye/.4f),7)];entry=entry&&interval.z>0&&interval.y>=eye;}
    }
    Check(entry,"entering the water with an adjacent held object does not open an optical camera pocket");
    Check(std::abs(held.Quantity()-heldQuantity)<1e-9,"held-object optical reconstruction preserves physical quantity");
    JudasWater::Grid gated;gated.Initialize(config,error);
    gated.Fill([](glm::vec3 p){return p.x<-.4f&&p.y<1.6f;});
    JudasWater::SolidBox gate;gate.center={0,1.6f,0};gate.half={.4f,1.6f,2};
    gated.SetSolids({gate});Check(gated.Step(1.f/60,error),"seated gate");
    const auto backed=JudasWater::BuildSurfaceField(gated);
    Check(backed.intervals[backed.Index(3,2,4)].z>0 &&
          backed.intervals[backed.Index(4,2,4)].z==0,
          "wet face covered but no synthetic sheet on the dry face of a moving barrier");
    JudasWater::Grid divided;divided.Initialize(config,error);
    divided.BakeStatic([](glm::vec3 p){return std::abs(p.x)<.06f;});
    divided.Fill([](glm::vec3 p){return p.x<0&&p.y<1.6f;});
    body.center={.2f,1,.2f};body.radius=.2f;body.half={.2f,.8f,.2f};
    divided.SetSolids({body});divided.Step(1.f/60,error);
    const auto drySide=JudasWater::BuildSurfaceField(divided);
    Check(drySide.intervals[drySide.Index(4,2,4)].z==0,
          "a dry swimmer behind a closed static wall does not acquire an optical water cavity");
    // Two adjoining films sit in successive Y cells on a cut bank. Their
    // numeric intervals miss by 12 cm: a per-patch height filter used to
    // emit two exposed walls, plus a break in the middle of the top.
    auto bank=field;
    for(int z=0;z<8;++z)for(int x=0;x<8;++x)for(int y=0;y<8;++y) {
        const int start=x<4?1:2;
        const float top=x<4?.68f:.92f;
        bank.intervals[bank.Index(x,y,z)]=y==start?glm::vec4(start*.4f,top,1,.35f)
                                                   :glm::vec4(-1,-1,0,y+1);
    }
    bank.IdentifySheets();
    for(unsigned lod:{1u,2u,4u}){
        auto bankMesh=JudasWater::BuildPoolSurface(bank,lod);
        int internal=0,lower=0,upper=0;
        bool continuous=true;
        for(const auto& v:bankMesh.vertices){
            if(v.tangent.z>.5f) {
                if(v.uv.x>.001f&&v.uv.x<3.199f&&v.uv.y>.001f&&v.uv.y<3.199f)++internal;
            } else if(std::abs(v.uv.x-1.6f)<1e-5f){
                const auto sample=bank.At(v.uv.x,v.uv.y,v.tangent.w,v.tangent.y);
                if(v.tangent.w<.8f)++lower;else ++upper;
                continuous=continuous&&std::abs(v.position.y-.8f)<1e-5f
                    &&std::abs(sample.height-.8f)<1e-5f&&std::abs(sample.coverage-1)<1e-5f
                    &&std::abs(sample.gradient.x-.45f)<1e-5f;
            }
        }
        Check(internal==0&&lower&&upper&&continuous,
              "low-tide film has one shared height and normal at the seam with no internal face");
    }
    // A dry column must remain dry, and changing the membership of a
    // neighbouring sheet invalidates a cached mesh even if heights barely move.
    auto divide=bank;
    for(int z=0;z<8;++z)for(int x=0;x<8;++x)for(int y=0;y<8;++y) {
        auto& v=divide.intervals[divide.Index(x,y,z)];
        if(x==4)v={-1,-1,0,8};else if(v.z>0)v.z=1;
    }
    divide.IdentifySheets();
    bool dry=divide.intervals[divide.Index(3,1,2)].z!=divide.intervals[divide.Index(5,2,2)].z;
    for(const auto& v:JudasWater::BuildPoolSurface(divide).vertices)
        dry=dry&&(std::abs(v.uv.x-1.8f)>.05f);
    Check(dry&&!divide.SameTopology(bank),"a dry channel remains open between shoreline sheets");
    auto relabel=bank;
    for(auto& v:relabel.intervals)if(v.z>0)v.z+=1;
    Check(!relabel.SameTopology(bank),"cached water geometry belongs to its original sheet");
    auto changed=field;
    for(auto& v:changed.intervals)if(v.z>0)v.y=1.7f;
    for(int z=0;z<8;++z)for(int x=0;x<8;++x)changed.intervals[changed.Index(x,4,z)]={0,1.7f,1,0};
    Check(changed.SameTopology(field),"changing level across a cell boundary reuses surface topology");
    // Two pools in one column must retain the dry air gap.
    JudasWater::Grid layers;layers.Initialize(config,error);
    layers.Fill([](glm::vec3 p){return p.y<.7f||(p.y>1.6f&&p.y<2.3f);});
    const auto layered=JudasWater::BuildSurfaceField(layers);
    const auto gap=layered.intervals[layered.Index(3,3,3)];
    Check(gap.z==0,"render intervals preserve an actual dry gap between separate layers");
    // The animation pair belongs to one continuous run. The endpoints are
    // optical samples only. A top can cross a vertical cell boundary.
    auto calm=field;
    calm.PrepareMotion(nullptr,0);
    auto wave=changed;
    for(auto& v:wave.intervals)if(v.z>0)v.w=1;
    for(auto& u:wave.flow)u={1,0};
    wave.PrepareMotion(&calm,1.f/60);
    const auto current=wave.motion[1];
    Check(wave.motion.size()==2*64&&std::abs(wave.motion[0].x-1.6f)<1.e-5f &&
          std::abs(current.x-1.7f)<1.e-5f && current.y>0 && current.y<1 &&
          current.z>0 && current.z<1 && current.w==0 && wave.intervals[0].w==1,
          "moving foam ramps up in the direction of the surface current without changing its source");
    auto spike=calm;
    for(auto& v:spike.intervals)if(v.z>0)v.z=2;
    spike.intervals[spike.Index(3,0,3)].y+=.06f;
    spike.PrepareMotion(&calm,1.f/60);
    const int tip=2*(3*8+3)+1;
    Check(std::abs(spike.motion[tip].x-1.63f)<1.e-5f &&
          std::abs(spike.motion[tip-2].x-1.6075f)<1.e-5f &&
          std::abs(spike.intervals[spike.Index(3,0,3)].y-1.66f)<1.e-5f,
          "the optical peak spreads across its wet neighbours without changing physical levels");
    auto fading=calm;
    fading.PrepareMotion(&spike,1.f/60);
    Check(spike.crests[13].w>0 && fading.crests[13].z==spike.crests[13].w &&
          fading.crests[13].w>0 && fading.crests[13].w<fading.crests[13].z &&
          fading.crests[13].y==0,"crest memory fades continuously and stays in its own packed column");
    spike.intervals[spike.Index(2,0,3)].z=3;
    spike.PrepareMotion(nullptr,0);
    Check(std::abs(spike.motion[tip].x-1.645f)<1.e-5f,
          "the crest filter refuses an axis crossing a different sheet");
    auto easing=field;
    easing.PrepareMotion(&wave,1.f/60);
    Check(easing.motion[0]==current && easing.motion[1].y>0 && easing.motion[1].y<current.y,
          "a quieting crest sheds wash progressively across fixed steps");
    for(float elapsed:{0.f,-1.f,1.f}){
        auto reset=field;
        reset.PrepareMotion(&wave,elapsed);
        Check(reset.motion[0]==reset.motion[1] && reset.motion[0].y==0 &&
              reset.motion[0].z==0,"no stale wash after rewind or long visibility gap");
    }
    auto split=layered;
    for(int z=0;z<8;++z)for(int y=0;y<8;++y)for(int x=0;x<8;++x) {
        const int i=split.Index(x,y,z);
        split.flow[i]={y<3?-1.f:1.f,0};
    }
    split.PrepareMotion(nullptr,0);
    Check(split.motion.size()==2*split.intervals.size() && split.motion.front().z<0 &&
          split.motion[2*split.Index(0,4,0)].z>0 && split.motion[2*split.Index(0,3,0)]==glm::vec4(0),
          "stacked currents stay separate across dry air");
    auto newShore=bank;
    newShore.PrepareMotion(&divide,1.f/60);
    const int east=2*4;
    Check(newShore.motion[east].x==newShore.motion[east+1].x &&
          newShore.motion[east].y==0 && newShore.motion[east+1].y>0,
          "a newly wet column starts on the current top without a ghost of a dry layer");
    auto presented=JudasWater::BuildSurfaceField(grid);
    presented.PrepareMotion(&calm,1.f/60);
    Check(!presented.motion.empty() && grid.Quantity()==afterMotion,
          "updating render history after the swimmer step leaves that step's exact quantity unchanged");
    JudasWater::Grid exactLayers;exactLayers.Initialize(config,error);
    // Put analytic boundaries between seed sample planes, rather than exactly
    // on a float-rounded .7/2.3 quadrature point from the separate gap fixture.
    exactLayers.Fill([](glm::vec3 p){return p.y<.8f||(p.y>1.6f&&p.y<2.4f);});
    const auto layerMesh=JudasWater::BuildPoolSurface(JudasWater::BuildSurfaceField(exactLayers));
    bool lowerLayer=false,upperLayer=false,distinct=true;
    for(const auto& v:layerMesh.vertices)if(v.tangent.z<.5f){
        const bool low=std::abs(v.position.y-.8f)<1e-5f,high=std::abs(v.position.y-2.4f)<1e-5f;
        lowerLayer|=low;upperLayer|=high;distinct=distinct&&(low||high);
    }
    Check(lowerLayer&&upperLayer&&distinct,"separate water layers retain both known surface heights without bridging their air gap");

    const auto root=std::filesystem::path(__FILE__).parent_path().parent_path()/"projects/water_v2_workshop";
    Project project;if(!project.Load((root/"water_v2_workshop.judasproj").string(),error)){std::cerr<<error;return 1;}
    EngineHost host;if(!host.Init("Water visual qualification",1280,800,false,error)){std::cerr<<error;return 1;}
    host.OpenProjectAssets(project.RootDir(),project.AssetsDir());host.Resources().SetBlockingMode(true);
    const auto connected=RunConnectedWaterControls(host.GetRenderer(),out.string());
    Check(connected.passed,connected.details);
    if(argc>2&&std::string(argv[2])=="--connected-only")return failures?1:0;
    const auto gpuControl=RunWaterVisualGpuControls(host.GetRenderer(),out.string());Check(gpuControl.passed,gpuControl.details);
    if(argc>2&&std::string(argv[2])=="--gpu-only"){
        std::cout<<checks<<" checks, "<<failures<<" failures\n";
        return failures?1:0;
    }
    auto& window=host.GetWindow();window.SetTestInputMode(true);window.Input().SetMap(project.Settings().input,error);
    auto& renderer=host.GetRenderer();auto& profiler=PerformanceProfiler::Get();profiler.Enable(true);
    std::ofstream rows(out/"timings.csv");rows<<"scene,frame,simulation_ms,render_cpu_ms,rendered\n";
    for(const std::string name:{"pool","rotated","radial","planet-basin"}){
        auto owned=std::make_unique<RuntimeWorld>();auto& world=*owned;world.ConfigureProject(project.Settings());
        Scene scene;if(!LoadSceneFromFile((root/"Scenes"/(name+".judas")).string(),scene,error)||!world.Build(scene,&host.Resources(),error)){std::cerr<<error;return 1;}
        host.Resources().WaitForAll();InteractivePlay play;
        if(!play.Begin(world,WorldCoordinates(world.Settings().worldOrigin),error)){std::cerr<<error;return 1;}
        auto* water=world.GridWater();const auto owners=water->Owners();const auto id=owners[0];
        const auto& settings=water->Find(id)->Configuration();
        const auto origin=water->Find(id)->ToWorld(glm::vec3(settings.cells.x*.5f*settings.cellSize,0,settings.cells.z*.5f*settings.cellSize));
        const auto rotation=settings.rotation;const auto up=rotation*glm::vec3(0,1,0);
        const auto definition=world.RuntimeDefinition(id);const float level=definition->fluidVolume->fillHeight;
        auto worldPoint=[&](glm::vec3 p){return origin+rotation*p;};
        auto step=[&](){window.Input().BeginFrame();host.PumpResources();play.Frame(window,renderer,1.f/60,false);};
        for(int frame=0;frame<40;++frame)step();
        const auto before=water->Find(id)->Quantity();
        auto render=[&](glm::vec3 eye,glm::vec3 target,const std::string& label,bool save){
            profiler.BeginFrame("Water visual "+name+" "+label);
            RenderWorldFrame(renderer,1280,800,world,glm::lookAt(worldPoint(eye),worldPoint(target),up),
                glm::perspective(glm::radians(70.f),1.6f,.05f,300.f),worldPoint(eye),1,1.f/60,WorldRenderPurpose::Observer);
            if(save){std::vector<unsigned char> pixels;renderer.CaptureFrame(1280,800,pixels);
                Check(WriteRgbPng((out/(name+"-"+label+".png")).string(),1280,800,pixels),"capture "+name+" "+label);}
            window.SwapBuffers();profiler.EndFrame();
        };
        render({1000,100,0},{2000,100,0},"offscreen",false);
        const auto hidden=profiler.History().back();
        Check(std::none_of(hidden.scopes.begin(),hidden.scopes.end(),[](const auto& scope){
            return std::string_view(scope.name).find("Grid water ")==0;
        }),name+" unseen water performs no visual field, surface, upload or optics work");
        render({-3,level+2,5.8f},{-1,level-.4f,0},"above",true);
        render({-3,level+.2f,3},{1,level-.05f,-2},"grazing",true);
        render({-3,level+.015f,2},{-1,level,-2},"waterline",true);
        render({-3,level-.55f,2},{1,level-.55f,-2},"under-horizontal",true);
        const float bank=-settings.cells.x*settings.cellSize*.5f;
        render({bank+.4f,level-.45f,0},{bank,level-.4f,-1},"wall-close",true);
        render({-3,level-.55f,2},{-2,level+1.5f,0},"under-up",true);
        render({-3,level-.55f,2},{-2,.2f,0},"under-down",true);
        render({-.8f,level+.45f,3.6f},{.1f,level-1.2f,2.6f},"shore",true);
        for(int i=0;i<7;++i)render({-3,level+.12f-i*.04f,2},{-1,level,-2},"cross-"+std::to_string(i),true);
        std::vector<double> simulation,submission;
        renderer.FinishForDiagnostics();profiler.BeginFrame("drain before measurement");
        renderer.PollProfileGPU();profiler.EndFrame();profiler.Clear();
        for(int frame=0;frame<180;++frame){
            if(frame==30)water->AddImpulse(id,worldPoint({-3,level-.1f,0}),rotation*glm::vec3(0,500,0),.6f);
            profiler.BeginFrame("Water measured "+name);
            auto start=Clock::now();step();
            simulation.push_back(std::chrono::duration<double,std::milli>(Clock::now()-start).count());
            const bool visible=measured||frame%30==0;
            double renderTime=0;
            if(visible){
                start=Clock::now();const auto eye=worldPoint({-3,level-.45f,2});
                RenderWorldFrame(renderer,1280,800,world,glm::lookAt(eye,worldPoint({1,level-.35f,-2}),up),
                    glm::perspective(glm::radians(70.f),1.6f,.05f,300.f),eye,1,1.f/60,WorldRenderPurpose::Observer);
                window.SwapBuffers();renderTime=std::chrono::duration<double,std::milli>(Clock::now()-start).count();submission.push_back(renderTime);
            }
            rows<<name<<','<<frame<<','<<simulation.back()<<','<<renderTime<<','<<visible<<'\n';
            profiler.EndFrame();
        }
        Check(!water->Paused(id),name+" disturbance remains physically healthy");
        Check(std::abs(water->Find(id)->Quantity()-before)<1e-5,name+" presentation and impulses conserve physical quantity");
        render({-3,level+1,3},{-2,level-.5f,-1},"disturbed",true);
        const auto added=water->ChangeWater(id,worldPoint({-3,level+.4f,0}),2,4);
        for(int i=0;i<30;++i)step();
        render({-3,level+1,3},{-2,level-.5f,-1},"rising-level",true);
        Check(added>0&&std::abs(water->Find(id)->Quantity()-before-added)<1e-5,name+" changing levels follow real source receipts");
        Measure(simulation,name+" simulation");Measure(submission,name+(measured?" render-submit-and-present":" sampled render (quick gate; not a benchmark)"));
        renderer.FinishForDiagnostics();renderer.PollProfileGPU();
        Check(profiler.Export((out/(name+"-profile.json")).string(),error),"retain named CPU/GPU intervals");
        Check(glGetError()==GL_NO_ERROR,name+" water rendering has no GL errors");
        const auto* scripts=world.Scripts();Check(scripts&&scripts->Diagnostics().empty(),name+" normal game scripts remain healthy");
        play.End();owned.reset();
    }
    const auto reused=RunWaterVisualGpuControls(renderer);
    Check(reused.passed,"small-camera optics remain correct after larger views: "+reused.details);
#if defined(__linux__) && !defined(__ANDROID__)
    CheckGraphicsRecreation(host,project,root);
#endif
    std::cout<<checks<<" checks, "<<failures<<" failures\n";
    return failures?1:0;
}
