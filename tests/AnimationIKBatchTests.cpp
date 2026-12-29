#include "EngineHost.h"
#include "Project.h"
#include "RuntimeWorld.h"
#include "SceneSerialization.h"
#include "JobSystem.h"
#include "PerformanceProfiler.h"
#include <SDL2/SDL.h>
#include <cstring>
#include <cstdio>
#include <stdexcept>
#include <atomic>
#include <vector>
#include <filesystem>

namespace {
int failures=0,checks=0;
void Check(bool ok,const char* message){++checks;failures+=!ok;std::printf("%s %s\n",ok?"PASS":"FAIL",message);}
bool SamePose(const SkeletalPose& a,const SkeletalPose& b){
 if(a.local.size()!=b.local.size())return false;
 for(size_t i=0;i<a.local.size();++i){const auto& x=a.local[i];const auto& y=b.local[i];
  if(std::memcmp(&x.translation,&y.translation,3*sizeof(float))||
     std::memcmp(&x.rotation,&y.rotation,4*sizeof(float))||
     std::memcmp(&x.scale,&y.scale,3*sizeof(float)))return false;
 }return true;
}
struct Endpoint {
 SkeletalPose reference,solved,final;
 FullBodyIKResult ik;
 float clock;
 std::string error;
 std::vector<glm::mat4> skin, previousWorld, recentWorld;
};
}
int main(int argc,char** argv){
 const auto root=argc>1?std::filesystem::path(argv[1]):std::filesystem::current_path();
 JobSystem jobs(3);
 for(unsigned lanes:{1u,2u,4u}){std::vector<unsigned> seen(10003);
  auto stats=jobs.ParallelFor(seen.size(),7,lanes,[&](size_t i){++seen[i];},"Independent outputs");
  bool once=stats.ownerItems+stats.workerItems==seen.size();for(auto n:seen)once&=n==1;
  Check(once,"one/two/four lanes produce every data output exactly once");
 }
 std::atomic<int> active{0};bool caught=false;
 try{jobs.ParallelFor(1000,1,4,[&](size_t i){struct Guard{std::atomic<int>& a;Guard(std::atomic<int>& x):a(x){++a;}~Guard(){--a;}} guard(active);if(i==17)throw std::runtime_error("item failure");},"Failing batch");}
 catch(const std::runtime_error&){caught=true;}
 Check(caught&&active==0&&jobs.Stats().running==0,"failed item joins helpers before caller data expires");
 {JobSystem single(1);std::vector<unsigned> output(257);auto parent=single.Submit([&](JobContext&){single.ParallelFor(output.size(),3,4,[&](size_t i){output[i]=unsigned(i+1);},"Nested batch");});
  bool correct=single.Wait(parent)==JobState::Completed;for(size_t i=0;i<output.size();++i)correct&=output[i]==i+1;
  Check(correct,"one-worker nested batch completes without worker starvation");single.Shutdown();
  auto stats=single.ParallelFor(output.size(),3,4,[&](size_t i){output[i]=9;},"Stopped pool");
  Check(stats.ownerItems==output.size()&&stats.workerItems==0,"stopped pool completes data on owner");
 }
 EngineHost host;std::string error;Check(host.Init("Independent IK exactness",320,240,false,error),"normal resource host");
 Project project;const bool loaded=project.Load((root/"projects/animation_studio/animation_studio.judasproj").string(),error);Check(loaded,"current animation project");
 if(!loaded){std::puts(error.c_str());host.Shutdown();return 1;}
 host.OpenProjectAssets(project.RootDir(),project.AssetsDir());Scene source,configuration;
 Check(LoadSceneFromFile(project.StartupScenePath(),source,error)&&LoadSceneFromFile((root/"tests/fixtures/ik/configuration.judas").string(),configuration,error),"current performer and IK configuration load");
 if(!source.Find(10)||!configuration.Find(10)||!configuration.Find(10)->animation->fullBodyIK)return 1;
 Scene scene;auto actor=*source.Find(10);actor.characterMotor.reset();actor.ragdoll.reset();actor.scripts.clear();actor.socket.reset();actor.parent=0;
 for(int i=0;i<40;++i){auto copy=actor;copy.id=100+i;copy.transform.position={float(i)*3,0,0};copy.animation->fullBodyIK=configuration.Find(10)->animation->fullBodyIK;copy.animation->fullBodyIK->targets.clear();scene.InsertObject(copy);}
 // A socket consumer after four queued producers, and a child of a socket,
 // expose stale ancestor poses if the owner publication boundary is wrong.
 auto socket=*scene.Find(104);socket.id=104;socket.socket=SceneSocketComponent{};socket.socket->enabled=true;socket.socket->target=100;socket.socket->joint="PalmB";*scene.Find(104)=socket;
 auto child=*scene.Find(105);child.parent=104;*scene.Find(105)=child;
 std::vector<std::vector<Endpoint>> reference;
 for(bool shared:{false,true}){
 reference.clear();
 for(unsigned lanes:{1u,2u,4u}){
  SDL_setenv("JUDAS_ANIMATION_LANES",std::to_string(lanes).c_str(),1);
  SDL_setenv("JUDAS_ANIMATION_PARALLEL_PUBLICATION",lanes==1?"0":"1",1);
  RuntimeWorld world;Check(world.Build(scene,&host.Resources(),error),"world with independent, socket and nested child actors");
  world.UpdateAnimations(0);host.Resources().WaitForAll();world.UpdateAnimations(0);
  for(int i=0;i<40;++i){auto* a=world.RuntimeAnimation(100+i);if(!a||!a->asset){std::puts("missing performer");return 1;}
   auto settings=*configuration.Find(10)->animation->fullBodyIK;FullBodyIKTarget target;target.id="hand";target.chain="palmB";target.space=IKTargetSpace::World;
   SceneTransform hand;world.JointPose(100+i,"PalmB","world",1,hand);target.position=glm::dvec3(hand.position+glm::vec3(-.06,.04,0));settings.targets={target};
   Check(world.ConfigureFullBodyIK(100+i,settings,error),"owner captures authored world target");
  }
  // Adjacent identical model-space requests, then single-field differences.
  // The one-lane reference solves every request independently.
  if(shared)for(int i=8;i<=15;++i){
   auto settings=*configuration.Find(10)->animation->fullBodyIK;
   FullBodyIKTarget target;target.id="shared";target.chain="palmB";target.space=IKTargetSpace::Model;
   SceneTransform hand;world.JointPose(108,"PalmB","model",1,hand);
   target.position=glm::dvec3(hand.position)+glm::dvec3(-.06,.04,0);
   if(i==11)target.position.x+=.08;
   if(i==12)settings.iterations=1;
   if(i==13)target.id="separate";
   if(i==14)target.positionWeight=0;
   settings.targets={target};
   Check(world.ConfigureFullBodyIK(100+i,settings,error),"model-space sharing and distinct inputs");
  }
  // A stale mapping must reject without publishing a partial pose/result,
  // independent of which lane evaluates it.
  world.RuntimeAnimation(116)->fullBodyIK->mapping.parents.clear();
  auto& profiler=PerformanceProfiler::Get();
  profiler.Clear();
  profiler.Enable(true);
  bool exact=true;
  for(int step=0;step<12;++step){
   // Both automatic and manually advanced clocks must publish once.
   if(step%2)for(int i=0;i<40;i+=3)world.AdvanceAnimation(100+i,1.f/60,error);
   {
    ProfileFrame frame("IK batch regression");
    world.PrepareAnimationReferences(1.f/60);world.UpdateAnimations(1.f/60);
   }
   std::vector<Endpoint> endpoints;
   for(int i=0;i<40;++i){auto* a=world.RuntimeAnimation(100+i);Endpoint e{a->referencePose,a->solvedReferencePose,a->finalPose,a->fullBodyIK->result,a->playback.time,a->error,a->skin,a->previousWorld,a->recentWorld};
    if(lanes>1){const auto& r=reference[step][i];exact&=SamePose(e.reference,r.reference)&&SamePose(e.solved,r.solved)&&SamePose(e.final,r.final)&&e.clock==r.clock&&e.error==r.error&&e.ik.iterations==r.ik.iterations&&e.ik.converged==r.ik.converged&&e.ik.targets.size()==r.ik.targets.size();
     exact &= e.skin == r.skin && e.previousWorld == r.previousWorld && e.recentWorld == r.recentWorld;
     for(size_t k=0;k<e.ik.targets.size()&&k<r.ik.targets.size();++k)exact&=e.ik.targets[k].id==r.ik.targets[k].id&&e.ik.targets[k].orientationError==r.ik.targets[k].orientationError&&e.ik.targets[k].status==r.ik.targets[k].status&&e.ik.targets[k].positionError==r.ik.targets[k].positionError;
    }endpoints.push_back(std::move(e));
   }if(lanes==1)reference.push_back(std::move(endpoints));
  }
  profiler.Enable(false);
  bool reused=false;
  for(const auto& frame:profiler.History())
   for(const auto& counter:frame.counters)
    if(counter.name=="IK identical inputs"&&counter.value>0)reused=true;
  if(shared)Check(reused==(lanes>1),"identical requests share work only on the batched path");
  Check(exact,"batched IK and palette preparation preserve exact poses, clocks, residuals and world histories");world.Destroy();
 }
 }
 SDL_setenv("JUDAS_ANIMATION_LANES","4",1);
 SDL_setenv("JUDAS_ANIMATION_PARALLEL_PUBLICATION","1",1);
 host.Shutdown();
 std::printf("SUMMARY %d checks %d failures\n",checks,failures);return failures?1:0;
}
