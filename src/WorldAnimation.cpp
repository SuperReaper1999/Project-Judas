#include "PerformanceProfiler.h"
#include "RuntimeWorld.h"
#include "ResourceManager.h"
#include <set>
#include <cstring>
#include <type_traits>
#include <array>
#include <cstdlib>
#include "Ragdoll.h"
#include <cmath>
#include <algorithm>
#include <glm/gtc/matrix_transform.hpp>
namespace {
// Observation collection is independent of rendering, seeking and pose recomposition.
void ObserveAnimationInterval(RuntimeWorld::AnimationInstance& a,float dt){
 a.step={};if(!a.asset||a.mixer.paused||dt<=0)return;
 float fraction=a.mixer.Transitioning()?std::clamp((a.mixer.elapsed+dt*.5f)/a.mixer.duration,0.f,1.f):1;
 float total=0;
 auto sample=[&](const AnimationPlayback& p,float weight,const std::string& source){
  if(!p.playing||p.stopped||weight<=0)return;
  auto clip=std::find_if(a.asset->clips.begin(),a.asset->clips.end(),[&](const auto& c){return c.name==p.clip;});
  if(clip==a.asset->clips.end()){if(p.clip.empty()&&!a.asset->clips.empty())clip=a.asset->clips.begin();else return;}
  const double from=p.time,to=from+double(dt)*p.speed;
  bool overflow=false;auto events=AnimationEventsBetween(*clip,from,to,p.loop,overflow);
  if(overflow||a.step.events.size()+events.size()>256){a.step.overflow=true;a.step.events.clear();}
  if(!a.step.overflow)for(auto& e:events){e.source=source;e.weight=weight;a.step.events.push_back(std::move(e));}
  if(source.rfind("layer:",0)==0)return; // layers never implicitly own root/world motion
  try{auto motion=RootMotionInterval(*clip,from,to,p.loop);a.step.motion.translation+=motion.translation*weight;
   if(weight>0){a.step.motion.rotation=glm::normalize(glm::slerp(a.step.motion.rotation,motion.rotation,weight/(total+weight)));total+=weight;}}
  catch(const std::exception& e){a.error=e.what();}
 };
 sample(a.playback,fraction,"base");
 for(size_t i=0;i<a.mixer.outgoing.size();++i)sample(a.mixer.outgoing[i].playback,a.mixer.outgoing[i].weight*(1-fraction),"outgoing:"+std::to_string(i));
 for(const auto& l:a.layers)if(l.settings.enabled)sample(l.playback,l.settings.weight,"layer:"+l.settings.id);
 if(a.step.overflow)a.error="animation event interval exceeds 256 markers; no partial events published";
}
bool PrepareLayer(const SkeletalAsset& asset,const AnimationLayerSettings& settings,RuntimeWorld::AnimationLayer& layer,std::string& error,
                  const std::vector<int>* preparedMask=nullptr){
 if(!ValidAnimationLayers({settings},error))return false;
 auto clip=std::find_if(asset.clips.begin(),asset.clips.end(),[&](const auto& c){return c.name==settings.clip;});
 if(clip==asset.clips.end()){error="unknown layer clip: "+settings.clip;return false;}
 layer.settings=settings;layer.playback.clip=settings.clip;layer.playback.time=settings.time;layer.playback.speed=settings.speed;
 if(preparedMask)layer.mask=*preparedMask;
 else if(!ResolveJointMask(asset.skeleton,settings.mask,layer.mask,error))return false;
 layer.reference=asset.skeleton.rest;
 if(!settings.referenceClip.empty()){auto ref=std::find_if(asset.clips.begin(),asset.clips.end(),[&](const auto& c){return c.name==settings.referenceClip;});if(ref==asset.clips.end()){error="unknown additive reference clip";return false;}layer.reference=SampleClip(asset.skeleton,*ref,settings.referenceTime);}
 if(settings.additive)for(const auto& p:layer.reference.local)for(int k=0;k<3;++k)if(std::abs(p.scale[k])<1e-8f){error="additive reference scale is zero";return false;}
 return true;
}
}
RuntimeWorld::AnimationInstance* RuntimeWorld::RuntimeAnimation(EntityId id){
 const auto* definition=RuntimeDefinition(id);if(!definition||!definition->animation||!definition->render)return nullptr;
 auto [it,fresh]=m_animationInstances.try_emplace(id);auto& instance=it->second;instance.owner=id;
 if(fresh){const auto& a=*definition->animation;instance.playback.clip=a.clip;instance.playback.playing=a.playOnStart;instance.playback.loop=a.loop;instance.playback.speed=a.speed;instance.playback.time=a.time;instance.mixer.paused=!a.playOnStart;}
 if(m_assets){auto asset=m_assets->TryGetSkeletal(definition->render->meshAsset);if(asset!=instance.asset){instance.asset=asset;instance.step={};instance.scriptAdvanced=false;instance.external.clear();instance.mixer.Clear();instance.layers.clear();instance.error.clear();instance.previousWorld.clear();instance.recentWorld.clear();instance.motionDt=0;instance.preparedM70=false;instance.previousFinalPose={};instance.fullBodyIK.reset();
  if(definition->animation->fullBodyIK){FullBodyIKRuntime k;k.settings=*definition->animation->fullBodyIK;instance.fullBodyIK=std::move(k);}
  if(asset){if(instance.fullBodyIK)instance.fullBodyIK->prepared=PrepareFullBodyIK(asset->skeleton,instance.fullBodyIK->settings,instance.fullBodyIK->mapping,instance.error);for(const auto& setting:definition->animation->layers){AnimationLayer layer;if(PrepareLayer(*asset,setting,layer,instance.error))instance.layers.push_back(std::move(layer));}ResolveAnimationPose(instance,0);}else instance.skin.clear();}}
 return &instance;
}
SkeletalPose RuntimeWorld::PresentedAnimationPose(EntityId id,float alpha)const{
 auto it=m_animationInstances.find(id);if(it==m_animationInstances.end())return {};const auto& a=it->second;
 if(!a.preparedM70||a.previousFinalPose.local.size()!=a.finalPose.local.size())return a.finalPose;
 return BlendPoses(a.previousFinalPose,a.finalPose,std::clamp(alpha,0.f,1.f));
}
const std::vector<glm::mat4>* RuntimeWorld::AnimationSkin(EntityId id,float alpha)const{
 const auto* draw=AnimationDrawSkin(id,alpha);
 if(!draw||draw->empty())return draw;
 const auto& a=m_animationInstances.at(id);
 if(!a.asset||a.asset->sourceToDraw.empty())return draw;
 // Source picking indexes the unmodified vertices. Expand only on request,
 // leaving the shared draw sample intact for other presentation consumers.
 a.sourceSkin.resize(a.asset->sourceToDraw.size());
 for(size_t i=0;i<a.sourceSkin.size();++i)a.sourceSkin[i]=draw->at(a.asset->sourceToDraw[i]);
 return &a.sourceSkin;
}
const std::vector<glm::mat4>* RuntimeWorld::AnimationDrawSkin(EntityId id,float alpha)const{
 auto it=m_animationInstances.find(id);if(it==m_animationInstances.end())return nullptr;const auto& a=it->second;
 if(alpha>=1||!a.preparedM70||!a.asset||a.previousFinalPose.local.size()!=a.finalPose.local.size())return &a.skin;
 a.presentedSkin=ResolveDrawSkin(*a.asset,PresentedAnimationPose(id,alpha));return &a.presentedSkin;
}
void RuntimeWorld::ResolveAnimationPose(AnimationInstance& instance,float dt,bool prepareSkin,std::vector<AnimationIKWork>* pendingIK){
 JUDAS_PROFILE_SCOPE("Final pose resolution");if(!instance.asset)return;
 const auto& skeleton=instance.asset->skeleton;
 // M70 references are evaluated exactly once at the fixed boundary. Physical
 // contributions can be replaced afterward without resampling clips or IK.
 if(!instance.preparedM70||dt>0){
  if(dt>0)ObserveAnimationInterval(instance,dt);
  const bool deferWorldIK=dt>0&&instance.scriptAdvanced;
  instance.sourcePose=instance.mixer.Sample(*instance.asset,instance.playback,dt);std::vector<PoseContribution> contributions;
  for(auto& layer:instance.layers){if(!layer.settings.enabled)continue;auto pose=layer.playback.Evaluate(*instance.asset,instance.mixer.paused?0:dt);PoseContribution c;c.pose=std::move(pose);c.reference=layer.reference;c.weight=layer.settings.weight;c.mask=layer.mask;c.additive=layer.settings.additive;contributions.push_back(std::move(c));}
  instance.referencePose=ResolvePose(skeleton,instance.sourcePose,contributions);
  struct Producer {int order;std::string id;const PoseContribution* external;const LimbIKSettings* limb;};
  std::vector<Producer> sources;for(const auto& [key,c]:instance.external)if(c.order<1000)sources.push_back({c.order,key,&c,nullptr});
  if(const auto* d=RuntimeDefinition(instance.owner);d&&d->animation)for(const auto& k:d->animation->limbs)if(k.enabled)sources.push_back({k.order,k.id,nullptr,&k});
  std::stable_sort(sources.begin(),sources.end(),[](const auto& a,const auto& b){return std::tie(a.order,a.id)<std::tie(b.order,b.id);});
  for(const auto& source:sources){if(source.external)instance.referencePose=ResolvePose(skeleton,instance.referencePose,{*source.external});else {if(deferWorldIK)continue;auto k=*source.limb;const auto* d=RuntimeDefinition(instance.owner);if(!d)continue;auto transform=PresentedTransform(instance.owner,d->transform,1);auto model=glm::translate(glm::mat4(1),transform.position)*glm::mat4_cast(transform.rotation)*glm::scale(glm::mat4(1),transform.scale);auto inverse=glm::inverse(model);k.target=glm::vec3(inverse*glm::vec4(k.target,1));k.pole=glm::vec3(inverse*glm::vec4(k.pole,1));SkeletalPose pose;float error=0;std::string diagnostic;if(SolveLimbIK(skeleton,instance.referencePose,k,pose,error,diagnostic))instance.referencePose=std::move(pose);else instance.error=diagnostic;}}
  instance.solvedReferencePose=instance.referencePose;
  if(!deferWorldIK&&instance.fullBodyIK&&instance.fullBodyIK->settings.enabled){auto& ik=*instance.fullBodyIK;if(!ik.prepared)ik.prepared=PrepareFullBodyIK(skeleton,ik.settings,ik.mapping,instance.error);
   if(ik.prepared&&ik.hasSample){const auto* d=RuntimeDefinition(instance.owner);if(d){auto transform=PresentedTransform(instance.owner,d->transform,1);std::vector<FullBodyIKTarget> modelTargets;
    if(FullBodyIKTargetsToModel(ik.sampledTargets,glm::dvec3(transform.position),transform.rotation,transform.scale,modelTargets,instance.error)){
     if(pendingIK){AnimationIKWork work;work.instance=&instance;work.targets=std::move(modelTargets);work.error=instance.error;pendingIK->push_back(std::move(work));return;}
     if(SolveFullBodyIK(skeleton,instance.referencePose,ik.mapping,modelTargets,ik.result,instance.error))instance.solvedReferencePose=ik.result.pose;
    }
   }}
  }
 }
 CompleteAnimationPose(instance,prepareSkin);
}
void RuntimeWorld::CompleteAnimationPose(AnimationInstance& instance,bool prepareSkin){
 const auto& skeleton=instance.asset->skeleton;
 // Physical authority is a final contributor. A target solve never overrides
 // the actual dynamic-body result, and never feeds it back into its reference.
 instance.finalPose=instance.solvedReferencePose;
 std::vector<std::pair<std::string,const PoseContribution*>> physical;for(const auto& [key,c]:instance.external)if(c.order>=1000)physical.push_back({key,&c});
 std::stable_sort(physical.begin(),physical.end(),[](const auto& a,const auto& b){return std::tie(a.second->order,a.first)<std::tie(b.second->order,b.first);});
 for(const auto& source:physical)instance.finalPose=ResolvePose(skeleton,instance.finalPose,{*source.second});
 if(prepareSkin)instance.skin=ResolveDrawSkin(*instance.asset,instance.finalPose);
}
namespace {
constexpr size_t kIKBatchLimit=32;
// Equal numerical values are insufficient here (notably signed zero).
template<class T> bool SameIKBits(const T& a,const T& b){
 static_assert(std::is_trivially_copyable_v<T>);
 return std::memcmp(&a,&b,sizeof(T))==0;
}
// Called only for the same immutable asset. Compare the compiled mapping
// and sampled model targets consumed by SolveFullBodyIK. Authored targets
// and joint names in the settings are superseded by those resolved inputs.
bool SameIKInputs(const FullBodyIKMapping& a,const FullBodyIKMapping& b,
                  const std::vector<FullBodyIKTarget>& x,const std::vector<FullBodyIKTarget>& y,
                  const SkeletalPose& p,const SkeletalPose& q){
 if(x.size()!=y.size()||p.local.size()!=q.local.size())return false;
 for(size_t i=0;i<x.size();++i){
  const auto& u=x[i];const auto& v=y[i];
  if(!SameIKBits(u.position,v.position)||!SameIKBits(u.orientation,v.orientation)||
     !SameIKBits(u.positionWeight,v.positionWeight)||!SameIKBits(u.orientationWeight,v.orientationWeight)||
     !SameIKBits(u.offset,v.offset)||!SameIKBits(u.frame,v.frame)||u.enabled!=v.enabled||
     u.space!=v.space||u.chain!=v.chain||u.id!=v.id)return false;
 }
 for(size_t i=0;i<p.local.size();++i)if(!SameIKBits(p.local[i],q.local[i]))return false;
 const auto& l=a.settings;const auto& r=b.settings;
 if(l.enabled!=r.enabled||l.iterations!=r.iterations||l.rootRotation!=r.rootRotation||
    !SameIKBits(l.rootMin,r.rootMin)||!SameIKBits(l.rootMax,r.rootMax)||
    !SameIKBits(l.positionTolerance,r.positionTolerance)||!SameIKBits(l.orientationTolerance,r.orientationTolerance)||
    !SameIKBits(l.orientationScale,r.orientationScale)||!SameIKBits(l.damping,r.damping)||
    !SameIKBits(l.maxAngularStep,r.maxAngularStep)||!SameIKBits(l.maxTranslationStep,r.maxTranslationStep)||
    l.limits.size()!=r.limits.size()||a.root!=b.root||a.joints!=b.joints||a.chains.size()!=b.chains.size()||
    a.limitNodes!=b.limitNodes||a.parents!=b.parents||a.names!=b.names)return false;
 for(size_t i=0;i<a.chains.size();++i){
  const auto& u=a.chains[i];const auto& v=b.chains[i];
  if(u.end!=v.end||u.joints!=v.joints||u.id!=v.id)return false;
 }
 for(size_t i=0;i<l.limits.size();++i){
  const auto& u=l.limits[i];const auto& v=r.limits[i];
  if(u.joint!=v.joint||!SameIKBits(u.frame,v.frame)||!SameIKBits(u.min,v.min)||
     !SameIKBits(u.max,v.max)||!SameIKBits(u.preferred,v.preferred)||
     !SameIKBits(u.preferenceWeight,v.preferenceWeight))return false;
 }
 return true;
}
}
void RuntimeWorld::PrepareAnimationReferences(float dt){
 // Prepare world-dependent inputs on the owner. Only independent root poses
 // may wait for an IK batch; flush before any parent/socket consumer so its
 // transform observes exactly the same preceding poses as the ordered path.
 // Batches are bounded independently of the number of actors in the world.
 unsigned lanes=4;
 if(const char* value=std::getenv("JUDAS_ANIMATION_LANES")){
  char* end=nullptr;const auto parsed=std::strtol(value,&end,10);
  if(end!=value&&!*end&&parsed>=1&&parsed<=4)lanes=unsigned(parsed);
 }
 auto* jobs=m_assets?m_assets->Jobs():nullptr;
 std::vector<AnimationIKWork> pending;
 const auto flush=[&]{
  if(pending.empty())return;
  JUDAS_PROFILE_SCOPE("Independent IK batch");
  const auto solve=[&](size_t i){auto& work=pending[i];const auto& a=*work.instance;
   work.solved=SolveFullBodyIK(a.asset->skeleton,a.referencePose,a.fullBodyIK->mapping,
                              work.targets,work.result,work.error);
  };
  // Compare neighbours only, within one immutable batch. No cross-tick cache.
  std::array<size_t,kIKBatchLimit> leaders{};
  size_t count=0;
  for(size_t i=0;i<pending.size();++i){
   if(i){
    const auto& prev=pending[leaders[count-1]];
    const auto& next=pending[i];
    const auto& a=*prev.instance;const auto& b=*next.instance;
    if(a.asset==b.asset&&SameIKInputs(a.fullBodyIK->mapping,b.fullBodyIK->mapping,
         prev.targets,next.targets,a.referencePose,b.referencePose))continue;
   }
   leaders[count++]=i;
  }
  // Keep the original scheduling threshold. Merging a pair must not
  // serialize the other independent solves in a four-actor batch.
  if(jobs&&pending.size()>=4&&lanes>1){
   const auto work=jobs->ParallelFor(count,1,lanes,[&](size_t i){solve(leaders[i]);},"Independent full-body IK");
   JUDAS_PROFILE_COUNTER("IK worker items",double(work.workerItems),ProfileCounterMode::Sum);
   JUDAS_PROFILE_COUNTER("IK owner items",double(work.ownerItems),ProfileCounterMode::Sum);
  }else for(size_t i=0;i<count;++i)solve(leaders[i]);
  JUDAS_PROFILE_COUNTER("IK identical inputs",double(pending.size()-count),ProfileCounterMode::Sum);
  for(size_t k=0;k<count;++k){
   const auto& first=pending[leaders[k]];
   const size_t end=k+1<count?leaders[k+1]:pending.size();
   for(size_t i=leaders[k]+1;i<end;++i){
    if(!first.solved){solve(i);continue;}
    pending[i].result=first.result;
    pending[i].result.solveMicroseconds=0;
    pending[i].solved=true;
   }
  }
  // Workers never mutate world state, pose clocks, callbacks or physics.
  for(auto& work:pending){auto& a=*work.instance;a.error=std::move(work.error);
   if(work.solved){a.fullBodyIK->result=std::move(work.result);a.solvedReferencePose=a.fullBodyIK->result.pose;}
   CompleteAnimationPose(a,true);
  }
  pending.clear();
 };
 for(auto id:m_animationOwners){const auto* d=RuntimeDefinition(id);if(!d||!d->animation||!d->animation->enabled)continue;
  const bool dependent=d->parent||(d->socket&&d->socket->enabled);
  if(dependent||pending.size()==kIKBatchLimit)flush();
  auto* batch=jobs&&lanes>1&&!dependent?&pending:nullptr;
  bool enabled=(d->ragdoll&&d->ragdoll->balance&&d->ragdoll->balance->enabled)||(d->animation->fullBodyIK&&d->animation->fullBodyIK->enabled)||(d->ragdoll&&d->ragdoll->physicalAnimation&&d->ragdoll->physicalAnimation->enabled);
  auto scripted=m_animationInstances.find(id);if(scripted!=m_animationInstances.end()&&scripted->second.scriptAdvanced){
   auto& a=scripted->second;const bool worldIK=(a.fullBodyIK&&a.fullBodyIK->settings.enabled)||std::any_of(d->animation->limbs.begin(),d->animation->limbs.end(),[](const auto& k){return k.enabled;});
   a.preparedM70=!worldIK;
   if(worldIK&&enabled){if(a.fullBodyIK){a.fullBodyIK->sampledTargets=a.fullBodyIK->settings.targets;a.fullBodyIK->hasSample=true;}ResolveAnimationPose(a,0,true,batch);a.preparedM70=true;}
   // Ordinary motors move later. Their legacy world-space limbs are recomposed
   // in UpdateAnimations; M70 references resolve here after the pre-step motor.
   continue;
  }
  if(!enabled){auto found=m_animationInstances.find(id);if(found!=m_animationInstances.end())found->second.preparedM70=false;continue;}
  auto* a=RuntimeAnimation(id);if(!a||!a->asset)continue;a->previousFinalPose=a->finalPose;if(a->fullBodyIK){a->fullBodyIK->sampledTargets=a->fullBodyIK->settings.targets;a->fullBodyIK->hasSample=true;}a->preparedM70=false;ResolveAnimationPose(*a,dt,true,batch);a->preparedM70=true;
 }
 flush();
}
void RuntimeWorld::UpdateAnimations(float dt) {
 JUDAS_PROFILE_SCOPE("Animation instances");
 struct PosePublication {
  AnimationInstance* instance;
  glm::mat4 model;
  std::vector<glm::mat4> skin, world;
 };
 std::vector<PosePublication> publications;
 const auto* parallel = std::getenv("JUDAS_ANIMATION_PARALLEL_PUBLICATION");
 const bool enabled = !parallel || parallel[0] != '0' || parallel[1] != '\0';
 auto* jobs = enabled && dt > 0 && m_animationOwners.size() >= 8 && m_assets
              ? m_assets->Jobs() : nullptr;
 constexpr std::size_t batchLimit = 32;
 std::size_t joints = 0;
 const auto resolve = [](PosePublication& publication) {
  const auto& instance = *publication.instance;
  const auto& skeleton = instance.asset->skeleton;
  publication.world = ResolveJointMatrices(skeleton, instance.finalPose);
  publication.skin = ResolveDrawSkinFromGlobals(*instance.asset, publication.world);
  for (auto& matrix : publication.world) matrix = publication.model * matrix;
 };
 const auto publish = [dt](PosePublication& publication) {
  auto& instance = *publication.instance;
  instance.previousWorld = std::move(instance.recentWorld);
  instance.skin = std::move(publication.skin);
  instance.recentWorld = std::move(publication.world);
  instance.motionDt = dt;
 };
 const auto flush = [&] {
  // Transform and attachment dependencies are sampled in owner order.
  // Workers read resolved poses and write only their own palette arrays.
  if (jobs && publications.size() >= 8 && joints >= 512) {
   const auto work = jobs->ParallelFor(publications.size(), 3, 2,
       [&](std::size_t i) { resolve(publications[i]); }, "Animation palette preparation");
   JUDAS_PROFILE_COUNTER("Animation helper palettes", double(work.workerItems), ProfileCounterMode::Sum);
  } else {
   for (auto& publication : publications) resolve(publication);
  }
  for (auto& publication : publications) publish(publication);
  publications.clear();
  joints = 0;
 };
 if (jobs) publications.reserve(std::min(batchLimit, m_animationOwners.size()));
 for (auto id : m_animationOwners) {
  const auto* definition = RuntimeDefinition(id);
  if (!definition) { m_animationInstances.erase(id); continue; }
  auto* instance = RuntimeAnimation(id);
  if (!instance || !instance->asset || !definition->animation->enabled) continue;
  // Joint motion and skinning consume the same final pose. Evaluate the
  // hierarchy once, retaining the original owner order and all IK decisions.
  ResolveAnimationPose(*instance, (instance->preparedM70 || instance->scriptAdvanced) ? 0 : dt, dt <= 0);
  if (dt > 0) {
   const auto transform = PresentedTransform(id, definition->transform, 1);
   const auto model = glm::translate(glm::mat4(1), transform.position) *
                      glm::mat4_cast(transform.rotation) * glm::scale(glm::mat4(1), transform.scale);
   PosePublication publication{instance, model, {}, {}};
   if (jobs) {
    joints += instance->finalPose.local.size();
    publications.push_back(std::move(publication));
    if (publications.size() == batchLimit) flush();
   } else {
    resolve(publication);
    publish(publication);
   }
  }
  if (instance->scriptAdvanced) instance->preparedM70 = true;
  instance->scriptAdvanced = false;
 }
 if (!publications.empty()) flush();
}
bool RuntimeWorld::AdvanceAnimation(EntityId id,float seconds,std::string& error){
 const auto* definition=RuntimeDefinition(id);if(!definition||!definition->animation||!definition->animation->enabled){error="animation component is disabled or unavailable";return false;}
 auto* a=RuntimeAnimation(id);if(!a||!a->asset){error="animation asset not ready";return false;}
 if(!std::isfinite(seconds)||seconds<=0||seconds>1||a->scriptAdvanced){error="advance requires 0 < seconds <= 1, once per fixed step";return false;}
 a->previousFinalPose=a->finalPose;
 if(a->fullBodyIK){a->fullBodyIK->sampledTargets=a->fullBodyIK->settings.targets;a->fullBodyIK->hasSample=true;}
 a->scriptAdvanced=true; // clock sampling precedes motion; world IK follows it
 a->mixer.paused=false;a->playback.playing=true;a->playback.stopped=false;a->preparedM70=false;
 ResolveAnimationPose(*a,seconds);
 // Explicit advancement takes the clock until resume/play/crossFade. This uses
 // the existing persisted pause state; no second hidden playback clock exists.
 a->mixer.paused=true;a->playback.playing=false;a->scriptAdvanced=true;a->preparedM70=true;return true;
}
bool RuntimeWorld::SetPoseContribution(EntityId id,const std::string& name,const PoseContribution& contribution,std::string& error){
 auto* instance=RuntimeAnimation(id);if(!instance||!instance->asset){error="animation asset is not ready";return false;}
 const auto& skeleton=instance->asset->skeleton;
 if(name.empty()||(!instance->external.count(name)&&instance->external.size()>=16)||!std::isfinite(contribution.weight)||contribution.weight<0||contribution.weight>1){error="invalid pose contribution";return false;}
 if(!ValidPose(skeleton,contribution.pose,error)||(!contribution.reference.local.empty()&&!ValidPose(skeleton,contribution.reference,error)))return false;
 for(int node:contribution.mask)if(node<0||size_t(node)>=skeleton.rest.local.size()){error="invalid pose mask";return false;}
 if(contribution.additive){const auto& ref=contribution.reference.local.empty()?skeleton.rest:contribution.reference;for(const auto& p:ref.local)for(int k=0;k<3;++k)if(std::abs(p.scale[k])<1e-8f){error="additive reference scale is zero";return false;}}
 auto copy=contribution;for(auto& p:copy.pose.local)p.rotation=glm::normalize(p.rotation);for(auto& p:copy.reference.local)p.rotation=glm::normalize(p.rotation);
 if(copy.order<1000)instance->preparedM70=false;
 instance->external[name]=std::move(copy);ResolveAnimationPose(*instance,0);return true;
}
void RuntimeWorld::RemovePoseContribution(EntityId id,const std::string& name){auto* instance=RuntimeAnimation(id);if(instance){auto found=instance->external.find(name);if(found!=instance->external.end()&&found->second.order<1000)instance->preparedM70=false;instance->external.erase(name);ResolveAnimationPose(*instance,0);}}
bool RuntimeWorld::SetFinalPose(EntityId id,const SkeletalPose& pose,std::string& error){PoseContribution c;c.pose=pose;return SetPoseContribution(id,"externalOverride",c,error);}
bool RuntimeWorld::SetAnimationLayer(EntityId id,const AnimationLayerSettings& settings,bool remove,std::string& error){
 auto* instance=RuntimeAnimation(id);if(!instance||!instance->asset){error="animation asset is not ready";return false;}
 auto it=std::find_if(instance->layers.begin(),instance->layers.end(),[&](const auto& l){return l.settings.id==settings.id;});
 if(remove){if(it!=instance->layers.end())instance->layers.erase(it);instance->preparedM70=false;ResolveAnimationPose(*instance,0);return true;}
 if(it==instance->layers.end()&&instance->layers.size()>=16){error="too many layers";return false;}
 // RuntimeAnimation clears the layers when the skeletal asset changes.
 const auto* preparedMask=it!=instance->layers.end()&&it->settings.mask==settings.mask?&it->mask:nullptr;
 AnimationLayer layer;if(!PrepareLayer(*instance->asset,settings,layer,error,preparedMask))return false;
 if(it!=instance->layers.end()){if(it->settings.clip==settings.clip){layer.playback=it->playback;layer.playback.speed=settings.speed;}*it=std::move(layer);}else instance->layers.push_back(std::move(layer));instance->preparedM70=false;ResolveAnimationPose(*instance,0);return true;
}

bool RuntimeWorld::JointPose(EntityId id,const std::string& key,const std::string& space,float alpha,SceneTransform& out){
 auto* a=RuntimeAnimation(id);if(!a||!a->asset)return false;const auto& s=a->asset->skeleton;int n=FindSkeletonJoint(s,key);if(n<0||size_t(n)>=a->finalPose.local.size())return false;
 auto presented=PresentedAnimationPose(id,alpha);
 if(space=="local"){const auto& t=presented.local[n];out={t.translation,t.rotation,t.scale};return true;}
 if(space!="model"&&space!="world")return false;
 auto matrix=ResolveJointMatrix(s,presented,n);
 if(space=="world"){auto* d=RuntimeDefinition(id);auto t=PresentedTransform(id,d->transform,alpha);matrix=glm::translate(glm::mat4(1),t.position)*glm::mat4_cast(t.rotation)*glm::scale(glm::mat4(1),t.scale)*matrix;}
 JointTransform t;std::string error;if(!DecomposeRigidPose(matrix,t,error))return false;out={t.translation,t.rotation,t.scale};return true;
}
bool RuntimeWorld::SetLimbIK(EntityId id,const LimbIKSettings& k,bool remove,std::string& error){
 auto* d=RuntimeDefinition(id);if(!d||!d->animation){error="entity has no animation";return false;}auto* a=RuntimeAnimation(id);if(!a||!a->asset){error="skeleton is not ready";return false;}
 auto settings=*d->animation;auto it=std::find_if(settings.limbs.begin(),settings.limbs.end(),[&](const auto& v){return v.id==k.id;});
 if(remove){if(it!=settings.limbs.end())settings.limbs.erase(it);}else{SkeletalPose tested;float residual=0;if(!SolveLimbIK(a->asset->skeleton,a->finalPose,k,tested,residual,error))return false;if(it==settings.limbs.end()){if(settings.limbs.size()>=16){error="16 limb contributor limit";return false;}settings.limbs.push_back(k);}else *it=k;}
 m_scriptDefinitions.at(id).animation=settings;a->preparedM70=false;ResolveAnimationPose(*a,0);return true;
}
bool RuntimeWorld::ConfigureFullBodyIK(EntityId id,const std::optional<FullBodyIKSettings>& settings,std::string& error){
 if(PhysicalBalanceOwnsJoints(id)){error="physical balance owns the mapped posture; cancel it before replacing shared IK configuration";return false;}
 auto* d=RuntimeDefinition(id);if(!d||!d->animation){error="entity has no animation";return false;}auto* a=RuntimeAnimation(id);if(!a||!a->asset){error="IK skeleton is not ready";return false;}
 std::optional<FullBodyIKRuntime> pending;
 if(settings){FullBodyIKRuntime candidate;candidate.settings=*settings;if(!PrepareFullBodyIK(a->asset->skeleton,candidate.settings,candidate.mapping,error))return false;candidate.prepared=true;
  auto transform=PresentedTransform(id,d->transform,1);std::vector<FullBodyIKTarget> converted;if(!FullBodyIKTargetsToModel(candidate.settings.targets,glm::dvec3(transform.position),transform.rotation,transform.scale,converted,error))return false;
  if(!SolveFullBodyIK(a->asset->skeleton,a->referencePose.local.empty()?a->finalPose:a->referencePose,candidate.mapping,converted,candidate.result,error))return false;
  candidate.result={};pending=std::move(candidate);
 }
 m_scriptDefinitions.at(id).animation->fullBodyIK=settings;a->fullBodyIK=std::move(pending);a->preparedM70=false;a->error.clear();return true;
}
bool RuntimeWorld::SetFullBodyIKTargets(EntityId id,const std::vector<FullBodyIKTarget>& targets,std::string& error){
 if(PhysicalBalanceOwnsJoints(id)){error="physical balance owns the mapped posture; cancel it before replacing shared IK targets";return false;}
 auto* d=RuntimeDefinition(id);auto* a=RuntimeAnimation(id);if(!d||!d->animation||!a||!a->asset||!a->fullBodyIK){error="IK configuration/skeleton is unavailable";return false;}auto settings=a->fullBodyIK->settings;settings.targets=targets;
 if(!ValidFullBodyIKSettings(settings,error))return false;
 auto transform=PresentedTransform(id,d->transform,1);std::vector<FullBodyIKTarget> converted;if(!FullBodyIKTargetsToModel(targets,glm::dvec3(transform.position),transform.rotation,transform.scale,converted,error))return false;
 // Submit atomically. The next fixed reference phase samples the targets; reads
 // during the calling callback still describe the previous resolved sample.
 a->fullBodyIK->settings.targets=targets;m_scriptDefinitions.at(id).animation->fullBodyIK=settings;return true;
}
bool RuntimeWorld::SetSocket(EntityId id,const SceneSocketComponent& s,bool remove,std::string& error){
 auto* d=RuntimeDefinition(id);if(!d){error="stale socket owner";return false;}if(remove){m_scriptDefinitions.at(id).socket.reset();return true;}
 if(!s.target||s.joint.empty()||d->body.has_value()||d->characterMotor||d->ragdoll||d->deformable){error="visual socket cannot own physical motion";return false;}
 auto* skeleton=RuntimeAnimation(s.target);if(!skeleton||!skeleton->asset||FindSkeletonJoint(skeleton->asset->skeleton,s.joint)<0){error="socket target skeleton/joint is unavailable";return false;}
 std::set<EntityId> seen{id};EntityId target=s.target;while(target){if(!seen.insert(target).second){error="socket attachment cycle";return false;}auto* t=RuntimeDefinition(target);if(!t){error="missing socket target";return false;}target=t->socket?t->socket->target:t->parent;}
 auto finite=[](glm::vec3 v){return std::isfinite(v.x)&&std::isfinite(v.y)&&std::isfinite(v.z);};if(!finite(s.offset.position)||!finite(s.offset.scale)){error="invalid socket transform";return false;}
 auto q=glm::dot(s.offset.rotation,s.offset.rotation);if(!std::isfinite(q)||q<1e-12f){error="invalid socket orientation";return false;}
 m_scriptDefinitions.at(id).socket=s;return true;
}
void RuntimeWorld::UpdateSockets(){
 std::set<EntityId> done,visiting;std::function<void(EntityId)> visit=[&](EntityId id){if(done.count(id)||!visiting.insert(id).second)return;const auto* d=RuntimeDefinition(id);if(d&&d->socket&&d->socket->enabled){const auto s=*d->socket;visit(s.target);SceneTransform joint;if(JointPose(s.target,s.joint,"world",1,joint)){SceneTransform pose;pose.position=joint.position+joint.rotation*(joint.scale*s.offset.position);pose.rotation=glm::normalize(joint.rotation*s.offset.rotation);pose.scale=joint.scale*s.offset.scale;SetRuntimeTransform(id,pose);}}visiting.erase(id);done.insert(id);};
 for(const auto& [id,d]:m_scriptDefinitions)if(d.socket)visit(id);
}
