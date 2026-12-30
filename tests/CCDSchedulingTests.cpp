// Current production CCD scheduling: exact serial/worker physical contracts.
// No third-party assets, renderer, tolerance widening or timing authority.
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cfenv>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <exception>
#include <filesystem>
#include <functional>
#include <iomanip>
#include <iostream>
#include <limits>
#include <map>
#include <memory>
#include <memory_resource>
#include <mutex>
#include <optional>
#include <queue>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <tuple>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>
#define private public
#include "physics/WorldInternal.h"
#undef private
#if defined(JUDAS_EXPERIMENTAL_CHALLENGER)
#include "Wheel.h"
#include "physics/ChallengerHullClock.h"
#endif
#include "PhysicsTestEnvironment.h"
#include <cstdlib>

namespace {
constexpr float dt=1.f/60;
unsigned checks=0;
void Check(bool condition,const std::string& label){
    ++checks;if(!condition)throw std::runtime_error(label);
}
using judas_physics_test::SavedEnvironment;
struct Words {
    std::vector<std::uint32_t> values;
    void Word(std::uint32_t value){values.push_back(value);}
    void Float(float value){
        Check(std::isfinite(value),"physical state is finite");
        std::uint32_t bits;std::memcpy(&bits,&value,sizeof(bits));Word(bits);
    }
    void Double(double value){
        Check(std::isfinite(value),"motion time is finite");
        std::uint64_t bits;std::memcpy(&bits,&value,sizeof(bits));
        Word(std::uint32_t(bits));Word(std::uint32_t(bits>>32));
    }
    void Vector(glm::vec3 value){Float(value.x);Float(value.y);Float(value.z);}
    void Pose(const BodyTransform& value){Vector(value.position);Float(value.rotation.w);
        Float(value.rotation.x);Float(value.rotation.y);Float(value.rotation.z);}
    template<class Bytes>void Serialized(const Bytes& bytes){Word(std::uint32_t(bytes.size()));for(auto byte:bytes)Word(static_cast<unsigned char>(byte));}
    std::uint64_t Hash()const{
        std::uint64_t result=14695981039346656037ull;
        for(auto value:values)for(unsigned i=0;i<4;++i){result^=(value>>(i*8))&255u;result*=1099511628211ull;}
        return result;
    }
};
Words Snapshot(PhysicsWorld& world){
    Words out;auto bodies=world.AliveBodies();
    std::sort(bodies.begin(),bodies.end(),[](auto a,auto b){return a.id<b.id;});
    out.Word(std::uint32_t(bodies.size()));
    for(auto body:bodies){
        out.Word(body.id);out.Pose(world.GetTransform(body));out.Pose(world.GetPreviousTransform(body));
        out.Vector(world.GetLinearVelocity(body));out.Vector(world.GetAngularVelocity(body));
        SaveArchive sleep;world.PersistSleep(sleep,body);out.Serialized(sleep.bytes);
        const auto segments=world.GetBodyMotionSegments(body);out.Word(std::uint32_t(segments.size()));
        for(const auto& leaf:segments){
            out.Double(leaf.begin);out.Double(leaf.end);out.Pose(leaf.start);out.Pose(leaf.endPose);
            out.Vector(leaf.linearVelocity);out.Vector(leaf.angularVelocity);out.Vector(leaf.pivotOffset);
            out.Word(leaf.movable);out.Word(leaf.prescribed);out.Word(leaf.exactRotation);
            out.Word(leaf.anchoredTranslation);out.Vector(leaf.translationOrigin);out.Double(leaf.translationTime);
        }
        std::vector<PhysicsWorld::BodyContactSample> samples;
        Check(world.ReadBodyContactSample(body,samples,64,128),"fixture contact observations fit the declared budget");
        out.Word(std::uint32_t(samples.size()));
        for(const auto& sample:samples){out.Word(sample.other.id);out.Vector(sample.point);
            out.Vector(sample.normal);out.Vector(sample.supportVelocity);out.Float(sample.normalImpulse);
            out.Float(sample.separation);out.Word(sample.sleeping);}
    }
    out.Word(std::uint32_t(world.LastStepContacts().size()));
    for(const auto& contact:world.LastStepContacts()){
        out.Vector(contact.point);out.Vector(contact.normal);out.Float(contact.penetration);
    }
    out.Word(std::uint32_t(world.LastStepTouchEvents().size()));
    for(const auto& event:world.LastStepTouchEvents()){
        out.Word(event.a.id);out.Word(event.b.id);out.Word(unsigned(event.phase));out.Word(event.sensor);
        out.Vector(event.point);out.Vector(event.normal);out.Vector(event.relativeVelocity);
        out.Word(event.impulseAvailable);out.Float(event.normalImpulse);
    }
    // Persisted touch history is observable next-step state, not diagnostic work.
    // Runtime slot/generation ID zero is valid; persistence reserves zero for
    // an absent project identity. This injective mapping retains generation.
    const auto identity=[](BodyHandle body){return std::uint64_t(body.id)+1;};
    const auto unusedResolver=[](std::uint64_t){return BodyHandle{};};
    SaveArchive touches;world.PersistTouches(touches,identity,unusedResolver);out.Serialized(touches.bytes);
    SaveArchive observations;world.PersistCompletedContactObservations(observations,identity,unusedResolver);
    out.Serialized(observations.bytes);
    const auto& stats=world.LastStepStats();
    out.Word(std::uint32_t(stats.impactEvents));out.Word(std::uint32_t(stats.impactSafetyFallback));
    out.Word(std::uint32_t(stats.impactResponseAttempts));out.Word(std::uint32_t(stats.impactResponsesApplied));
    return out;
}
double Counter(const char* name){
    const auto history=PerformanceProfiler::Get().History();
    if(!history.empty())for(const auto& counter:history.back().counters)
        if(counter.name==name)return counter.value;
    return 0;
}
struct Scene {
    PhysicsWorld world;std::vector<BodyHandle> bodies,receivers;
    std::vector<std::pair<BodyHandle,BodyHandle>> recontacts;
    std::vector<std::pair<BodyHandle,BodyHandle>> nearMisses;
    glm::quat frame=glm::angleAxis(.47f,glm::normalize(glm::vec3(1,2,-3)));
    Scene(JobSystem& jobs,unsigned kind){
        Check(world.Init(),"procedural query world initializes");world.SetJobSystem(&jobs,4);
        if(kind>=4)frame=glm::quat(1,0,0,0); // exact axis symmetry in tie controls
        if(kind==8){
            bodies.push_back(world.CreateStaticBox({0,-.5f,0},{3,.5f,3},0,0));
            const auto rotation=glm::angleAxis(-.7853981633974483f,glm::vec3(0,0,1));
            const auto matrix=ContactRotation(rotation);
            const glm::vec3 half(.6f,.08f,.1f);
            const float height=std::nextafter(float(std::abs(matrix[0].y)*half.x+
                std::abs(matrix[1].y)*half.y),-std::numeric_limits<float>::infinity());
            const auto panel=world.CreateShape(Shape::Box(half),{{0,height,0},rotation},true,1,0,0);
            bodies.push_back(panel);world.SetAngularVelocity(panel,{0,0,300});
            const auto m=BoxVsBoxManifold({0,height,0},rotation,half,{0,-.5f,0},glm::quat(1,0,0,0),{3,.5f,3});
            Check(m.count>0&&!m.uncertain,"rotating continuation starts in actual zero-margin contact");
            for(int k=0;k<m.count;++k){
                const auto r=matrix*m.points[k].localAnchorA;
                const auto v=glm::cross(glm::dvec3(0,0,300),r);
                Check(glm::dot(v,glm::dvec3(m.points[k].normal))>=0,
                    "touching rotating control is initially nonapproaching before later deepening");
            }
            return;
        }
        const auto create=[&](glm::vec3 center,unsigned index,glm::quat localRotation,float mass,float restitution){
            const auto rotation=frame*localRotation;
            const glm::vec3 half{.22f,.18f,.16f};
            Shape shape=Shape::Box(half);glm::vec3 offset(0);
            if(index%2&&kind<4){offset={.17f,-.09f,.13f};CompoundBox child;child.localCenter=offset;
                child.halfExtents=half;child.key=index+1;shape=Shape::Compound({child});}
            const auto handle=world.CreateShape(shape,{frame*center-rotation*offset,rotation},true,mass,.4f,restitution);
            bodies.push_back(handle);return handle;
        };
        // Independent corridors provide many simultaneous root queries without
        // depending on the generic 256-manifold worker path. The compounds are
        // genuine offset-child descriptors, rather than renamed centred boxes.
        for(unsigned lane=0;lane<24;++lane){
            // Keep the independent cases isolated even after energetic grazing
            // responses. Case 3 instead packs shared neighbours deliberately.
            const float z=kind==3?(float(lane%6)-2.5f)*.7f:float(lane)*128;
            const float y=kind==3?(float(lane/6)-1.5f)*.7f:0;
            if(kind==4){
                const auto left=create({-.95f,0,z},3*lane,glm::quat(1,0,0,0),1,1);
                create({0,0,z},3*lane+1,glm::quat(1,0,0,0),1,1);
                const auto right=create({.95f,0,z},3*lane+2,glm::quat(1,0,0,0),1,1);
                world.SetLinearVelocity(left,{90,0,0});world.SetLinearVelocity(right,{-90,0,0});
            }else if(kind==5){
                // The struck body and touching receiver have lower keys than
                // the incoming striker: propagated immediate contact reorders.
                create({0,0,z},3*lane,glm::quat(1,0,0,0),1,1);
                receivers.push_back(create({.44f,0,z},3*lane+1,glm::quat(1,0,0,0),1,1));
                const auto striker=create({-.95f,0,z},3*lane+2,glm::quat(1,0,0,0),1,1);
                world.SetLinearVelocity(striker,{90,0,0});
            }else if(kind==2){
                const auto striker=create({-.95f,0,z},3*lane,glm::quat(1,0,0,0),1,1);
                create({0,0,z},3*lane+1,glm::quat(1,0,0,0),1,1);
                receivers.push_back(create({.95f,0,z},3*lane+2,glm::quat(1,0,0,0),1,1));
                world.SetLinearVelocity(striker,frame*glm::vec3(90,0,0));
            }else{
                const bool nearMiss=kind==1&&lane%4==3;
                const float lateral=nearMiss?.9f:kind==1&&lane%4==1?.27f:0.f;
                const auto rotation=kind==1||kind==3?glm::angleAxis(.11f*float(lane%3),glm::vec3(0,0,1)):glm::quat(1,0,0,0);
                const float x=kind==6?.2f:1.2f;
                const float restitution=kind==7?1.f:.2f;
                const auto a=create({-x,y,z},2*lane,rotation,1,restitution);
                const auto b=create({x,y+lateral,z},2*lane+1,rotation,kind==7?1.f:1.3f,restitution);
                world.SetLinearVelocity(a,frame*glm::vec3(70,0,0));
                world.SetLinearVelocity(b,frame*glm::vec3(-70,0,0));
                if(kind==1||kind==3){world.SetAngularVelocity(a,frame*glm::vec3(3,float(7+lane%5),40));
                    world.SetAngularVelocity(b,frame*glm::vec3(-4,-11,-35));}
                if(nearMiss)nearMisses.push_back({a,b});
                if(kind==7)recontacts.push_back({a,b});
            }
        }
    }
};
struct Result {
    std::vector<Words> steps;std::size_t helperJobs=0,helperRoots=0,submitted=0;
    std::size_t lazyDeferred=0,lazyFlushes=0;
    unsigned actualLanes=0,recontactEnters=0;bool response=false,receiverMoved=false;
};
Result Run(JobSystem& jobs,unsigned lanes,unsigned kind){
    const auto laneText=std::to_string(lanes);
    SavedEnvironment laneMode("JUDAS_MK2_QUERY_LANES",laneText.c_str());
    auto& profiler=PerformanceProfiler::Get();profiler.ConfigureEnvironment("CCD scheduling correctness");
    profiler.Clear();profiler.Enable(true);
    const auto before=jobs.Stats();Scene scene(jobs,kind);Result result;
    // Dense pair sharing needs fewer intervals; the independent cases also
    // cover origin translation and generation-reused body slots.
    const unsigned stepCount=kind==3?10:kind==8?4:24;
    for(unsigned step=0;step<stepCount;++step){
        if(step==6&&kind==7)for(const auto& pair:scene.recontacts)for(auto body:{pair.first,pair.second})
            scene.world.ApplyLinearImpulse(body,-2.f*scene.world.GetMass(body)*scene.world.GetLinearVelocity(body));
        if(step==6&&kind!=7)scene.world.ApplyAngularImpulse(scene.bodies[0],scene.frame*glm::vec3(.03f,.02f,-.04f));
        if(step==8)scene.world.ShiftOrigin({128.5,-64.25,32.125});
        if(step==12){
            const auto old=scene.bodies[0];const auto at=scene.world.GetTransform(old);
            scene.world.DestroyBody(old);
            scene.bodies[0]=scene.world.CreateDynamicBox(at.position+scene.frame*glm::vec3(0,1,0),{.2f,.17f,.14f},1,.4f,.2f);
            scene.world.SetLinearVelocity(scene.bodies[0],scene.frame*glm::vec3(4,-3,2));
            Check(scene.bodies[0].id!=old.id&&!scene.world.IsDynamicBody(old),"reused slot rejects stale query identity");
        }
        {ProfileFrame frame("CCD query worker correctness");scene.world.Step(dt);}
        result.helperJobs+=std::size_t(std::max(0.,Counter("Physics CCD query helper jobs")));
        result.helperRoots+=std::size_t(std::max(0.,Counter("Physics CCD query helper roots")));
        result.actualLanes=std::max(result.actualLanes,unsigned(std::max(0.,Counter("Physics CCD query worker lanes"))));
        result.lazyDeferred+=std::size_t(std::max(0.,Counter("Physics CCD lazy deferred futures")));
        result.lazyFlushes+=std::size_t(std::max(0.,Counter("Physics CCD lazy immediate flushes")));
        result.response|=scene.world.LastStepStats().impactResponsesApplied>0||scene.world.LastStepContactCount()>0;
        if(!scene.recontacts.empty())for(const auto& event:scene.world.LastStepTouchEvents()){
            const auto pair=scene.recontacts.front();
            if(event.phase==PhysicsWorld::TouchPhase::Enter&&
               ((event.a.id==pair.first.id&&event.b.id==pair.second.id)||
                (event.a.id==pair.second.id&&event.b.id==pair.first.id)))++result.recontactEnters;
        }
        for(const auto& event:scene.world.LastStepTouchEvents())for(const auto& pair:scene.nearMisses)
            Check(!((event.a.id==pair.first.id&&event.b.id==pair.second.id)||
                    (event.a.id==pair.second.id&&event.b.id==pair.first.id)),"a certified near miss never becomes a collision event");
        for(auto receiver:scene.receivers)result.receiverMoved|=glm::length(scene.world.GetLinearVelocity(receiver))>1;
        result.steps.push_back(Snapshot(scene.world));
    }
    const auto after=jobs.Stats();result.submitted=std::size_t(after.submitted-before.submitted);
    Check(after.running==0&&after.queued==0,"all query helpers are joined before the completed boundary");
    Check(after.failed==before.failed,"no worker query failed silently");
    Check(result.response,"the fixture produces real physical collision responses");
    if(kind==2||kind==5)Check(result.receiverMoved,"newly accelerated bodies reach receivers beyond their old stationary futures");
    if(kind==7)Check(result.recontactEnters>=2,"physical separation and later recontact both occurred");
    const auto diagnostics=profiler.Diagnostics();
    Check(diagnostics.droppedEvents==0&&diagnostics.truncatedFrames==0,
          "bounded fixture profiling retains actual helper diagnostics");
    std::printf("CCD-SCHEDULING case=%u lanes=%u actual=%u helper_jobs=%zu helper_roots=%zu deferred=%zu flushes=%zu final_hash=%016llx\n",
        kind,lanes,result.actualLanes,result.helperJobs,result.helperRoots,result.lazyDeferred,result.lazyFlushes,
        static_cast<unsigned long long>(result.steps.back().Hash()));
    return result;
}

// A full Step exercises speculative rows, swept observations and ordered publication.
// Standalone cooked convexes can borrow frozen lanes. Page callbacks must stay
// on the owner even when enough adjacent requests would fill a batch.
void CheckResidentHullQueries(JobSystem& jobs) {
    MeshData mesh;
    for (int z : {-1,1}) for (int y : {-1,1}) for (int x : {-1,1}) {
        MeshVertex v;
        v.position = {.24f*x+.03f*z,.25f*y,.21f*z};
        mesh.vertices.push_back(v);
    }
    mesh.indices={0,4,6,0,6,2,1,3,7,1,7,5,0,1,5,0,5,4,2,6,7,2,7,3,0,2,3,0,3,1,4,5,7,4,7,6};
    CollisionCookSettings settings;
    settings.convex = true;
    auto hull = std::make_shared<CollisionAsset>();
    std::string error;
    Check(CookCollision(mesh,settings,*hull,error),"cook skewed hull "+error);
    const auto owner = std::this_thread::get_id();
    std::atomic<unsigned> callbacks{0},wrongThread{0};
    auto paged = std::make_shared<CollisionAsset>(*hull);
    paged->acquirePage = [&] {
        ++callbacks;
        if (std::this_thread::get_id()!=owner) ++wrongThread;
        return hull;
    };
    auto replay = [&](unsigned lanes,bool stream) {
        const auto text = std::to_string(lanes);
        SavedEnvironment mode("JUDAS_MK2_QUERY_LANES",text.c_str());
        auto& profiler=PerformanceProfiler::Get();
        profiler.Clear();
        profiler.Enable(true);
        PhysicsWorld world;
        Check(world.Init(),"convex world");
        world.SetJobSystem(&jobs,4);
        const auto shape=Shape::Cooked(stream?paged:hull,"skewed");
        for (unsigned i=0;i<48;++i) {
            const float x=2.f*i;
            world.CreateShape(shape,{{x,0,0},{1,0,0,0}},false,0,.6f,0);
            const auto body=world.CreateShape(i%2?shape:Shape::Box(glm::vec3(.25f)),
                {{x,.74f,0},{1,0,0,0}},true,1,.6f,0);
            world.SetLinearVelocity(body,{0,-90,0});
            world.SetAngularVelocity(body,{0,1,0});
        }
        std::vector<std::vector<std::uint32_t>> frames;
        double roots=0;
        bool touched=false;
        for (unsigned i=0;i<4;++i) {
            {ProfileFrame frame("resident convex CCD");world.Step(dt);}
            roots+=Counter("Physics CCD query frozen roots");
            touched|=!world.LastStepTouchEvents().empty();
            frames.push_back(Snapshot(world).values);
        }
        Check(touched,"convex fixture has actual contacts");
        Check((lanes>1&&!stream)?roots>=8:roots==0,"resident hull batch and serial fallback");
        return frames;
    };
    const auto reference=replay(1,false);
    for(unsigned lanes:{2u,4u})
        Check(replay(lanes,false)==reference,"ordered convex CCD continuation");
    Check(replay(4,true)==reference && callbacks>0 && !wrongThread,"paged hull remains owner-only");
}

using FrozenWorld=PhysicsWorld::Impl;
unsigned FrozenSlot(BodyHandle handle){return handle.id&FrozenWorld::kSlotMask;}
struct FrozenResult {
    Words state;std::size_t deferred=0,flushes=0,reused=0;
    std::size_t prepared=0,largestBatch=0;
};
FrozenResult FrozenControl(JobSystem& jobs,unsigned lanes,unsigned kind,bool observe=false){
    const auto laneText=std::to_string(lanes);
    SavedEnvironment laneMode("JUDAS_MK2_QUERY_LANES",laneText.c_str());
    auto& profiler=PerformanceProfiler::Get();profiler.ConfigureEnvironment("CCD frozen scheduling correctness");
    profiler.Clear();profiler.Enable(true);
    PhysicsWorld physics;Check(physics.Init(),"frozen procedural world initializes");
    // The spill case produces more searches than a single profiler frame can
    // store debugger wait scopes. Count each search directly in that case.
    std::size_t searches=0;
    if(observe && kind==6)
        physics.SetCollisionSearchObserver([&](const auto&){++searches;});
    else if(observe)
        physics.SetDebugObserver([](const auto&){});
    physics.SetJobSystem(&jobs,4);
    auto& world=*physics.m_impl;
    const auto box=[&](glm::vec3 position,glm::vec3 velocity,float restitution=1.f){
        const auto body=physics.CreateDynamicBox(position,{.22f,.18f,.16f},1,0,restitution);
        physics.SetLinearVelocity(body,velocity);return body;
    };
    BodyHandle separatedA{},separatedB{},receiver{},rotatingPanel{},rotatingFloor{};
    std::vector<BodyHandle> ordered;
    if(kind==0){
        // A one-binary32-ULP gap is a real, very near future arrival. The
        // unrelated later event must never be chosen before this deferred root.
        separatedA=box({0,0,128},{0,0,0});
        separatedB=box({std::nextafter(.44f,std::numeric_limits<float>::infinity()),0,128},{-70,0,0});
        box({0,0,256},{0,0,0});box({.66f,0,256},{-70,0,0});
        box({0,0,0},{70,0,0});box({.43f,0,0},{-70,0,0});
    }else if(kind==1){
        // New lower-key pair (center,receiver) becomes approaching at time0
        // only after higher-key striker/center response has propagated load.
        box({0,0,0},{0,0,0});receiver=box({.44f,0,0},{0,0,0});
        box({-.44f,0,0},{70,0,0});
        box({0,0,128},{0,0,0});box({.66f,0,128},{-70,0,0});
    }else if(kind==2){
        // Both arrivals are initially immediate. The first impulse changes the
        // other queued pair, requiring its exact new trajectory observation.
        box({-.44f,0,0},{70,0,0});box({0,0,0},{0,0,0});box({.44f,0,0},{-70,0,0});
        box({0,0,128},{0,0,0});box({.66f,0,128},{-70,0,0});
    }else if(kind==3){
        // A touching but initially opening rotating box later deepens. Its
        // continuation cannot disappear when an unrelated immediate pair runs.
        rotatingFloor=physics.CreateStaticBox({0,-.5f,0},{3,.5f,3},0,0);
        const auto rotation=glm::angleAxis(-.7853981633974483f,glm::vec3(0,0,1));
        const auto matrix=ContactRotation(rotation);const glm::vec3 half(.6f,.08f,.1f);
        const float height=std::nextafter(float(std::abs(matrix[0].y)*half.x+
            std::abs(matrix[1].y)*half.y),-std::numeric_limits<float>::infinity());
        const auto panel=physics.CreateShape(Shape::Box(half),{{0,height,0},rotation},true,1,0,0);
        rotatingPanel=panel;physics.SetAngularVelocity(panel,{0,0,300});
        const auto m=BoxVsBoxManifold({0,height,0},rotation,half,{0,-.5f,0},glm::quat(1,0,0,0),{3,.5f,3});
        Check(m.count>0&&!m.uncertain,"frozen rotating control begins touching");
        for(int k=0;k<m.count;++k)
            Check(glm::dot(glm::cross(glm::dvec3(0,0,300),matrix*m.points[k].localAnchorA),
                  glm::dvec3(m.points[k].normal))>=0,"frozen rotating contact initially opens");
        box({0,0,128},{70,0,0});box({.43f,0,128},{-70,0,0});
    }else if(kind==5 || kind==6){
        // Real hits beyond the first 256 pairs (and in the spill case, the
        // entire worker budget) must win on time, then on pair key.
        const auto sphere=[&](glm::vec3 position,glm::vec3 velocity){
            const auto body=physics.CreateDynamicSphere(position,.22f,1,0,1);
            physics.SetLinearVelocity(body,velocity);
            return body;
        };
        if(kind==6){
            // Four pairs of staggered racks give 4 * 64 * 64 candidate
            // parts. They pass through each other's gaps without contact.
            std::vector<CompoundBox> teeth(64);
            for(unsigned i=0;i<teeth.size();++i){
                teeth[i].key=i+1;
                teeth[i].localCenter={0,0,float(i)-31.5f};
                teeth[i].halfExtents=glm::vec3(.1f);
            }
            for(int i=1;i<=4;++i){
                const float z=-128.f*i;
                const auto rack=physics.CreateDynamicCompoundBoxes({-1,0,z},teeth,1,0,1);
                physics.CreateDynamicCompoundBoxes({0,0,z+.5f},teeth,1,0,1);
                physics.SetLinearVelocity(rack,{90,0,0});
            }
        }
        const auto later=box({0,0,0},{0,0,0});
        sphere({1.f,0,0},{-70,0,0});
        // Every diagonal pass has overlapping swept bounds but misses.
        for(unsigned i=1;kind==5 && i<=270;++i){
            const float z=4.f*i;
            if(i%2) sphere({0,0,z},{0,0,0});
            else box({0,0,z},{0,0,0});
            sphere({1.f,.38f,z+.37f},{-70,0,0});
        }
        for(float z:{1100.f,1104.f}){
            ordered.push_back(sphere({0,0,z},{0,0,0}));
            sphere({.66f,0,z},{-70,0,0});
        }
        ordered.push_back(later);
        box({0,0,1120},{70,0,0});box({.43f,0,1120},{-70,0,0});
    }else if(kind==9 || kind==10){
        // Only capsule pairs can supply a deferred future here. One shared
        // endpoint is redirected now, while the isolated future must survive.
        auto limb=[&](float x,float z,float speed){
            auto body=physics.CreateShape(Shape::Capsule(.22f,.2f),{{x,0,z},{1,0,0,0}},true,1,0,1);
            physics.SetLinearVelocity(body,{speed,0,0});
            return body;
        };
        receiver=box({0,0,128},{0,0,0});
        limb(std::nextafter(.44f,std::numeric_limits<float>::infinity()),128,-70);
        limb(-.44f,0,70);
        limb(0,0,0);
        box({.66f,0,0},{0,0,0});
        limb(0,256,0);
        limb(.66f,256,-70);
        if(kind==10){
            // Hold the clock at zero through several independent transfers.
            // Each incoming limb redirects the middle one towards a third
            // body. Interleaved isolated futures must keep their slot order.
            for(unsigned lane=0;lane<16;++lane){
                const float z=512.f+float(lane)*8.f;
                limb(-.44f,z,70);
                limb(0,z,0);
                box({.66f,0,z},{0,0,0});
                limb(0,z+4,0);
                if(lane%2)limb(.66f,z+4,-70);
                else box({.66f,0,z+4},{-70,0,0});
            }
        }
    }else{
        // A redirected body's newly possible arrival precedes every previously
        // queued future event, despite that pair's earlier stationary future.
        box({0,0,0},{0,0,0});receiver=box({.4401f,0,0},{0,0,0});
        box({-.44f,0,0},{70,0,0});
        box({0,0,128},{0,0,0});box({.66f,0,128},{-70,0,0});
    }
    // Deliberately begin at the CCD boundary, bypassing native initial rows
    // which would otherwise consume these precise immediate/future controls.
    world.work={};world.work.active=true;world.stats={};world.stepDuration=dt;
    for(auto slot:world.aliveSlots){
        auto& body=world.bodies[slot];const auto initial=body.rigidBody;
        body.motion.Begin(world.MakeHandle(slot).id,initial,dt,true);
        body.rigidBody=body.motion.Evaluate(dt);world.InvalidateImpactPose(slot);
    }
    if(kind==0){
        const auto a=FrozenSlot(separatedA),b=FrozenSlot(separatedB);
        Check(!world.PairTouches(a,b,0,0,0),"one-ULP gap is genuinely separated at the current timestamp");
        const auto hit=world.ImpactTime(a,b,0,0,0,dt);
        Check(hit>0&&hit<dt,"represented near-future root is strictly after now and inside this interval");
        std::printf("FROZEN-NEAR-FUTURE hit=%.17g phase_dt=%.17g\n",hit,double(dt));
    }
    {
        ProfileFrame frame("CCD frozen scheduling correctness");
        world.Mk2Continuous(dt);world.FinishTouches();
    }
    Check(world.stats.impactResponsesApplied>0,"frozen controls perform actual collision response");
    if(observe && kind==6)
        Check(searches>FrozenWorld::kMaxInitialContactPairs,"search observer also covers spill contacts");
    if(!ordered.empty()){
        std::vector<unsigned> hits;
        for(const auto& row:world.mk2ImpactObservations)
            for(auto target:ordered)
                if(row.key.slotA==FrozenSlot(target) && row.normalImpulse>0)
                    hits.push_back(row.key.slotA);
        Check(hits==std::vector<unsigned>{FrozenSlot(ordered[0]),FrozenSlot(ordered[1]),FrozenSlot(ordered[2])},
              "late batch arrivals publish by actual time and stable pair key");
    }
    if(receiver.IsValid())Check(glm::length(physics.GetLinearVelocity(receiver))>1,
        "changed future actually reaches the previously stationary receiver");
    if(rotatingPanel.IsValid()){
        const auto a=std::min(FrozenSlot(rotatingPanel),FrozenSlot(rotatingFloor));
        const auto b=std::max(FrozenSlot(rotatingPanel),FrozenSlot(rotatingFloor));
        Check(std::any_of(world.mk2ImpactObservations.begin(),world.mk2ImpactObservations.end(),
            [&](const auto& row){return row.key.slotA==a&&row.key.slotB==b&&row.normalImpulse>0;}),
            "initially opening rotation later produces its own physical contact impulse");
    }
    FrozenResult result;result.state=Snapshot(physics);
    // Direct CCD controls have not run outer native publication, so include
    // their actual impulse observations explicitly instead of losing them.
    result.state.Word(std::uint32_t(world.mk2ImpactObservations.size()));
    for(const auto& row:world.mk2ImpactObservations){
        result.state.Word(row.key.slotA);result.state.Word(row.key.slotB);
        result.state.Word(row.key.generationA);result.state.Word(row.key.generationB);
        result.state.Word(std::uint32_t(row.key.partA));result.state.Word(std::uint32_t(row.key.partB));
        result.state.Double(row.localAnchorA.x);result.state.Double(row.localAnchorA.y);result.state.Double(row.localAnchorA.z);
        result.state.Vector(row.normal);result.state.Float(row.normalImpulse);
        result.state.Vector(row.tangentImpulse);result.state.Float(row.separation);
    }
    result.deferred=std::size_t(std::max(0.,Counter("Physics CCD lazy deferred futures")));
    result.flushes=std::size_t(std::max(0.,Counter("Physics CCD lazy immediate flushes")));
    result.reused=std::size_t(std::max(0.,Counter("Physics CCD reused starts")));
    result.prepared=std::size_t(std::max(0.,Counter("Physics CCD prepared search starts")));
    result.largestBatch=std::size_t(std::max(0.,Counter("Physics CCD largest frozen batch")));
    const auto diagnostics=profiler.Diagnostics();
    Check(diagnostics.droppedEvents==0&&diagnostics.truncatedFrames==0,"frozen control diagnostics are complete");
    const auto jobState=jobs.Stats();Check(jobState.running==0&&jobState.queued==0,"frozen helpers join before observation");
    std::printf("FROZEN-SCHEDULING case=%u lanes=%u deferred=%zu flushes=%zu hash=%016llx\n",
        kind,lanes,result.deferred,result.flushes,static_cast<unsigned long long>(result.state.Hash()));
    return result;
}
}

namespace {
struct HullReplay {
    Words arrivalState, state;
    std::vector<std::tuple<unsigned,unsigned,unsigned,double>> events;
    double work=0;
    unsigned publications=0, queries=0, solves=0;
    bool latePatch=false;
    bool futurePatch=false;
    bool futureArrival=false;
    bool attempted=false;
    unsigned supportSweeps=0, supportPublications=0;
    float wheelForce=0;
    bool crushed=false;
    float rebound=0;
};
HullReplay HullTransactionControl(bool proposed, bool forced, bool supported=false, bool compound=false,
                                  [[maybe_unused]] bool coupledWheel=false, bool opposedSupport=false) {
    PhysicsWorld physics;
    Check(physics.Init(),"hull transaction world initializes");
    const CompoundBox trailing{{-.5f,0,-.125f},{.05f,.05f,.05f}};
    const auto hull=compound
        ? physics.CreateDynamicCompoundBoxes({0,0,0},{{{0,0,0},{.25f,.25f,.25f}},trailing},1,0,.8f)
        : physics.CreateDynamicBox({0,0,0},{.25f,.25f,.25f},1,0,.8f);
    const auto wall=physics.CreateStaticBox({.5f,0,0},{.25f,2,2},0,.8f);
    const auto floor=physics.CreateStaticBox({0,-.5f,0},{2,.25f,2},0,0);
    if (supported) physics.SetConstraintSupports({{hull,floor,true}});
    const auto later=coupledWheel && !opposedSupport
        ? physics.CreateStaticBox({0,0,-.625f},{.25f,.25f,.25f},0,0)
        : physics.CreateStaticBox({0,.625f,0},{2,.25f,.25f},0,0);
    const auto future=physics.CreateStaticBox(
        {0,0,std::nextafter(.50f,std::numeric_limits<float>::infinity())},{2,.25f,.25f},0,0);
    physics.SetLinearVelocity(hull,{70,0,2});
    auto& native=*physics.m_impl;
    const auto hullSlot=FrozenSlot(hull);
    const auto wallSlot=FrozenSlot(wall);
    const auto laterSlot=FrozenSlot(later);
    const auto futureSlot=FrozenSlot(future);
    std::optional<FrozenWorld::HullArrivalTrial> proposal;
    if (proposed) {
        Shape contracted=coupledWheel && !opposedSupport
            ? Shape::Compound({{{.0625f,0,-.0625f},{.1875f,.25f,.3125f}}})
            : Shape::Compound({{{.0625f,.0625f,0},{.1875f,.3125f,.25f}}});
        if (compound) contracted.boxes.push_back(trailing);
        contracted.pivotOffset=native.bodies[hullSlot].shape.pivotOffset;
        // 0.125 m of prescribed box shortening at an 8192 N yield load.
        proposal.emplace(native,hullSlot,std::move(contracted),1024.0,forced);
    }
#if defined(JUDAS_EXPERIMENTAL_CHALLENGER)
    struct GroundedWheel {
        WheelInstance wheel;
        WheelInstance::TrialIteration scratch;
        unsigned sweeps=0, publications=0;
        static WheelInstance::TrialIteration::Body Input(BodyHandle handle,const RigidBody& body) {
            return {handle,body.position,body.linearVelocity,body.angularVelocity,body.inverseMass,
                    body.ResponseInertiaWorld()};
        }
    } support;
    if (coupledWheel) {
        support.scratch.chassis.handle=hull;
        support.scratch.ground.handle=floor;
        support.wheel.settings.chassis=1;
        support.wheel.settings.mount={0,.15f,0};
        support.wheel.settings.radius=.1f;
        support.wheel.PrepareInterval(physics,hull,dt);
        Check(support.wheel.state.contact && support.wheel.state.body.id==floor.id,
              "native hull fixture prepares a real wheel against its floor");
        if (proposal) proposal->supports.push_back({
            hull,floor,&support,
            [](void* data,const RigidBody& chassis,const RigidBody& ground,double arrival) {
                auto& local=*static_cast<GroundedWheel*>(data);
                // This test prepared the wheel at the same instant as the
                // wall contact. It cannot authorise a later root.
                if (arrival!=0) return false;
                local.scratch.chassis=GroundedWheel::Input(local.scratch.chassis.handle,chassis);
                local.scratch.ground=GroundedWheel::Input(local.scratch.ground.handle,ground);
                return local.wheel.BeginTrialIteration(local.scratch);
            },
            [](void* data,RigidBody& chassis,RigidBody& ground) {
                auto& local=*static_cast<GroundedWheel*>(data);
                local.scratch.chassis.linear=chassis.linearVelocity;
                local.scratch.chassis.angular=chassis.angularVelocity;
                local.scratch.ground.linear=ground.linearVelocity;
                local.scratch.ground.angular=ground.angularVelocity;
                const auto change=local.wheel.SolveTrialIteration(local.scratch);
                ++local.sweeps;
                chassis.linearVelocity=local.scratch.chassis.linear;
                chassis.angularVelocity=local.scratch.chassis.angular;
                ground.linearVelocity=local.scratch.ground.linear;
                ground.angularVelocity=local.scratch.ground.angular;
                return change;
            },
            [](const void* data) {
                const auto& local=*static_cast<const GroundedWheel*>(data);
                const double spin=local.scratch.state.angularVelocity;
                return .5*local.wheel.settings.spinInertia*spin*spin;
            },
            [](void* data) noexcept {
                auto& local=*static_cast<GroundedWheel*>(data);
                local.wheel.PublishTrialIteration(local.scratch);
                ++local.publications;
            }
        });
    }
#endif
    for (auto slot:native.aliveSlots) {
        auto& body=native.bodies[slot];
        body.motion.Begin(native.MakeHandle(slot).id,body.rigidBody,dt,true);
        body.rigidBody=body.motion.Evaluate(dt);
        native.InvalidateImpactPose(slot);
    }
    Check(native.PairTouches(hullSlot,wallSlot,0,0,0),"wall is actually touching at CCD entry");
    Check(!native.PairTouches(hullSlot,laterSlot,0,0,0),"second support is outside the original shape");
    Check(!native.PairTouches(hullSlot,futureSlot,0,0,0),"one-ULP future pair is geometrically separated");
    HullReplay result;
    physics.SetDebugObserver([&](const auto& trace){
        result.events.emplace_back(unsigned(trace.phase),trace.a,trace.b,trace.localTime);
        if(trace.phase!=PhysicsWorld::DebugPhase::ToiSelected)return;
        if ((trace.a==hull.id&&trace.b==future.id) ||
            (trace.a==future.id&&trace.b==hull.id))
            result.futureArrival |= trace.localTime>0;
    });
    struct ClearTrial { ~ClearTrial() { FrozenWorld::hullArrival = nullptr; } } clearTrial;
    native.hullArrival = proposal ? &*proposal : nullptr;
    native.Mk2Continuous(dt);
    native.FinishTouches();
    result.rebound=physics.GetLinearVelocity(hull).x;
#if defined(JUDAS_EXPERIMENTAL_CHALLENGER)
    result.supportSweeps=support.sweeps;
    result.supportPublications=support.publications;
    result.wheelForce=support.wheel.state.normalForce;
#endif

    const auto& finalShape=native.bodies[hullSlot].shape;
    result.crushed=finalShape.type==ShapeType::CompoundBoxes && finalShape.boxes[0].halfExtents.x==.1875f;
    if (native.hullArrival) {
        const auto& trial=*native.hullArrival;
        result.attempted=trial.attempted;
        result.work=trial.plasticWork;
        result.publications=trial.publications;
        result.queries=trial.queries;
        result.solves=trial.solves;
        result.latePatch=trial.discoveredLate;
        result.futurePatch=trial.admittedSlots.count(futureSlot)!=0;
    }
    const auto snapshot = [&] {
        auto state=Snapshot(physics);
        for (auto slot:native.aliveSlots) {
            const auto& body=native.bodies[slot];
            state.Double(double(body.impactTrajectoryRevision));
            state.Double(double(body.contactObservationRevision));
            state.Word(unsigned(body.shape.type));
            state.Vector(body.shape.halfExtents);
            state.Float(body.rigidBody.inverseMass);
            for (int column=0;column<3;++column)
                state.Vector(body.rigidBody.inverseInertiaLocal[column]);
        }
        state.Word(unsigned(native.contactCache.size()));
        for (const auto& entry:native.contactCache) {
            state.Word(entry.key.slotA);
            state.Word(entry.key.slotB);
            state.Word(entry.key.generationA);
            state.Word(entry.key.generationB);
            state.Word(unsigned(entry.key.partA));
            state.Word(unsigned(entry.key.partB));
            for (int axis=0;axis<3;++axis) state.Double(entry.localAnchorA[axis]);
            state.Vector(entry.normal);
            state.Float(entry.normalImpulse);
            state.Vector(entry.tangentImpulse);
            state.Float(entry.separation);
            state.Double(double(entry.observationRevisionA));
            state.Double(double(entry.observationRevisionB));
            state.Float(entry.macroSteadyNormal);
        }
        return state;
    };
    physics.SetDebugObserver({});
    result.arrivalState=snapshot();
    for (int tick=0;tick<4;++tick) physics.Step(dt);
    result.state=snapshot();
    return result;
}
void CheckHullTransaction() {
    const auto rigid=HullTransactionControl(false,false);
    const auto rejected=HullTransactionControl(true,true);
    Check(rejected.latePatch,"forced rejection occurs after late contact closure");
    Check(!rejected.crushed && rejected.work==0 && rejected.publications==0,
          "forced rejection leaves original material and geometry");
    Check(rejected.events==rigid.events && rejected.arrivalState.values==rigid.arrivalState.values &&
          rejected.state.values==rigid.state.values,
          "forced rejection matches independent rigid CCD order and follow-on state");
    const auto supportedRigid=HullTransactionControl(false,false,true);
    const auto supportedTrial=HullTransactionControl(true,false,true);
    Check(supportedTrial.attempted && !supportedTrial.crushed && supportedTrial.solves==0 &&
          supportedTrial.work==0 && supportedTrial.publications==0,
          "wheel-style external support prevents material publication");
    Check(supportedTrial.events==supportedRigid.events &&
          supportedTrial.arrivalState.values==supportedRigid.arrivalState.values &&
          supportedTrial.state.values==supportedRigid.state.values,
          "external support fallback matches independent supported rigid control");
    const auto accepted=HullTransactionControl(true,false);
    Check(accepted.crushed && std::abs(accepted.work-1024.0)<0.02 && accepted.publications==1,
          "accepted material work and the permanent shape publish once");
    Check(accepted.latePatch && !accepted.futurePatch && accepted.futureArrival,
          "late exact contact joins the trial and one-ULP arrival remains future");
    Check(accepted.rebound>rigid.rebound,
          "material work changes the actual first response");
    Check(accepted.queries<=20 && accepted.solves==3 && rejected.queries==accepted.queries &&
          rejected.solves==accepted.solves,"accepted and rejected trials have bounded work");
    const auto compound=HullTransactionControl(true,false,false,true);
    Check(compound.crushed && compound.latePatch && !compound.futurePatch &&
          compound.futureArrival && compound.publications==1 && std::abs(compound.work-1024.0)<0.02,
          "compound hull closes over child primitives, preserving late and future contact ordering");
#if defined(JUDAS_EXPERIMENTAL_CHALLENGER)
    const auto groundedRigid=HullTransactionControl(false,false,true,true,true);
    const auto groundedReject=HullTransactionControl(true,true,true,true,true);
    const auto grounded=HullTransactionControl(true,false,true,true,true);
    std::fprintf(stderr,"HULL-GROUNDED work_J=%.6f wheel_N=%.6f sweeps=%u publications=%u queries=%u solves=%u\n",
        grounded.work,grounded.wheelForce,grounded.supportSweeps,grounded.supportPublications,
        grounded.queries,grounded.solves);
    Check(grounded.supportSweeps>0 && grounded.supportPublications==1 && grounded.wheelForce>0 &&
          grounded.crushed && grounded.latePatch && !grounded.futurePatch &&
          std::abs(grounded.work-1024.)<.02,
          "real suspension participates in the compound contact solve and publishes once");
    Check(groundedReject.supportSweeps==grounded.supportSweeps && groundedReject.supportPublications==0 &&
          groundedReject.wheelForce==groundedRigid.wheelForce &&
          groundedReject.events==groundedRigid.events &&
          groundedReject.arrivalState.values==groundedRigid.arrivalState.values &&
          groundedReject.state.values==groundedRigid.state.values,
          "late rejection discards wheel and hull work and matches independent grounded rigid control");
    const auto pinnedRigid=HullTransactionControl(false,false,true,true,true,true);
    const auto pinned=HullTransactionControl(true,false,true,true,true,true);
    Check(pinned.supportSweeps>0 && pinned.supportPublications==0 && !pinned.crushed &&
          pinned.events==pinnedRigid.events && pinned.arrivalState.values==pinnedRigid.arrivalState.values &&
          pinned.state.values==pinnedRigid.state.values,
          "an opposed spring and hard contact that fail to close leave the rigid track untouched");
#endif
    std::printf("HULL-COMPOUND work_J=%.6f queries=%u solves=%u\n",compound.work,compound.queries,compound.solves);
    std::printf("HULL-TRANSACTION work_J=%.6f rigid_vx=%.6f crumple_vx=%.6f queries=%u solves=%u\n",
                accepted.work,rigid.rebound,accepted.rebound,accepted.queries,accepted.solves);
}
}
#if defined(JUDAS_EXPERIMENTAL_CHALLENGER)
void CheckNativePlasticSled() {
    struct Result {
        std::vector<Words> states;
        double retained=0;
        unsigned publications=0, proposals=0;
    };
    const auto replay=[](bool active,bool forced,float yaw,float skew,
                         float speed=19.f,bool parking=false,bool slowArrival=true) {
        PhysicsWorld world;
        Check(world.Init(),"plastic sled world initializes");
        const auto facing=glm::angleAxis(yaw,glm::vec3(0,1,0));
        const auto profile=Shape::Compound({{{-.24f,0,-.25f},{.235f,.14f,.25f}},
            {{.24f,0,-.247f},{.235f,.14f,.25f}},{{0,0,.25f},{.49f,.16f,.23f}}});
        const auto hull=world.CreateShape(profile,{glm::vec3(0),facing*glm::angleAxis(skew,glm::vec3(0,1,0))},
                                        true,1125.f,.3f,.1f);
        const auto wall=world.CreateStaticBox(facing*glm::vec3(0,0,-.735f),facing,{2,2,.125f},.3f,.1f);
        Check(hull.IsValid() && wall.IsValid(),"authored sled and barrier have real native bodies");
        world.SetLinearVelocity(hull,facing*glm::vec3(0,0,-speed));
        Result result;
        for (unsigned step=0;step<12;++step) {
            ChallengerHullClock clock;
            clock.physics=&world;
            clock.chassis=hull;
            clock.barrier=wall;
            clock.material=active;
            clock.forceReject=forced;
            clock.trace=std::getenv("JUDAS_NATIVE_PLASTIC_TRACE")!=nullptr;
            clock.plastic.restHalfDepth={.25,.25};
            clock.plastic.yieldLoad={270000.,300000.};
            if (parking) {
                clock.plastic.UseParkingBuffer();
                clock.plastic.slowArrival=slowArrival;
            }
            clock.advance=[](float,float){};
            clock.stage=[](const std::function<bool()>& solve)->std::function<void()> {
                // This authored sled has no secondary participants.
                if (!solve()) return {};
                return []{};
            };
            struct RestoreClock {
                ChallengerHullClock* previous;
                ~RestoreClock(){ ChallengerHullClock::active=previous; }
            } restore{ChallengerHullClock::active};
            ChallengerHullClock::active=&clock;
            world.Step(dt);
            result.publications+=clock.materialPublished;
            result.proposals+=clock.proposalStarted;
            Shape current;
            BodyTransform pose;
            Check(world.GetBodyShape(hull,current,pose,false),"sled keeps one authoritative compound");
            auto state=Snapshot(world);
            for (const auto& child:current.boxes) {
                state.Vector(child.localCenter);
                state.Vector(child.halfExtents);
            }
            result.states.push_back(std::move(state));
            result.retained=2*(.25-current.boxes[0].halfExtents.z);
        }
        return result;
    };
    // The default material is outside its initial envelope at parking speed.
    const auto standard=replay(true,false,0,0,4);
    const auto ordinaryCCD=replay(true,false,0,0,4,true,false);
    const auto soft=replay(true,false,0,0,4,true);
    const auto below=replay(true,false,0,0,1.5f,true);
    const auto above=replay(true,false,0,0,5.5f,true);
    const auto control=replay(false,false,0,0,4,true);
    const auto rollback=replay(true,true,0,0,4,true);
    std::fprintf(stderr,"PARKING standard_m=%.7f ordinary_ccd_m=%.7f soft_m=%.7f below_m=%.7f above_m=%.7f publications=%u\n",
                 standard.retained,ordinaryCCD.retained,soft.retained,below.retained,above.retained,soft.publications);
    Check(!standard.publications && !below.publications && !above.publications,
          "parking envelope and ordinary material keep unsupported arrivals rigid");
    Check(soft.publications>1 && soft.retained>ordinaryCCD.retained+.001 && soft.retained<=.375,
          "parking buffer retains bounded stroke on the original chassis");
    Check(rollback.proposals && !rollback.publications && rollback.retained==0,"parking rejection discards stroke");
    for (size_t i=0;i<control.states.size();++i)
        Check(control.states[i].values==rollback.states[i].values,"parking rollback restores rigid replay");
    const auto rigid=replay(false,false,0,0);
    const auto reject=replay(true,true,0,0);
    Check(rigid.states.size()==reject.states.size(),"sled rejection covers the whole replay");
    for (size_t i=0;i<rigid.states.size();++i)
        Check(rigid.states[i].values==reject.states[i].values,"sled forced rejection preserves rigid motion and geometry");
    Check(reject.publications==0 && reject.retained==0,"rejected sled publishes zero crush");
    const auto straight=replay(true,false,0,0);
    const auto angled=replay(true,false,.65f,.025f);
    std::fprintf(stderr,"NATIVE-PLASTIC-SLED straight_m=%.6f angled_m=%.6f publications=%u,%u\n",
                 straight.retained,angled.retained,straight.publications,angled.publications);
    Check(straight.publications>0 && straight.retained>.03,"authored sled yields on its two staggered front zones");
    Check(angled.publications>0 && angled.retained>.015,"rotated barrier and oblique authored sled yield in native contact");
}
#endif

static void CheckSparseBatchReset() {
    FrozenWorld::CCDQueryStorage lane;
    auto caches={&lane.impactPoseSamples,&lane.impactAnchorSamples};
    for (auto* cache : caches) {
        cache->resize(16);
        for (auto& sample : *cache) {
            sample.time=sample.boundStart=0;
            sample.tightValid=true;
        }
    }
    lane.impactPoseEvaluations=42;
    const unsigned first[]={3,7,7,20};
    lane.ResetPairBatch(first,4);
    Check(!lane.impactPoseEvaluations,"sparse reset clears lane counters");
    const auto invalid=[](const auto& s) {
        return std::isnan(s.time) && std::isnan(s.boundStart) && !s.tightValid;
    };
    for (auto* cache : caches) {
        Check(invalid((*cache)[3]) && invalid((*cache)[7]),"both endpoints lose prior poses and bounds");
        Check((*cache)[5].tightValid,"unrelated slots are untouched");
        cache->resize(21);
        Check(invalid((*cache)[20]),"new endpoint starts invalid");
    }
    const unsigned next[]={5,20};
    lane.ResetPairBatch(next,2);
    for (auto* cache : caches)
        Check(invalid((*cache)[5]),"a later batch invalidates its own endpoints");
    lane.Reset();
    for (auto* cache : caches)
        Check(std::all_of(cache->begin(),cache->end(),invalid),"sensor reset covers the whole lane");
}

int main(){try{
    CheckSparseBatchReset();
    CheckHullTransaction();
#if defined(JUDAS_EXPERIMENTAL_CHALLENGER)
    CheckNativePlasticSled();
    if (std::getenv("JUDAS_NATIVE_PLASTIC_ONLY")) return 0;
#endif
    // Current production algorithms are authoritative. No historical eager
    // solver or contact-cadence switch is retained just for this regression.
    SavedEnvironment depth("JUDAS_PROFILE_DEPTH","1");
    JobSystem jobs(3);
    CheckResidentHullQueries(jobs);
    const auto eagerCapsules=FrozenControl(jobs,1,9,true);
    Check(!eagerCapsules.deferred,"debug observer retains eager capsule searches");
    for(unsigned lanes:{1u,2u,4u}){
        const auto scheduled=FrozenControl(jobs,lanes,9);
        Check(scheduled.deferred && scheduled.prepared,"capsule future survives to the barrier");
        Check(scheduled.state.values==eagerCapsules.state.values,
              "capsule deferral preserves ordered impulses, motion and history");
    }
    const auto eagerFrontier=FrozenControl(jobs,1,10,true);
    for(unsigned lanes:{1u,2u,4u}){
        const auto scheduled=FrozenControl(jobs,lanes,10);
        Check(scheduled.flushes>=16 && scheduled.prepared>=16,
              "many simultaneous redirects retain an independent future frontier");
        Check(lanes==1 ? scheduled.largestBatch==0 : scheduled.largestBatch>=16,
              "only the multi-lane path batches the surviving capsule futures");
        Check(scheduled.state.values==eagerFrontier.state.values,
              "dirty slots and frozen searches preserve eager impulse and motion order");
    }
    std::array<std::size_t,5> helperCoverage{};
    std::size_t lazyDeferred=0,lazyFlushes=0;
    for(unsigned kind=0;kind<9;++kind){
        const auto reference=Run(jobs,1,kind);
        Check(reference.helperJobs==0&&reference.helperRoots==0,"one lane retains serial geometry publication");
        lazyDeferred+=reference.lazyDeferred;lazyFlushes+=reference.lazyFlushes;
        for(unsigned lanes:{2u,4u})for(unsigned repeat=0;repeat<2;++repeat){
            const auto current=Run(jobs,lanes,kind);
            Check(current.steps.size()==reference.steps.size(),"matched runs cover the same fixed intervals");
            for(std::size_t step=0;step<reference.steps.size();++step){
                if(current.steps[step].values!=reference.steps[step].values)
                    throw std::runtime_error("query workers changed exact physical/contact/motion/history state at case "+
                        std::to_string(kind)+" step "+std::to_string(step)+" lanes "+std::to_string(lanes));
                Check(current.steps[step].Hash()==reference.steps[step].Hash(),"exact per-step physical hash matches current serial scheduling");
            }
            if(current.helperJobs&&current.helperRoots&&current.submitted&&current.actualLanes==lanes)
                ++helperCoverage[lanes];
            lazyDeferred+=current.lazyDeferred;lazyFlushes+=current.lazyFlushes;
        }
    }
    for(unsigned kind=0;kind<7;++kind){
        const auto reference=FrozenControl(jobs,1,kind);
        // The observer requests each observation, including those that would
        // normally be reused while independent pairs resolve at the same time.
        const auto observed=FrozenControl(jobs,1,kind,true);
        Check(observed.reused==0 && observed.state.values==reference.state.values,
              "deferred starts preserve ordered motion, touch history and impulses");
        Check(reference.reused>0,"unchanged deferred start actually reused");
        if(kind>=5)
            Check(reference.prepared>256 && reference.largestBatch==0 && observed.prepared==0,
                  "serial mixed roots reuse exact starts while observed queries run in full");
        lazyDeferred+=reference.deferred;lazyFlushes+=reference.flushes;
        for(unsigned lanes:{2u,4u})for(unsigned repeat=0;repeat<2;++repeat){
            const auto current=FrozenControl(jobs,lanes,kind);
            if(kind>=5)
                Check(current.largestBatch>256 && current.prepared==reference.prepared,
                      "wide mixed batch consumes the same prepared starts as the owner");
            if(kind==6)
                Check(current.largestBatch==FrozenWorld::kMaxInitialContactPairs &&
                      current.prepared>current.largestBatch,
                      "worker budget leaves real collisions for the serial tail");
            Check(current.reused==reference.reused,"same deferred starts across worker counts");
            Check(current.state.values==reference.state.values,
                "frozen immediate/future ordering preserves exact physical and impulse state across workers");
            lazyDeferred+=current.deferred;lazyFlushes+=current.flushes;
        }
    }
    // Overlap-only controls need not expose independent work. Require genuine
    // helpers in representative suite cases, rather than in every tiny scene.
    for(unsigned lanes:{2u,4u})
        Check(helperCoverage[lanes]>0,"actual helper roots cover two/four-lane query configurations");
    Check(lazyDeferred>0&&lazyFlushes>0,"production scheduling actually retained future roots while immediate arrivals ran");
    std::printf("SUMMARY checks=%u failures=0 deferred=%zu immediate_flushes=%zu\n",checks,lazyDeferred,lazyFlushes);return 0;
}catch(const std::exception& error){std::fprintf(stderr,"FAIL after %u checks: %s\n",checks,error.what());return 1;}}
