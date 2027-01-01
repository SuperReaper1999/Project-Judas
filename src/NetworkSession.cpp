#include "Prefab.h"
#include "NetworkSession.h"
#include "RuntimeWorld.h"
#include "SceneSession.h"
#include "WorldStreaming.h"
#include "modding/ModRuntime.h"
#include "ResourceManager.h"
#include "SaveService.h"
#include "CharacterMotor.h"
#include "../third_party/nlohmann/json.hpp"
#include <algorithm>
#include <deque>
#include <cmath>
#include <cstring>
#include <optional>
#include <random>
#include <sstream>
using Json=nlohmann::json;
namespace {
constexpr double InputTimeoutSeconds = .25;
std::string Token(){std::random_device r;std::ostringstream s;for(int i=0;i<4;++i){auto n=r();s<<std::hex<<n<<'-';}return s.str();}
const char* RepresentationIssue(const SceneObject* d, bool spawned=false) {
    if (!d) return "entity is absent or destroyed";
    // One support inventory serves both host admission and client validation.
    // These remain explicit boundaries, never instructions to discard a component.
    const bool rig = d->animation && d->animation->enabled && d->ragdoll &&
        d->ragdoll->enabled && !d->ragdoll->playOnStart && !d->ragdoll->physicalAnimation &&
        !d->body && !d->characterMotor;
    const std::pair<bool, const char*> restrictions[] = {
        {d->id >= kRuntimeEntityIdBase && !spawned, "runtime-spawned identity has no replication contract"},
        {spawned && (d->landscape || d->basicWater || d->hairGroom || d->weather ||
            d->weatherResponse || d->navigationSurface || d->navigationAgent || d->navigationObstacle ||
            d->navigationLink || d->navigationModifier || d->ui || d->renderCamera || d->audioEmitter ||
            d->particleEmitter || d->audioListener || d->audioZone || d->gravity || d->light ||
            d->celestial || d->atmosphere || d->combustible), "runtime replicas require a simple prefab root"},
        {bool(d->parent), "parented entities require an authored root for replication"},
        {bool(d->wheel), "wheel state is not replicated"},
        {bool(d->powertrain), "powertrain state is not replicated"},
        {bool(d->ragdoll) && !rig, "ragdoll articulation is not replicated"},
        {bool(d->deformable), "deformable state is not replicated"},
        {bool(d->animation) && !rig && !(spawned && d->animation->enabled && d->render && !d->render->meshAsset.empty()), "animation state is not replicated"},
        {bool(d->joint), "joint state is not replicated"},
        {bool(d->socket), "socket attachment state is not replicated"},
        {bool(d->planet), "planet state is not replicated"},
        {bool(d->fluidVolume), "advanced fluid state is not replicated (including Grid Water V2)"},
    };
    for (const auto& restriction : restrictions)
        if (restriction.first) return restriction.second;
    return nullptr;
}
// Full local pose, including unmapped joints, so a new observer needs no
// playback history. Fixed-width big-endian hex float bits in the JSON frame.
constexpr char ReplicaPose[] = "networkRagdoll";
constexpr char LivePose[] = "networkAnimation";
std::string PackPose(const SkeletalPose& pose) {
    std::string bytes;
    bytes.reserve(80 * pose.local.size());
    auto write = [&](float value) {
        uint32_t bits;
        static_assert(sizeof bits == sizeof value);
        std::memcpy(&bits, &value, sizeof bits);
        for (int shift=28; shift>=0; shift-=4)
            bytes += "0123456789abcdef"[(bits >> shift) & 15];
    };
    for (const auto& joint : pose.local) {
        for (int i=0;i<3;++i) write(joint.translation[i]);
        for (int i=0;i<4;++i) write(joint.rotation[i]);
        for (int i=0;i<3;++i) write(joint.scale[i]);
    }
    return bytes;
}
bool ReadPose(const Json& data, const Skeleton& skeleton, PoseContribution& result) {
    if (!data.is_string()) return false;
    const auto& bytes = data.get_ref<const std::string&>();
    if (bytes.size()!=80*skeleton.rest.local.size() ||
        bytes.find_first_not_of("0123456789abcdef")!=std::string::npos) return false;
    size_t index=0;
    auto read = [&]() {
        uint32_t bits=0;
        for (int i=0;i<8;++i) {
            char c=bytes[index++];
            bits=bits*16 + (c<='9'?c-'0':c-'a'+10);
        }
        float value;
        std::memcpy(&value,&bits,sizeof value);
        return value;
    };
    result.order=1000;
    result.pose=skeleton.rest;
    for (auto& joint : result.pose.local) {
        for (int i=0;i<3;++i) joint.translation[i]=read();
        for (int i=0;i<4;++i) joint.rotation[i]=read();
        for (int i=0;i<3;++i) joint.scale[i]=read();
        if (std::abs(glm::dot(joint.rotation,joint.rotation)-1)>.01f) return false;
    }
    std::string error;
    return ValidPose(skeleton,result.pose,error);
}
// Simple clip playback is deterministic with matching assets. Keep IK,
// layered, externally driven and physical results on the pose channel.
bool ClipOnly(const SceneObject& d,const RuntimeWorld::AnimationInstance& a){
 return a.layers.empty()&&!a.fullBodyIK&&a.external.empty()&&d.animation->limbs.empty()&&
        !a.mixer.Transitioning();
}
Json Playback(const RuntimeWorld::AnimationInstance& a){
 const auto& p=a.playback;
 return Json::array({p.clip,p.time,p.speed,p.playing,p.loop,p.stopped,a.mixer.paused});
}
struct ClockState {AnimationPlayback playback;bool paused=false;};
bool ReadClock(const Json& j,const SkeletalAsset& asset,ClockState& state){
 if(!j.is_array()||j.size()!=7||!j[0].is_string()||!j[1].is_number()||!j[2].is_number())return false;
 for(size_t i=3;i<7;++i)if(!j[i].is_boolean())return false;
 auto& p=state.playback;
 p.clip=j[0].get<std::string>();p.time=j[1].get<float>();p.speed=j[2].get<float>();
 p.playing=j[3].get<bool>();p.loop=j[4].get<bool>();p.stopped=j[5].get<bool>();state.paused=j[6].get<bool>();
 if(!std::isfinite(p.time)||p.time<0||!std::isfinite(p.speed))return false;
 return p.clip.empty()||std::any_of(asset.clips.begin(),asset.clips.end(),[&](const auto& clip){
  return clip.name==p.clip&&p.time<=clip.duration+.001f;
 });
}
using Baseline=std::map<std::string,Json>;
constexpr const char* DeltaFields[]={"entity","owner","state","p","q","v","w","scale","prefab"};
bool Supported(const SceneObject* d) { return RepresentationIssue(d) == nullptr; }
bool Data(const std::string& s){std::string error;return s.size()<=1024&&ScriptSystem::ValidateJson(s,error,false);}
Json V(glm::dvec3 v){return Json::array({v.x,v.y,v.z});}
bool Vec(const Json& j,glm::dvec3& v,double limit=1e15){if(!j.is_array()||j.size()!=3)return false;for(int i=0;i<3;++i){if(!j[i].is_number())return false;v[i]=j[i].get<double>();if(!std::isfinite(v[i])||std::abs(v[i])>limit)return false;}return true;}
bool Text(const Json& j,const char* key,std::string& out,size_t max){auto it=j.find(key);if(it==j.end()||!it->is_string())return false;out=it->get<std::string>();return out.size()<=max;}
bool Counter(const Json& j,const char* key,uint64_t& n){auto it=j.find(key);if(it==j.end()||!it->is_number_unsigned())return false;n=it->get<uint64_t>();return n<=9007199254740991ULL;}
}
struct NetworkSession::Impl {
 RuntimeWorld& world;NetworkTransport transport;Options options;Launch launch;
 std::string mode="offline",status="offline",error,peerId,content,session,reconnect;
 uint64_t disconnects=0;
 uint64_t generation=1,nextEntity=1,nextPeer=1,tick=0,inputSequence=0;double now=0,lastPump=-1,lastSnapshot=-1,lastInputSend=-1,lastReceive=0,lastHeartbeat=-1,clientHandshake=-1,simulation=0;
 bool starting=false;
 struct Identity{std::string value,error;};std::shared_ptr<Identity> identity;JobHandle identityJob;
 Baseline received;
 bool admissionHeld=false;
 uint64_t admissionRefusals=0;
 struct Remote{Baseline sent;double poseCredit=49152,wireCredit=122880,refill=0;size_t cursor=0;Peer peer;uint32_t socket=0;std::string secret;double absent=0,lastInput=-1;uint64_t sequence=0;std::map<std::string,float> input;glm::dvec3 interest{0};double radius=1e12;};
 std::set<uint32_t> rejectedSockets;
 std::map<std::string,Remote> peers;std::map<uint32_t,std::string> sockets;std::map<uint32_t,double> pending;
 std::map<std::string,Entry> entries;std::map<std::string,float> outgoing;
 double lastControlUpdate=-1;
 bool controlPending=false;
 void RefreshControls(){lastControlUpdate=now;controlPending=true;}
 void PumpControls(){
  if(mode!="client"||status!="connected"||lastControlUpdate<0)return;
  // The transport also runs while gameplay is suspended. Never renew held
  // levels from a pump alone or resurrect them as a new press after timeout.
  // A sample awaiting the 30 Hz send cadence may be slightly younger
  // than the host's last level. It cannot extend that level over a gap.
  if(now-lastControlUpdate>InputTimeoutSeconds ||
     (lastInputSend>=0 && now-lastInputSend>InputTimeoutSeconds)){
   outgoing.clear();
   lastControlUpdate=lastInputSend=-1;
   controlPending=false;
   // Supersede any wholly unsent periodic state before Poll can flush it.
   // Reliable action transitions remain ordered and are never coalesced.
   if(transport.PendingBytes(1))Send(1,{{"t","input"},{"sequence",++inputSequence},{"values",outgoing}},true);
   return;
  }
  if(controlPending&&now-lastInputSend>=1./30){
   if(Send(1,{{"t","input"},{"sequence",++inputSequence},{"values",outgoing}},true))controlPending=false;
   lastInputSend=now;
  }
 }
 struct Sample{SceneTransform pose;glm::dvec3 absolute{0};double received=0;};
 struct Replica{EntityPhysicalState original;glm::dvec3 capturedOrigin{0};bool visible=true;std::deque<Sample> samples;bool initialized=false,relevant=false,articulated=false,live=false;};std::map<EntityId,Replica> replicas;
 struct Spawn {EntityId local,remote; AssetId asset; glm::vec3 scale;};
 using Spawns=std::map<std::string,Spawn>;
 Spawns spawned;
 void RetireMissing(const Spawns& keep){
  for(const auto& [id,spawn]:spawned)if(!keep.count(id)){
   replicas.erase(spawn.local);
   entries.erase(id);
   world.RemoveRegionObject(spawn.local);
  }
 }
 void ClearSpawned(){RetireMissing({});spawned.clear();}

 // Resolve only local content. Host script slots must never start on observers.
 bool StageSpawn(const Json& row,Entry& e,Spawns& incoming,std::map<EntityId,SceneObject>& pending){
  AssetId asset;
  glm::dvec3 scale;
  if(!Text(row,"prefab",asset,128)||!row.contains("scale")||!Vec(row["scale"],scale,1e6)||
     !world.Resources()||!world.Resources()->Assets())return false;
  Spawn spawn{0,e.entity,asset,glm::vec3(scale)};
  if(auto old=spawned.find(e.id);old!=spawned.end()){
   spawn.local=old->second.local;
   if(old->second.remote!=spawn.remote||old->second.asset!=asset||
      old->second.scale!=spawn.scale||!world.RuntimeDefinition(spawn.local))return false;
  }else{
   Scene source;
   std::string issue;
   if(entries.count(e.id)||!LoadPrefab(*world.Resources()->Assets(),asset,source,issue)||
      source.Objects().size()!=1||RepresentationIssue(&source.Objects().front(),true))return false;
   spawn.local=world.NextRuntimeEntityId()+pending.size();
   auto& definition=pending[spawn.local];
   definition=source.Objects().front();
   definition.id=spawn.local;
   definition.scripts.clear();
   definition.transform.scale=spawn.scale;
  }
  e.entity=spawn.local;
  return incoming.emplace(e.id,spawn).second;
 }
 uint64_t snapshots=0,rejected=0;std::set<EntityId> published;
 explicit Impl(RuntimeWorld& w):world(w){}
 void Gate(bool value){if(auto c=world.SceneControl())c->networkActive=value;}
 // Region handles are local to one residency history. Only a persistent
 // authored ID has the same meaning on both sides of a composed session.
 bool ReplicaRoot(EntityId id)const{
  auto c=world.SceneControl();
  if(!c)return false;
  if(!c->ComposedProject())return true;
  auto* stream=c->StreamingIfLoaded();
  return stream&&id<kRuntimeEntityIdBase&&stream->Owner(id)=="root";
 }
 bool ValidOptions(const Options& o,bool host,std::string& e){
  if(o.address.empty()||o.address.size()>15||o.port>65535||(!host&&!o.port)||o.maxPeers<1||o.maxPeers>24||o.snapshotHz<1||o.snapshotHz>30||o.name.size()>64||o.controls.size()>32){e="Invalid network options (IPv4, port, 1..24 peers, 1..30 Hz, 32 controls)";return false;}
  std::set<std::string> controls;for(auto& name:o.controls)if(name.empty()||name.size()>64||!controls.insert(name).second){e="Control names must be distinct nonempty strings up to 64 bytes";return false;}
  auto c=world.SceneControl();auto* r=world.Resources();
  if(!c||!r||!r->Assets()||!r->Jobs()){e="Networking requires a project with resources/jobs";return false;}
  const auto mods=c->ProjectConfig().ModSession();
  if(c->ComposedProject()){
   if(o.address!="127.0.0.1"||(host&&!launch.dedicated)){
    e="Composed sessions require dedicated loopback hosting and loopback clients";return false;
   }
   if(mods)for(const auto& selection:mods->snapshot.resolution.ordered)
    if(selection.package->manifest.executable){e="Composed networking requires data-only mods";return false;}
   if(!c->Streaming(world,e))return false;
  }else if(mods){e="Single-scene networking requires an unmodded project";return false;}
  if(host)for(auto& name:o.controls){auto* entry=c->ProjectConfig().Settings().input.Find(name);if(!entry||entry->vector){e="Network controls must name project scalar actions/axes";return false;}}
  if(world.Scripts()&&world.Scripts()->HasReloaded()){e="Stop and Play after script reload before opening a content-checked session";return false;}
  if(c->OperationInProgress()){e="Wait for pending scene/save operations before opening a session";return false;}return true;
 }
 void BeginIdentity(){auto c=world.SceneControl();auto project=c->ProjectConfig();auto assets=*world.Resources()->Assets();auto scenes=c->Scenes();identity=std::make_shared<Identity>();auto product=identity;
  identityJob=world.Resources()->Jobs()->Submit([product,project,assets,scenes](JobContext& job){ComputeSaveContentFingerprint(project,assets,scenes,product->value,product->error,&job);},JobPriority::Normal,"network content identity");starting=true;Gate(true);
 }
 void Neutral(Remote& r){r.input.clear();if(auto* ps=world.PlayersIfLoaded())if(auto* p=ps->Find(r.peer.player)){std::string e;p->input.SubmitLogical({},e);}}
 void RemovePlayer(Remote& r){if(!r.peer.player)return;if(world.UIIfLoaded())world.UI().RemovePlayer(r.peer.player);if(auto* ps=world.PlayersIfLoaded())ps->Remove(r.peer.player);}
 bool SendSerialized(uint32_t socket,const std::string& bytes,bool replaceable=false){std::string e;if(!transport.Send(socket,bytes,replaceable,e)){++rejected;error=e;return false;}return true;}
 bool Send(uint32_t socket,const Json& j,bool replaceable=false){return SendSerialized(socket,j.dump(),replaceable);}
 void Reject(uint32_t socket,const std::string& why){++rejected;error=why;rejectedSockets.insert(socket);pending.erase(socket);
  if(mode=="client"){status="disconnected";outgoing.clear();}else if(auto it=sockets.find(socket);it!=sockets.end()){auto& r=peers.at(it->second);++disconnects;r.peer.connected=false;r.absent=now;Neutral(r);sockets.erase(it);lastSnapshot=-1;}
  transport.Disconnect(socket,why);
 }
 bool InputValue(const Json& j,std::map<std::string,float>& out){if(!j.is_object()||j.size()>32)return false;for(auto it=j.begin();it!=j.end();++it){if(std::find(options.controls.begin(),options.controls.end(),it.key())==options.controls.end()||!it.value().is_number())return false;double v=it.value().get<double>();auto* entry=world.SceneControl()->ProjectConfig().Settings().input.Find(it.key());if(!std::isfinite(v)||v< -1||v>1||!entry||entry->vector||(!entry->axis&&v!=0&&v!=1))return false;out[it.key()]=float(v);}return true;}
 void Welcome(uint32_t socket,const Json& j){
  std::string hash,name,secret;if(!Text(j,"content",hash,64)||hash!=content||!Text(j,"name",name,64)||!Text(j,"token",secret,160)||j.value("version",0)!=2){Reject(socket,"Protocol/content mismatch or invalid hello");return;}
  // Check before consuming a reservation or allocating a new player.
  if(admissionHeld){
   ++admissionRefusals;
   Reject(socket,"Admission closed");
   return;
  }
  Remote* remote=nullptr;for(auto& pair:peers)if(!secret.empty()&&pair.second.secret==secret&&!pair.second.peer.connected&&now-pair.second.absent<15)remote=&pair.second;
  if(!remote){if(peers.size()>=options.maxPeers){Reject(socket,"Session peer/reservation capacity reached");return;}Remote r;r.peer.id=std::to_string(nextPeer++);r.peer.name=name;r.secret=Token();std::string e;auto* player=world.Players().CreateSessionPlayer(name,world.SceneControl()->ProjectConfig().Settings().input,e);if(!player){Reject(socket,e);return;}r.peer.player=player->id;remote=&peers.emplace(r.peer.id,std::move(r)).first->second;}
  remote->sent.clear();remote->poseCredit=49152;remote->wireCredit=122880;remote->refill=simulation;
  remote->socket=socket;remote->peer.connected=true;remote->sequence=0;remote->lastInput=now;Neutral(*remote);sockets[socket]=remote->peer.id;pending.erase(socket);
  Send(socket,{{"t","welcome"},{"version",2},{"session",session},{"peer",remote->peer.id},{"token",remote->secret},{"controls",options.controls}});
  lastSnapshot=-1;
 }
 void HostMessage(uint32_t socket,const Json& j){
  const auto type=j.value("t",std::string());if(type=="hello"){if(sockets.count(socket)){Reject(socket,"Duplicate hello");return;}Welcome(socket,j);return;}
  auto it=sockets.find(socket);if(it==sockets.end()){Reject(socket,"Handshake required");return;}auto& r=peers.at(it->second);
  if(type=="ping")return;
  if(type=="interest"){glm::dvec3 position;double radius=j.value("radius",-1.);if(!j.contains("position")||!Vec(j["position"],position)||!std::isfinite(radius)||radius<1||radius>1e9){Reject(socket,"Invalid interest");return;}r.interest=position;r.radius=radius;lastSnapshot=-1;return;}
  if(type!="input"){Reject(socket,"Client cannot publish authoritative state");return;}
  uint64_t seq=0;std::map<std::string,float> values;if(!Counter(j,"sequence",seq)||seq<=r.sequence||!j.contains("values")||!InputValue(j["values"],values)){Reject(socket,"Invalid/stale control input");return;}
  // Flood bounds are per peer as well as transport bytes. No unbounded callback queue.
  if(auto* players=world.PlayersIfLoaded())if(auto* player=players->Find(r.peer.player)){std::string e;if(!player->input.SubmitLogical(values,e)){Reject(socket,e);return;}}
  r.sequence=seq;r.lastInput=now;r.input=std::move(values);
 }
 void ClientMessage(const Json& j){
  const auto type=j.value("t",std::string());if(type=="welcome"){
   std::string nextSession,id,token;if(status!="connecting"||j.value("version",0)!=2||!Text(j,"session",nextSession,160)||!Text(j,"peer",id,20)||!Text(j,"token",token,160)||!j.contains("controls")||!j["controls"].is_array()||j["controls"].size()>32){Reject(1,"Invalid welcome");return;}
   options.controls.clear();for(auto& x:j["controls"]){if(!x.is_string()||x.get<std::string>().size()>64){Reject(1,"Invalid control schema");return;}options.controls.push_back(x.get<std::string>());}session=nextSession;peerId=id;reconnect=token;status="connected";error.clear();lastReceive=now;return;
  }
  if(type=="ping")return;
  if(type!="snapshot"||status!="connected"){Reject(1,"Unexpected server message");return;}
  uint64_t remoteTick=0;if(!Counter(j,"tick",remoteTick)||!j.contains("entries")||!j["entries"].is_array()||j["entries"].size()>64||!j.contains("peers")||!j["peers"].is_array()||j["peers"].size()>25){Reject(1,"Invalid snapshot envelope");return;}
  if(remoteTick<=tick&&snapshots)return;
  // TCP deltas refer to the last delivered packet, even while a local
  // skeleton is loading. Membership itself is always complete.
  Baseline decoded;
  for(auto row:j["entries"]){
   std::string key;
   if(!Text(row,"id",key,160)||decoded.count(key)){Reject(1,"Invalid snapshot identity");return;}
   if(auto old=received.find(key);old!=received.end()){
    for(auto field:DeltaFields)if(!row.contains(field)&&old->second.contains(field))row[field]=old->second[field];
    for(auto field:{"rig","animated"})if(row.contains(field)&&row[field].is_null()){
     if(old->second.contains(field))row[field]=old->second[field];else row.erase(field);
    }
   }
   decoded.emplace(key,std::move(row));
  }
  received=std::move(decoded);
  std::map<EntityId,ClockState> clocks;
  // Validate the entire publication before mutating any world state.
  std::map<std::string,Entry> next;std::map<EntityId,EntityPhysicalState> poses;size_t newReplicas=0;
  Spawns incoming;
  std::set<EntityId> wireIds,living;
  std::map<EntityId,SceneObject> pending;
  std::map<EntityId,PoseContribution> articulations;
  for(auto& [key,row]:received){Entry e;std::string entity;glm::dvec3 position,velocity,angular;
   if(!Text(row,"id",e.id,160)||!Text(row,"entity",entity,20)||!Text(row,"owner",e.owner,20)||!row.contains("state")||!Data(row["state"].dump())||entity.empty()||entity.find_first_not_of("0123456789")!=std::string::npos){Reject(1,"Invalid replicated entry");return;}
   try{e.entity=std::stoull(entity);}catch(...){Reject(1,"Invalid entity key");return;}
   if(!wireIds.insert(e.entity).second){Reject(1,"Duplicate replicated root");return;}
   const bool runtime=e.entity>=kRuntimeEntityIdBase;
   if(!ReplicaRoot(e.entity)){
    Reject(1,"Composed snapshots require authored roots");return;
   }
   if(runtime){
    if(!StageSpawn(row,e,incoming,pending)){Reject(1,"Invalid runtime prefab replica");return;}
   }else if(row.contains("prefab")||spawned.count(e.id)||!Supported(world.RuntimeDefinition(e.entity))){
    Reject(1,"Unsupported authored replica");return;
   }
   if(!Vec(row.at("p"),position)||!Vec(row.at("v"),velocity,1e6)||!Vec(row.at("w"),angular,1e6)||!row.contains("q")||!row["q"].is_array()||row["q"].size()!=4){Reject(1,"Unsupported replicated pose");return;}
   glm::quat q;for(int n=0;n<4;++n){if(!row["q"][n].is_number()){Reject(1,"Invalid quaternion");return;}q[n]=row["q"][n].get<float>();}const auto norm=glm::dot(q,q);if(!std::isfinite(norm)||std::abs(norm-1)>0.01f){Reject(1,"Nonunit quaternion");return;}
   if((runtime||!replicas.count(e.entity))&&replicas.size()-spawned.size()+ ++newReplicas>64){Reject(1,"Session replica capacity reached");return;}
   if(next.count(e.id)||poses.count(e.entity)){Reject(1,"Duplicate replicated identity");return;}
   EntityPhysicalState pose;pose.position=glm::vec3(position-world.Settings().worldOrigin);pose.rotation=glm::normalize(q);pose.linearVelocity=glm::vec3(velocity);pose.angularVelocity=glm::vec3(angular);
   if(row.contains("rig")||row.contains("animated")||row.contains("clip")){
    const bool clock=row.contains("clip");
    if(clock&&(!runtime||row.contains("rig")||row.contains("animated"))){Reject(1,"Invalid playback mode");return;}
    const bool live=clock||row.contains("animated");
    const auto* d=pending.count(e.entity)?&pending.at(e.entity):world.RuntimeDefinition(e.entity);
    if(!d||!d->animation||!d->render||(live?(!runtime||row.contains("rig")):!d->ragdoll)){
     Reject(1,"Unexpected rig");return;
    }
    // A first publication may precede the local object. Resolve the skeleton
    // before committing any of the snapshot, then retry on the next full tick.
    auto* resources=world.Resources();
    const auto& mesh=d->render->meshAsset;
    auto asset=resources->TryGetSkeletal(mesh);
    if(!asset){
     if(resources->RequestRig(mesh,JobPriority::High)==ResourceState::Failed){
      Reject(1,"Missing replica skeleton");return;
     }
     // Retry only this new root. Other actors and despawns still publish.
     if(pending.erase(e.entity)){incoming.erase(e.id);continue;}
     return;
    }
    if(clock){
     if(!ReadClock(row["clip"],*asset,clocks[e.entity])){Reject(1,"Invalid animation clock");return;}
    }else{
     const auto* a=pending.count(e.entity)?nullptr:world.RuntimeAnimation(e.entity);
     if((a&&a->external.size()>=16&&!a->external.count(ReplicaPose)&&!a->external.count(LivePose))||
        !ReadPose(row[live?"animated":"rig"],asset->skeleton,articulations[e.entity])){
      Reject(1,"Invalid replicated rig pose");return;
     }
     if(live)living.insert(e.entity);
    }
   }
   e.state=row["state"].dump();poses[e.entity]=pose;next[e.id]=std::move(e);
  }
  std::map<std::string,Remote> nextPeers;for(auto& row:j["peers"]){Remote r;if(!Text(row,"id",r.peer.id,20)||!Text(row,"name",r.peer.name,64)||!row.contains("connected")||!row["connected"].is_boolean()){Reject(1,"Invalid peer roster");return;}r.peer.connected=row["connected"].get<bool>();if(nextPeers.count(r.peer.id)){Reject(1,"Duplicate peer");return;}nextPeers[r.peer.id]=std::move(r);}
  std::vector<EntityId> created;
  for(auto& [local,definition]:pending){
   const auto& pose=poses.at(local);
   definition.transform.position=pose.position;
   definition.transform.rotation=pose.rotation;
   std::string issue;
   if(!world.CreateEntity(definition,&pose,&issue)){
    for(auto id:created)world.RemoveRegionObject(id);
    Reject(1,"Cannot instantiate replica: "+issue);return;
   }
   created.push_back(local);
  }
  RetireMissing(incoming);
  spawned=std::move(incoming);
  for(auto& pair:replicas)pair.second.relevant=false;
  for(auto& pair:poses){auto& r=replicas[pair.first];if(!r.initialized){world.GetEntityState(pair.first,r.original);r.capturedOrigin=world.Settings().worldOrigin;r.visible=world.RuntimeDefinition(pair.first)->renderVisible;r.initialized=true;}
   if(!r.articulated && world.RagdollActive(pair.first)){
    std::string issue;
    world.LeaveRagdoll(pair.first,0,issue);
   }
   auto rig=articulations.find(pair.first);
   const bool live=living.count(pair.first);
   if(r.articulated && (rig==articulations.end()||live!=r.live)){
    world.RemovePoseContribution(pair.first,r.live?LivePose:ReplicaPose);
    r.articulated=false;
    r.samples.clear();
   }
   if(auto clock=clocks.find(pair.first);clock!=clocks.end()){
    auto* a=world.RuntimeAnimation(pair.first);
    a->mixer.Clear();a->mixer.paused=clock->second.paused;
    a->playback=clock->second.playback;
    a->preparedM70=false;
    world.ResolveAnimationPose(*a,0);
   }
   if(rig!=articulations.end()){
    r.live=live;
    std::string issue;
    if(!world.SetPoseContribution(pair.first,live?LivePose:ReplicaPose,rig->second,issue)){Reject(1,issue);return;}
    r.samples.clear(); // Present the root and joints from the same tick.
    r.articulated=true;
   }
   // Only presentation history is disposable. Decode every ordered delta
   // above, but keep just the final endpoint for each client timestamp.
   constexpr double maxInterpolationGap = .25;
   constexpr size_t maxSamples = 16;
   auto& history = r.samples;
   if(!history.empty() && now - history.back().received > maxInterpolationGap)
    history.clear();
   Sample sample;
   sample.pose = world.RuntimeDefinition(pair.first)->transform;
   sample.absolute = world.Settings().worldOrigin + glm::dvec3(pair.second.position);
   sample.pose.position = pair.second.position;
   sample.pose.rotation = pair.second.rotation;
   sample.received = now;
   if(!history.empty() && history.back().received == now){
    history.back() = sample;
   }else{
    if(history.size() >= maxSamples) history.pop_front();
    history.push_back(sample);
   }
   r.relevant=true;
   world.SetEntityState(pair.first,pair.second);world.SetRenderVisible(pair.first,true,r.visible);
  }
  for(auto& pair:replicas)if(!pair.second.relevant){
   if(pair.second.articulated)world.RemovePoseContribution(pair.first,pair.second.live?LivePose:ReplicaPose);
   pair.second.articulated=false;
   pair.second.samples.clear(); // Re-entry must start at the new baseline.
   world.SetRenderVisible(pair.first,true,false);
  }
  entries=std::move(next);peers=std::move(nextPeers);tick=remoteTick;lastReceive=now;++snapshots;
 }
 // One ordered baseline per connection. Never replace an enqueued delta.
 // Rotate expensive pose samples independently of the complete root roster.
 void Publish(Remote& peer,Json& list,const Json& roster){
  Baseline next;
  std::vector<size_t> physical;
  for(size_t i=0;i<list.size();++i){
   auto& row=list[i];
   auto id=row.at("id").get<std::string>();
   next[id]=row;
   if(auto old=peer.sent.find(id);old!=peer.sent.end()){
    for(auto field:DeltaFields)
     if(row.contains(field)&&old->second.contains(field)&&old->second[field]==row[field])row.erase(field);
   }
   if(row.contains("rig")||row.contains("animated")){
    physical.push_back(i);
    row[row.contains("rig")?"rig":"animated"]=nullptr;
   }
  }
  Json message={{"t","snapshot"},{"tick",tick},{"entries",std::move(list)},{"peers",roster}};
  const std::string envelope=message.dump();
  size_t bytes=envelope.size();
  if(bytes>65536){error="Root snapshot exceeds 64 KiB";++rejected;return;}
  auto& rows=message["entries"];
  const double elapsed=simulation-peer.refill;
  // Leave transport headroom for control traffic and charge gameplay first.
  const double wire=std::min(122880.,peer.wireCredit+elapsed*122880.);
  double credit=std::min(49152.,peer.poseCredit+elapsed*49152.);
  size_t cursor=peer.cursor;
  bool blocked=false;
  for(size_t n=0;n<physical.size();++n){
   const size_t index=(peer.cursor+n)%physical.size();
   auto& row=rows[physical[index]];
   const auto id=row.at("id").get<std::string>();
   const char* field=row.contains("rig")?"rig":"animated";
   auto& pose=next.at(id)[field];
   const auto cost=pose.get_ref<const std::string&>().size();
   auto old=peer.sent.find(id);
   const bool known=old!=peer.sent.end()&&old->second.contains(field);
   if(known&&old->second[field]==pose)continue;
   if(cost<=credit&&bytes+cost<=wire&&bytes+cost<=65536&&!blocked){
    row[field]=pose;
    bytes+=cost;credit-=cost;cursor=index+1;
   }else{
    if(known)pose=old->second[field];
    else {next.at(id).erase(field);row.erase(field);}
    if(cost<=49152&&bytes+cost<=65536)blocked=true;
    if(cost>49152)error="Physical pose exceeds 48 KiB sample budget";
   }
  }
  // Pose-less snapshots have not changed since the envelope size check.
  if(physical.empty()?SendSerialized(peer.socket,envelope):Send(peer.socket,message)){
   peer.sent=std::move(next);peer.wireCredit=std::max(0.,wire-bytes-4);peer.poseCredit=credit;peer.refill=simulation;peer.cursor=cursor;
  }
 }
 void Snapshot(){
  Json roster=Json::array();roster.push_back({{"id","host"},{"name",options.name},{"connected",true}});
  bool eligible=false;
  for(auto& pair:peers){
   auto& peer=pair.second;
   roster.push_back({{"id",pair.first},{"name",peer.peer.name},{"connected",peer.peer.connected}});
   eligible|=peer.peer.connected&&transport.PendingBytes(peer.socket)<=64;
  }
  if(!eligible){++snapshots;lastSnapshot=simulation;return;}
  // A snapshot observes one authoritative world state. Cache each relevant
  // root's wire row once, then copy it into each peer's mutable delta list.
  // Build rows lazily so out-of-interest rigs do not incur pose packing.
  struct Candidate {
   const Entry* entry;
   const SceneObject* definition;
   EntityPhysicalState pose;
   glm::dvec3 absolute;
   std::optional<Json> row;
   bool unavailable=false;
  };
  std::vector<Candidate> candidates;
  candidates.reserve(entries.size());
  for(auto& pair:entries){
   auto& entry=pair.second;
   const auto* definition=world.RuntimeDefinition(entry.entity);
   EntityPhysicalState pose;
   if(!definition||!world.GetEntityState(entry.entity,pose))continue;
   candidates.push_back({&entry,definition,pose,world.Settings().worldOrigin+glm::dvec3(pose.position),{},false});
  }
  for(auto& remote:peers){auto& peer=remote.second;if(!peer.peer.connected||transport.PendingBytes(peer.socket)>64)continue;Json list=Json::array();for(auto& candidate:candidates){
    if(glm::length(candidate.absolute-peer.interest)>peer.radius||candidate.unavailable)continue;
    if(!candidate.row){
     const auto& e=*candidate.entry;
     const auto& pose=candidate.pose;
     Json row={{"id",e.id},{"entity",std::to_string(e.entity)},{"owner",e.owner},{"state",Json::parse(e.state)},{"p",V(candidate.absolute)},{"q",{pose.rotation.x,pose.rotation.y,pose.rotation.z,pose.rotation.w}},{"v",V(pose.linearVelocity)},{"w",V(pose.angularVelocity)}};
     const auto* asset=world.SpawnedPrefab(e.entity);
     if(asset){row["prefab"]=*asset;row["scale"]=V(glm::dvec3(candidate.definition->transform.scale));}
     const bool fallen=candidate.definition->ragdoll&&world.RagdollActive(e.entity);
     if(fallen||(candidate.definition->animation&&asset)){
      auto* animation=world.RuntimeAnimation(e.entity);
      if(!animation||!animation->asset||animation->finalPose.local.empty()){
       candidate.unavailable=true;
       continue;
      }
      if(!fallen&&ClipOnly(*candidate.definition,*animation))row["clip"]=Playback(*animation);
      else row[fallen?"rig":"animated"]=PackPose(animation->finalPose);
     }
     candidate.row=std::move(row);
    }
    list.push_back(*candidate.row);
   }
   Publish(peer,list,roster);
  }++snapshots;lastSnapshot=simulation;
 }
};
NetworkSession::NetworkSession(RuntimeWorld& w):p(std::make_unique<Impl>(w)){}
NetworkSession::~NetworkSession(){Close();}
bool NetworkSession::Host(const Options& o,std::string& e){if(Active()){e="Close the existing session first";return false;}if(!p->ValidOptions(o,true,e))return false;Close();p->options=o;p->mode="host";p->peerId="host";p->status="starting";p->session=Token();p->BeginIdentity();return true;}
bool NetworkSession::Join(const Options& o,std::string& e){if(Active()&&p->status!="disconnected"){e="Close the existing session first";return false;}if(!p->ValidOptions(o,false,e))return false;auto token=(p->options.address==o.address&&p->options.port==o.port)?p->reconnect:std::string();Close();p->reconnect=token;p->options=o;p->mode="client";p->status="starting";p->BeginIdentity();return true;}
void NetworkSession::Close(){
 p->lastControlUpdate=-1;p->controlPending=false;
 p->ClearSpawned();
 if(p->identityJob.IsValid()){auto* r=p->world.Resources();if(r&&r->Jobs()){r->Jobs()->Cancel(p->identityJob);r->Jobs()->Forget(p->identityJob);}p->identityJob={};}p->identity.reset();
 p->transport.Stop();for(auto& pair:p->peers)p->RemovePlayer(pair.second);p->peers.clear();p->sockets.clear();p->pending.clear();
 for(auto& pair:p->replicas)if(p->world.RuntimeDefinition(pair.first)){if(pair.second.articulated)p->world.RemovePoseContribution(pair.first,pair.second.live?LivePose:ReplicaPose);auto original=pair.second.original;original.position=glm::vec3(pair.second.capturedOrigin+glm::dvec3(original.position)-p->world.Settings().worldOrigin);p->world.SetEntityState(pair.first,original);p->world.SetRenderVisible(pair.first,true,pair.second.visible);}
 p->received.clear();p->replicas.clear();p->entries.clear();p->published.clear();p->outgoing.clear();p->mode="offline";p->status="offline";p->error.clear();p->peerId.clear();p->reconnect.clear();p->starting=false;p->lastPump=-1;p->tick=0;p->simulation=0;p->snapshots=0;p->inputSequence=0;p->lastSnapshot=-1;p->lastInputSend=-1;p->lastHeartbeat=-1;p->lastReceive=0;p->clientHandshake=-1;++p->generation;p->Gate(false);
}
void NetworkSession::Pump(double now){
 if(!Active()||!std::isfinite(now)||(p->lastPump>=0&&now<p->lastPump))return;
 p->now=now;p->lastPump=now;
 if(p->starting){auto* jobs=p->world.Resources()->Jobs();if(!jobs->IsFinished(p->identityJob))return;auto identity=p->identity;jobs->Forget(p->identityJob);p->identityJob={};p->identity.reset();p->starting=false;
  if(!identity->error.empty()||identity->value.empty()){p->error=identity->error.empty()?"Network content identity failed":identity->error;p->status="disconnected";return;}p->content=identity->value;
  NetworkTransport::Settings settings;settings.maxPeers=p->options.maxPeers;std::string e;bool ok=p->mode=="host"?p->transport.Listen(p->options.address,uint16_t(p->options.port),settings,e):p->transport.Connect(p->options.address,uint16_t(p->options.port),settings,e);if(!ok){p->error=e;p->status="disconnected";return;}p->status=p->mode=="host"?"listening":"connecting";
 }
 for(auto& pair:p->peers)if(auto* ps=p->world.PlayersIfLoaded())if(auto* player=ps->Find(pair.second.peer.player))player->input.BeginFrame();
 p->rejectedSockets.clear();
 // A live TCP socket is not a completed session. Check before consuming this
 // pump's messages so a late welcome cannot outrun the deadline; pings and
 // other received bytes deliberately do not renew this independent timeout.
 if(p->mode=="client"&&p->status=="connecting"&&p->clientHandshake>=0&&now-p->clientHandshake>=5)
  p->Reject(1,"Session handshake timed out");
 p->PumpControls();
 p->transport.Poll(now);
 for(auto& ev:p->transport.Events()){
  if(ev.type==NetworkTransport::Event::Connected){if(p->mode=="host")p->pending[ev.peer]=now;else{p->clientHandshake=now;p->Send(1,{{"t","hello"},{"version",2},{"content",p->content},{"name",p->options.name},{"token",p->reconnect}});}}
  else if(ev.type==NetworkTransport::Event::Disconnected||ev.type==NetworkTransport::Event::Error){if(p->mode=="client"){p->status="disconnected";p->error=ev.data;p->outgoing.clear();}else if(auto i=p->sockets.find(ev.peer);i!=p->sockets.end()){auto& r=p->peers.at(i->second);++p->disconnects;r.peer.connected=false;r.absent=now;p->Neutral(r);p->sockets.erase(i);p->lastSnapshot=-1;}p->pending.erase(ev.peer);}
  else if(ev.type==NetworkTransport::Event::Message){if(p->rejectedSockets.count(ev.peer))continue;try{auto j=Json::parse(ev.data,[](int depth,Json::parse_event_t,const Json&){if(depth>16)throw std::runtime_error("message nesting exceeds16");return true;});if(!j.is_object()||!j.contains("t")||!j["t"].is_string())throw std::runtime_error("message object/type required");if(p->mode=="host")p->HostMessage(ev.peer,j);else p->ClientMessage(j);}catch(const std::exception& ex){p->Reject(ev.peer,std::string("Invalid network message: ")+ex.what());}}
 }
 if(p->mode=="host")for(auto& pair:p->peers)if(!pair.second.peer.connected||now-pair.second.lastInput>InputTimeoutSeconds)p->Neutral(pair.second);
 for(auto it=p->pending.begin();it!=p->pending.end();)if(now-it->second>5){auto id=it->first;it=p->pending.erase(it);p->Reject(id,"Handshake timed out");}else ++it;
 for(auto it=p->peers.begin();it!=p->peers.end();)if(p->mode=="host"&&!it->second.peer.connected&&now-it->second.absent>=15){for(auto& entry:p->entries)if(entry.second.owner==it->first)entry.second.owner.clear();p->RemovePlayer(it->second);it=p->peers.erase(it);}else ++it;
 if(p->mode=="client"&&p->status!="connected")p->ClearSpawned();
 if(now-p->lastHeartbeat>=1){if(p->mode=="host"){for(auto& pair:p->peers)if(pair.second.peer.connected)p->Send(pair.second.socket,{{"t","ping"}});}else if(p->status=="connected")p->Send(1,{{"t","ping"}});p->lastHeartbeat=now;}
}
void NetworkSession::BeforeFixed(float){
 // A running client can hold its last submitted intent between input changes.
 // Modal frames and transport-only pumps do not execute this gameplay step.
 if(p->mode=="client"&&p->status=="connected"&&!p->outgoing.empty())p->RefreshControls();
}
void NetworkSession::AfterFixed(float dt){
 if(p->mode!="host"||p->status!="listening")return;
 p->simulation+=dt;
 ++p->tick;
 for(auto it=p->entries.begin();it!=p->entries.end();){
  const auto entity=it->second.entity;
  if(p->world.RuntimeDefinition(entity)){++it;continue;}
  if(entity>=kRuntimeEntityIdBase)p->published.erase(entity);
  it=p->entries.erase(it);
  p->lastSnapshot=-1;
 }
 if(p->lastSnapshot<0||p->simulation-p->lastSnapshot>=1./p->options.snapshotHz)p->Snapshot();
}
uint64_t NetworkSession::HostDisconnectCount()const{return p->disconnects;}
bool NetworkSession::Active()const{return p->mode!="offline";}
bool NetworkSession::Client()const{return p->mode=="client";}
const std::string& NetworkSession::Mode()const{return p->mode;}
const std::string& NetworkSession::Status()const{return p->status;}
const std::string& NetworkSession::Error()const{return p->error;}
const std::string& NetworkSession::PeerId()const{return p->peerId;}
void NetworkSession::SetAdmissionHold(bool held){p->admissionHeld=p->launch.dedicated&&held;}
uint64_t NetworkSession::AdmissionRefusals()const{return p->admissionRefusals;}
void NetworkSession::SetLaunch(std::string mode,std::string address,unsigned port,bool dedicated){p->launch={std::move(mode),std::move(address),port,dedicated};}
const NetworkSession::Launch& NetworkSession::LaunchOptions()const{return p->launch;}
std::vector<NetworkSession::Peer> NetworkSession::Peers()const{std::vector<Peer> out;if(p->mode=="host")out.push_back({"host",p->options.name,true,0});for(auto& pair:p->peers)out.push_back(pair.second.peer);return out;}
const std::map<std::string,NetworkSession::Entry>& NetworkSession::EntryIndex()const{return p->entries;}
std::vector<NetworkSession::Entry> NetworkSession::Entries()const{std::vector<Entry> out;for(auto& pair:p->entries)out.push_back(pair.second);return out;}
bool NetworkSession::Replicate(EntityId entity,const std::string& owner,const std::string& state,std::string& id,std::string& e){
 EntityPhysicalState initial;
 if(p->mode!="host"){e="Only a host can register authoritative replication";return false;}
 if(!p->ReplicaRoot(entity)){
  e="Composed replication requires an authored persistent root";return false;
 }
 if(const auto* issue=RepresentationIssue(p->world.RuntimeDefinition(entity),p->world.SpawnedPrefab(entity)!=nullptr)){e="Cannot replicate entity "+std::to_string(entity)+": "+issue;return false;}
 if(!p->world.GetEntityState(entity,initial)){e="Replication requires an entity with physical/transform state";return false;}
 if(p->entries.size()>=64||(!p->published.count(entity)&&p->published.size()>=64)){e="Session replication limit is 64 retained roots";return false;}
 if(!Data(state)){e="Replicated state requires valid JSON up to 1024 bytes";return false;}
 if(!owner.empty()&&owner!="host"&&!p->peers.count(owner)){e="Unknown owner peer";return false;}for(auto& pair:p->entries)if(pair.second.entity==entity){e="Entity already replicated";return false;}
 id=p->session+":"+std::to_string(p->nextEntity++);p->published.insert(entity);p->entries[id]={id,owner,state,entity};p->lastSnapshot=-1;return true;
}
bool NetworkSession::Forget(const std::string& id,std::string& e){
 auto it=p->entries.find(id);
 if(p->mode!="host"||it==p->entries.end()){e="Host and current network entity required";return false;}
 if(it->second.entity>=kRuntimeEntityIdBase)p->published.erase(it->second.entity);
 p->entries.erase(it);
 p->lastSnapshot=-1;
 return true;
}
bool NetworkSession::SetOwner(const std::string& id,const std::string& peer,std::string& e){auto it=p->entries.find(id);if(p->mode!="host"||it==p->entries.end()||(!peer.empty()&&peer!="host"&&!p->peers.count(peer))){e="Host, current network entity and known peer required";return false;}if(it->second.owner!=peer){it->second.owner=peer;p->lastSnapshot=-1;}return true;}
bool NetworkSession::SetState(const std::string& id,const std::string& json,std::string& e){auto it=p->entries.find(id);if(p->mode!="host"||it==p->entries.end()||!Data(json)){e="Host, current entry and <=1024-byte JSON state required";return false;}it->second.state=json;return true;}
bool NetworkSession::SendInput(const std::map<std::string,float>& value,std::string& e){Json j=value;std::map<std::string,float> out;if(p->mode!="client"||p->status!="connected"||!p->InputValue(j,out)){e="Connected client and declared finite [-1,1] scalar controls required";return false;}bool actionChanged=false;for(const auto& name:p->options.controls){const auto* entry=p->world.SceneControl()->ProjectConfig().Settings().input.Find(name);if(entry&&!entry->axis){const float before=p->outgoing.count(name)?p->outgoing.at(name):0,after=out.count(name)?out.at(name):0;actionChanged|=before!=after;}}
 if(actionChanged&&!p->Send(1,{{"t","input"},{"sequence",++p->inputSequence},{"values",out}},false)){e=p->error;return false;}
 if(actionChanged)p->lastInputSend=p->now;
 p->outgoing=std::move(out);p->RefreshControls();return true;}
std::map<std::string,float> NetworkSession::Input(const std::string& id)const{auto it=p->peers.find(id);if(p->mode!="host"||it==p->peers.end()||!it->second.peer.connected||p->now-it->second.lastInput>InputTimeoutSeconds)return {};return it->second.input;}
bool NetworkSession::SetInterest(glm::dvec3 position,double radius,std::string& e){if(p->mode!="client"||p->status!="connected"||!std::isfinite(radius)||radius<1||radius>1e9||!std::isfinite(position.x)||!std::isfinite(position.y)||!std::isfinite(position.z)||glm::length(position)>1e15){e="Connected client and finite absolute position/radius1..1e9 required";return false;}return p->Send(1,{{"t","interest"},{"position",V(position)},{"radius",radius}});}
bool NetworkSession::Presentation(EntityId id,SceneTransform& pose)const{auto it=p->replicas.find(id);if(p->mode!="client"||it==p->replicas.end()||!it->second.initialized)return false;const auto& samples=it->second.samples;if(samples.empty())return false;double target=p->now-.1;const auto* a=&samples.front();const auto* b=a;for(auto& sample:samples){b=&sample;if(sample.received>=target)break;a=&sample;}float t=b->received>a->received?float(std::clamp((target-a->received)/(b->received-a->received),0.,1.)):1;pose.position=glm::vec3(glm::mix(a->absolute,b->absolute,double(t))-p->world.Settings().worldOrigin);pose.rotation=glm::normalize(glm::slerp(a->pose.rotation,b->pose.rotation,t));return true;}
NetworkSession::Statistics NetworkSession::Stats()const{return {p->transport.GetStats(),p->snapshots,p->rejected,p->mode=="client"&&p->snapshots?std::max(0.,p->now-p->lastReceive):0,p->entries.size(),p->peers.size()};}
uint64_t NetworkSession::Generation()const{return p->generation;}
uint16_t NetworkSession::Port()const{return p->transport.BoundPort();}
