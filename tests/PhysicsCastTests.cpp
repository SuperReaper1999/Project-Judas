#include "CollisionGeometry.h"
#include "PhysicsWorld.h"
#include "RadialTerrain.h"
#include <glm/gtc/quaternion.hpp>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <stdexcept>
int checks=0,failures=0;
void Check(bool ok,const char* name){++checks;if(!ok)++failures;std::printf("%s %s\n",ok?"PASS":"FAIL",name);}
bool Near(float a,float b){return std::abs(a-b)<3e-5f;}
void TestAxialBodies(){
    const auto cylinder=Shape::Cylinder(.5f,1);
    const auto capsule=Shape::Capsule(.5f,.5f);
    for(const auto &shape:{cylinder,capsule}){
        const auto mass=ShapeMassProperties(shape);
        const bool flat=shape.type==ShapeType::Cylinder;
        const double pi=std::acos(-1.);
        Check(std::abs(mass.volume-(flat?pi/2:5*pi/12))<1e-10,"axial volume");
        Check(std::abs(mass.inertia[1][1]-(flat?pi/16:pi/32+pi/60))<1e-10,"axial inertia");
        PhysicsWorld w;w.Init();
        BodyTransform origin{{3,0,0},{1,0,0,0}};
        auto body=w.CreateShape(shape,origin,false,0,.6f,0);
        Shape invalid=shape;invalid.radius=0;
        bool rejected=false;
        try {w.CreateShape(invalid,origin,true,1,.6f,0);}
        catch(const std::invalid_argument&){rejected=true;}
        Check(rejected&&w.AliveBodyCount()==1,"invalid axial body rejected before insertion");
        bool truncated=false;
        auto overlap=w.OverlapShape(shape,origin,{},4,truncated);
        Check(overlap.size()==1&&!truncated&&overlap.front().id==body.id,"coincident axial overlap");
        auto ray=w.Raycast({3,2,0},{0,-1,0},3);
        Check(ray.hit&&ray.shape==shape.type&&Near(ray.distance,1),"axial end ray");
        Check(!w.Raycast({3.4f,2,.4f},{0,-1,0},3).hit,"circular footprint excludes box corners");
        BodyTransform p{{0,0,0},{1,0,0,0}};
        auto sweep=w.CylinderCast(p,.25f,.5f,{1,0,0},4);
        Check(sweep.hit&&Near(sweep.distance,2.25f)&&Near(sweep.point.x,2.5f),"cylinder sweep and surface witness");
        auto round=w.CapsuleCast(p,.25f,.5f,{1,0,0},4);
        Check(round.hit&&Near(round.distance,2.25f),"capsule sweep");
        auto sphere=w.SphereCast({3,3,0},.25f,{0,-1,0},4);
        Check(sphere.hit&&Near(sphere.distance,1.75f),"sphere sweep against axial end");
        Check(w.SetMotionType(body,BodyMotionType::Kinematic,2,false)&&
              w.SetKinematicVelocity(body,{.1f,0,0},{0,.5f,0}),"kinematic axial motion");
        w.Step(1.f/60);
        Check(w.GetTransform(body).position.x>3&&w.SetMotionType(body,BodyMotionType::Static,2,false),"axial kinematic publication");
        w.SetBodySensor(body,true);
        auto moving=w.CreateDynamicSphere({3,.2f,0},.2f,1,.6f,0);
        w.Step(1.f/60);
        Check(!w.LastStepTouchEvents().empty()&&w.LastStepTouchEvents().front().sensor&&
              glm::length(w.GetLinearVelocity(moving))==0,"axis sensor reports without response");
        for(float bounce:{0.f,.5f}) {
            PhysicsWorld spin;spin.Init();
            spin.CreateStaticSphere({.75f,.5f,0},.12f,.5f,bounce);
            auto spinner=spin.CreateShape(shape,{{0,0,0},{1,0,0,0}},true,1,.5f,bounce);
            spin.SetAngularVelocity(spinner,{0,0,-70});
            spin.Step(1.f/60);
            Check(spin.LastStepStats().contactPoints>0&&spin.GetAngularVelocity(spinner).z>-69&&
                  glm::length(spin.GetLinearVelocity(spinner))>1,
                  "rotating axial body transfers momentum outside its initial footprint");
            if(bounce>0) Check(spin.LastStepStats().impactEvents>0,"rotating rebound records an impact");
        }
        PhysicsWorld drop;drop.Init();
        drop.CreateStaticBox({0,-.05f,0},{5,.05f,5},.6f,0);
        auto falling=drop.CreateShape(shape,{{1,2,0},{1,0,0,0}},true,1,.6f,0);
        drop.SetLinearVelocity(falling,{0,-300,0});
        drop.Step(1.f/60);
        Check(drop.GetTransform(falling).position.y>.97f&&drop.GetLinearVelocity(falling).y>-1,"axial CCD through thin floor");
        for(int i=0;i<120;++i){
            drop.ApplyLinearAcceleration(falling,{0,-9.81f,0},1.f/60);
            drop.Step(1.f/60);
        }
        Check(std::abs(drop.GetTransform(falling).position.y-1)<.005f,"axial support settles on floor");
    }
}
int main(){
 TestAxialBodies();
 PhysicsWorld world;world.Init();auto far=world.CreateStaticSphere({8,0,0},1,0,0);
 auto box=world.CreateStaticBox({4,0,0},{1,1,1},0,0);auto before=world.GetTransform(box);
 auto hit=world.Raycast({0,0,0},{5,0,0},10);Check(hit.hit&&hit.body.id==box.id&&Near(hit.distance,3)&&Near(hit.fraction,.3f),"nearest ray / normalized direction / fraction");
 Check(glm::length(hit.point-glm::vec3(3,0,0))<3e-5f&&glm::length(hit.normal-glm::vec3(-1,0,0))<3e-5f,"ray surface point and outward normal");
 Check(!world.Raycast({0,4,0},{1,0,0},10).hit,"ray miss");
 Check(!world.Raycast({0,0,0},{1,0,0},2.9f).hit,"maximum distance clips hit");
 PhysicsQueryFilter filter;filter.ignoredBodies={box};hit=world.Raycast({0,0,0},{1,0,0},10,filter);
 Check(hit.hit&&hit.body.id==far.id&&Near(hit.distance,7),"ignored generation-aware body");
 world.SetCollisionFilter(box,2,0);world.SetBodyTags(box,CategoryBit(3));filter={};filter.includeLayers=CategoryBit(2);filter.requiredTags=CategoryBit(3);
 Check(world.Raycast({0,0,0},{1,0,0},10,filter).body.id==box.id,"layer and required tag filter independent of physical mask");
 filter.excludedTags=CategoryBit(3);Check(!world.Raycast({0,0,0},{1,0,0},10,filter).hit,"excluded tag");filter={};filter.excludeLayers=CategoryBit(2);
 Check(world.Raycast({0,0,0},{1,0,0},10,filter).body.id==far.id,"excluded layer");
 world.SetBodyEnabled(box,false);Check(world.Raycast({0,0,0},{1,0,0},10).body.id==far.id,"disabled collider omitted");world.SetBodyEnabled(box,true);
 world.SetBodySensor(box,true);Check(world.Raycast({0,0,0},{1,0,0},10).body.id==far.id,"sensor opt-in");filter={};filter.includeSensors=true;
 Check(world.Raycast({0,0,0},{1,0,0},10,filter).body.id==box.id,"sensor explicitly queried");world.SetBodySensor(box,false);
 hit=world.SphereCast({0,0,0},.5f,{1,0,0},10);Check(hit.body.id==box.id&&Near(hit.distance,2.5f)&&Near(hit.point.x,3),"sphere cast surface witness");
 hit=world.CapsuleCast({{0,0,0},{1,0,0,0}},.25f,.75f,{1,0,0},10);Check(hit.body.id==box.id&&Near(hit.distance,2.75f),"independent capsule dimensions (no player shape needed)");
 hit=world.BoxCast({{0,0,0},{1,0,0,0}},{.5f,.5f,.5f},{1,0,0},10);Check(hit.body.id==box.id&&Near(hit.distance,2.5f)&&Near(hit.point.x,3),"box cast robust SAT and target surface witness");
 hit=world.BoxCast({{0,0,0},{1,0,0,0}},{.5f,.5f,.5f},{1,0,0},10,filter);Check(Near(hit.distance,2.5f),"box filtering shared");
 auto rotated=world.CreateStaticBox({0,0,-5},glm::angleAxis(glm::radians(45.f),glm::vec3(0,1,0)),{1,1,1},0,0);
 hit=world.Raycast({0,0,0},{0,0,-1},10);Check(hit.body.id==rotated.id&&Near(hit.distance,5-std::sqrt(2.f)),"rotated box analytic ray");
 hit=world.SphereCast({0,0,0},.5f,{0,0,-1},10);Check(hit.body.id==rotated.id&&Near(hit.distance,5-std::sqrt(2.f)-.5f),"sphere against rotated box corner");
 auto after=world.GetTransform(box);Check(before.position==after.position&&before.rotation==after.rotation&&world.GetLinearVelocity(box)==glm::vec3(0),"queries leave pose and velocity unchanged");
 auto inside=world.Raycast({4,0,0},{1,0,0},0);Check(inside.hit&&inside.initialOverlap&&inside.distance==0,"zero distance initial overlap");
 auto thin=world.CreateStaticBox({20,0,0},{.0001f,1,1},0,0);hit=world.Raycast({10,0,0},{1,0,0},10000);Check(hit.body.id==thin.id&&Near(hit.distance,9.9999f),"long ray cannot skip thin box");
 world.DestroyBody(box);auto replacement=world.CreateStaticSphere({4,0,0},.5f,0,0);filter={};filter.ignoredBodies={box};
 Check(replacement.id!=box.id&&world.Raycast({0,0,0},{1,0,0},10,filter).body.id==replacement.id,"stale ignore cannot suppress reused slot");
 bool invalid=false;try{world.Raycast({0,0,0},{0,0,0},10);}catch(const std::invalid_argument&){invalid=true;}Check(invalid,"invalid direction rejected");
 auto terrain=std::make_shared<RadialTerrain>(2,[](const glm::vec3&){return 0.f;},0);
 auto ground=world.CreateStaticTerrain({0,10,0},{1,0,0,0},terrain,0,0);
 hit=world.Raycast({0,15,0},{0,-1,0},6);Check(hit.body.id==ground.id&&Near(hit.distance,3)&&Near(hit.point.y,12)&&Near(hit.normal.y,1),"real radial terrain ray / independent flat elevation oracle");
 hit=world.SphereCast({0,15,0},.25f,{0,-1,0},6);Check(hit.body.id==ground.id&&Near(hit.distance,2.75f),"radial terrain sphere cast");
 hit=world.CapsuleCast({{0,15,0},{1,0,0,0}},.25f,.5f,{0,-1,0},6);Check(hit.body.id==ground.id&&Near(hit.distance,2.25f),"radial terrain capsule samples");
 hit=world.CylinderCast({{0,15,0},{1,0,0,0}},.25f,.5f,{0,-1,0},6);
 Check(hit.body.id==ground.id&&Near(hit.distance,2.5f)&&Near(hit.point.y,12),"flat radial cap has no capsule extension");
 const auto side=glm::angleAxis(glm::radians(90.f),glm::vec3(0,0,1));
 hit=world.CylinderCast({{0,15,0},side},.25f,.5f,{0,-1,0},6);
 Check(hit.body.id==ground.id&&Near(hit.distance,2.75f),"rotated radial cylinder barrel");
 hit=world.CylinderCast({{.55f,15,0},{1,0,0,0}},.25f,.5f,{0,-1,0},6);
 Check(hit.body.id==ground.id&&Near(hit.distance,4.5f-std::sqrt(4.f-.09f)),"off-axis radial rim");
 Check(world.CylinderCast({{0,12,0},side},.25f,.5f,{1,0,0},0).initialOverlap,"radial initial overlap");
 for(auto kind:{ShapeType::Cylinder,ShapeType::Capsule}) {
    PhysicsWorld parts;parts.Init();
    CompoundBox child{{1,0,0},{0,.5f,0}};
    child.key=36;child.type=kind;child.radius=.25f;child.rotation=side;
    auto compound=Shape::Compound({child});
    const auto props=ShapeMassProperties(compound);
    const auto individual=ShapeMassProperties(kind==ShapeType::Cylinder?Shape::Cylinder(.25f,.5f):Shape::Capsule(.25f,.5f));
    Check(glm::length(props.center-glm::dvec3(1,0,0))<1e-6&&std::abs(props.inertia[0][0]-individual.inertia[1][1])<1e-6,"rotated compound centre and inertia");
    auto body=parts.CreateShape(compound,{{0,0,0},side},true,2,.4f,0);
    auto cast=parts.Raycast({0,4,0},{0,-1,0},5);
    Check(cast.body.id==body.id&&Near(cast.distance,kind==ShapeType::Cylinder?2.5f:2.25f),"compound parent and child rotations");
    parts.SetBodySensor(body,true);
    Check(!parts.Raycast({0,4,0},{0,-1,0},5).hit,"compound axial sensor filtering");
    parts.SetBodySensor(body,false);
    parts.CreateStaticBox({0,-1,0},{3,.02f,3},.5f,0);
    parts.SetLinearVelocity(body,{0,-200,0});
    parts.Step(1.f/60);
    const auto pose=parts.GetTransform(body);
    const auto center=pose.position+pose.rotation*child.localCenter;
    Check(center.y>-.5f && parts.LastStepStats().contactPoints>0,"compound axial thin floor CCD");
 }
 world.Shutdown();world.Init();for(int x=0;x<32;++x)for(int z=0;z<32;++z)world.CreateStaticBox({float(x*4),0,float(z*4)},{.5f,.5f,.5f},0,0);
 PhysicsCastStats stats;auto start=std::chrono::steady_clock::now();unsigned total=0;
 for(int i=0;i<10000;++i){world.Raycast({-2,0,0},{1,0,0},130,{},&stats);total+=stats.primitivesTested;}
 double rays=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();start=std::chrono::steady_clock::now();
 for(int i=0;i<10000;++i)world.SphereCast({-2,0,0},.25f,{1,0,0},130);
 double spheres=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
 Check(stats.broadphaseCandidates==32&&total==320000,"real broadphase limits 1024-body world to 32 ray candidates");
 std::printf("PERF 10000 rays %.6f ms; 10000 sphere casts %.6f ms; candidates %u / 1024\n",rays,spheres,stats.broadphaseCandidates);
 std::printf("SUMMARY %d checks %d failures\n",checks,failures);return failures?1:0;
}
