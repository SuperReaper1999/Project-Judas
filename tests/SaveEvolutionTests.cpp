#include "SaveEvolution.h"
#include "Simulation.h"
#include "JobSystem.h"
#include "WorldPersistence.h"
#include "ScriptSystem.h"
#include "AssetDatabase.h"
#include "InteractivePlay.h"
#include "ResourceManager.h"
#include "RuntimeWorld.h"
#include "SaveService.h"
#include "SceneSession.h"
#include "Scene.h"
#include "SceneSerialization.h"
#include "NamedAuthoring.h"
#include "SceneFingerprint.h"
#include "Project.h"
#include "../third_party/nlohmann/json.hpp"
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <limits>
#include <chrono>
#include <thread>
#include <cstdlib>
using J=nlohmann::json;
namespace {int checks=0,failures=0;void check(bool b,const char* s){++checks;failures+=!b;std::printf("%s %s\n",b?"PASS":"FAIL",s);}std::string h(char c){return std::string(64,c);}}
#if defined(__linux__) && !defined(__ANDROID__)
static void CheckLiveSlot(const std::filesystem::path &scratch, bool sameOwner) {
    namespace fs = std::filesystem;
    const auto dir = fs::absolute(scratch / (sameOwner ? "slot-wide" : "slot-world"));
    fs::create_directories(dir / "Assets");
    const auto path = dir / "Assets/counter.js";
    std::ofstream(path) << R"JS(export const properties={initial:{type:"number",default:0}};
export default class {
    constructor({properties}) { this.state={count:properties.initial}; }
    fixedUpdate() { this.state.count++; }
})JS";
    AssetDatabase db;
    db.Scan(dir.string(), (dir / "Assets").string());
    AssetRecord record;
    std::string error, report;
    if (!db.Track(path.string(), record, error)) throw std::runtime_error(error);
    ResourceManager resources(nullptr, &db);
    Scene scene;
    const auto first = scene.CreateObject("First").id;
    const auto second = sameOwner ? first : scene.CreateObject("Second").id;
    const uint64_t sibling = sameOwner ? (uint64_t{1} << 32) + 1 : 1;
    scene.Find(first)->scripts.push_back({1, record.id, true, R"({"initial":10})"});
    scene.Find(second)->scripts.push_back({sibling, record.id, true, R"({"initial":70})"});
    GameSnapshot saved;
    saved.project = "slot-test";
    saved.content = h('a');
    saved.scene = "slot";
    InputSystem input;
    auto step = [&](RuntimeWorld &world) {
        input.BeginFixedStep();
        StepAuthoritativeWorld(world, input, 1.f / 60);
        if (!world.Scripts() || !world.Scripts()->Diagnostics().empty())
            throw std::runtime_error("slot fixture script failed");
    };
    {
        RuntimeWorld source;
        if (!source.Build(scene, &resources, error)) throw std::runtime_error(error);
        step(source);
        step(source);
        if (!WorldPersistence::Capture(source, saved.participants, error)) throw std::runtime_error(error);
    }
    // Exercise the participant reader with a new unpublished world per bad
    // record set. No checksum failure can mask a slot validation regression.
    auto reject = [&](std::string data, const char *reason, const char *label) {
        auto chunks = saved.participants;
        chunks.at("scripts").data = std::move(data);
        RuntimeWorld candidate;
        std::string failure;
        if (!candidate.Build(scene, &resources, failure, nullptr, nullptr, true) ||
            !WorldPersistence::Prepare(candidate, failure))
            throw std::runtime_error(failure);
        check(!WorldPersistence::Restore(candidate, chunks, failure) &&
              failure.find(reason) != std::string::npos, label);
    };
    auto slotData = [&](SceneObjectId owner, uint64_t slot) {
        SaveArchive archive;
        uint32_t count = 2;
        uint64_t original = 1;
        std::string state = R"({"count":12})";
        auto entity = first;
        archive(count, entity, original, state, owner, slot, state);
        return archive.bytes;
    };
    reject(slotData(first, 1), "saved script slot unavailable/duplicate", "duplicate script slot rejected");
    reject(slotData(second, 7), "saved script slot unavailable/duplicate", "stale script slot rejected");
    if (sameOwner) {
        RuntimeWorld exact;
        if (!exact.Build(scene, &resources, error, nullptr, nullptr, true) ||
            !WorldPersistence::Prepare(exact, error)) throw std::runtime_error(error);
        check(WorldPersistence::Restore(exact, saved.participants, error),
              "distinct same-owner script IDs sharing the low 32 bits restore together");
        for (uint64_t only : {uint64_t{1}, sibling}) {
            SaveArchive one;
            uint32_t count = 1;
            auto owner = first;
            std::string json = R"({"count":12})";
            one(count, owner, only, json);
            reject(one.bytes, "required restored script slot missing", "low bits cannot mask missing sibling");
        }
    }
    auto truncated = saved.participants.at("scripts").data;
    truncated.pop_back();
    reject(truncated, "truncated save string", "truncated script participant rejected");

    J policy = J::parse(R"({"format":1,"compatibility":"slot-test","version":1,
        "sources":[{"content":"","compatibility":"","version":0}],
        "steps":[{"from":0,"to":1,"operations":[{"kind":"scriptSlot","from":1,"to":7}]}]})");
    policy["sources"][0]["content"] = saved.content;
    policy["steps"][0]["operations"][0]["entity"] = first;
    GameSnapshot moved, decoded;
    Scene restoredScene;
    RuntimeWorld restored;
    if (!EvolveSave(policy.dump(), h('b'), "", saved, true, moved, report, error) ||
        !DecodeGameSnapshot(EncodeGameSnapshot(moved), decoded, error) ||
        !WorldPersistence::SceneFrom(decoded.participants, restoredScene, error) ||
        !restored.Build(restoredScene, &resources, error, nullptr, nullptr, true) ||
        !WorldPersistence::Prepare(restored, error) ||
        !WorldPersistence::Restore(restored, decoded.participants, error))
        throw std::runtime_error(error);
    step(restored);
    const auto records = restored.Scripts()->Capture();
    auto continued = [&](uint64_t entity, uint64_t slot, int count) {
        for (const auto &entry : records)
            if (entry.entity == entity && entry.slot == slot) return J::parse(entry.json).at("count") == count;
        return false;
    };
    check(records.size() == 2 && continued(first, 7, 13) && continued(second, sibling, 73),
          "new world resumes the remapped counter and untouched sibling exactly once");
}

static void CheckRestoredLimbExit(const std::filesystem::path &scratch) {
    namespace fs = std::filesystem;
    const auto dir = fs::absolute(scratch / "limb-exit");
    const auto assets = dir / "Assets";
    const auto fixture = fs::path(__FILE__).parent_path() / "fixtures/animation";
    fs::create_directories(assets);
    for (auto file : {"bend_bar.glb", "bend_bar.glb.judasmeta"})
        fs::copy_file(fixture / "Assets" / file, assets / file);
    const auto path = assets / "trigger.js";
    std::ofstream(path) << R"JS(export default class {
        constructor(){ this.state={enter:0, exit:0, joints:[]}; }
        onTriggerEnter(){ this.state.enter++; }
        onTriggerExit(e){ this.state.exit++; this.state.joints.push(e.selfJoint || e.otherJoint || ""); }
    })JS";
    AssetDatabase db;
    db.Scan(dir.string(), assets.string());
    std::string error;
    auto require = [&](bool ok) { if (!ok) throw std::runtime_error(error); };
    AssetRecord script;
    require(db.Track(path.string(), script, error));
    JobSystem jobs(2);
    ResourceManager resources(nullptr, &db, &jobs);
    Scene original, scene;
    require(LoadSceneFromFile((fixture / "ragdoll.judas").string(), original, error));
    auto actor = *original.Find(10);
    actor.ragdoll->receiveContactEvents = true;
    actor.animation->playOnStart = false;
    actor.scripts = {{1,script.id,true,"{}"}};
    require(scene.InsertObject(actor));
    auto &sensor = scene.CreateObject("Trigger");
    sensor.scripts = actor.scripts;
    auto &body = sensor.body.emplace();
    body.sensor = true;
    body.halfExtents = {9,9,9};
    resources.RequestRig(actor.render->meshAsset, JobPriority::Normal);
    resources.WaitForAll();
    InputSystem input;
    auto step = [&](RuntimeWorld &w) {
        input.BeginFixedStep();
        StepAuthoritativeWorld(w, input, 1.f / 60);
    };
    RuntimeWorld warm, cold;
    require(warm.Build(scene, &resources, error));
    warm.StartScripts(&input);
    warm.UpdateAnimations(0);
    require(warm.EnterRagdoll(actor.id, error));
    step(warm);
    std::map<std::string,SaveChunk> chunks;
    Scene saved;
    require(WorldPersistence::Capture(warm, chunks, error));
    require(WorldPersistence::SceneFrom(chunks, saved, error));
    require(cold.Build(saved, &resources, error, nullptr, nullptr, true));
    require(WorldPersistence::Prepare(cold, error));
    require(WorldPersistence::Restore(cold, chunks, error));
    WorldPersistence::Published(cold);
    auto leave = [&](RuntimeWorld &w) {
        require(w.LeaveRagdoll(actor.id, 0, error));
        step(w);
        require(w.Scripts() && w.Scripts()->Diagnostics().empty());
        std::map<EntityId,J> states;
        for (const auto &entry : w.Scripts()->Capture()) {
            auto state = J::parse(entry.json);
            check(state.at("enter")==3 && state.at("exit")==3 && state.at("joints").size()==3 &&
                  std::all_of(state.at("joints").begin(), state.at("joints").end(),
                              [](const J &name){ return name.is_string() && name!=""; }),
                  "all limb exits carry joint identity on both sides");
            states.emplace(entry.entity, state);
        }
        return states;
    };
    const auto reference = leave(warm);
    check(reference.size()==2 && reference==leave(cold),
          "immediate post-load ragdoll exit preserves owner and trigger callbacks");
}

static void CheckProgressModes(const std::filesystem::path& scratch){
 namespace fs=std::filesystem;
 const auto home=fs::absolute(scratch/"profiles");
 if(setenv("XDG_DATA_HOME",home.c_str(),1)!=0)throw std::runtime_error("cannot isolate profiles");
 JobSystem jobs(1);
 AssetDatabase assets;
 ResourceManager resources(nullptr,&assets,&jobs);
 Project project;
 std::string error;
 if(!Project::CreateNew((home/"sample").string(),"Profile",project,error)){
  auto path=home/"sample/Profile.judasproj";
  if(!project.Load(path.string(),error))throw std::runtime_error(error);
 }
 project.Settings().saveMode="off";
 const auto scene=project.Resolve("Scenes/first.judas");
 SceneSession off(project,scene);
 auto& disabled=*off.Saves(resources);
 for(auto op:{"list","load","save","delete"})
  check(!disabled.Request(op,"demo","","{}",error)&&error.find("disabled")!=std::string::npos,
        "disabled saves refuse every storage operation");
 check(disabled.Root().empty()&&!disabled.Busy(),"disabled saves avoid slot and worker setup");

 // No runtime world exists here. Any reliance on world capture or installation is a failure.
 project.Settings().saveMode="progress";
 std::unique_ptr<RuntimeWorld> absent;
 InteractivePlay play;
 auto run=[&](SaveService& service,const char* op,const char* slot,const std::string& payload="",bool migrate=false){
  error.clear();
  auto token=service.Request(op,slot,"demo","{}",error,migrate,payload);
  if(!token)throw std::runtime_error(error);
  auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(10);
  while(service.Busy()){
   if(std::chrono::steady_clock::now()>deadline)throw std::runtime_error("progress operation timeout");
   service.Advance(absent,play,error);
   std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  return *service.Status(token);
 };
 SceneSession first(project,scene);
 auto& old=*first.Saves(resources);
 for(auto payload:{"","42","[]","{bad","null"})
  check(!old.Request("save","demo","","{}",error,false,payload),"missing or invalid progress rejected");
 const std::string data=R"({"cash":25,"unlocks":["wash"]})";
 check(!old.Request("load","demo","","{}",error,false,data),"load cannot smuggle a progress write");
 auto oversized=std::string("{\"text\":\"")+std::string(65536,'x')+"\"}";
 check(!old.Request("save","demo","","{}",error,false,oversized),"oversized progress rejected");
 // Use a new slot on each run so a previous regression failure cannot hide behind stale state.
 const auto key=std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
 const auto fresh=key+"next";
 check(run(old,"save",key.c_str(),data).state=="completed","progress writes without a world");
 SaveStorage storage(old.Root());GameSnapshot stored;bool recovered=false;
 check(storage.Read(key,stored,recovered,error)&&stored.participants.size()==1&&
       stored.participants.at("progress").data==data,"profile contains only the opted-in data");
 SceneSession edited(project,project.Resolve("Scenes/replacement.judas"));
 auto& same=*edited.Saves(resources);
 auto loaded=run(same,"load",key.c_str());
 check(loaded.state=="completed"&&loaded.progress==data&&loaded.progressVersion==1&&
       edited.Current()=="Scenes/replacement.judas"&&!absent,"new scene retains its own state on progress read");
 project.Settings().progressVersion=2;
 SceneSession next(project,scene);
 auto& newer=*next.Saves(resources);
 check(run(newer,"load",key.c_str()).state=="failed","older schema needs explicit migration");
 loaded=run(newer,"load",key.c_str(),"",true);
 check(loaded.state=="completed"&&loaded.progress==data&&loaded.progressVersion==1&&!loaded.migrated,
       "migration returns original schema and leaves conversion to gameplay");
 check(run(newer,"save",key.c_str(),data).state=="failed","upgrade cannot overwrite source");
 check(run(newer,"save",fresh.c_str(),R"({"credits":25})").state=="completed","save new schema separately");
 check(run(old,"load",fresh.c_str(),"",true).state=="failed","future progress cannot be forced into an old reader");
 check(run(old,"save",fresh.c_str(),data).state=="failed","old writer cannot downgrade a future slot");
 SceneSession editor(project,scene);editor.EnableEditorPlay();
 check(editor.Saves(resources)->Root()!=newer.Root(),"Editor progress isolated from player progress");
 check(run(newer,"delete",fresh.c_str()).state=="completed"&&run(old,"delete",key.c_str()).state=="completed",
       "explicit progress deletion");
}
#endif
int main(int argc,char** argv){if(argc!=2)return 2;std::string error,report;GameSnapshot old;old.project=h('1');old.scene="Scenes/old.judas";old.content=h('a');old.metadata="{}";
 auto exact=DescribeSaveCompatibility(old,old.content,{},"");
 check(exact.empty(),"matching identities have no mismatch diagnosis");
 auto changed=DescribeSaveCompatibility(old,h('b'),{"new-game",3},"");
 check(changed.find(old.content)!=std::string::npos&&changed.find(h('b'))!=std::string::npos,"diagnosis exposes both saved and installed content fingerprints");
 check(changed.find("Content version changed: saved 0; installed 3")!=std::string::npos&&changed.find("Compatibility identity changed")!=std::string::npos,"diagnosis distinguishes version and compatibility changes");
 check(changed.find("before world replacement")!=std::string::npos&&changed.find("matching game build")!=std::string::npos,"refusal explains safe recovery without migrating or replacing world");
 auto malformed=old;malformed.modContext="not json";
 check(!DescribeSaveCompatibility(malformed,old.content,{},"").empty(),"malformed mod metadata is diagnosed without throwing from listing");
 SaveArchive scripts;uint32_t n=1;uint64_t entity=10,slot=1;std::string state="{\"coins\":7,\"unknown\":{\"keep\":true}}";scripts(n,entity,slot,state);old.participants["scripts"]={1,scripts.bytes};
 SaveArchive session;std::map<std::string,std::string> values{{"quest","{\"stage\":3}"}};std::string locale="en";session(values,locale);old.participants["session"]={1,session.bytes};
 Scene scene;SceneObject object;object.id=10;object.name="Old display";object.prefabAsset=std::string(32,'a');object.prefabRoot=10;object.prefabSource=1;object.prefabIds[1]=10;object.scripts.push_back({1,std::string(32,'b'),true,"{}"});object.body=SceneBodyComponent{};object.render=SceneRenderComponent{};scene.Objects().push_back(object);std::string text;SaveSceneToString(scene,text);SaveArchive entities;entities(text);entities.bytes+="opaque native entity tail";old.participants["entities"]={1,entities.bytes};old.participants["native-unknown"]={77,"exact opaque bytes"};
 J p={{"format",1},{"compatibility","lab"},{"version",2},{"sources",J::array({{{"content",h('a')},{"compatibility",""},{"version",0}}})},{"steps",J::array({{{"from",0},{"to",1},{"operations",J::array({{{"kind","script"},{"entity",10},{"slot",1},{"patch",J::array({{{"op","test"},{"path","/coins"},{"value",7}},{{"op","move"},{"from","/coins"},{"path","/credits"}}})}}})}},{{"from",1},{"to",2},{"operations",J::array({{{"kind","session"},{"key","quest"},{"patch",J::array({{{"op","add"},{"path","/chapter"},{"value","arrival"}}})}},{{"kind","scenePath"},{"from","Scenes/old.judas"},{"to","Scenes/new.judas"}},{{"kind","scene"},{"patch",J::array({{{"op","replace"},{"path","/data/objects/0/name"},{"value","New display"}}})}}})}}})}};
 GameSnapshot output;output.project="sentinel";auto original=EncodeGameSnapshot(old);check(!EvolveSave(p.dump(),h('b'),"",old,false,output,report,error),"migration requires explicit opt-in");check(output.project=="sentinel"&&EncodeGameSnapshot(old)==original,"failure preserves input and output");auto start=std::chrono::steady_clock::now();check(EvolveSave(p.dump(),h('b'),"",old,true,output,report,error),"ordered guarded two-step upgrade");auto elapsed=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();check(output.compatibility=="lab"&&output.contentVersion==2&&output.content==h('b')&&output.scene=="Scenes/new.judas","ordered identity and scene path upgrade");
 {SaveArchive a(output.participants.at("scripts").data);a(n,entity,slot,state);a.Finish();auto j=J::parse(state);check(j.at("credits")==7&&!j.contains("coins")&&j.at("unknown").at("keep")==true,"script patch preserves unknown state");}
 auto slotPolicy = p;
 auto &operation = slotPolicy["steps"][0]["operations"][0];
 operation = {{"kind", "scriptSlot"}, {"entity", 10}, {"from", 1}, {"to", 2}};
 constexpr uint64_t maxSceneId = std::numeric_limits<int64_t>::max();
 for (uint64_t destination : {uint64_t{2}, maxSceneId}) {
     auto policy = slotPolicy;
     policy["steps"][0]["operations"][0]["to"] = destination;
     GameSnapshot moved, roundtrip;
     const bool migrated = EvolveSave(policy.dump(), h('b'), "", old, true, moved, report, error) &&
                           DecodeGameSnapshot(EncodeGameSnapshot(moved), roundtrip, error);
     const auto label = std::string("scriptSlot to ") + std::to_string(destination);
     check(migrated, (label + " migrates and round-trips the snapshot").c_str());
     if (!migrated) continue;
     SaveArchive state(roundtrip.participants.at("scripts").data);
     uint32_t count = 0;
     uint64_t id = 0, slot = 0;
     std::string json;
     state(count);
     state(id, slot, json);
     state.Finish();
     check(count == 1 && id == 10 && slot == destination && J::parse(json).at("coins") == 7,
           (label + " preserves per-instance state under the new key").c_str());
     Scene scene;
     SaveArchive entities(roundtrip.participants.at("entities").data);
     std::string text;
     entities(text);
     const auto *object = LoadSceneFromString(text, scene, error) ? scene.Find(10) : nullptr;
     check(object && object->scripts.size() == 1 && object->scripts.front().id == destination,
           (label + " loads the same binding through the scene reader").c_str());
 }
 auto badSlot=slotPolicy;badSlot["steps"][0]["operations"][0]["to"]=1;GameSnapshot untouched;untouched.project="sentinel";check(!EvolveSave(badSlot.dump(),h('b'),"",old,true,untouched,report,error)&&untouched.project=="sentinel","invalid script slot remap fails atomically");
 for (const auto &field : {"entity", "from", "to"}) {
     for (const auto &invalid : {J(true), J(-2), J(std::string(field) == "entity" ? 10.5 : std::string(field) == "from" ? 1.5 : 2.5),
                                J(0), J(maxSceneId + 1), J(std::numeric_limits<uint64_t>::max())}) {
         auto unsafe = slotPolicy;
         unsafe["steps"][0]["operations"][0][field] = invalid;
         GameSnapshot rejected;
         rejected.project = "unchanged";
         const auto description = std::string("refuse scriptSlot ") + field + "=" + invalid.dump() + " without coercion";
         check(!EvolveSave(unsafe.dump(), h('b'), "", old, true, rejected, report, error) &&
                   rejected.project == "unchanged" && EncodeGameSnapshot(old) == original, description.c_str());
     }
 }
 check(output.participants.at("entities").data.find("opaque native entity tail")!=std::string::npos,"scene migration retains complete native entity tail");
 check(output.participants.at("native-unknown").data==old.participants.at("native-unknown").data&&output.participants.at("native-unknown").version==77,"unknown native state retained byte-exact for normal loader to accept or reject");
 GameSnapshot decoded;check(DecodeGameSnapshot(EncodeGameSnapshot(output),decoded,error)&&decoded.contentVersion==2&&decoded.compatibility=="lab","version4 roundtrip");auto encoded=EncodeGameSnapshot(output);auto at=encoded.find("lab");encoded[at]='x';check(!DecodeGameSnapshot(encoded,decoded,error),"identity header corruption rejected");check(DecodeGameSnapshot(original,decoded,error)&&decoded.contentVersion==0,"legacy container read unchanged");
 check(EvolveSave(p.dump(),h('b'),"",output,false,decoded,report,error)&&report=="exact","current version reload needs no migration");
 auto selector=p;selector["steps"][1]["operations"][2]={{"kind","prefab"},{"asset",std::string(32,'a')},{"patch",J::array({{{"op","replace"},{"path","/name"},{"value","Updated prefab instance"}}})}};check(EvolveSave(selector.dump(),h('b'),"",old,true,decoded,report,error),"prefab instances selected by asset identity");if(!error.empty())std::printf("SELECTOR %s\n",error.c_str());
 selector["steps"][1]["operations"][2]={{"kind","entity"},{"entity",10},{"patch",J::array({{{"op","replace"},{"path","/fields/render.color"},{"value",J::array({.2,.3,.4})}}})}};check(EvolveSave(selector.dump(),h('b'),"",old,true,decoded,report,error),"stable entity selector evolves allowed component appearance");if(!error.empty())std::printf("SELECTOR %s\n",error.c_str());
 auto multiple=old;Scene secondScene=scene;auto second=object;second.id=11;second.prefabRoot=second.prefabSource=0;second.prefabAsset.clear();second.prefabIds.clear();secondScene.Objects().push_back(second);SaveSceneToString(secondScene,text);SaveArchive multipleEntities;multipleEntities(text);multiple.participants["entities"].data=multipleEntities.bytes;SaveArchive multipleScripts;n=2;multipleScripts(n);for(uint64_t id:{10u,11u}){uint64_t k=1;auto json=J({{"coins",id==10?7:9}}).dump();multipleScripts(id,k,json);}multiple.participants["scripts"].data=multipleScripts.bytes;
 for (int kind=0; kind<4; ++kind) {
     auto invalid = selector;
     auto &steps = invalid["steps"];
     if (kind == 0) steps[0]["operations"][0]["slot"] = 1.5;
     if (kind == 1) steps[0]["operations"][0]["entity"] = 10.5;
     if (kind == 2) steps[1]["operations"][2]["entity"] = 10.5;
     if (kind == 3) steps[1]["operations"][2] = {{"kind","prefab"},{"asset",""},{"patch",J::array()}};
     GameSnapshot rejected;
     rejected.project="sentinel";
     check(!EvolveSave(invalid.dump(),h('b'),"",kind==3 ? multiple : old,true,rejected,report,error)
           && rejected.project=="sentinel","invalid migration selector cannot address unrelated state");
 }
 auto assetPolicy=p;assetPolicy["steps"][0]["operations"][0]={{"kind","script"},{"asset",std::string(32,'b')},{"slot",1},{"patch",J::array({{{"op","move"},{"from","/coins"},{"path","/credits"}}})}};check(EvolveSave(assetPolicy.dump(),h('b'),"",multiple,true,decoded,report,error),"asset-selected runtime script instances migrate together");
 {SaveArchive a(decoded.participants.at("scripts").data);a(n);bool independent=n==2;for(unsigned i=0;i<n;++i){uint64_t id=0,k=0;std::string json;a(id,k,json);independent&=J::parse(json).at("credits")==int(id==10?7:9);}a.Finish();check(independent,"per-instance progress remains independent under a shared migration");}
 auto broad=old;Scene broadScene=scene;for(uint64_t id=11;id<301;++id){auto extra=object;extra.id=id;extra.name="Ordinary repeated prop";extra.prefabRoot=extra.prefabSource=0;extra.prefabAsset.clear();extra.prefabIds.clear();extra.scripts.clear();broadScene.Objects().push_back(extra);}SaveSceneToString(broadScene,text);SaveArchive broadEntities;broadEntities(text);broad.participants["entities"].data=broadEntities.bytes;
 std::printf("SCENE_BOUNDARY legacy_bytes=%zu\n",text.size());
 check(text.size()>65536&&EvolveSave(p.dump(),h('b'),"",broad,true,decoded,report,error),"scene document budget is independent of 64 KiB script JSON budget");
 auto bad=p;bad["steps"][0]["operations"][0]["patch"][0]["value"]=8;output.project="sentinel";check(!EvolveSave(bad.dump(),h('b'),"",old,true,output,report,error)&&output.project=="sentinel","guard failure atomic");
 bad=p;bad["steps"].erase(bad["steps"].begin());check(!EvolveSave(bad.dump(),h('b'),"",old,true,output,report,error),"missing edge rejected");bad=p;bad["sources"][0]["content"]=h('c');check(!EvolveSave(bad.dump(),h('b'),"",old,true,output,report,error),"unapproved content rejected");bad=p;bad["sources"][0]["compatibility"]="another";check(!EvolveSave(bad.dump(),h('b'),"",old,true,output,report,error),"compatibility identity mismatch rejected");
 bad=p;bad["steps"][1]["operations"][2]["patch"][0]["path"]="/data/objects/0/fields/position/0";bad["steps"][1]["operations"][2]["patch"][0]["value"]=100;check(!EvolveSave(bad.dump(),h('b'),"",old,true,output,report,error),"physical continuation cannot be retuned through scene patch");
 bad=p;bad["steps"][0]["operations"][0]["kind"]="dropEverything";check(!EvolveSave(bad.dump(),h('b'),"",old,true,output,report,error),"unknown operation fails closed");bad=p;bad["ignored"]=true;check(!ValidateSaveEvolution(bad.dump(),error),"unknown policy field rejected");bad=p;bad["steps"][0]["to"]=2;check(!ValidateSaveEvolution(bad.dump(),error),"nonconsecutive or branching edge rejected");
 auto modded=old;modded.modContext=J({{"format",1},{"signature","old"},{"contractSha256",h('1')},{"active",J::array({{{"id","pack"},{"version","1.0.0"},{"sha256",h('2')}}})}}).dump();check(!EvolveSave(p.dump(),h('b'),"",modded,true,output,report,error)&&error.find("pack")!=std::string::npos,"missing mod diagnosis includes saved dependency identity");
 auto newMods=J::parse(modded.modContext);newMods["active"][0]["version"]="2.0.0";check(!EvolveSave(p.dump(),h('b'),newMods.dump(),modded,true,output,report,error),"changed mod version not silently substituted");bad=p;bad["modTransitions"]=J::array({{{"from",J::parse(modded.modContext)},{"to",newMods}}});check(EvolveSave(bad.dump(),h('b'),newMods.dump(),modded,true,output,report,error),"exact author-approved mod transition allowed");newMods["active"][0]["sha256"]=h('9');check(!EvolveSave(bad.dump(),h('b'),newMods.dump(),modded,true,output,report,error),"same version different package bytes rejected");
 ProjectSettings settings;settings.saveEvolution=p.dump();ProjectSettings loaded;check(Project::ParseFromString(Project::SerializeToString(settings),loaded,error)&&loaded.saveEvolution==p.dump(),"project policy legacy serialization");std::string named;check(LegacyToNamed(Project::SerializeToString(settings),"project",named,error)&&Project::ParseFromString(named,loaded,error)&&loaded.saveEvolution==p.dump(),"project policy named serialization");
 std::filesystem::create_directories(argv[1]);SaveStorage storage(argv[1]);check(storage.Write("original",old,error),"original fixture stored");std::ifstream f(std::filesystem::path(argv[1])/"original.save",std::ios::binary);std::string bytes((std::istreambuf_iterator<char>(f)),{});check(bytes==original,"source fixture bytes exact");check(EvolveSave(p.dump(),h('b'),"",old,true,output,report,error)&&storage.Write("upgraded",output,error),"migration publishes separate destination");std::ifstream f2(std::filesystem::path(argv[1])/"original.save",std::ios::binary);std::string after((std::istreambuf_iterator<char>(f2)),{});check(after==bytes,"source save never rewritten");
 check(!storage.Write("original",output,error,true),"new-slot publication refuses existing destination under storage lock");
 SaveArchive envelope(original);std::string magic,header,payload;envelope(magic,header,payload);header[0]=1;SaveArchive legacy;legacy(magic,header,payload);{std::ofstream raw(std::filesystem::path(argv[1])/"legacy.save",std::ios::binary);raw<<legacy.bytes;}
 check(storage.Write("legacy",output,error),"normal overwrite retains legacy previous generation");std::ifstream previous(std::filesystem::path(argv[1])/"legacy.previous",std::ios::binary);std::string preserved((std::istreambuf_iterator<char>(previous)),{});check(preserved==legacy.bytes,"previous generation keeps exact original container bytes");check(storage.ReadPrevious("legacy",decoded,error)&&decoded.contentVersion==0,"explicit previous-good read independent of current generation");
 header[0]=99;SaveArchive future;future(magic,header,payload);{std::ofstream raw(std::filesystem::path(argv[1])/"future.save",std::ios::binary);raw<<future.bytes;}
 check(!storage.Write("future",output,error)&&error.find("newer save")!=std::string::npos,"newer container cannot be overwritten by an older writer");std::ifstream newer(std::filesystem::path(argv[1])/"future.save",std::ios::binary);std::string futureBytes((std::istreambuf_iterator<char>(newer)),{});check(futureBytes==future.bytes,"unsupported future bytes preserved exactly");
 auto v2=old;v2.participants["entities"].version=2;
 check(EvolveSave(p.dump(),h('b'),"",v2,true,output,report,error),"entity participant v2 supports the existing authorized migration workflow");
 check(output.participants.at("entities").version==2&&output.participants.at("entities").data.find("opaque native entity tail")!=std::string::npos,"migration preserves v2 native physical tail and version exactly");
 auto futureEntities=old;futureEntities.participants["entities"].version=99;
 check(!EvolveSave(p.dump(),h('b'),"",futureEntities,true,output,report,error),"unknown entity participant version still fails closed");
#if defined(__linux__) && !defined(__ANDROID__)
 CheckProgressModes(argv[1]);
 CheckLiveSlot(argv[1], false);
 CheckLiveSlot(argv[1], true);
 CheckRestoredLimbExit(argv[1]);
#endif
 std::printf("Migration ms=%.6f bytes=%zu checks=%d failures=%d\n",elapsed,original.size(),checks,failures);return failures?1:0;
}
