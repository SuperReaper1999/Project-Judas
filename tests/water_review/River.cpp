#include "WaterReview.h"
#include "SaveArchive.h"

namespace WaterReview {
namespace {
struct Result {
    double pocket=0,initialPocket=0,start=0,head=0,upstream=0,below=0,basin=0,peakBasin=0,added=0,removed=0,displaced=0;
    int bendTick=-1,endTick=-1;
};
Result Run(Lab& lab,const char* name,Scene scene,bool open,bool pump=false,bool returnFlow=false){
    InputSystem input;
    std::string error;
    Check(input.SetMap(lab.project.Settings().input,error),error);
    JobSystem jobs(2);
    ResourceManager resources(nullptr,&lab.assets,&jobs);
    RuntimeWorld world;
    world.ConfigureProject(lab.project.Settings());
    Check(world.Build(scene,&resources,error),error);
    auto *g=world.GridWater()->Find(5);
    Check(g,"missing headwater grid");
    Result r;
    r.start=g->Quantity();
    auto pocket=[&](){
        double volume=0;
        for(int k=0;k<int(g->Cells().size());++k)if(g->Cells()[k].water>0){
            const float x=g->ToWorld(g->Center(k)).x;
            if(x>=-1.55f && x<-1.05f)volume+=g->Cells()[k].water;
        }
        return volume;
    };
    r.initialPocket=pocket();
    auto h=world.RuntimeBody(4);
    // Lifting at this phase trapped a trace air pocket that went negative
    // at tick 407, preventing a subsequent save even without the pump.
    constexpr int lift=103,pumpStart=487;
    for(int i=0;i<(returnFlow?2400:pump?727:600);++i){
        input.BeginFrame();
        input.SetPhysical("key:G",open && (i==lift || (returnFlow && i==420)));
        input.SetPhysical("key:F",pump && i==pumpStart);
        input.BeginFixedStep();
        StepAuthoritativeWorld(world,input,1.f/60);
        Check(world.GridWater()->Error().empty(),"river paused: "+world.GridWater()->Error());
        Check(world.Scripts()->Diagnostics().empty(),"river script diagnostic");
        r.added=g->AddedQuantity();
        r.removed=g->RemovedQuantity();
        Check(std::abs(g->Quantity()-r.start-r.added+r.removed)<1e-6,"river ledger");
        if(!pump || i<pumpStart)Check(r.added==0 && r.removed==0,"unrequested source");
        r.upstream=r.below=r.basin=0;
        for(int k=0;k<int(g->Cells().size());++k){
            const auto& cell=g->Cells()[k];
            if(!(cell.water>=0 && cell.displaced>=0 && cell.airMass>=0 && cell.capacity>=0 &&
                 cell.staticCapacity>=cell.capacity && cell.water<=cell.capacity+1e-10)){
                std::cerr<<"invalid "<<name<<" "<<i<<":"<<k<<" water="<<cell.water<<" displaced="<<cell.displaced
                         <<" air="<<cell.airMass<<" capacity="<<cell.capacity<<" static="<<cell.staticCapacity<<std::endl;
                Check(false,"invalid water before save");
            }
            if(cell.water<=0)continue;
            auto p=g->ToWorld(g->Center(k));
            if(p.x<-.8f)r.upstream+=cell.water;
            if(p.x>-.60863733f)r.below+=cell.water;
            if(p.x>3.5f && p.z>-.5f)r.basin+=cell.water;
        }
        if(i==lift-1){r.head=r.upstream;r.pocket=pocket();}
        if(i==407 || i==568){
            SaveArchive archive;
            auto copy=*g;
            copy.Persist(archive);
            SaveArchive read(archive.bytes);
            JudasWater::Grid restored;
            restored.Persist(read);
            read.Finish();
            Check(restored.Quantity()==g->Quantity(),"river snapshot lost water");
        }
        if(r.below>.1 && r.bendTick<0)r.bendTick=i;
        if(r.basin>.1 && r.endTick<0)r.endTick=i;
        r.peakBasin=std::max(r.peakBasin,r.basin);
        r.displaced=std::max(r.displaced,g->Stats().storedDisplacement);
        if(i%150==119)std::cout<<"tick "<<i<<" x<gate="<<r.upstream<<" lower="<<r.below<<" outlet="<<r.basin<<'\n';
    }
    auto y=world.Physics().GetTransform(h).position.y;
    std::cout<<name<<" m3="<<r.start<<" pocket="<<r.initialPocket<<"->"<<r.pocket<<" initial="<<r.head<<" above="<<r.upstream
             <<" below="<<r.below<<" basin="<<r.basin<<" peak="<<r.peakBasin<<" bend="<<r.bendTick
             <<" outlet="<<r.endTick<<" gate="<<y<<" added="<<r.added<<" removed="<<r.removed
             <<" displaced="<<r.displaced<<std::endl;
    Check(std::abs(y-(open && !returnFlow?3.75f:.95f))<.001f,"kinematic gate never moved or blocked unexpectedly");
    world.Destroy();
    resources.Shutdown();
    return r;
}
}

void Lab::River(bool qualify){
    EditorDocument doc;
    EditorContext c{doc,project,panels,requests,host,assets};
    auto dry=TerrainV2::Create(129,129,.25f);
    dry.bottom=-3;
    dry.top=6;
    dry.layerColours={{{.24f,.33f,.15f},{.45f,.33f,.19f},{.30f,.31f,.24f},{.3f,.45f,.26f}}};
    for(unsigned i=0;i<dry.heights.size();++i){
        float x=.25f*(i%129)-16,z=.25f*(i/129)-16;
        float ripple=.5f+.24f*std::sin(x*3.f-z)+.20f*std::sin(x*.7f-z*2.f);
        dry.heights[i]=2.38f-.059f*(x+4)+ripple*.20f;
        float bank=1-glm::smoothstep(1.f,2.9f,std::abs(z-glm::mix(-1.8f,.65f,glm::smoothstep(-2.f,2.f,x))));
        dry.weights[i]={(1-bank)*(1-ripple),bank*ripple,bank*(1-ripple),(1-bank)*ripple};
    }
    Base(c,dry,"River");
    auto& scene=doc.GetScene();
    auto& view=scene.CreateObject("River watch");
    view.ui=SceneUIComponent{"c0ac0000000000000000000000000005","review"};
    view.scripts.push_back({1,"c0ac0000000000000000000000000006",true,"{}"});
    auto& gate=scene.CreateObject("Lift gate");
    // Align both gate faces with cell boundaries (the curved brush places
    // column 24 at x=.01636267). A partially occupied voxel can trap a film.
    gate.transform.position={-.85863733f,.95f,-1.25f};
    gate.render.emplace();
    gate.render->color={.91f,.35f,.06f};
    gate.body.emplace();
    gate.body->motion=SceneBodyMotion::Kinematic;
    gate.body->halfExtents=gate.render->halfExtents={.25f,1.26f,2.35f};
    Check(doc.SaveAs((root/"Scenes/River.judas").string(),error),error);
    Draft d;
    d.terrain=1;d.shape=Draft::River;d.mode=Draft::Mode::Advanced;
    d.level=2;d.depth=1.2f;d.cell=.25f;d.bank=.75f;d.width=3.2f;
    d.points={{-6,-1.8f},{-2,-1.8f},{2,.65f},{6,.65f}};
    d.headwater=true;d.fall=.8f;
    auto before=scene;
    auto invalid=d;
    invalid.fall=-1;
    Check(!LakeBrush::Apply(invalid,c,error) && ScenesEqual(before,scene),"negative fall accepted");
    invalid=d;invalid.confluence=true;
    Check(!LakeBrush::Apply(invalid,c,error) && ScenesEqual(before,scene),"ambiguous branch accepted");
    invalid=d;invalid.cell=.05f;invalid.fall=20;
    Check(!LakeBrush::Apply(invalid,c,error) && ScenesEqual(before,scene),"over-budget river accepted");
    Check(LakeBrush::Apply(d,c,error),error);
    Check(d.water==5 && scene.Find(d.water)->fluidVolume,"missing river owner");
    const auto after=scene;
    doc.Undo();
    Check(ScenesEqual(before,scene),"river undo");
    doc.Redo();
    Check(ScenesEqual(after,scene),"river redo");
    Check(doc.Save(error),error);
    EditorDocument reopened;
    Check(reopened.Load(doc.Path(),error),error);
    EditorContext active{reopened,project,panels,requests,host,assets};
    reopened.Select(5);
    Draft read;
    Check(LakeBrush::Load(read,active,error),error);
    Check(read.Release() && read.fall==d.fall && read.points==d.points,"headwater recipe lost");
    auto actual=reopened.GetScene();
    TerrainV2::Source bed;
    Check(TerrainV2::LoadAsset(assets.Find(read.revision)->path,bed,error),error);
    float start=bed.heights[57*129+48],mid=bed.heights[62*129+64],end=bed.heights[67*129+84];
    std::cout<<"river bed "<<start<<", "<<mid<<", "<<end<<std::endl;
    Check(std::abs(start-.8f)<1e-5 && start>mid && mid>end && end<.15f,"river bed gradient");
    read.mode=Draft::Mode::Basic;
    Check(LakeBrush::Apply(read,active,error),error);
    Check(reopened.GetScene().Find(5)->basicWater.has_value(),"no Basic switch");
    reopened.Undo();
    Check(ScenesEqual(actual,reopened.GetScene()),"undo to sloped river failed");
    if(!qualify)return;
    reopened.Select(5);
    Check(LakeBrush::Load(read,active,error),error);
    auto wind=read;
    wind.windResponse=.6f;
    Check(LakeBrush::Apply(wind,active,error),error);
    Check(LakeBrush::Load(wind,active,error,5) && wind.windResponse==.6f,"wind on headwater");
    wind.mode=Draft::Mode::Basic;
    Check(LakeBrush::Apply(wind,active,error),error);
    Check(LakeBrush::Load(wind,active,error,5) && wind.windResponse==.6f,"dormant wind lost");
    wind.mode=Draft::Mode::Advanced;
    Check(LakeBrush::Apply(wind,active,error),error);
    Check(reopened.GetScene().Find(5)->fluidVolume->windResponse==.6f,"wind lost on Advanced return");
    for(int step=0;step<3;++step)reopened.Undo();
    Check(ScenesEqual(actual,reopened.GetScene()),"wind undo");
    auto straight=read;
    straight.points={{-6.f,0.f},{6.f,0.f}};
    Check(!LakeBrush::Apply(straight,active,error) && ScenesEqual(actual,reopened.GetScene()),"changed control count");
    doc.Undo();
    straight=d;
    straight.points={{-6.f,0.f},{6.f,0.f}};
    straight.reaches.clear();straight.water=0;
    Check(LakeBrush::Apply(straight,c,error),error);
    Check(scene.Find(straight.water)->fluidVolume->fillOutline.size()==4,"head cutoff duplicated at a mitre");
    doc.Undo();
    Check(ScenesEqual(before,scene),"simple river undo");
    read.fall=0;
    Check(LakeBrush::Apply(read,active,error),error);
    auto level=reopened.GetScene();
    auto zero=actual;
    zero.Find(2)->gravity->magnitude=0;
    auto flow=Run(*this,"fall",actual,true);
    auto flat=Run(*this,"level",level,true);
    auto blocked=Run(*this,"closed",actual,false);
    auto drift=Run(*this,"zero",zero,true);
    auto returned=Run(*this,"return",actual,true,true,true);
    Check(returned.peakBasin>.1 && returned.removed>1 && returned.below<1e-5 &&
          std::abs(returned.start-returned.upstream)<1e-5,"closed pump must return the entire tailwater");
    auto sustained=Run(*this,"pump",actual,true,true);
    Check(flow.start>1 && std::abs(flow.start-flat.start)<.001 && flow.bendTick>120 &&
          flow.endTick>flow.bendTick && flow.basin>flat.basin+.1,"insufficient downhill contrast");
    Check(flow.pocket>flow.initialPocket+1 && flow.pocket>drift.pocket+1 &&
          flow.below>flat.below+1 && flow.head>flow.start-.001,"no accumulation or excess downhill transport");
    Check(blocked.below<1e-5 && drift.below<1e-5 && blocked.upstream>flow.upstream+1,"leaking gate or gravity control");
    Check(sustained.added>1 && sustained.removed>=sustained.added &&
          sustained.removed-sustained.added<=1 && sustained.upstream>flow.upstream+1,"unaccounted pump volume");
}
}
