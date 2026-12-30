#include "PhysicsWorld.h"
#include "DynamicBody.h"
#include "JobSystem.h"
#include "PhysicsTestEnvironment.h"
#include "PerformanceProfiler.h"
#include "SaveArchive.h"
#include "WorldPersistence.h"
#include "RuntimeWorld.h"
#include <cstdio>
#include <cstring>
#include <cmath>
#include <functional>
#include <limits>
#include <string>

namespace {
int checks=0, failures=0;
constexpr float dt=1.f/60;
void Check(bool value,const char* name){++checks;if(!value){++failures;std::printf("FAIL %s\n",name);}}
bool Throws(const std::function<void()>& fn){try{fn();return false;}catch(const std::exception&){return true;}}
bool Near(glm::vec3 a,glm::vec3 b,float tolerance=3e-6f){return glm::length(a-b)<tolerance;}
void Word(std::string& bytes,size_t offset,uint32_t value){for(int i=0;i<4;++i)bytes.at(offset+i)=char(value>>(8*i));}
void CopyMotion(PhysicsWorld& from,BodyHandle a,PhysicsWorld& to,BodyHandle b){
 auto pose=from.GetTransform(a);to.ResetBody(b,pose.position,pose.rotation);
 to.SetLinearVelocity(b,from.GetLinearVelocity(a));to.SetAngularVelocity(b,from.GetAngularVelocity(a));
}
struct Articulation {
 PhysicsWorld world;BodyHandle a,b;JointHandle joint;
 Articulation(){world.Init();a=world.CreateShape(Shape::Box({.2f,.3f,.2f}),{{-.5f,2,0},glm::quat(1,0,0,0)},true,2,.8f,0);
  b=world.CreateShape(Shape::Box({.2f,.3f,.2f}),{{.5f,2,0},glm::quat(1,0,0,0)},true,3,.8f,0);
  JointSettings s;s.type=JointType::Ball;s.bodyA=a;s.bodyB=b;s.anchorA={.5f,0,0};s.anchorB={-.5f,0,0};joint=world.CreateJoint(s);
  JointAngularDrive drive;drive.enabled=true;drive.target=glm::angleAxis(.35f,glm::vec3(0,0,1));drive.stiffness=80;drive.damping=8;drive.maxTorque=20;
  Check(world.SetJointAngularDrive(joint,drive),"generic angular drive accepted");world.SetAngularVelocity(a,{.3f,0,.5f});
 }
 void MatchMotion(const Articulation& source){auto& from=const_cast<PhysicsWorld&>(source.world);CopyMotion(from,source.a,world,a);CopyMotion(from,source.b,world,b);}
 std::string Save(){SaveArchive archive;world.PersistJointContinuation(archive,joint);return archive.bytes;}
 void Restore(const std::string& bytes){SaveArchive archive(bytes);world.PersistJointContinuation(archive,joint);archive.Finish();}
};
void JointContinuation(){
 Articulation source;for(int i=0;i<5;++i)source.world.Step(dt);auto saved=source.Save();
 Articulation restored;restored.MatchMotion(source);auto pose=restored.world.GetTransform(restored.a);auto velocity=restored.world.GetLinearVelocity(restored.a);
 restored.Restore(saved);JointState a,b;source.world.GetJoint(source.joint,a);restored.world.GetJoint(restored.joint,b);
 Check(a.angularDrive.enabled==b.angularDrive.enabled&&a.angularDrive.target==b.angularDrive.target&&a.angularDrive.relativeAngularVelocity==b.angularDrive.relativeAngularVelocity&&a.angularDrive.stiffness==b.angularDrive.stiffness&&a.angularDrive.damping==b.angularDrive.damping&&a.angularDrive.maxTorque==b.angularDrive.maxTorque&&a.angularDrive.impulses==b.angularDrive.impulses,"actual latched command and drive history restore exactly");
 Check(restored.world.GetTransform(restored.a).position==pose.position&&restored.world.GetTransform(restored.a).rotation==pose.rotation&&restored.world.GetLinearVelocity(restored.a)==velocity,"continuation restore does not change physical pose or velocity");
 source.world.Step(dt);restored.world.Step(dt);
 Check(Near(source.world.GetTransform(source.a).position,restored.world.GetTransform(restored.a).position)&&Near(source.world.GetLinearVelocity(source.a),restored.world.GetLinearVelocity(restored.a))&&Near(source.world.GetAngularVelocity(source.a),restored.world.GetAngularVelocity(restored.a))&&Near(source.world.GetAngularVelocity(source.b),restored.world.GetAngularVelocity(restored.b)),"same fixed-step joint continuation closes physical state");
 Articulation wrong;wrong.MatchMotion(source);
 Check(Throws([&]{wrong.Restore(saved);}),"different captured physical boundary rejects joint continuation");
 Articulation truncated;truncated.MatchMotion(restored);auto current=restored.Save();
 Check(Throws([&]{truncated.Restore(current.substr(0,current.size()-1));}),"truncated joint record rejects before use");
 auto nonfinite=current;Word(nonfinite,nonfinite.size()-4,0x7fc00000);Check(Throws([&]{truncated.Restore(nonfinite);}),"nonfinite numerical history rejects");
 auto newer=current;Word(newer,0,99);Check(Throws([&]{truncated.Restore(newer);}),"unsupported newer solver identity rejects");
 // Version 1 (MK1) has no warm interval: its impulses were per whole step.
 {SaveArchive layout(current);uint32_t version=0;std::string context;float interval=0;layout(version,context,interval);const auto at=layout.position;
  auto legacy=current.substr(0,at)+current.substr(at+4);Word(legacy,0,1);auto perStep=current;uint32_t bits=0;std::memcpy(&bits,&interval,4);Word(perStep,at,bits);
  Articulation old,stated;old.MatchMotion(restored);stated.MatchMotion(restored);old.Restore(legacy);stated.Restore(perStep);old.world.Step(dt);stated.world.Step(dt);
  Check(version==2&&old.world.GetAngularVelocity(old.a)==stated.world.GetAngularVelocity(stated.a)&&old.world.GetLinearVelocity(old.b)==stated.world.GetLinearVelocity(stated.b),"version 1 joint history restores as per-step impulses");}
 auto nonunit=current;SaveArchive scan(current);uint32_t version=0;std::string context;float interval=0,warmInterval=0;scan(version,context,interval);if(version>=2)scan(warmInterval);for(int i=0;i<12;++i){float impulse=0;scan(impulse);}bool enabled=false;scan(enabled);Word(nonunit,scan.position,0x40000000);
 Check(Throws([&]{truncated.Restore(nonunit);}),"unnormalized saved latched quaternion cannot bypass command validation");
 Articulation stale;stale.world.DestroyBody(stale.a);Check(Throws([&]{stale.Restore(current);}),"destroyed joint/body handles cannot accept saved continuation");
 // A changed timestep must discard numerical guesses, without discarding the
 // authored actuator command. It must match an otherwise identical cold solve.
 Articulation changed,cold;changed.MatchMotion(restored);cold.MatchMotion(restored);changed.Restore(current);
 JointState command;restored.world.GetJoint(restored.joint,command);cold.world.SetJointAngularDrive(cold.joint,command.angularDrive);
 changed.world.Step(dt*.5f);cold.world.Step(dt*.5f);
 Check(Near(changed.world.GetLinearVelocity(changed.a),cold.world.GetLinearVelocity(cold.a))&&Near(changed.world.GetAngularVelocity(changed.a),cold.world.GetAngularVelocity(cold.a)),"changed cadence discards restored guesses without rescaling them");
 changed.world.GetJoint(changed.joint,command);Check(command.angularDrive.enabled,"cadence change retains valid actuator intent");
 for(int mutation=0;mutation<4;++mutation){Articulation guard;guard.MatchMotion(restored);guard.Restore(current);
  if(mutation==0){auto p=guard.world.GetTransform(guard.a);guard.world.ResetBody(guard.a,p.position,p.rotation);}
  if(mutation==1)guard.world.SetBodyEnabled(guard.a,false);
  if(mutation==2)guard.world.SetMassDistribution(guard.a,2.5f,glm::mat3(.2f));
  if(mutation==3){JointState state;guard.world.GetJoint(guard.joint,state);state.settings.lower-=.1f;guard.world.SetJoint(guard.joint,state.settings);}
  JointState state;guard.world.GetJoint(guard.joint,state);Check(state.angularDrive.impulses==glm::vec3(0)&&state.angularDrive.enabled,"changed reconstructed context invalidates guesses while retaining actuator intent");
 }
}
// Numeric context equality must distinguish real changes from IEEE zero signs.
// Mutate the serialized fixture, never the restored physical state or tolerances.
void SignedZeroContinuation() {
    Articulation source;
    for (int i = 0; i < 5; ++i) source.world.Step(dt);
    const auto saved = source.Save();
    SaveArchive record(saved);
    uint32_t version = 0;
    std::string context;
    record(version, context);
    const auto historyOffset = record.position;
    SaveArchive fields(context);
    JointSettings settings;
    fields(settings.type, settings.anchorA, settings.anchorB, settings.frameA, settings.frameB,
           settings.enabled, settings.limits, settings.motor, settings.spring, settings.lower,
           settings.upper, settings.speed, settings.maxForce, settings.rest, settings.stiffness,
           settings.damping, settings.rotationalResistance);
    const auto bodiesOffset = fields.position;
    std::string first, second;
    fields(first, second);
    fields.Finish();
    SaveArchive body(first);
    glm::vec3 position, linear, angular;
    glm::quat rotation;
    float inverseMass = 0;
    glm::mat3 inertia;
    body(position, rotation, linear, angular, inverseMass);
    const auto inertiaOffset = body.position;
    body(inertia);
    unsigned flipped = 0;
    for (int column = 0; column < 3; ++column)
        for (int row = 0; row < 3; ++row)
            if (inertia[column][row] == 0) {
                Word(first, inertiaOffset + (column * 3 + row) * 4,
                     std::signbit(inertia[column][row]) ? 0 : 0x80000000u);
                ++flipped;
            }
    SaveArchive bodies;
    bodies(first, second);
    auto signedContext = context.substr(0, bodiesOffset) + bodies.bytes;
    SaveArchive header;
    header(version, signedContext);
    const auto changed = header.bytes + saved.substr(historyOffset);
    Check(flipped >= 6 && changed != saved, "fixture genuinely changes inertia zero signs");
    Articulation restored;
    restored.MatchMotion(source);
    const auto pose = restored.world.GetTransform(restored.a);
    const auto velocity = restored.world.GetLinearVelocity(restored.a);
    Check(!Throws([&] { restored.Restore(changed); }),
          "signed-zero inertia continuation accepts numerically identical state");
    Check(restored.world.GetTransform(restored.a).position == pose.position &&
              restored.world.GetTransform(restored.a).rotation == pose.rotation &&
              restored.world.GetLinearVelocity(restored.a) == velocity,
          "signed-zero comparison performs no physical repair");
    source.world.Step(dt);
    restored.world.Step(dt);
    Check(source.world.GetTransform(source.a).position == restored.world.GetTransform(restored.a).position &&
              source.world.GetAngularVelocity(source.b) == restored.world.GetAngularVelocity(restored.b),
          "signed-zero history continues to the exact uninterrupted endpoint");
    // Force the typed fallback, then independently alter one real field. Even a
    // one-ULP difference must remain a rejection: there is no fuzzy comparison.
    for (int mutation = 0; mutation < 5; ++mutation) {
        auto altered = signedContext;
        if (mutation == 0) {
            // First body's position X, after the joint prefix and string length.
            Word(altered, bodiesOffset + 4, 0x3f800000u);
        } else if (mutation == 1) {
            const auto next = std::nextafter(inertia[0][0], std::numeric_limits<float>::infinity());
            uint32_t bits;
            std::memcpy(&bits, &next, 4);
            Word(altered, bodiesOffset + 4 + inertiaOffset, bits);
        } else if (mutation == 2) {
            // Joint type: valid enum, different mechanical constraint.
            Word(altered, 0, uint32_t(JointType::Fixed));
        } else if (mutation == 3) {
            // Linear velocity X follows position and orientation in body context.
            Word(altered, bodiesOffset + 4 + 12 + 16, 0x3f800000u);
        } else {
            altered.push_back('x');
        }
        SaveArchive badHeader;
        badHeader(version, altered);
        const auto bad = badHeader.bytes + saved.substr(historyOffset);
        Articulation rejected;
        // Match the original capture, not the subsequently advanced source.
        rejected.world.ResetBody(rejected.a, pose.position, pose.rotation);
        // Restore all original motion using the context bytes directly.
        SaveArchive originalFirst(context.substr(bodiesOffset));
        std::string aBytes, bBytes;
        originalFirst(aBytes, bBytes);
        auto apply = [&](const std::string &bytes, BodyHandle handle) {
            SaveArchive physical(bytes);
            glm::vec3 p, v, w;
            glm::quat q;
            physical(p, q, v, w);
            rejected.world.ResetBody(handle, p, q);
            rejected.world.SetLinearVelocity(handle, v);
            rejected.world.SetAngularVelocity(handle, w);
        };
        apply(aBytes, rejected.a);
        apply(bBytes, rejected.b);
        Check(Throws([&] { rejected.Restore(bad); }),
              "typed zero fallback still rejects changed physical fields or trailing context");
    }
}
struct Contacts {
 PhysicsWorld world;BodyHandle floor,body;
 explicit Contacts(bool reverse=false){world.Init();auto createFloor=[&]{floor=world.CreateShape(Shape::Box({3,.5f,3}),{{0,-.5f,0},glm::quat(1,0,0,0)},false,0,.8f,0);};
  auto createBody=[&]{body=world.CreateShape(Shape::Box({.5f,.5f,.5f}),{{0,.5f,0},glm::quat(1,0,0,0)},true,4,.8f,0);};
  if(reverse){createBody();createFloor();}else{createFloor();createBody();}
 }
 uint64_t Id(BodyHandle h)const{return h.id==floor.id?1:h.id==body.id?2:0;}
 BodyHandle Resolve(uint64_t id)const{return id==1?floor:id==2?body:BodyHandle{};}
 std::string Save(){SaveArchive a;world.PersistCompletedContactObservations(a,[&](BodyHandle h){return Id(h);},[&](uint64_t id){return Resolve(id);});return a.bytes;}
 void Restore(const std::string& bytes){SaveArchive a(bytes);world.PersistCompletedContactObservations(a,[&](BodyHandle h){return Id(h);},[&](uint64_t id){return Resolve(id);});a.Finish();}
 void Match(Contacts& source){CopyMotion(source.world,source.floor,world,floor);CopyMotion(source.world,source.body,world,body);}
 bool History(SaveArchive& a,const std::function<bool(BodyHandle)>& include={}){
  return world.PersistContactHistory(a,[&](BodyHandle h){return Id(h);},
                                    [&](uint64_t id){return Resolve(id);},include);
 }
};
void ContactHistory() {
    Contacts source;
    SaveArchive empty;
    Check(!source.History(empty) && empty.bytes.empty(), "no contact extension at boot");
    source.world.SetLinearVelocity(source.body, {1, 0, .3f});
    for (int i = 0; i < 4; ++i) {
        source.world.ApplyLinearAcceleration(source.body, {0, -9.81f, 0}, dt);
        source.world.Step(dt);
    }
    SaveArchive excluded, saved;
    Check(!source.History(excluded, [&](BodyHandle h) {return h.id != source.body.id;}) &&
              excluded.bytes.empty(), "no solver seeds from an excluded pair");
    Check(source.History(saved), "moving frictional contacts carry warm history");
    if (saved.bytes.empty()) return;
    Contacts same, reverse(true), checkpoint;
    checkpoint.Match(source);
    same.Match(source);
    reverse.Match(source);
    SaveArchive a(saved.bytes), b(saved.bytes), again;
    Check(same.History(a) && same.History(again) && again.bytes == saved.bytes,
          "fresh handles preserve every serialized warm row and point order");
    Check(reverse.History(b) && !reverse.world.HasRestoredCompletedContactObservations(dt),
          "reversed slots remap history without publishing synthetic impact samples");
    for (int i = 0; i < 10; ++i) {
        for (auto *fixture : {&source, &same, &reverse}) {
            fixture->world.ApplyLinearAcceleration(fixture->body, {0, -9.81f, 0}, dt);
            fixture->world.Step(dt);
        }
        Check(source.world.GetTransform(source.body).position == same.world.GetTransform(same.body).position &&
                  source.world.GetLinearVelocity(source.body) == same.world.GetLinearVelocity(same.body) &&
                  source.world.GetAngularVelocity(source.body) == same.world.GetAngularVelocity(same.body),
              "a warm restore follows the uninterrupted solve exactly");
    }
    Check(Near(source.world.GetTransform(source.body).position,
               reverse.world.GetTransform(reverse.body).position, .001f),
          "changing the pair orientation preserves the direction of friction");
    for (int mutation = 0; mutation < 9; ++mutation) {
        auto bytes = saved.bytes;
        if (mutation == 0) Word(bytes, 0, 0);            // zero interval
        if (mutation == 1) Word(bytes, 4, 65537);        // excessive count
        if (mutation == 2) Word(bytes, 8, 3);            // missing body
        if (mutation == 3) Word(bytes, 16, 1);           // self pair
        if (mutation == 4) Word(bytes, 24, 0xffffffff);  // negative primitive
        if (mutation == 5) Word(bytes, 68, 0xbf800000);  // negative normal load
        if (mutation == 6) Word(bytes, 72, 0x7fc00000);  // nonfinite friction
        if (mutation == 7) bytes.pop_back();
        if (mutation == 8) bytes.push_back(0);
        SaveArchive bad(bytes), check;
        Contacts fresh;
        fresh.Match(checkpoint);
        Check(Throws([&] {fresh.History(bad);}) && !fresh.History(check),
              "invalid history rejected before installing any solver seeds");
    }
    Contacts wrong;
    SaveArchive moved(saved.bytes);
    Check(Throws([&] {wrong.History(moved);}), "matching IDs cannot warm a changed physical context");
}

void CompletedPublication(){
 Contacts boot,unpublished;auto beforeStep=boot.Save();unpublished.Restore(beforeStep);
 Check(!unpublished.world.HasRestoredCompletedContactObservations(dt),"unpublished boot state is not a completed-empty observation");
 // The existing contact regression uses this same ordinary four-step resting
 // box setup. Merely touching a sphere with no continuing load need not publish
 // a positive support impulse; an archived observation must be real.
 for(int i=0;i<4;++i){boot.world.ApplyLinearAcceleration(boot.body,{0,-9.81f,0},dt);boot.world.Step(dt);}
 std::vector<PhysicsWorld::BodyContactSample> original;Check(boot.world.ReadBodyContactSample(boot.body,original)&&!original.empty()&&original.front().normalImpulse>0,"source exposes actual solved contact load");
 auto saved=boot.Save();Contacts restored(true);restored.Match(boot);auto velocity=restored.world.GetLinearVelocity(restored.body);restored.Restore(saved);
 Check(restored.world.HasRestoredCompletedContactObservations(dt)&&!restored.world.HasRestoredCompletedContactObservations(dt*.5f),"restored publication is usable only at its genuine completed cadence");
 std::vector<PhysicsWorld::BodyContactSample> actual;Check(restored.world.ReadBodyContactSample(restored.body,actual)&&actual.size()==original.size(),"restored samples survive canonical body-order reversal");
 bool matches=actual.size()==original.size();for(size_t i=0;i<actual.size()&&i<original.size();++i)matches&=actual[i].other.id==restored.floor.id&&actual[i].other.id!=boot.floor.id&&Near(actual[i].point,original[i].point)&&Near(actual[i].normal,original[i].normal)&&Near(actual[i].supportVelocity,original[i].supportVelocity)&&actual[i].normalImpulse==original[i].normalImpulse&&actual[i].separation==original[i].separation;
 Check(matches,"readonly observation preserves real point normal load separation and support velocity with new safe handles");
 Check(restored.world.GetLinearVelocity(restored.body)==velocity&&restored.world.LastStepTouchEvents().empty()&&restored.world.LastStepContacts().empty(),"observation restore neither replays impulses nor synthesizes callbacks/solver contacts");
 SaveArchive incomplete;boot.world.PersistCompletedContactObservations(incomplete,[&](BodyHandle h){return boot.Id(h);},[&](uint64_t id){return boot.Resolve(id);},[&](BodyHandle h){return h.id!=boot.floor.id;});Contacts omitted;omitted.Match(boot);omitted.Restore(incomplete.bytes);
 Check(!omitted.world.HasRestoredCompletedContactObservations(dt),"excluded readable contact cannot masquerade as a complete empty publication");
 Contacts bad;bad.Match(boot);bad.world.ResetBody(bad.body,{0,3,0},glm::quat(1,0,0,0));Check(Throws([&]{bad.Restore(saved);}),"observation from a different physical boundary rejects");
 Contacts truncated;truncated.Match(boot);Check(Throws([&]{truncated.Restore(saved.substr(0,saved.size()-1));}),"truncated observation record rejects");
 auto newer=saved;Word(newer,0,99);Check(Throws([&]{truncated.Restore(newer);}),"newer observation format rejects");
 SaveArchive scan(saved);uint32_t version=0,count=0;bool ready=false;uint64_t epoch=0;float interval=0;scan(version,ready,epoch,interval);auto countOffset=scan.position;scan(count);auto excessive=saved;Word(excessive,countOffset,65537);Check(Throws([&]{truncated.Restore(excessive);}),"observation row count is bounded before allocation");
 uint64_t first=0,second=0;int partA=0,partB=0;glm::dvec3 anchorA{0},anchorB{0};scan(first,second,partA,partB,anchorA,anchorB);auto nonfinite=saved;Word(nonfinite,scan.position,0x7fc00000);Check(Throws([&]{truncated.Restore(nonfinite);}),"nonfinite contact normal rejects");
 restored.world.Step(dt);Check(!restored.world.HasRestoredCompletedContactObservations(dt),"restored-only publication token expires at ordinary next Step");
 // Completed-empty and unpublished are different even though both expose zero
 // contacts. No geometry-derived substitute or synthetic support is acceptable.
 PhysicsWorld emptySource,emptyRestored;emptySource.Init();emptyRestored.Init();emptySource.Step(dt);SaveArchive a;emptySource.PersistCompletedContactObservations(a,[](BodyHandle){return uint64_t(0);},[](uint64_t){return BodyHandle{};});SaveArchive read(a.bytes);emptyRestored.PersistCompletedContactObservations(read,[](BodyHandle){return uint64_t(0);},[](uint64_t){return BodyHandle{};});read.Finish();
 Check(emptyRestored.HasRestoredCompletedContactObservations(dt),"genuine completed-empty epoch survives restoration");
 // Pair suppression after a solve invalidates the old contact for consumers;
 // capturing must use that same filtering, rather than make a valid save fail.
 boot.world.SetPairCollisionEnabled(boot.floor,boot.body,false);auto suppressed=boot.Save();Contacts filtered;filtered.Match(boot);filtered.world.SetPairCollisionEnabled(filtered.floor,filtered.body,false);filtered.Restore(suppressed);actual.clear();
 Check(filtered.world.ReadBodyContactSample(filtered.body,actual)&&actual.empty(),"captured observations respect changed bilateral pair filtering");
}
void PhasedContactPublication() {
    PhysicsWorld world;
    world.Init();
    const auto floor = world.CreateStaticBox({0, -.5f, 0}, {8, .5f, 3}, .5f, 0);
    const BodyHandle bodies[] = {
        world.CreateDynamicSphere({-3, .25f, 0}, .25f, 1, .5f, 0),
        world.CreateDynamicSphere({0, .25f, 0}, .25f, 2, .5f, 0),
        world.CreateDynamicSphere({3, .25f, 0}, .25f, 4, .5f, 0),
    };
    // The new lower key has to be merged before the two already observed
    // pairs. All three must still match their own row in the last interval.
    world.SetPairCollisionEnabled(floor, bodies[0], false);
    float intervalLoad[3][3]{};
    std::vector<PhysicsWorld::BodyContactSample> rows;
    world.StepCoupled(dt, 3, [&](float h, unsigned interval) {
        if (interval == 1) {
            world.ResetBody(bodies[0], {-3, .25f, 0}, {1, 0, 0, 0});
            world.SetPairCollisionEnabled(floor, bodies[0], true);
        }
        for (const auto body : bodies)
            world.ApplyLinearAcceleration(body, {0, -9.81f, 0}, h);
    }, [&](float, unsigned interval) {
        for (unsigned i = 0; i < 3; ++i) {
            const bool active = i != 0 || interval != 0;
            Check(world.ReadBodyContactSample(bodies[i], rows) &&
                      rows.size() == (active ? 1u : 0u),
                  "phased fixture exposes the expected interval contact rows");
            if (rows.size() == 1)
                intervalLoad[i][interval] = rows.front().normalImpulse;
        }
    });
    for (unsigned i = 0; i < 3; ++i) {
        const float expected = intervalLoad[i][0] + intervalLoad[i][1] + intervalLoad[i][2];
        Check(expected > 0 && world.ReadBodyContactSample(bodies[i], rows) &&
                  rows.size() == 1 && rows.front().other.id == floor.id &&
                  rows.front().normalImpulse == expected,
              "phased publication finds each ordered key and accumulates its own loads once");
    }
}
void IndependentQueryPublication(){
 Contacts source;
 for(int i=0;i<4;++i){source.world.ApplyLinearAcceleration(source.body,{0,-9.81f,0},dt);source.world.Step(dt);}
 const auto saved=source.Save();
 std::vector<PhysicsWorld::BodyContactSample> original;
 Check(source.world.ReadBodyContactSample(source.body,original)&&!original.empty(),"query isolation starts from actual positive physical contact");
 for(int mutation=0;mutation<5;++mutation){
  Contacts restored;restored.Match(source);
  auto proxy=restored.world.CreateQueryCapsule(.3f,.5f,{{100,3,0},glm::quat(1,0,0,0)});
  restored.Restore(saved);
  if(mutation==0){auto pose=restored.world.GetTransform(proxy);restored.world.ResetBody(proxy,pose.position,pose.rotation);}
  if(mutation==1)restored.world.SetBodyEnabled(proxy,false);
  if(mutation==2)restored.world.SetCollisionFilter(proxy,1,CategoryBit(0));
  if(mutation==3)restored.world.DestroyBody(proxy);
  if(mutation==4)restored.world.SetBodyTags(proxy,CategoryBit(0));
  std::vector<PhysicsWorld::BodyContactSample> actual;
  Check(restored.world.HasRestoredCompletedContactObservations(dt),"independent query-only refresh does not demote physical publication");
  Check(restored.world.ReadBodyContactSample(restored.body,actual)&&!actual.empty()&&actual.size()==original.size()&&actual.front().normalImpulse==original.front().normalImpulse,"query-only mutation preserves real completed load without replay");
 }
 Contacts physical;physical.Match(source);physical.Restore(saved);
 auto pose=physical.world.GetTransform(physical.body);physical.world.ResetBody(physical.body,pose.position+glm::vec3(0,1,0),pose.rotation);
 Check(!physical.world.HasRestoredCompletedContactObservations(dt),"ordinary physical mutation still demotes restored publication");
 Contacts connected;connected.Match(source);
 auto proxy=connected.world.CreateQueryCapsule(.3f,.5f,{{100,3,0},glm::quat(1,0,0,0)});
 JointSettings settings;settings.type=JointType::Ball;settings.bodyA=connected.body;settings.bodyB=proxy;
 auto joint=connected.world.CreateJoint(settings);Check(joint.IsValid(),"query-only endpoint can be explicitly mechanically connected");
 connected.Restore(saved);pose=connected.world.GetTransform(proxy);connected.world.ResetBody(proxy,pose.position,pose.rotation);
 Check(!connected.world.HasRestoredCompletedContactObservations(dt),"mechanically connected query proxy remains a physical invalidation");
}
void WorldContactHistory(bool joint) {
    // Deliberately create the support last in ID order, first in solve order.
    Scene scene;
    auto box = scene.CreateObject("box").id;
    auto extra = scene.CreateObject("unrelated").id;
    auto floor = scene.CreateObject("support").id;
    scene.Find(floor)->body = SceneBodyComponent{};
    scene.Find(floor)->body->halfExtents = {4, .5f, 4};
    scene.Find(floor)->transform.position = {0, -.5f, 0};
    scene.Find(box)->body = SceneBodyComponent{};
    scene.Find(box)->body->motion = SceneBodyMotion::Dynamic;
    scene.Find(box)->body->managed = true;
    scene.Find(box)->transform.position = {0, .5f, 0};
    std::swap(scene.Objects()[0], scene.Objects()[2]);
    if (joint) {
        auto other = scene.CreateObject("suspended").id;
        scene.Find(other)->body = *scene.Find(box)->body;
        scene.Find(other)->transform.position = {0, 5, 0};
        auto pin = scene.CreateObject("pin").id;
        SceneJointComponent definition;
        definition.bodyA = other;
        definition.settings.type = JointType::Ball;
        scene.Find(pin)->joint = definition;
        scene.Find(pin)->transform.position = {0, 5, 0};
    }
    RuntimeWorld source;
    std::string error;
    if (!source.Build(scene, nullptr, error)) throw std::runtime_error(error);
    auto step = [&](RuntimeWorld &world) {
        world.Physics().ApplyLinearAcceleration(world.RuntimeBody(box), {0, -9.81f, 0}, dt);
        world.Physics().Step(dt);
    };
    source.Physics().SetLinearVelocity(source.RuntimeBody(box), {.7f, 0, .25f});
    for (int i = 0; i < 3; ++i) step(source);
    std::map<std::string, SaveChunk> chunks;
    Scene loaded;
    if (!WorldPersistence::Capture(source, chunks, error) ||
        !WorldPersistence::SceneFrom(chunks, loaded, error)) throw std::runtime_error(error);
    Check(loaded.Objects()[0].id == floor && loaded.Objects()[1].id == extra &&
              loaded.Objects()[2].id == box, "only physical entries follow original solve order");
    Check(chunks.at("contacts").version == (joint ? 4u : 3u), "warm extension respects joint publication");
    auto restore = [&](RuntimeWorld &world, const auto &candidate) {
        error.clear();
        return world.Build(loaded, nullptr, error, nullptr, nullptr, true) &&
               WorldPersistence::Prepare(world, error) && WorldPersistence::Restore(world, candidate, error);
    };
    RuntimeWorld restored;
    if (!restore(restored, chunks)) throw std::runtime_error(error);
    auto identity = [&](BodyHandle h) {return source.EntityIdOfBody(h);};
    auto resolve = [&](uint64_t id) {return source.RuntimeBody(id);};
    SaveArchive prior;
    source.Physics().PersistTouches(prior, identity, resolve);
    if (joint) source.Physics().PersistCompletedContactObservations(prior, identity, resolve);
    auto old = chunks;
    old.at("contacts") = {joint ? 2u : 1u, prior.bytes};
    RuntimeWorld legacy;
    Check(restore(legacy, old), "v1/v2 contact records still load without solver history");
    step(legacy);
    const auto &events = legacy.Physics().LastStepTouchEvents();
    Check(events.size() == 1 && events.front().phase == PhysicsWorld::TouchPhase::Stay,
          "old saves keep contact callback phase");
    auto invalid = chunks;
    invalid.at("contacts").data.pop_back();
    RuntimeWorld damaged, mismatched;
    Check(!restore(damaged, invalid), "truncated contact history prevents publication");
    invalid = chunks;
    invalid.at("contacts").version = joint ? 3u : 4u;
    Check(!restore(mismatched, invalid), "wrong joint/contact pair cannot bypass validation");
    for (int i = 0; i < 30; ++i) {
        step(source);
        step(restored);
        const auto from = source.RuntimeBody(box), to = restored.RuntimeBody(box);
        Check(source.Physics().GetTransform(from).position == restored.Physics().GetTransform(to).position &&
                  source.Physics().GetLinearVelocity(from) == restored.Physics().GetLinearVelocity(to) &&
                  source.Physics().GetAngularVelocity(from) == restored.Physics().GetAngularVelocity(to),
              "restored contact solve follows uninterrupted motion");
    }
}

void DeferredArrivalRestore(bool mixed, unsigned lanes, bool capsules=false) {
    judas_physics_test::SavedEnvironment laneMode("JUDAS_MK2_QUERY_LANES", std::to_string(lanes).c_str());
    // Save just before several independent, symmetric three-body collisions.
    // A fresh world must rebuild the frontier, with or without the debugger.
    Scene scene;
    for (int lane=0; lane<12; ++lane) {
        for (int side : {-1,0,1}) {
            auto& box=scene.CreateObject("Parcel");
            box.transform.position={2.45f*side,0,128.f*lane};
            box.body=SceneBodyComponent{};
            box.body->motion=SceneBodyMotion::Dynamic;
            box.body->halfExtents={.22f,.18f,.16f};
            if (capsules && !(lane%2) && side) {
                box.body->shape=SceneShape::Capsule;
                box.body->radius=.22f;
            } else if (mixed && lane%2 && side) {
                box.body->shape=SceneShape::Sphere;
                box.body->radius=.22f;
            }
            box.body->friction=.4f;
            box.body->restitution=1;
            box.body->initialLinearVelocity={-90.f*side,0,0};
        }
    }
    JobSystem jobs(3);
    RuntimeWorld original,restored,observed;
    std::string error;
    if (!original.Build(scene,nullptr,error)) throw std::runtime_error(error);
    const auto step=[](RuntimeWorld& world) {
        world.Physics().Step(dt);
        // Match the game's completed-step publication before capturing the scene.
        SyncDynamicBodiesFromPhysics(world.DynamicBodies(),world.Physics());
    };
    step(original);
    const auto capture=[&](RuntimeWorld& world) {
        std::map<std::string,SaveChunk> chunks;
        if (!WorldPersistence::Capture(world,chunks,error)) throw std::runtime_error(error);
        return chunks;
    };
    const auto saved=capture(original);
    Scene loaded;
    if (!WorldPersistence::SceneFrom(saved,loaded,error)) throw std::runtime_error(error);
    for (auto* world : {&restored,&observed}) {
        if (!world->Build(loaded,nullptr,error,nullptr,nullptr,true) ||
            !WorldPersistence::Prepare(*world,error) || !WorldPersistence::Restore(*world,saved,error))
            throw std::runtime_error(error);
        WorldPersistence::Published(*world);
    }
    observed.Physics().SetDebugObserver([](const auto&){});
    if (mixed) restored.Physics().SetJobSystem(&jobs,4);
    auto& profiler=PerformanceProfiler::Get();
    profiler.Clear();
    profiler.Enable(true);
    for (auto* world : {&original,&restored,&observed}) {
        { ProfileFrame frame("Restored simultaneous contacts"); step(*world); }
        const auto history=profiler.History();
        if (history.empty()) throw std::runtime_error("missing simultaneous contact profile");
        bool reused=false,batched=false;
        for (const auto& c:history.back().counters) {
            if (c.name=="Physics CCD reused starts" && c.value>0) reused=true;
            if (c.name=="Physics CCD largest frozen batch" && c.value>0) batched=true;
        }
        if (mixed)
            Check(batched==(lanes>1 && world==&restored),
                  "mixed searches batch only for the restored world with worker lanes enabled");
        Check(reused==(world!=&observed) && world->Physics().LastStepStats().impactResponsesApplied>0,
              "real simultaneous impacts exercise deferred starts only on ordinary paths");
    }
    profiler.Enable(false);
    const auto expected=capture(original);
    for (auto* world : {&restored,&observed}) {
        const auto actual=capture(*world);
        bool same=expected.size()==actual.size();
        for (const auto& [key,value] : expected) {
            auto it=actual.find(key);
            same &= it!=actual.end() && it->second.version==value.version && it->second.data==value.data;
        }
        Check(same,"restored simultaneous impacts preserve exact published save contents");
    }
}
void WorldParticipant(){
 Scene scene;auto a=scene.CreateObject("first joint body").id;auto b=scene.CreateObject("second joint body").id;
 for(auto id:{a,b}){auto* o=scene.Find(id);o->body=SceneBodyComponent{};o->body->managed=true;o->body->motion=SceneBodyMotion::Dynamic;}
 scene.Find(a)->transform.position={-1,2,0};scene.Find(b)->transform.position={1,2,0};
 auto owner=scene.CreateObject("ordinary authored joint").id;SceneJointComponent definition;definition.bodyA=a;definition.bodyB=b;definition.settings.type=JointType::Ball;definition.settings.anchorA={1,0,0};definition.settings.anchorB={-1,0,0};scene.Find(owner)->joint=definition;
 RuntimeWorld source,restored;std::string error;
 Check(source.Build(scene,nullptr,error),"ordinary private runtime fixture builds");source.Physics().Step(dt);
 std::map<std::string,SaveChunk> chunks;Check(WorldPersistence::Capture(source,chunks,error),"ordinary WorldPersistence captures continuation");
 Check(chunks.at("contacts").version==2&&chunks.size()<=17,"completed publication uses versioned existing participant without growing slot limit");
 Scene loaded;Check(WorldPersistence::SceneFrom(chunks,loaded,error)&&restored.Build(loaded,nullptr,error,nullptr,nullptr,true)&&WorldPersistence::Prepare(restored,error)&&WorldPersistence::Restore(restored,chunks,error),"normal reconstruction restores completed publication at safe outer boundary");
 Check(restored.Physics().HasRestoredCompletedContactObservations(dt),"WorldPersistence publishes actual completed-empty state to next producer phase");
 auto broken=chunks;broken["contacts"].data.pop_back();RuntimeWorld reject;reject.Build(loaded,nullptr,error,nullptr,nullptr,true);WorldPersistence::Prepare(reject,error);Check(!WorldPersistence::Restore(reject,broken,error),"truncated versioned context rejects private candidate");
 auto newer=chunks;newer["contacts"].version=99;RuntimeWorld rejectVersion;rejectVersion.Build(loaded,nullptr,error,nullptr,nullptr,true);WorldPersistence::Prepare(rejectVersion,error);Check(!WorldPersistence::Restore(rejectVersion,newer,error),"unsupported newer publication version rejects");
 auto missing=chunks;missing.erase("contacts");RuntimeWorld rejectMissing;rejectMissing.Build(loaded,nullptr,error,nullptr,nullptr,true);WorldPersistence::Prepare(rejectMissing,error);Check(!WorldPersistence::Restore(rejectMissing,missing,error),"new articulated context cannot silently lose its completed publication");
}
void MassFieldValidation() {
    PhysicsWorld world;
    world.Init();
    const auto body = world.CreateDynamicBox({0, 0, 0}, {.3f, .4f, .5f}, 3, .6f, 0);
    SaveArchive saved;
    world.PersistBodyMass(saved, body);
    for (int mutation = 0; mutation < 5; ++mutation) {
        auto bytes = saved.bytes;
        if (mutation == 0) Word(bytes, 0, 0); // zero inverse mass on a dynamic body
        if (mutation == 1) Word(bytes, 4, 0xbf800000u); // negative inertia
        if (mutation == 2) Word(bytes, 8, 0x3f800000u); // asymmetric tensor
        if (mutation == 3) Word(bytes, 4, 0x7fc00000u); // NaN
        if (mutation == 4) bytes.pop_back();
        const auto before = world.GetMass(body);
        Check(Throws([&] { SaveArchive input(bytes); world.PersistBodyMass(input, body); }),
              "invalid/truncated physical mass record rejects");
        Check(world.GetMass(body) == before, "failed mass decoding cannot mutate live mass");
    }
    const auto anchor = world.CreateStaticBox({0, 0, 0}, {1, 1, 1}, .6f, 0);
    Check(Throws([&] { SaveArchive input(saved.bytes); world.PersistBodyMass(input, anchor); }),
          "dynamic mass record cannot change static authority");
}
void AxialContinuation(bool compound=false) {
    Scene scene;
    auto add=[&](SceneShape type,float y,bool dynamic) {
        auto& o=scene.CreateObject("axial contact");
        o.body=SceneBodyComponent{};
        o.body->shape=type;o.body->radius=.5f;o.body->halfExtents={.5f,.5f,.5f};
        o.body->motion=dynamic?SceneBodyMotion::Dynamic:SceneBodyMotion::Static;
        o.body->managed=dynamic;o.body->mass=2;
        o.transform.position={0,y,0};
        return o.id;
    };
    add(SceneShape::Box,-.5f,false);
    auto bottom=add(SceneShape::Cylinder,.5f,true);
    auto top=add(SceneShape::Capsule,2.f,true);
    if(compound) {
        for(auto id:{bottom,top}) {
            auto& body=*scene.Find(id)->body;
            body.shape=SceneShape::Compound;
            CompoundBox child{{0,0,0},{.5f,.5f,.5f}};
            child.radius=.5f;child.key=72;
            child.type=id==top?ShapeType::Capsule:ShapeType::Cylinder;
            child.rotation={0,0,1,0};
            body.compoundBoxes={child};
        }
    }
    RuntimeWorld live,cold;
    std::string error;
    Check(live.Build(scene,nullptr,error),"axial stack builds");
    auto advance=[&](RuntimeWorld& w) {
        for(auto id:{bottom,top})w.Physics().ApplyLinearAcceleration(w.RuntimeBody(id),{0,-9.81f,0},dt);
        w.Physics().Step(dt);
    };
    live.Physics().SetAngularVelocity(live.RuntimeBody(bottom),{0,.1f,0});
    for(int i=0;i<60;++i)advance(live);
    Check(live.Physics().GetTransform(live.RuntimeBody(top)).position.y>1.99f,"rotating mixed stack stays supported");
    std::map<std::string,SaveChunk> chunks;
    Scene loaded;
    bool ok=WorldPersistence::Capture(live,chunks,error)&&WorldPersistence::SceneFrom(chunks,loaded,error)&&
        cold.Build(loaded,nullptr,error,nullptr,nullptr,true)&&WorldPersistence::Prepare(cold,error)&&WorldPersistence::Restore(cold,chunks,error);
    Check(ok,"native axial bodies reconstruct through full world save");
    if(!ok){std::puts(error.c_str());return;}
    for(int i=0;i<10;++i){
        advance(live);advance(cold);
        for(auto id:{bottom,top}){
            auto a=live.RuntimeBody(id),b=cold.RuntimeBody(id);
            Check(live.Physics().GetTransform(a).position==cold.Physics().GetTransform(b).position&&
                  live.Physics().GetTransform(a).rotation==cold.Physics().GetTransform(b).rotation&&
                  live.Physics().GetLinearVelocity(a)==cold.Physics().GetLinearVelocity(b)&&
                  live.Physics().GetAngularVelocity(a)==cold.Physics().GetAngularVelocity(b),"exact axial continuation");
        }
    }
}
void DurableMassProperties() {
    Scene scene;
    const auto bodyId = scene.CreateObject("custom physical mass body").id;
    auto *definition = scene.Find(bodyId);
    definition->body = SceneBodyComponent{};
    definition->body->managed = true;
    definition->body->motion = SceneBodyMotion::Dynamic;
    definition->body->mass = 2;
    definition->transform.position = {0, 2, 0};
    SceneJointComponent joint;
    joint.bodyA = bodyId;
    joint.settings.type = JointType::Ball;
    joint.settings.anchorB = {0, 2, 0};
    scene.Find(scene.CreateObject("physical joint owner").id)->joint = joint;
    RuntimeWorld source, restored;
    std::string error;
    Check(source.Build(scene, nullptr, error), "mass fixture builds");
    const auto body = source.RuntimeBody(bodyId);
    glm::mat3 inertia(.31f);
    inertia[0][1] = inertia[1][0] = .025f;
    Check(source.Physics().SetMassDistribution(body, 2.125f, inertia),
          "fixture authors actual mass/inertia independent of shape defaults");
    source.Physics().SetAngularVelocity(body, {.1f, .2f, .3f});
    source.Physics().Step(dt);
    std::map<std::string, SaveChunk> chunks;
    Scene loaded;
    const bool captured = WorldPersistence::Capture(source, chunks, error);
    Check(captured, "mass fixture captures ordinary save participants");
    const bool ready = captured && WorldPersistence::SceneFrom(chunks, loaded, error) &&
        restored.Build(loaded, nullptr, error, nullptr, nullptr, true) &&
        WorldPersistence::Prepare(restored, error) && WorldPersistence::Restore(restored, chunks, error);
    Check(ready, "actual mass/inertia survives native cold reconstruction");
    if (!ready) { std::printf("MASS ERROR %s\n", error.c_str()); return; }
    Check(source.Physics().GetMass(body) == restored.Physics().GetMass(restored.RuntimeBody(bodyId)),
          "actual mass is restored rather than recomputed from original authoring");
    source.Physics().Step(dt);
    restored.Physics().Step(dt);
    Check(source.Physics().GetTransform(body).position == restored.Physics().GetTransform(restored.RuntimeBody(bodyId)).position &&
              source.Physics().GetAngularVelocity(body) == restored.Physics().GetAngularVelocity(restored.RuntimeBody(bodyId)),
          "custom mass tensor retains exact first continued physical endpoint");
}
void PhysicalEntityPersistence(){
 Scene scene;auto id=scene.CreateObject("ordinary static prescribed body").id;auto* o=scene.Find(id);o->body=SceneBodyComponent{};o->body->motion=SceneBodyMotion::Static;o->body->managed=false;o->body->shape=SceneShape::Box;
 RuntimeWorld source,restored;std::string error;Check(source.Build(scene,nullptr,error),"static body builds");Check(WorldPersistence::Prepare(source,error),"normal persistence preparation materializes static entity record");auto body=source.RuntimeBody(id);auto* record=source.FindEntity(id);
 Check(body.IsValid()&&record&&record->slot==std::numeric_limits<std::size_t>::max(),"ordinary static body uses slotless entity state");
 const glm::vec3 position(2,3,4),velocity(.1f,-.2f,.3f),angular(.4f,.5f,-.6f);const auto rotation=glm::angleAxis(.43f,glm::normalize(glm::vec3(1,2,3)));
 source.Physics().ResetBody(body,position,rotation);source.Physics().SetLinearVelocity(body,velocity);source.Physics().SetAngularVelocity(body,angular);
 EntityPhysicalState cached;source.GetEntityState(id,cached);Check(cached.position!=position,"fixture exposes independently prescribed body vs cached entity state");
 std::map<std::string,SaveChunk> chunks;Check(WorldPersistence::Capture(source,chunks,error),"existing world participant captures live static motion");Scene loaded;const bool ready=WorldPersistence::SceneFrom(chunks,loaded,error)&&restored.Build(loaded,nullptr,error,nullptr,nullptr,true)&&WorldPersistence::Prepare(restored,error)&&WorldPersistence::Restore(restored,chunks,error);Check(ready,"normal private restoration succeeds");if(!ready)std::printf("ERROR %s\n",error.c_str());
 auto result=restored.RuntimeBody(id);const auto a=source.Physics().GetTransform(body),b=restored.Physics().GetTransform(result);
 Check(a.position==b.position&&a.rotation==b.rotation,"actual prescribed static pose round trips exactly");Check(source.Physics().GetLinearVelocity(body)==restored.Physics().GetLinearVelocity(result)&&source.Physics().GetAngularVelocity(body)==restored.Physics().GetAngularVelocity(result),"actual prescribed static velocities round trip exactly");Check(restored.Physics().GetMotionType(result)==BodyMotionType::Static,"static authority is unchanged");

 // Reduced entities have retained authoritative state and no native body.
 for(auto fidelity:{SimulationFidelity::Coarse,SimulationFidelity::Dormant}){
  Scene reduced;auto did=reduced.CreateObject("ordinary managed body").id;auto* def=reduced.Find(did);def->body=SceneBodyComponent{};def->body->managed=true;def->body->motion=SceneBodyMotion::Dynamic;
  RuntimeWorld live,again;Check(live.Build(reduced,nullptr,error),"managed fixture builds");auto obsolete=live.RuntimeBody(did);Check(live.SetEntityFidelity(did,fidelity,&error),"normal reduced authority transition succeeds");
  EntityPhysicalState desired;desired.position={7,8,9};desired.rotation=glm::angleAxis(.23f,glm::normalize(glm::vec3(1,1,2)));desired.linearVelocity={.7f,.8f,.9f};desired.angularVelocity={.1f,.2f,.3f};Check(live.SetEntityState(did,desired)&&!live.RuntimeBody(did).IsValid()&&!live.Physics().IsDynamicBody(obsolete),"reduced cached state is independent from obsolete native handle");
  std::map<std::string,SaveChunk> saved;Scene next;bool ok=WorldPersistence::Capture(live,saved,error)&&WorldPersistence::SceneFrom(saved,next,error)&&again.Build(next,nullptr,error,nullptr,nullptr,true)&&WorldPersistence::Prepare(again,error)&&WorldPersistence::Restore(again,saved,error);Check(ok,"Coarse or Dormant cached-state snapshot restores");EntityPhysicalState actual;Check(again.GetEntityState(did,actual)&&actual.position==desired.position&&actual.rotation==desired.rotation&&actual.linearVelocity==desired.linearVelocity&&actual.angularVelocity==desired.angularVelocity&&again.FindEntity(did)->fidelity==fidelity,"reduced pose/velocity/fidelity stay authoritative");
 }
 // A motor observation capsule is derived query geometry, not root authority.
 for(bool enabled:{true,false}){
  ProjectClassification categories;categories.collision.names[7]="MotorFixture";categories.collision.nextId=8;categories.tags.names[0]="Fixture";categories.tags.nextId=1;
  Scene motorScene;auto mid=motorScene.CreateObject("offset character motor").id;
  CharacterMotorSettings motorSettings;motorSettings.offset={.9f,1.3f,-.4f};motorSettings.collisionLayer=7;motorSettings.collisionMask=CategoryBit(0);motorSettings.enabled=enabled;
  motorScene.Find(mid)->characterMotor=motorSettings;motorScene.Find(mid)->tags=CategoryBit(0);
  RuntimeWorld live,again;Check(live.Build(motorScene,nullptr,error,&categories)&&WorldPersistence::Prepare(live,error),"offset motor fixture prepares");
  EntityPhysicalState desired;desired.position={3,4,5};desired.rotation=glm::angleAxis(.7f,glm::normalize(glm::vec3(1,2,3)));desired.linearVelocity={.2f,.3f,.4f};
  Check(live.SetEntityState(mid,desired),"normal root motor state is authored");live.UpdateCharacters(1.f/60);
  auto* motor=live.RuntimeCharacter(mid);EntityPhysicalState rootState;live.GetEntityState(mid,rootState);auto proxy=live.RuntimeBody(mid);
  Check(motor&&proxy.IsValid()&&live.Physics().GetTransform(proxy).position!=motor->position,"nonzero-offset proxy differs from root");
  std::map<std::string,SaveChunk> saved;Scene next;
  bool ok=WorldPersistence::Capture(live,saved,error)&&WorldPersistence::SceneFrom(saved,next,error)&&again.Build(next,nullptr,error,&categories,nullptr,true)&&WorldPersistence::Prepare(again,error)&&WorldPersistence::Restore(again,saved,error);
  Check(ok,"offset motor ordinary snapshot restores");if(!ok)std::printf("ERROR %s\n",error.c_str());
  auto* actual=again.RuntimeCharacter(mid);auto restoredProxy=again.RuntimeBody(mid);
  Check(actual&&actual->position==motor->position&&actual->orientation==motor->orientation&&actual->velocity==motor->velocity,"root motor pose and velocity are not replaced by observation proxy");
  // The normal entity transform setter normalizes this cached quaternion again;
  // motor state and query geometry above/below retain exact captured bits.
  EntityPhysicalState restoredRoot;
  Check(again.GetEntityState(mid,restoredRoot)&&restoredRoot.position==rootState.position&&glm::length(glm::vec4(restoredRoot.rotation.x,restoredRoot.rotation.y,restoredRoot.rotation.z,restoredRoot.rotation.w)-glm::vec4(rootState.rotation.x,rootState.rotation.y,rootState.rotation.z,rootState.rotation.w))<2e-7f&&restoredRoot.linearVelocity==rootState.linearVelocity,"entity root state remains motor root rather than offset proxy");
  Check(again.Physics().GetLinearVelocity(restoredProxy)==live.Physics().GetLinearVelocity(proxy),"observation proxy velocity policy remains unchanged");
  const auto originalPose=live.Physics().GetTransform(proxy),restoredPose=again.Physics().GetTransform(restoredProxy);
  Check(originalPose.position==restoredPose.position&&originalPose.rotation==restoredPose.rotation,"motor query geometry is exact before first resumed callback");
  unsigned layer=0;CategoryMask mask=0;
  Check(again.Physics().GetCollisionFilter(restoredProxy,layer,mask)&&layer==7&&mask==CategoryBit(0),"motor query collision layer and mask restore before first step");
  Check(again.Physics().IsBodyEnabled(restoredProxy)==enabled,"disabled motor handoff does not expose an enabled query capsule");
  PhysicsQueryFilter filter;filter.requiredTags=CategoryBit(0);
  auto originalTagged=live.Physics().QueryBodiesInAabb({-20,-20,-20},{20,20,20},filter),restoredTagged=again.Physics().QueryBodiesInAabb({-20,-20,-20},{20,20,20},filter);
  Check(originalTagged.size()==(enabled?1u:0u)&&restoredTagged.size()==originalTagged.size(),"motor authored tags are queryable before first resumed callback");
  filter.excludedTags=CategoryBit(0);
  Check(again.Physics().QueryBodiesInAabb({-20,-20,-20},{20,20,20},filter).empty(),"motor excluded-tag filtering works before first step");
  filter={};filter.includeLayers=CategoryBit(7);
  const auto origin=originalPose.position+glm::vec3(3,0,0);
  const auto sourceHit=live.Physics().Raycast(origin,{-1,0,0},6,filter),restoredHit=again.Physics().Raycast(origin,{-1,0,0},6,filter);
  Check(sourceHit.hit==enabled&&restoredHit.hit==sourceHit.hit,"motor enabled and disabled layer-filtered rays match before first step");
  Check(!sourceHit.hit||(glm::length(sourceHit.point-restoredHit.point)<3e-6f&&std::abs(sourceHit.distance-restoredHit.distance)<3e-6f),"motor restored nonzero-offset ray geometry matches actual source");
  again.UpdateCharacters(1.f/60);actual=again.RuntimeCharacter(mid);
  Check(again.Physics().GetTransform(restoredProxy).position==actual->position+actual->orientation*actual->settings.offset,"normal first fixed motor update retains offset observation geometry");
 }
}
}
int main(){try{AxialContinuation();AxialContinuation(true);JointContinuation();SignedZeroContinuation();ContactHistory();WorldContactHistory(false);WorldContactHistory(true);CompletedPublication();PhasedContactPublication();IndependentQueryPublication();DeferredArrivalRestore(false,4);DeferredArrivalRestore(true,1);DeferredArrivalRestore(true,4);DeferredArrivalRestore(true,4,true);WorldParticipant();MassFieldValidation();DurableMassProperties();PhysicalEntityPersistence();}catch(const std::exception& e){Check(false,e.what());}std::printf("SUMMARY %d checks %d failures\n",checks,failures);return failures?1:0;}
