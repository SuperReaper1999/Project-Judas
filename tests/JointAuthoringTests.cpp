#include "WorldPersistence.h"
#include "Prefab.h"
#include "RuntimeWorld.h"
#include "ResourceManager.h"
#include "SceneSerialization.h"
#include "SceneFingerprint.h"
#include "InputSystem.h"
#include "ScriptSystem.h"
#include <filesystem>
#include <fstream>
#include <cstdio>
int checks=0,failures=0;void Check(bool v,const char* s){++checks;failures+=!v;std::printf("%s %s\n",v?"PASS":"FAIL",s);}

static void JointLifecycle(const std::filesystem::path& dir,AssetDatabase& assets,ResourceManager& resources){
    const auto path=dir/"Assets"/"joint-patch.js";
    std::ofstream(path)<<R"JS(import {physics,world} from 'judas';
export default class {
    constructor({entity}) { this.owner=entity; this.i=0; }
    update() {
        const i=this.i++;
        if(i===0) {
            this.j=physics.createJoint(this.owner,{type:'hinge',bodyA:world.entity('2'),anchorB:{x:1,y:0,z:0}});
            this.j.setLimits(-.25,.25);
            this.j.configure({enabled:false});
        } else if(i===1) this.j.configure({enabled:true});
        else if(i===2) this.j.destroy();
    }
})JS";
    std::string error;
    AssetRecord record;
    Check(assets.Track(path.string(),record,error),"register joint lifecycle script");
    Scene scene;
    auto& owner=scene.CreateObject("Translated owner");
    owner.scripts.push_back({1,record.id,true,"{}"});
    owner.transform.position={10,0,0};
    owner.transform.rotation=glm::angleAxis(.5f,glm::vec3(0,0,1));
    const auto rotation=owner.transform.rotation;
    const auto anchor=owner.transform.position+rotation*glm::vec3(1,0,0);
    auto& body=scene.CreateObject("Participant");
    body.body=SceneBodyComponent{};
    body.body->motion=SceneBodyMotion::Dynamic;
    body.transform.position=anchor;
    RuntimeWorld world;
    InputSystem input;
    if(!world.Build(scene,&resources,error)){Check(false,"build joint lifecycle script");return;}
    for(int phase=0;phase<2;++phase){
        world.UpdateScripts(&input,.02f);
        JointState state;
        Check(world.Scripts()&&world.Scripts()->Diagnostics().empty()&&
              world.Physics().GetJoint(world.RuntimeJoint(1),state)&&
              state.settings.enabled==(phase==1)&&state.settings.limits&&
              state.settings.lower==-.25f&&state.settings.upper==.25f&&
              glm::length(state.settings.anchorB-anchor)<1e-5f&&
              glm::length(state.settings.frameB-rotation)<1e-5f&&
              world.RuntimeDefinition(1)->joint->settings.anchorB==glm::vec3(1,0,0),
              "partial configure retains setters and transforms the authored frame just once");
    }
    Check(!world.SetRuntimeMotionType(2,SceneBodyMotion::Kinematic,false,error),"participant stays pinned");
    world.UpdateScripts(&input,.02f);
    Check(!world.RuntimeJoint(1).IsValid()&&world.SetRuntimeMotionType(2,SceneBodyMotion::Kinematic,false,error),
          "script destroy releases motion authority");

    Scene managed;
    for(int i=0;i<4;++i){
        auto& object=managed.CreateObject("Managed body");
        object.body=SceneBodyComponent{};
        object.body->motion=SceneBodyMotion::Dynamic;
        object.body->managed=true;
        object.transform.position.x=float(i*3);
    }
    RuntimeWorld live;
    SceneJointComponent joint;
    joint.bodyA=3;
    joint.bodyB=4;
    joint.settings.anchorB={-3,0,0};
    if(!live.Build(managed,&resources,error)||!live.SetRuntimeJoint(1,joint,false,error)||
       !live.SetRuntimeJoint(2,joint,false,error)){Check(false,"create shared runtime joints");return;}
    Check(!live.SetEntityFidelity(3,SimulationFidelity::Coarse)&&
          !live.SetEntityFidelity(4,SimulationFidelity::Dormant)&&live.RuntimeJoint(1).IsValid(),
          "both live endpoints refuse reduced fidelity");
    std::map<std::string,SaveChunk> chunks;
    Scene saved;
    RuntimeWorld restored;
    if(!WorldPersistence::Capture(live,chunks,error)||!WorldPersistence::SceneFrom(chunks,saved,error)||
       !restored.Build(saved,&resources,error,nullptr,nullptr,true)||!WorldPersistence::Prepare(restored,error)||
       !WorldPersistence::Restore(restored,chunks,error)){Check(false,"restore shared runtime joints");return;}
    for(auto* w:{&live,&restored}){
        auto replacement=joint;
        replacement.bodyB=99;
        const auto first=w->RuntimeJoint(1);
        Check(!w->SetRuntimeJoint(1,replacement,false,error)&&w->RuntimeJoint(1).id==first.id,
              "invalid replacement preserves the original joint");
        replacement.bodyB=2;
        Check(w->SetRuntimeJoint(1,replacement,false,error)&&!w->SetEntityFidelity(4,SimulationFidelity::Coarse)&&
              !w->SetEntityFidelity(2,SimulationFidelity::Coarse),"shared and replacement participants stay pinned");
        Check(w->SetRuntimeJoint(2,{},true,error)&&w->SetEntityFidelity(4,SimulationFidelity::Coarse)&&
              !w->SetEntityFidelity(3,SimulationFidelity::Coarse),"only final release permits demotion");
        Check(w->DestroyEntity(2)&&!w->RuntimeDefinition(1)->joint&&
              w->SetEntityFidelity(3,SimulationFidelity::Coarse),"participant destruction retires the surviving owner's joint");
    }
}
int main(){
 namespace fs=std::filesystem;auto dir=fs::temp_directory_path()/"judas-m45-authoring";fs::remove_all(dir);fs::create_directories(dir/"Assets");std::string error,text;
 Scene source;auto& a=source.CreateObject("Root");auto root=a.id;a.body=SceneBodyComponent{};a.body->motion=SceneBodyMotion::Dynamic;
 auto& b=source.CreateObject("Child");auto child=b.id;b.parent=root;b.transform.position={2,0,0};b.body=SceneBodyComponent{};b.body->motion=SceneBodyMotion::Dynamic;
 b.joint=SceneJointComponent{};b.joint->bodyA=root;b.joint->bodyB=child;b.joint->settings.anchorA={1,0,0};b.joint->settings.anchorB={-1,0,0};
 SaveSceneToString(source,text);Scene round;Check(LoadSceneFromString(text,round,error)&&ScenesEqual(source,round),"joint authored roundtrip");
 std::string hash,changed;ComputeSceneFingerprint(source,hash,error);round.Find(child)->joint->settings.enabled=false;ComputeSceneFingerprint(round,changed,error);Check(hash!=changed,"joint settings affect canonical authored fingerprint");
 auto path=(dir/"Assets/assembly.judasprefab").string();SaveSceneToFile(source,path,error);AssetDatabase assets;assets.Scan(dir.string(),(dir/"Assets").string());AssetRecord asset;Check(assets.Track(path,asset,error),"joint prefab normal asset");
 Scene scene;SceneTransform place;SceneObjectId first,second;Check(InstantiatePrefab(scene,source,asset.id,place,first,error),"first joint prefab");place.position={5,0,0};Check(InstantiatePrefab(scene,source,asset.id,place,second,error),"second joint prefab");auto c=scene.Find(first)->prefabIds.at(child);Check(scene.Find(c)->joint->bodyA==first&&scene.Find(c)->joint->bodyB==c,"stable participant remapping");
 Scene before=scene;scene.Find(c)->joint->settings.enabled=false;CapturePrefabEdits(before,scene);Scene resolved;Check(ResolvePrefabs(scene,&assets,resolved,error)&&!resolved.Find(c)->joint->settings.enabled,"generic joint override");
 ResourceManager resources(nullptr,&assets);RuntimeWorld world;Check(world.Build(scene,&resources,error),"joint prefab actual world build");auto h=world.RuntimeJoint(c);JointState state;Check(h.IsValid()&&world.Physics().GetJoint(h,state)&&!state.active,"runtime joint respects authored override");
 auto spawned=world.SpawnPrefab(asset.id,place,error);EntityId jointOwner=0;for(const auto& o:world.ScriptObjects())if(o.parent==spawned&&o.joint)jointOwner=o.id;
 Check(spawned&&jointOwner&&world.RuntimeJoint(jointOwner).IsValid(),"runtime spawned participant hierarchy creates joint");
 std::map<std::string,SaveChunk> saved;Scene savedScene;RuntimeWorld restored;Check(WorldPersistence::Capture(world,saved,error)&&WorldPersistence::SceneFrom(saved,savedScene,error)&&restored.Build(savedScene,&resources,error,nullptr,nullptr,true)&&WorldPersistence::Prepare(restored,error)&&WorldPersistence::Restore(restored,saved,error)&&restored.RuntimeJoint(jointOwner).IsValid(),"created joint hierarchy current snapshot persistence");
 auto retained=world.RuntimeJoint(jointOwner);world.DestroyHierarchy(spawned,error);Check(!world.Physics().GetJoint(retained,state),"hierarchy destruction invalidates joint");
 Scene invalid=source;invalid.Find(child)->joint->bodyA=999;SaveSceneToString(invalid,text);Check(!LoadSceneFromString(text,round,error),"missing participant rejected atomically");
 source.DestroyObject(root);Check(source.Objects().empty(),"hierarchy deletion clears joint references");
 JointLifecycle(dir,assets,resources);
 std::printf("SUMMARY %d checks %d failures ERROR %s\n",checks,failures,error.c_str());return failures?1:0;
}
