#include "WorldPersistence.h"
#include "lighting/ShadowSystem.h"
#include "WorldPresentation.h"
#include "EngineHost.h"
#include "RuntimeWorld.h"
#include "Simulation.h"
#include "SceneSerialization.h"
#include "SceneFingerprint.h"
#include <glm/gtc/matrix_transform.hpp>
#include <chrono>
#include <filesystem>
#include <cstdio>
int checks=0,failures=0;
void Check(bool ok,const char* text){++checks;failures+=!ok;std::printf("%s %s\n",ok?"PASS":"FAIL",text);}
bool Near(glm::vec3 a,glm::vec3 b,float tolerance=2e-4f){return glm::length(a-b)<tolerance;}
// Exercise the actual generated stress rig, including its authored joint frames.
// A final quaternion alone cannot distinguish a stationary head from a full turn.
static int PassiveNeck(const std::filesystem::path& project){
    Scene scene;
    std::string error;
    if(!LoadSceneFromFile((project/"Scenes/separated.judas").string(),scene,error)){
        std::puts(error.c_str());
        return 1;
    }
    for(unsigned i=11;i<110;++i)scene.DestroyObject(i);
    auto* actor=scene.Find(10);
    if(!actor||!actor->render||!actor->ragdoll||actor->ragdoll->bones.size()!=14)return 1;
    actor->scripts.clear();
    auto valid=[](const RagdollDefinition& rig){
        if(rig.bones.size()!=14)return false;
        const auto& neck=rig.bones[1];
        const auto& joint=neck.constraint;
        return neck.joint=="Cranial"&&neck.parent=="Pivot"&&joint.type==JointType::Hinge&&
               joint.limits&&joint.lower==-.65f&&joint.upper==.65f;
    };
    Check(valid(*actor->ragdoll),"passive neck has an authored bounded hinge");
    EngineHost host;
    if(!host.Init("Passive neck",320,240,false,error))return 1;
    host.OpenProjectAssets(project.string(),(project/"Assets").string());
    auto& resources=host.Resources();
    resources.GetMesh(actor->render->meshAsset,error);
    resources.WaitForAll();
    RuntimeWorld original,restored;
    if(!original.Build(scene,&resources,error)){std::puts(error.c_str());return 1;}
    auto step=[&](RuntimeWorld& world){StepPlayedWorld(world,host.GetWindow(),1.f/60);};
    for(int i=0;i<12;++i)step(original);
    std::map<std::string,SaveChunk> chunks;
    Scene snapshot;
    if(!original.RagdollActive(10)||!WorldPersistence::Capture(original,chunks,error)||
       !WorldPersistence::SceneFrom(chunks,snapshot,error)||
       !restored.Build(snapshot,&resources,error,nullptr,nullptr,true)||
       !WorldPersistence::Prepare(restored,error)||!WorldPersistence::Restore(restored,chunks,error)){
        std::puts(error.c_str());
        return 1;
    }
    const auto* savedActor=snapshot.Find(10);
    Check(savedActor&&savedActor->ragdoll&&valid(*savedActor->ragdoll)&&restored.RagdollActive(10),
          "mid-fall restore keeps neck settings");
    for(auto* world:{&original,&restored}){
        auto& physics=world->Physics();
        auto head=world->RuntimeBody(world->RagdollBody(10,"Cranial"));
        auto body=world->RuntimeBody(world->RagdollBody(10,"Pivot"));
        auto floor=world->RuntimeBody(1);
        if(!head.IsValid()||!body.IsValid()||!floor.IsValid())return 1;
        bool contact=false,bounded=true,coherent=true;
        float low=0,high=0;
        for(int i=0;i<160;++i){
            // Excite both stops in free fall, then let the floor impact play out.
            if(i==0||i==5)
                physics.SetAngularVelocity(head,physics.GetTransform(body).rotation*
                                                glm::vec3(i==0?18.f:-18.f,0,0));
            step(*world);
            for(const auto& e:physics.LastStepTouchEvents())
                if(e.phase!=PhysicsWorld::TouchPhase::Exit&&(e.a.id==floor.id||e.b.id==floor.id))
                    contact=true;
            auto q=glm::normalize(glm::inverse(physics.GetTransform(body).rotation)*physics.GetTransform(head).rotation);
            if(q.w<0)q=-q;
            float angle=2*std::atan2(q.x,q.w);
            low=std::min(low,angle);
            high=std::max(high,angle);
            bounded&=std::abs(angle)<.67f&&std::hypot(q.y,q.z)<.01f;
            SceneTransform h,b;
            coherent&=world->JointPose(10,"Cranial","world",1,h)&&world->JointPose(10,"Pivot","world",1,b)&&
                      std::abs(glm::dot(glm::normalize(glm::inverse(b.rotation)*h.rotation),q))>1-1e-5f;
        }
        std::printf("neck range %.6f .. %.6f rad\n",low,high);
        Check(contact&&low<-.55f&&high>.55f,"drop exercises both directions and contacts the floor");
        Check(bounded&&coherent,"physical and skinned head remain bounded throughout impact");
    }
    restored.Destroy();
    original.Destroy();
    return failures?1:0;
}
int main(int argc,char** argv){
 if(argc==3&&std::string(argv[1])=="--neck")return PassiveNeck(std::filesystem::absolute(argv[2]));
 namespace fs=std::filesystem;fs::path out=argc==3?argv[2]:"build/m48-focused";fs::create_directories(out);std::string error;Scene scene,round;
 Check(LoadSceneFromFile("tests/fixtures/animation/ragdoll.judas",scene,error),"ordinary authored ragdoll scene loads");
 if(failures){std::puts(error.c_str());return 1;}std::string text;SaveSceneToString(scene,text);Check(LoadSceneFromString(text,round,error)&&ScenesEqual(scene,round),"mapping/passive constraints serialize normally");
 std::string h1,h2;ComputeSceneFingerprint(scene,h1,error);round.Find(10)->ragdoll->bones[1].mass=3;ComputeSceneFingerprint(round,h2,error);Check(h1!=h2,"mapping contributes to baseline fingerprint");
 EngineHost host;Check(host.Init("M48 focused",320,240,false,error),"real EngineHost context/resources");if(failures)return 1;
 host.OpenProjectAssets(fs::absolute("tests/fixtures/animation").string(),fs::absolute("tests/fixtures/animation/Assets").string());auto& resources=host.Resources();
 resources.GetMesh("46464646464646464646464646464601",error);resources.WaitForAll();
 // Core fixture has no behaviour scripts; all physics steps below use the ordinary game fixed-step function.
 for(auto& o:scene.Objects())o.scripts.clear();scene.Find(11)->animation->clip="Wave";
 {
  Scene modified=scene;auto& bone=modified.Find(10)->ragdoll->bones.at(1);
  bone.shape=RagdollShape::Capsule;bone.radius=.16f;bone.halfExtents.y=.3f;
  RuntimeWorld mapped,restored;
  bool ok=mapped.Build(modified,&resources,error);
  if(ok){mapped.UpdateAnimations(0);ok=mapped.EnterRagdoll(10,error);}
  if(ok)StepPlayedWorld(mapped,host.GetWindow(),1.f/60);
  std::map<std::string,SaveChunk> chunks;Scene snapshot;
  ok=ok&&WorldPersistence::Capture(mapped,chunks,error)&&WorldPersistence::SceneFrom(chunks,snapshot,error)&&
     restored.Build(snapshot,&resources,error,nullptr,nullptr,true)&&WorldPersistence::Prepare(restored,error)&&
     WorldPersistence::Restore(restored,chunks,error);
  auto hasCapsule=[](RuntimeWorld& w) {
   Shape s;BodyTransform pose;
   return w.Physics().GetBodyShape(w.RuntimeBody(w.RagdollBody(10,"Elbow")),s,pose)&&
          s.type==ShapeType::Capsule&&s.halfHeight==.3f&&s.radius==.16f&&!s.asset;
  };
  Check(ok&&hasCapsule(mapped)&&hasCapsule(restored),"mapped native capsule dimensions survive cold reconstruction");
  if(!ok)std::puts(error.c_str());
 }
 RuntimeWorld world;Check(world.Build(scene,&resources,error),"normal runtime builds shared animation and ragdoll authoring");world.UpdateAnimations(0);
 auto* a=world.RuntimeAnimation(10);a->playback.Seek(*a->asset,.5);world.ResolveAnimationPose(*a,0);auto entryPose=a->finalPose;
 auto globals=PoseGlobalMatrices(a->asset->skeleton,entryPose);auto transform=world.PresentedTransform(10,scene.Find(10)->transform,1);auto model=glm::translate(glm::mat4(1),transform.position)*glm::mat4_cast(transform.rotation);
 Check(!JudasLighting::RuntimeShadowScene(world,1.f).volatileContent,"inactive authored rigs permit exact per-chart reuse");

 auto shadowFrame=[&](bool reuse){
#if defined(_WIN32)
     _putenv_s("JUDAS_SHADOW_REUSE",reuse?"1":"0");
#else
     setenv("JUDAS_SHADOW_REUSE",reuse?"1":"0",1);
#endif
     auto& renderer=host.GetRenderer();
     renderer.ResetStats();
     const glm::vec3 eye{0,4,12};
     RenderWorldFrame(renderer,320,240,world,glm::lookAt(eye,glm::vec3(0,1,0),glm::vec3(0,1,0)),
                      glm::perspective(glm::radians(60.f),320.f/240,.1f,100.f),eye,1.f);
     GLint unit=0,width=0,height=0,layers=0;
     glGetIntegerv(GL_ACTIVE_TEXTURE,&unit);
     glActiveTexture(GL_TEXTURE1);
     glGetTexLevelParameteriv(GL_TEXTURE_2D_ARRAY,0,GL_TEXTURE_WIDTH,&width);
     glGetTexLevelParameteriv(GL_TEXTURE_2D_ARRAY,0,GL_TEXTURE_HEIGHT,&height);
     glGetTexLevelParameteriv(GL_TEXTURE_2D_ARRAY,0,GL_TEXTURE_DEPTH,&layers);
     std::vector<float> depth;
     if(width>0&&height>0&&layers==3){
         depth.resize(std::size_t(width)*std::size_t(height)*3);
         glGetTexImage(GL_TEXTURE_2D_ARRAY,0,GL_DEPTH_COMPONENT,GL_FLOAT,depth.data());
         if(glGetError()!=GL_NO_ERROR)depth.clear();
     }
     glActiveTexture(GLenum(unit));
     return depth;
 };
 const auto stationaryDepth=shadowFrame(false);
 shadowFrame(true);
 const auto reusedDepth=shadowFrame(true);
 Check(!stationaryDepth.empty()&&stationaryDepth==reusedDepth&&host.GetRenderer().Stats().reusedShadowPasses==3,
       "all cached directional cascade depths equal forced redraw for a stationary rig");
 a->playback.Seek(*a->asset,.75f);world.ResolveAnimationPose(*a,0);
 const auto movedDepth=shadowFrame(true);
 Check(movedDepth!=stationaryDepth&&movedDepth==shadowFrame(false),
       "animation invalidates changed depth even though the physical rig is inactive");
 a->playback.Seek(*a->asset,.5f);world.ResolveAnimationPose(*a,0);
 size_t baseline=world.Physics().AliveBodyCount();Check(world.EnterRagdoll(10,error),"enter from current mid-Wave pose");if(!world.RagdollActive(10)){std::puts(error.c_str());return 1;}
 Check(JudasLighting::RuntimeShadowScene(world,1.f).volatileContent,"active physical rig uses conservative chart redraw");
 const auto activeDepth=shadowFrame(true);
 Check(host.GetRenderer().Stats().shadowPasses==3&&!activeDepth.empty()&&activeDepth==shadowFrame(false),
       "active physical rig redraws all cascades with depth equal to the forced control");
 auto rootId=world.RagdollBody(10,"Root"),elbowId=world.RagdollBody(10,"Elbow"),tipId=world.RagdollBody(10,"Tip");auto root=world.RuntimeBody(rootId),elbow=world.RuntimeBody(elbowId),tip=world.RuntimeBody(tipId);
 bool positions=true;for(int i=0;i<3;++i){const char* keys[]={"Root","Elbow","Tip"};auto body=world.RuntimeBody(world.RagdollBody(10,keys[i]));auto expected=model*globals[i]*glm::vec4(0,.5,0,1);positions&=Near(world.Physics().GetTransform(body).position,glm::vec3(expected));}
 Check(positions&&world.Physics().AliveBodyCount()==baseline+3,"bone/body offsets produce current resolved world transforms");
 Check(Near(a->finalPose.local[1].translation,entryPose.local[1].translation)&&std::abs(glm::dot(a->finalPose.local[1].rotation,entryPose.local[1].rotation))>1-1e-5f,"physics source preserves activation pose without bind flash");
 PhysicsQueryFilter query;query.ignoredBodies={world.RuntimeBody(1)};auto centre=world.Physics().GetTransform(root).position;auto hit=world.Physics().Raycast(centre+glm::vec3(0,0,3),{0,0,-1},6,query);Check(hit.hit&&world.EntityIdOfBody(hit.body)==rootId,"M44 query sees mapped ordinary entity/body");
 std::map<std::string,SaveChunk> saved;Scene savedScene;Check(WorldPersistence::Capture(world,saved,error)&&WorldPersistence::SceneFrom(saved,savedScene,error),"current snapshot captures articulation ownership");RuntimeWorld continued;
 const bool continuedOkay=continued.Build(savedScene,&resources,error,nullptr,nullptr,true)&&WorldPersistence::Prepare(continued,error)&&WorldPersistence::Restore(continued,saved,error);
 Check(continuedOkay&&continued.RagdollActive(10)&&continued.RagdollBody(10,"Root")&&continued.IsTransientEntity(continued.RagdollBody(10,"Root")),"modern snapshot restores internal bodies under their articulation owner");continued.Destroy();
 auto pairs=world.Physics().FindCollidingPairs();bool adjacent=false;for(auto p:pairs)adjacent|=(p.a.id==root.id&&p.b.id==elbow.id)||(p.a.id==elbow.id&&p.b.id==root.id);Check(!adjacent,"adjacent collision suppressed by generation-aware physical filter");
 world.Physics().ApplyLinearImpulse(tip,{3,0,0});Check(world.Physics().GetLinearVelocity(tip).x>1,"ordinary impulse changes mapped body momentum");
 Check(world.IsBuilt(),"ordinary game fixed-step path starts");auto start=std::chrono::steady_clock::now();
 for(int i=0;i<120;++i)StepPlayedWorld(world,host.GetWindow(),1.f/60);
 double one=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count()/120;
 Check(world.RagdollActive(10)&&world.Physics().GetTransform(root).position.y<centre.y&&std::isfinite(world.Physics().GetLinearVelocity(root).x),"normal Judas gravity/contact path advances finite ragdoll");
 float maxAnchorError=0,maxAngle=0;auto bodies=std::vector<BodyHandle>{root,elbow,tip};
 for(size_t i=1;i<bodies.size();++i){auto child=world.Physics().GetTransform(bodies[i]);auto parent=world.Physics().GetTransform(bodies[i-1]);auto local=glm::normalize(glm::inverse(parent.rotation)*child.rotation);maxAngle=std::max(maxAngle,std::abs(2*std::atan2(local.z,local.w)));}
 // Observe the named constraints via their mapped skeleton pivot positions.
 auto finalGlobals=PoseGlobalMatrices(a->asset->skeleton,a->finalPose);auto current=world.PresentedTransform(10,transform,1);auto currentModel=glm::translate(glm::mat4(1),current.position)*glm::mat4_cast(current.rotation);
 for(int i=0;i<3;++i){auto expected=currentModel*finalGlobals[i]*glm::vec4(0,.5,0,1);maxAnchorError=std::max(maxAnchorError,glm::length(world.Physics().GetTransform(bodies[i]).position-glm::vec3(expected)));}
 Check(maxAngle<1.25f&&maxAnchorError<.002f,"M45 hinge limits and physics-to-local hierarchy mapping remain coherent");
 auto captured=a->finalPose;Check(world.LeaveRagdoll(10,.4,error)&&!world.RagdollActive(10)&&world.Physics().AliveBodyCount()==baseline,"leave releases bodies/constraints immediately");
 Check(std::abs(glm::dot(a->finalPose.local[1].rotation,captured.local[1].rotation))>1-1e-5f,"return contribution captures physical pose without one-frame reset");
 for(int i=0;i<30;++i)StepPlayedWorld(world,host.GetWindow(),1.f/60);Check(!a->external.count("ragdollReturn"),"visual return retires cleanly through M47");
 Check(!JudasLighting::RuntimeShadowScene(world,1.f).volatileContent,"released rig returns to ordinary caster tracking");
 Check(!world.Physics().IsDynamicBody(root),"retired generation handle is invalid");
 Check(world.EnterRagdoll(11,error),"oblique instance maps through arbitrary reference basis");auto rotatedRoot=world.RuntimeBody(world.RagdollBody(11,"Root"));Check(rotatedRoot.id!=root.id&&!world.Physics().SetPairCollisionEnabled(root,rotatedRoot,false),"slot reuse does not resurrect old handles or exclusions");
 auto dead=world.RagdollBody(11,"Tip");world.DestroyEntity(dead);world.UpdateRagdolls(0);Check(!world.RagdollActive(11)&&world.Physics().AliveBodyCount()==baseline,"mapped body destruction tears down remaining articulation");
 SceneTransform placement;placement.position={6,3,0};auto spawned=world.SpawnPrefab("46464646464646464646464646464604",placement,error);world.UpdateAnimations(0);Check(spawned&&world.EnterRagdoll(spawned,error),"prefab-spawned ordinary instance supports ragdoll");world.SetRagdollEnabled(spawned,false,error);Check(!world.RagdollActive(spawned)&&world.DestroyHierarchy(spawned,error),"disable and hierarchy destruction clean physics");
 std::vector<EntityId> group;for(int i=0;i<5;++i){placement.position={float(i*4-8),5,5};auto id=world.SpawnPrefab("46464646464646464646464646464604",placement,error);world.UpdateAnimations(0);if(id&&world.EnterRagdoll(id,error))group.push_back(id);}
 start=std::chrono::steady_clock::now();for(int i=0;i<120;++i)StepPlayedWorld(world,host.GetWindow(),1.f/60);double five=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count()/120;
 Check(group.size()==5,"small group shares one immutable skeleton with independent articulations");for(auto id:group)world.DestroyHierarchy(id,error);Check(world.Physics().AliveBodyCount()==baseline,"group destruction leaves no orphaned physics");
 world.EnterRagdoll(10,error);world.LeaveRagdoll(10,.4f,error);world.RestoreAuthoredState();world.UpdateAnimations(0);
 Check(world.RuntimeAnimation(10)->external.empty()&&world.RuntimeAnimation(10)->playback.time==0,"authored reset clears return contribution and mixer state");
 world.UpdateAnimations(.1f);world.EnterRagdoll(10,error);auto replacedBody=world.RuntimeBody(world.RagdollBody(10,"Root"));
 resources.Invalidate("46464646464646464646464646464601");resources.GetMesh("46464646464646464646464646464601",error);resources.WaitForAll();
 auto* reloaded=world.RuntimeAnimation(10);Check(reloaded->previousWorld.empty()&&reloaded->recentWorld.empty()&&reloaded->motionDt==0,"asset replacement invalidates pose motion observations");
 world.UpdateRagdolls(0);Check(!world.RagdollActive(10)&&!world.Physics().IsDynamicBody(replacedBody)&&world.Physics().AliveBodyCount()==baseline,"asset replacement safely retires old articulation");
 world.Destroy();Check(world.Build(scene,&resources,error),"Stop/reload reconstructs authored world");world.UpdateAnimations(0);Check(!world.RagdollActive(10)&&world.Physics().AliveBodyCount()==baseline,"fresh Play has no stale bodies/constraints");world.Destroy();
 auto freeScene=scene;for(auto& o:freeScene.Objects()){if(o.body)o.body.reset();if(o.ragdoll){o.animation->clip="Wave";o.animation->playOnStart=false;}}
 std::vector<glm::vec3> endpoints;auto rotation=glm::angleAxis(.7f,glm::normalize(glm::vec3(1,2,3)));
 for(int trial=0;trial<2;++trial){auto equivalent=freeScene;if(trial)for(auto& o:equivalent.Objects()){o.transform.position=rotation*o.transform.position;o.transform.rotation=rotation*o.transform.rotation;}
  Check(world.Build(equivalent,&resources,error),"equivalent free-fall authored scene builds");world.UpdateAnimations(0);Check(world.EnterRagdoll(10,error),"equivalent current-pose articulation enters");world.IsBuilt();
  auto body=world.RuntimeBody(world.RagdollBody(10,"Root"));auto before=world.Physics().GetTransform(body).position;
  for(int i=0;i<30;++i)StepPlayedWorld(world,host.GetWindow(),1.f/60);auto change=world.Physics().GetTransform(body).position-before;endpoints.push_back(trial?glm::inverse(rotation)*change:change);world.Destroy();
 }
 Check(Near(endpoints[0],endpoints[1],.002f),"rotated gravity/world articulation produces equivalent physical displacement");
 // The preflight is derived from live bodies and must survive a rebuilt
 // handle table without serializing a cached support or tentative placement.
 {
  auto recovery=scene;
  auto& settings=recovery.Find(10)->characterMotor.emplace();
  settings.enabled=false;
  recovery.Find(10)->ragdoll->physicalAnimation=PhysicalAnimationSettings{};
  RuntimeWorld before,after;
  PhysicalAnimationPlacement candidate;
  candidate.position={-2,.95f,0};
  const auto probe=[&](RuntimeWorld& w){return std::string(w.RecoveryStatus(10,candidate));};
  std::map<std::string,SaveChunk> chunks;
  Scene snapshot;
  bool ok=before.Build(recovery,&resources,error);
  if(ok)before.UpdateAnimations(0);
  PhysicalAnimationRequest passive;
  passive.mode=PhysicalAnimationMode::Passive;
  passive.motorHandoff=true;
  ok=ok&&before.RequestPhysicalAnimation(10,passive,error);
  if(ok)StepPlayedWorld(before,host.GetWindow(),1.f/60);
  ok=ok&&probe(before)=="ready"&&
     WorldPersistence::Capture(before,chunks,error)&&WorldPersistence::SceneFrom(chunks,snapshot,error);
  Check(ok,"supported passive rig captures without queuing a return");
  PhysicalAnimationRequest guarded;
  guarded.resumeMotor=true;
  guarded.placement=candidate;
  guarded.maxRecoveryDistance=3.f;
  auto queued=chunks;
  bool captured=ok&&before.RequestPhysicalAnimation(10,guarded,error)&&
      WorldPersistence::Capture(before,queued,error)&&queued.at("physical-animation").version==3;
  Check(captured&&chunks.at("physical-animation").version==1,"only pending guarded return requires version three");
  before.Destroy();
  ok=ok&&after.Build(snapshot,&resources,error,nullptr,nullptr,true)&&WorldPersistence::Prepare(after,error)&&
     WorldPersistence::Restore(after,chunks,error)&&probe(after)=="ready"&&after.RagdollActive(10);
  Check(ok,"restored rig samples real support with rebuilt handles");
  if(ok){
   after.Physics().CreateStaticBox(candidate.position,{.5f,.2f,.5f},.5f,0);
   Check(probe(after)=="blocked"&&after.RagdollActive(10),"post-restore obstruction invalidates previous clearance");
  }else std::puts(error.c_str());
  after.Destroy();
  RuntimeWorld restored;
  captured=captured&&WorldPersistence::SceneFrom(queued,snapshot,error)&&
      restored.Build(snapshot,&resources,error,nullptr,nullptr,true)&&WorldPersistence::Prepare(restored,error)&&
      WorldPersistence::Restore(restored,queued,error);
  auto pending=restored.PhysicalAnimationSnapshot(10).pending;
  Check(captured&&pending&&pending->maxRecoveryDistance==3.f,"guard survives handle reconstruction");
  if(captured){
   GravitySelection zero;
   zero.acceleration=glm::vec3(0);
   restored.SetGravitySelection(10,zero,error);
   StepPlayedWorld(restored,host.GetWindow(),1.f/60);
   auto result=restored.PhysicalAnimationSnapshot(10);
   Check(restored.RagdollActive(10)&&!result.pending&&result.mode==PhysicalAnimationMode::Passive&&
         result.diagnostic.find("no-gravity")!=std::string::npos,"restored pending return refuses lost gravity");
  }else std::puts(error.c_str());
  restored.Destroy();
 }
 host.Shutdown();
 std::printf("PERFORMANCE one_articulation_whole_fixed_step_ms=%.6f five_articulations_whole_fixed_step_ms=%.6f samples=120 mapped_bodies_each=3\n",one,five);std::printf("OBSERVATIONS mapped_center_residual=%.9g max_hinge_angle=%.9g\n",maxAnchorError,maxAngle);
 std::printf("SUMMARY %d checks %d failures\n",checks,failures);return failures?1:0;
}
