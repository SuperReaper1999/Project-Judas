#include "WaterReview.h"
#include "editor/PlanetWater.h"

namespace WaterReview {
namespace {
// Rotate the projected patch boundaries relative to the world-aligned box.
// Keep the box inside one cube face, as required by native terrain cutouts.
void Rotated(PlanetSettings settings) {
    settings.rotation=glm::angleAxis(.47,glm::dvec3(0,1,0));
    SceneFluidVolumeComponent water;
    water.countX=20;water.countY=6;water.countZ=18;water.spacing=.5f;
    PlanetWater::Bounds box({0,-2.5f,0},water);
    std::map<SceneObjectId,TerrainV2::Source> tiles;
    std::string error;
    for(unsigned i=0;i<4;++i){
        glm::dvec3 ray(i&1?.003:-.003,1,i&2?.003:-.003);
        Check(TerrainV2::CreatePlanetPatch(settings,ray,32,tiles[i+1],error),error);
    }
    SceneObjectId anchor=0;
    const glm::dvec3 origin(0,settings.radius,0);
    Check(box.Covered(settings,origin,tiles,anchor,error) && anchor,"rotated coverage");
    for(unsigned i=1;i<=4;++i) {
        auto missing=tiles.extract(i);
        Check(!box.Covered(settings,origin,tiles,anchor,error),"accepted incomplete rotated coverage");
        tiles.insert(std::move(missing));
    }
}
// Use the same planet paint under the bed and on the streamed globe.
// An outer ridge gives the swimmer a bearing without adding tank walls.
void Banks(PlanetSettings &planet,const Draft &pond) {
    planet.palette={{{.18f,.30f,.19f},{.45f,.36f,.24f},{.19f,.24f,.265f},{.76f,.61f,.42f}}};
    auto ray=[&](glm::vec2 p){return glm::normalize(glm::dvec3(p.x,planet.radius,p.y));};
    PlanetPaintStroke shore{3,3.25,{}};
    for(auto p:pond.points)shore.path.push_back(ray(p));
    shore.path.push_back(shore.path.front());
    planet.paint.push_back({1,12,{ray({-3,0}),ray({4,0})}});
    planet.paint.push_back(shore);
    planet.paint.push_back({2,4.5,{ray({-2,0}),ray({2,-.4f})}});
    planet.paint.push_back({2,6,{ray({-9,5}),ray({-6,10})}});
    PlanetHeightPatch rim{{0,1,0},48,97,{}};
    for(int x=-48;x<=48;++x)for(int z=-48;z<=48;++z){
        double r=std::hypot(x,z), a=std::atan2(z,x);
        double ridge=5.4+2.4*std::sin(7*a)+1.2*std::cos(13*a)+.6*std::sin(1.2*x+.3*z);
        rim.heights.push_back(ridge*glm::smoothstep(11.,21.,r)*(1-glm::smoothstep(24.,37.,r)));
    }
    planet.patches.push_back(std::move(rim));
}
struct Crossing {
    float wave=0;
    std::vector<glm::vec3> marker;
    int approach=0, wading=0, swimming=0, far=0, landed=0, displaced=0;
};
Crossing Swim(Lab &lab,const Scene &scene,SceneObjectId water,bool pulse) {
    JobSystem jobs(2);
    ResourceManager resources(nullptr,&lab.assets,&jobs);
    RuntimeWorld world;
    world.ConfigureProject(lab.project.Settings());
    Check(world.Build(scene,&resources,lab.error),lab.error);
    InputSystem input;
    Check(input.SetMap(lab.project.Settings().input,lab.error),lab.error);
    auto *g=world.GridWater()->Find(water);
    auto *m=world.RuntimeCharacter(3);
    Check(g && m,"missing polar swimmer or grid");
    const auto quantity=g->Quantity();
    const glm::vec3 centre{0,-1000,0};
    for(int x:{3,20}){
        auto p=g->ToWorld(g->Center(g->Index(x,3,9)));
        Check(glm::distance(g->Gravity(p),glm::normalize(centre-p)*9.81f)<1.e-5f,
              "opposite banks need actual local radial gravity");
    }
    Check(g->WetPoint({0,-2,0}) && !g->WetPoint({6.65f,-2,-4.65f}) &&
          g->Cells()[g->Index(25,0,0)].staticCapacity==0,
          "water leaked through a projected bank or left a dry seam");
    Crossing result;
    const auto h=world.RuntimeBody(4);
    const glm::vec3 sensor{-1,-.35f,1.5f};
    for(int i=0;i<670;++i){
        input.BeginFrame();
        input.SetPhysical("key:W",i>=35 && i<490);
        input.SetPhysical("key:Space",i>=225 && i<410);
        input.SetPhysical("key:F",pulse && i==93);
        input.BeginFixedStep();
        StepAuthoritativeWorld(world,input,1.f/60);
        auto pos=m->position;
        auto depth=world.SampleWater(pos,glm::normalize(pos-centre),.6f,.3f).immersion;
        const auto support=m->result.supported;
        if(i<36 && support && depth==0)++result.approach;
        if(support && depth>.05f)++result.wading;
        if(!support && depth>.55f){
            ++result.swimming;
            if(pos.x<-.1f && pos.z<-.1f)++result.far;
        }
        if(pos.x<-6 && support && depth==0)++result.landed;
        glm::vec3 wet;
        auto displaced=g->ImmersedBox(JudasWater::ReadBox(world.Physics(),h,glm::vec3(.2f)),wet);
        if(displaced>.01f)++result.displaced;
        result.marker.push_back(world.Physics().GetTransform(h).position);
        if(i>=93 && i<160)
            result.wave=std::max(result.wave,std::abs(g->Velocity(sensor).x));
        if(i==118){
            auto field=JudasWater::BuildSurfaceField(*g);
            for(float x:{-.12f,.12f})for(float z:{-.12f,.12f}){
                glm::vec3 w{x,-.5f,z},p=g->ToLocal(w);
                auto surface=field.At(p.x,p.z,p.y);
                Check(g->WetPoint(w) && surface.coverage>.9f && surface.height>p.y,
                      "visual field and occupancy disagree at a terrain seam");
            }
        }
        Check(std::abs(quantity-g->Quantity())<1.e-6 && g->AddedQuantity()==0 && g->RemovedQuantity()==0,
              "polar lake water budget changed");
    }
    std::cout<<"Polar lake pulse="<<pulse<<" m3="<<quantity<<" start="<<result.approach
             <<" wade="<<result.wading<<" swim="<<result.swimming<<" across="<<result.far
             <<" landed="<<result.landed<<" displacement="<<result.displaced
             <<" vx="<<result.wave<<" float-x="<<result.marker.back().x<<'\n';
    return result;
}
}

void Lab::Planet(bool qualify) {
    EditorDocument doc;
    EditorContext c{doc,project,panels,requests,host,assets};
    auto &scene=doc.GetScene();
    auto &settings=scene.Settings();
    settings.name="Polar lake";
    settings.sunDirection={-.4f,.80f,.44f};
    settings.ambientColor={.25f,.29f,.34f};
    settings.backgroundColor={.49f,.73f,.88f};
    settings.worldOrigin={0,1000,0};
    PlanetSettings planet;
    planet.radius=1000;
    planet.collisionSpacing=.5;
    planet.collisionRadius=12;
    if(qualify)Rotated(planet);
    Draft d;
    d.terrain=1;d.mode=Draft::Mode::Advanced;
    d.level=0;d.depth=2.5f;d.bank=3;d.cell=.5f;
    d.points={{-6,-3},{0,-5},{6,-4},{7,0},{6,4},{-4,5},{-6,2}};
    Banks(planet,d);
    scene.CreateObject("Planet / Water Brush").planet=planet;
    auto &field=scene.CreateObject("Radial gravity");
    field.transform.position={0,-1000,0};
    field.gravity.emplace().regionRadius=10000;
    auto &player=scene.CreateObject("Swimmer");
    player.transform.position={10,1,.9f};
    player.characterMotor.emplace();
    player.ui=SceneUIComponent{"c0ac0000000000000000000000000005","review"};
    player.scripts.push_back({1,"c0ac0000000000000000000000000004",true,R"({"planet":true})"});
    auto &marker=scene.CreateObject("Floating marker");
    marker.transform.position={.35f,.05f,1.5f};
    marker.render.emplace().color={.95f,.055f,.015f};
    marker.body.emplace().motion=SceneBodyMotion::Dynamic;
    marker.body->restitution=0;
    marker.render->halfExtents=marker.body->halfExtents=glm::vec3(.2f);
    marker.body->mass=22;
    auto path=(root/"Scenes/Planet.judas").string();
    for(int x:{-1,1})for(int z:{-1,1}){
        if(qualify && x==1 && z==1){
            Check(doc.SaveAs(path,error),error);
            auto before=scene;
            auto incomplete=d;
            Check(!LakeBrush::Apply(incomplete,c,error) && error.find("Cover the whole")!=std::string::npos &&
                  ScenesEqual(before,scene) && !doc.IsDirty(),"missing patch changed provider: "+error);
        }
        TerrainV2::Source source;
        Check(TerrainV2::CreatePlanetPatch(planet,{x/128.,1,z/128.},32,source,error),error);
        TerrainRevision::Products products;
        Check(TerrainRevision::Cook(source,c,products,"polar-",error),error);
        auto &tile=scene.CreateObject(std::string(x<0?"West":"East")+(z<0?" / north":" / south"));
        tile.transform=TerrainV2::PlanetTerrainPlacement(planet,*source.chart,settings.worldOrigin);
        tile.body.emplace();
        tile.render.emplace().color=glm::vec3(1);
        tile.landscape.emplace().planet=1;
        TerrainRevision::Install(&tile,products);
    }
    Check(doc.SaveAs(path,error),error);
    const auto before=scene;
    if(qualify){
        Draft over=d;
        over.cell=.05f;
        Check(!LakeBrush::Apply(over,c,error) && error.find("262144")!=std::string::npos &&
              ScenesEqual(before,scene) && !doc.IsDirty(),"excessive polar grid changed provider");
    }
    Check(LakeBrush::Apply(d,c,error),error);
    const auto saved=scene;
    Check(d.water && saved.Find(d.water)->fluidVolume && doc.CanUndo(),"missing Advanced lake");
    Check(saved.Find(1)->planet->patches.size()==planet.patches.size()+1 &&
          saved.Find(1)->planet->patches.front().heights==planet.patches.front().heights,
          "Water Brush changed the outer ridge");
    doc.Undo();
    Check(ScenesEqual(scene,before),"undo left projected edits behind");
    doc.Redo();
    Check(ScenesEqual(scene,saved),"redo missed the water or a chart");
    Check(doc.Save(error),error);
    if(!qualify)return;
    EditorDocument re;
    Check(re.Load(path,error),error);
    EditorContext edit{re,project,panels,requests,host,assets};
    const auto initial=re.GetScene();
    Draft read;
    for(SceneObjectId id:{SceneObjectId(1),SceneObjectId(8),SceneObjectId(d.water)}){
        re.Select(id);
        Check(LakeBrush::Load(read,edit,error),error);
        Check(read.water==d.water && read.mode==d.mode && read.points==d.points && read.revision==d.revision,
              "planet, sibling and body must reach the same saved recipe");
    }
    auto stale=read;
    read.mode=Draft::Mode::Basic;
    Check(LakeBrush::Apply(read,edit,error),error);
    Check(re.GetScene().Find(d.water)->basicWater && !re.GetScene().Find(d.water)->fluidVolume,
          "mode switch duplicated the water");
    auto plain=re.GetScene();
    Check(!LakeBrush::Apply(stale,edit,error) && ScenesEqual(plain,re.GetScene()),"stale water revision accepted");
    re.Undo();
    Check(ScenesEqual(initial,re.GetScene()) && LakeBrush::Load(read,edit,error,d.water) &&
          read.mode==d.mode,"undo did not recover Advanced recipe");
    re.Redo();
    Check(ScenesEqual(plain,re.GetScene()) && LakeBrush::Load(read,edit,error,d.water) &&
          read.mode==Draft::Mode::Basic,"redo did not recover Basic recipe");
    read.mode=Draft::Mode::Advanced;
    read.depth=2;
    Check(LakeBrush::Apply(read,edit,error),error);
    Check(re.GetScene().Find(d.water)->fluidVolume->fillHeight==2,"mode reversion changed identity");
    auto pulse=Swim(*this,initial,d.water,true);
    auto quiet=Swim(*this,initial,d.water,false);
    Check(pulse.approach>5 && pulse.wading && pulse.swimming>60 && pulse.far>15 && pulse.landed>25,
          "walk, wade, swim across both seams and stand");
    // Compare at equal ticks. The float has a small natural oscillation
    // even when the player sends no pulse.
    float lift=0;
    for(int i=0;i<160;++i){
        auto delta=pulse.marker[i]-quiet.marker[i];
        if(i<93)Check(glm::length(delta)<1.e-6f,"unmatched initial float");
        else lift=std::max(lift,delta.y);
    }
    auto travel=pulse.marker.back().x-quiet.marker.back().x;
    std::cout<<"Matched polar pulse: vertical difference="<<lift<<" m, horizontal difference="<<travel<<" m\n";
    Check(pulse.displaced>360 && pulse.wave>quiet.wave+.1f && lift>.01f && travel>.25f,
          "physical wave and marker response");
}
} // namespace WaterReview
