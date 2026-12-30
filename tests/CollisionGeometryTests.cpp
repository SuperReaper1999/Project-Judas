#include "CollisionAsset.h"
#include "CollisionGeometry.h"
#include "PhysicsWorld.h"
#include "CharacterMotor.h"
#include "UniformGravity.h"
#include "RadicalGravity.h"
#include "CollisionAuthoring.h"
#include "Deformable.h"
#include <glm/gtc/matrix_transform.hpp>
#include <fstream>
#include <chrono>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <glm/gtc/quaternion.hpp>
namespace {
unsigned checks=0;
void require(bool condition,const char* message){++checks;if(!condition)throw std::runtime_error(message);}
MeshData cube(){MeshData m;for(int z:{-1,1})for(int y:{-1,1})for(int x:{-1,1}){MeshVertex v;v.position={float(x),float(y),float(z)};m.vertices.push_back(v);}m.indices={0,4,6,0,6,2,1,3,7,1,7,5,0,1,5,0,5,4,2,6,7,2,7,3,0,2,3,0,3,1,4,5,7,4,7,6};return m;}
void checkTriangleResponseCone(){
 // A thin box overlaps a finite wall's lower edge by about 9 cm. Its
 // independently projected minimum translation is sideways, even when the
 // box's face normal has a small backward component. Snapping that axis to
 // the wall face would instead create about 22 cm of face penetration.
 const std::array<glm::vec3,3> vertices{{{0,-1,-1},{0,-1,1},{0,1,-1}}};
 const double boundary=std::atan(1.); // equal backward and tangential components
 for(bool twoSided:{false,true})for(bool reverseWinding:{false,true}){
  MeshData source;for(auto p:vertices){MeshVertex v;v.position=p;source.vertices.push_back(v);}
  source.indices=reverseWinding?std::vector<uint32_t>{0,2,1}:std::vector<uint32_t>{0,1,2};
  CollisionCookSettings settings;settings.convex=false;settings.twoSided=twoSided;
  CollisionAsset cooked;std::string error;require(CookCollision(source,settings,cooked,error),"normal-cone finite wall independently cooks");
  for(bool rotated:{false,true}){
   const auto frame=rotated?glm::angleAxis(.79f,glm::normalize(glm::vec3(1,2,-3))):glm::quat(1,0,0,0);
   const auto r=glm::mat3_cast(glm::normalize(glm::dquat(frame)));const auto front=r*glm::dvec3(-1,0,0);
   PrimitivePose wall;wall.shape=Shape::Cooked(std::make_shared<CollisionAsset>(cooked),"finite wall response fixture");wall.parentOrientation=frame;
   for(double angle:{0.,-.002,-.2,-.6,-boundary+.01,-boundary-.01,-1.1})for(double margin:{-.05,0.,.02}){
    PrimitivePose box;box.shape=Shape::Box({.23f,.4f,.1f});box.parentPosition=frame*glm::vec3(-.01f,-.5f,-1.01f);box.parentOrientation=frame*glm::angleAxis(float(angle),glm::vec3(0,1,0));
    auto contacts=CookedContacts(box,wall,margin);const bool allowed=!reverseWinding||twoSided;
    require(bool(contacts.count)==allowed,"one-sided winding culls backside; two-sided finite overlap survives");
    require(CookedHasContacts(box,wall,margin)==bool(contacts.count),"normal-cone Boolean truth agrees with real manifold");
    if(!allowed)continue;
    const auto bodyRotation=glm::mat3_cast(glm::normalize(glm::dquat(box.parentOrientation)));
    const glm::dvec3 lateral=-bodyRotation[2];
    const bool backwardDominates=-glm::dot(lateral,front)>std::sqrt(.5);
    const auto expected=backwardDominates?front:lateral;
    // Independent projection of the eight body vertices and three triangle
    // vertices; this oracle does not call SAT or its contact normal chooser.
    double minimum=INFINITY,maximum=-INFINITY;
    for(int z:{-1,1})for(int y:{-1,1})for(int x:{-1,1}){auto p=glm::dvec3(box.parentPosition)+bodyRotation*(glm::dvec3(x,y,z)*glm::dvec3(box.shape.halfExtents));minimum=std::min(minimum,glm::dot(p,expected));}
    for(auto p:vertices)maximum=std::max(maximum,glm::dot(r*glm::dvec3(p),expected));
    const double projectedGap=minimum-maximum;
    if(!rotated&&!twoSided&&!reverseWinding&&margin==0)std::cout<<"NORMAL_CONE angle="<<angle<<" expected_gap="<<projectedGap<<" actual_gap="<<contacts.points[0].signedSeparation<<" normal="<<contacts.points[0].preciseNormal.x<<","<<contacts.points[0].preciseNormal.y<<","<<contacts.points[0].preciseNormal.z<<"\n";
    for(int i=0;i<contacts.count;++i){const auto& c=contacts.points[i];
     require(glm::length(c.preciseNormal-expected)<1e-6,"lateral SAT normal survives unless backward component dominates");
     require(backwardDominates?c.signedSeparation>=projectedGap-1e-6:std::abs(c.signedSeparation-projectedGap)<1e-6,"lateral depth remains its finite projection; deep face witnesses retain real clipped depths");
    }
    auto reversed=CookedContacts(wall,box,margin);
    require(reversed.count==contacts.count&&glm::length(reversed.points[0].preciseNormal+contacts.points[0].preciseNormal)<1e-7,"reversed pair order preserves response cone and depth");
   }
   // The box still crosses the infinite wall plane, but a full metre gap to
   // the finite triangle's edge is a miss for positive and negative margins.
   PrimitivePose outside;outside.shape=Shape::Box({.23f,.4f,.1f});outside.parentPosition=frame*glm::vec3(-.01f,-.5f,-2);outside.parentOrientation=frame*glm::angleAxis(-.002f,glm::vec3(0,1,0));
   for(double margin:{-.01,0.,.1})require(!CookedContacts(outside,wall,margin).count&&!CookedHasContacts(outside,wall,margin),"normal correction cannot invent a contact beyond a finite triangle edge");
  }
 }
}
}
int main(){try{
 checkTriangleResponseCone();
 const auto temporary=std::filesystem::temp_directory_path()/("judas-m78-collision-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
 std::filesystem::create_directories(temporary);
 const auto file=[&](const char* name){return (temporary/name).string();};
 // A junction clipped at a projection boundary can leave a narrow adjacent
 // triangle. Side distances straddle 1e-9 while the dihedral is unchanged.
 for(bool reverse:{false,true}){
    MeshData crease;
    for(auto p:{glm::vec3(0),glm::vec3(0,0,1),glm::vec3(1,0,0),glm::vec3(-1e-5,-4e-10,0)})
        crease.vertices.push_back({p});
    crease.indices={0,1,2,1,0,3};
    if(reverse)std::rotate(crease.indices.begin(),crease.indices.begin()+3,crease.indices.end());
    CollisionAsset cooked,check;
    std::string why;
    if(!CookCollision(crease,{},cooked,why) ||
       !SaveCollisionAsset(file("seam.judascollision"),cooked,why))throw std::runtime_error("seam: "+why);
    require(cooked.faces[0].active[0] && cooked.faces[1].active[0],"convex seam independent of triangle order");
    auto bad=cooked;
    bad.faces[0].active[0]=bad.faces[1].active[0]=false;
    require(!SaveCollisionAsset(file("seam.judascollision"),bad,why),"wrong edge flags still fail");
    require(LoadCollisionAsset(file("seam.judascollision"),check,why) && check.faces[0].active[0],
            "last good seam retained after failed validation");
 }
 std::string error;CollisionAsset asset;CollisionCookSettings settings;settings.convex=true;
 if(!CookCollision(cube(),settings,asset,error))throw std::runtime_error(error);require(true,"convex cook");require(std::abs(asset.volume-8)<1e-8,"cube convex volume");require(glm::length(asset.centerOfMass)<1e-8,"cube convex COM");require(std::abs(asset.unitInertia[0][0]-16./3)<1e-8,"analytic cube inertia");
 require(SaveCollisionAsset(file("judas-m64-test.judascollision"),asset,error),error.c_str());CollisionAsset loaded;require(LoadCollisionAsset(file("judas-m64-test.judascollision"),loaded,error),error.c_str());require(loaded.faces.size()==asset.faces.size(),"cook roundtrip");
 auto shared=std::make_shared<CollisionAsset>(asset);Shape hull=Shape::Cooked(shared,"fixture");RigidBody body;body.position={0,0,0};body.orientation={1,0,0,0};auto pose=PrimitiveAt(hull,body,0);auto point=PointGeometry({0,0,0},pose);require(point.valid&&point.contains&&std::abs(point.gap-1)<1e-8,"inside nearest surface distinct from contains");
 PhysicsWorld world;world.Init();auto h=world.CreateShape(hull,{{0,0,0},{1,0,0,0}},false,0,.5,0);auto hit=world.Raycast({0,0,5},{0,0,-1},10);require(hit.hit&&hit.body.id==h.id&&std::abs(hit.distance-4)<1e-5,"hull ray exact face");auto sphere=world.SphereCast({0,0,5},.5,{0,0,-1},10);require(sphere.hit&&std::abs(sphere.distance-3.5)<1e-4,"hull sphere cast");
 settings.convex=false;MeshData plane;for(auto p:{glm::vec3(-10,0,-10),glm::vec3(10,0,-10),glm::vec3(10,0,10),glm::vec3(-10,0,10)}){MeshVertex v;v.position=p;plane.vertices.push_back(v);}plane.indices={0,2,1,0,3,2};if(!CookCollision(plane,settings,loaded,error))throw std::runtime_error(error);require(true,"plane cook");require(!loaded.faces[0].active[0],"coplanar diagonal inactive");Shape mesh=Shape::Cooked(std::make_shared<CollisionAsset>(loaded),"plane");auto floor=world.CreateShape(mesh,{{0,-3,0},{1,0,0,0}},false,0,.5,0);auto ray=world.Raycast({5,0,5},{0,-1,0},10);require(ray.hit&&ray.body.id==floor.id&&std::abs(ray.distance-3)<1e-5,"mesh ray real triangle");require(!world.Raycast({5,-4,5},{0,1,0},.5).hit,"one sided mesh backface");
 // Exact live pile poses. Near-coplanar rim triangles used to produce
 // duplicate horizon edges on expansion 13 of the penetration query.
 {
    PrimitivePose a,b;
    a.shape=b.shape=Shape::Cylinder(.3f,.3f);
    a.parentPosition={-0x1.340826p+0f,0x1.d6ba4cp-1f,0x1.446a24p+3f};
    a.parentOrientation={0x1.ff1662p-1f,0x1.f3327p-7f,-0x1.d4e768p-5f,-0x1.dddbccp-8f};
    b.parentPosition={-0x1.1c8c12p+0f,0x1.cb001cp-1f,0x1.579ad8p+3f};
    b.parentOrientation={0x1.ffd41ap-1f,0x1.904036p-9f,-0x1.9e5be8p-6f,-0x1.2c051ap-8f};
    auto query=[](const PrimitivePose& a,const PrimitivePose& b){
        return AxialDistance(a.shape,PrimitiveCenter(a),PrimitiveRotation(a),b,0);
    };
    auto left=query(a,b),right=query(b,a);
    require(left.contains&&right.contains&&std::abs(left.gap+.00037021)<1e-8&&
            std::abs(left.gap-right.gap)<1e-9&&glm::dot(left.normal,right.normal)<-.99999,
            "tilted cylinder rim maintains a closed horizon in both orders");
    // Nearly touching cap against a level cap, with the exact axes at impact.
    b.parentPosition={0x1.33d70ap+2f,0x1.e3d25cp-1f,0x1.9eb852p+3f};
    b.parentOrientation={1,0,0,0};
    auto cap=AxialDistance(a.shape,{0x1.33da82p+2,0x1.5dd4d8p-2,0x1.9ec41p+3},
        glm::dmat3(
            {0x1.fff98835dcc23p-1,-0x1.4586ad3d902dp-7,-0x1.a96d180a61853p-16},
            {0x1.4586ad3d99b36p-7,0x1.fff7d2fcd6fdfp-1,0x1.4e8d7ff5241cdp-8},
            {-0x1.a96cfae33f001p-16,-0x1.4e8d7ff5492f3p-8,0x1.fffe4ac6fa3bbp-1}),b,0);
    require(cap.contains&&std::abs(cap.gap)<1e-7,"near-tangent cap keeps a connected horizon");
 }
 // Face separation must account for margin, rotation and large translations.
 for(float origin:{0.f,8192.f})for(float angle:{0.f,.63f}){
    PrimitivePose limb,box;
    limb.shape=Shape::Capsule(.25f,.5f);
    box.shape=Shape::Box({.5f,.5f,.5f});
    const auto q=glm::angleAxis(angle,glm::normalize(glm::vec3(1,2,3)));
    limb.parentOrientation=box.parentOrientation=q;
    box.parentPosition={origin,origin,origin};
    for(float gap:{-.01f,.01f,.04f}){
        limb.parentPosition=box.parentPosition+q*glm::vec3(.75f+gap,0,0);
        for(float margin:{0.f,.02f}){
            const bool expected=gap<margin;
            require((AxialContacts(limb,box,margin).count>0)==expected &&
                    (AxialContacts(box,limb,margin).count>0)==expected,
                    "capsule face separation retains signed margin in both orientations");
        }
    }
 }
 for(auto shape:{Shape::Cylinder(.5f,.5f),Shape::Capsule(.5f,.5f)}){
    RigidBody axial;axial.orientation={1,0,0,0};
    const bool cylinder=shape.type==ShapeType::Cylinder;
    const float height=cylinder?.5f:1;
    for(const auto& other:{mesh,hull,Shape::Box({1,1,1}),Shape::Sphere(1),Shape::Capsule(.5f,.5f),Shape::Cylinder(.5f,1)}){
        float level=(other.type==ShapeType::TriangleMesh?0:1)+height;
        axial.position={0,level+.01f,0};
        require(!ComputeContacts(shape,axial,other,body).count,"separation beyond the axial support");
        axial.position.y=level-.01f;
        auto ab=ComputeContacts(shape,axial,other,body),ba=ComputeContacts(other,body,shape,axial);
        require(ab.count&&ba.count&&ab.points[0].normal.y>.9999f&&ba.points[0].normal.y<-.9999f&&
                std::abs(ab.points[0].penetration-.01f)<1e-5f,"opposed axial contacts and physical depth");
        if(cylinder&&(other.type==ShapeType::Box||other.type==ShapeType::Cylinder))
            require(ab.count==4,"flat cap supports a four-point patch");
    }
    PhysicsWorld side;side.Init();
    const auto spin=glm::angleAxis(glm::half_pi<float>(),glm::vec3(0,0,1));
    auto id=side.CreateShape(shape,{{4,1,0},spin},false,0,.5,0);
    auto ray=side.Raycast({0,1,0},{1,0,0},6);
    require(ray.hit&&ray.body.id==id.id&&std::abs(ray.distance-(4-height))<1e-5f,"rotated cap ray");
    require(side.Raycast({4,1.5,2},{0,0,-1},4).hit&&!side.Raycast({4,1.5001,2},{0,0,-1},4).hit,"grazing curved surface and adjacent miss");
    auto sample=side.ClosestPoint({4,2,0},3);
    require(std::abs(sample.point.y-1.5)<1e-5,"closest curved side point");
 }
 auto touchingRay=world.Raycast({5,-3,5},{1,0,0},0);require(touchingRay.hit&&touchingRay.initialOverlap&&touchingRay.distance==0,"zero distance tangent ray detects existing mesh touch");
 bool truncated=false;
 auto overlaps=world.OverlapShape(Shape::Sphere(.25f),{{5,-2.8f,5},{1,0,0,0}}, {},8,truncated);
 require(overlaps.size()==1&&overlaps.front().id==floor.id&&!truncated,
         "stationary overlap finds the cooked floor once across its triangle seam");
 require(world.OverlapShape(Shape::Sphere(.25f),{{5,-2.749999f,5},{1,0,0,0}}, {},8,truncated).empty(),
         "stationary overlap rejects a positive gap within cast tolerance on the cooked mesh");
 auto dynamic=world.CreateShape(hull,{{5,-2.1f,0},{1,0,0,0}},true,2,.5,0);world.ApplyLinearAcceleration(dynamic,{0,-9.8,0},1.f/60);world.Step(1.f/60);require(world.LastStepContactCount()>0,"dynamic hull contact mesh");

 // Tilted face contacts must report their own witness depths, not one SAT
 // minimum copied onto every corner. Verify geometry independently of solver.
 PrimitivePose tilted,flatSheet;tilted.shape=Shape::Box({.4,.2,.3});tilted.parentPosition={0,.23,0};tilted.parentOrientation=glm::angleAxis(.3f,glm::vec3(0,0,1));flatSheet.shape=mesh;
 // A whole face beyond a capsule end must give the same witness as the
 // endpoint alone, including on the shared diagonal and beyond a rim.
 for(double x:{0.,3.,10.125}) {
  const glm::dvec3 foot(x,.25,0),head(x,1.25,0);
  const auto reference=SegmentGeometry(foot,foot,.3,flatSheet);
  for(bool reverse:{false,true}) {
   const auto hit=SegmentGeometry(reverse?head:foot,reverse?foot:head,.3,flatSheet);
   require(reference.valid && hit.valid && hit.gap==reference.gap &&
           hit.point==reference.point && hit.normal==reference.normal,
           "capsule endpoint agrees with point witness in either direction");
  }
 }
 const auto crossing=SegmentGeometry({0,-.1,0},{0,.2,0},.3,flatSheet);
 require(crossing.valid && std::abs(crossing.gap+.3)<1e-9,
         "interior crossing still tests the segment");
 for(double margin:{0.,.2}){auto contact=CookedContacts(tilted,flatSheet,margin);require(contact.count>0,"inclined box real mesh contacts exist");for(int i=0;i<contact.count;++i){auto& c=contact.points[i];auto wa=glm::dvec3(tilted.parentPosition)+glm::mat3_cast(glm::normalize(glm::dquat(tilted.parentOrientation)))*c.localWitnessA;auto wb=c.localWitnessB;require(std::abs(c.signedSeparation-glm::dot(c.preciseNormal,wa-wb))<1e-9,"each clipped contact uses its actual witness plane gap");require(c.signedSeparation<=margin,"above-margin tilted witnesses are excluded");}}
 require(asset.polygons.size()==6&&asset.edges.size()==12,"cooked cube has six full contact faces, twelve physical edges");
 // CCD asks an exact Boolean question; physical response still uses the full
 // accepted manifold. Include separated/penetrating states, reversed order,
 // positive/negative margins and the unchanged sphere/capsule dispatchers.
 for(auto target:{mesh,hull})for(auto query:{Shape::Box({.4,.2,.3}),hull,Shape::Sphere(.2f),Shape::Capsule(.2f,.3f)})
  for(float y:{-.1f,.2f,.23f,3.f})for(double margin:{-.01,0.,.2}){
   PrimitivePose a,b;a.shape=query;b.shape=target;a.parentPosition={0,y,0};a.parentOrientation=glm::angleAxis(.3f,glm::vec3(0,0,1));
   require(CookedHasContacts(a,b,margin)==(CookedContacts(a,b,margin).count>0),"Boolean cooked truth matches complete accepted manifold");
   require(CookedHasContacts(b,a,margin)==(CookedContacts(b,a,margin).count>0),"reversed Boolean cooked truth matches complete manifold");
  }
 CollisionAsset failed;auto malformed=cube();malformed.indices[0]=999;require(!CookCollision(malformed,settings,failed,error),"out of range source diagnosed");malformed=cube();malformed.vertices[0].position.x=INFINITY;require(!CookCollision(malformed,settings,failed,error),"nonfinite source rejected");
 auto mirrored=settings;mirrored.transform[0][0]=-1;require(!CookCollision(cube(),mirrored,failed,error),"mirrored cook rejected");auto sheared=settings;sheared.transform[1][0]=.2;require(!CookCollision(cube(),sheared,failed,error),"sheared cook rejected");
 auto scaled=settings;scaled.convex=true;scaled.transform[0][0]=2;scaled.transform[1][1]=3;scaled.transform[2][2]=4;scaled.transform[3][0]=5;require(CookCollision(cube(),scaled,failed,error)&&std::abs(failed.volume-192)<1e-6&&std::abs(failed.centerOfMass.x-5)<1e-6,"positive nonuniform baked scale / offset COM");
 auto offsetHull=Shape::Cooked(std::make_shared<CollisionAsset>(failed),"offset");PhysicsWorld asymmetric;asymmetric.Init();auto off=asymmetric.CreateShape(offsetHull,{{7,8,9},{1,0,0,0}},true,3,0,0);require(glm::length(asymmetric.GetTransform(off).position-glm::vec3(7,8,9))<1e-5,"authored pivot survives COM simulation");asymmetric.ApplyImpulseAtPoint(off,{0,1,0},{14,8,9});require(asymmetric.GetAngularVelocity(off).z>0,"off centre impulse uses true hull COM/inertia");asymmetric.Step(.01);auto path=asymmetric.GetBodyMotionSegments(off);require(!path.empty(),"asymmetric resolved motion recorded");auto endpoint=PhysicsWorld::EvaluateBodyMotionSegment(path.back(),path.back().end);require(glm::length(endpoint.position-asymmetric.GetTransform(off).position)<1e-4,"COM rotation preserves pivot motion trajectory");
 bool rejected=false;try{world.CreateShape(mesh,{},true,1,0,0);}catch(const std::invalid_argument&){rejected=true;}require(rejected,"dynamic concavity rejected");require(!world.SetBodySensor(floor,true),"open mesh volume sensor rejected");
 auto cp=world.ClosestPoint({0,0,0},2);require(cp.hit&&cp.body.id==h.id&&cp.contains&&std::abs(cp.distance-1)<1e-5,"nearest surface distinct from convex occupied point");require(!world.ClosestPoint({100,100,100},1).hit,"bounded closest-point miss");PhysicsQueryFilter ignore;ignore.ignoredBodies={h};require(!world.Raycast({0,0,5},{0,0,-1},5,ignore).hit,"new geometry ignored safe handle");world.SetBodyEnabled(h,false);require(!world.Raycast({0,0,5},{0,0,-1},5).hit,"disabled cooked collider rejected");world.SetBodyEnabled(h,true);world.SetCollisionFilter(h,3,kAllCategories);PhysicsQueryFilter layers;layers.includeLayers=CategoryBit(2);require(!world.Raycast({0,0,5},{0,0,-1},5,layers).hit,"M39 layer filtering applies to hull");world.SetBodyTags(h,CategoryBit(2));PhysicsQueryFilter tags;tags.excludedTags=CategoryBit(2);require(!world.Raycast({0,0,5},{0,0,-1},5,tags).hit,"M39 tags filter cooked queries");
 auto capsule=world.CapsuleCast({{0,0,5},{1,0,0,0}},.25,.5,{0,0,-1},10);require(capsule.hit&&std::abs(capsule.distance-3.75)<1e-4,"capsule hull analytic sweep");auto castBox=world.BoxCast({{0,0,5},{1,0,0,0}},{.25,.25,.25},{0,0,-1},10);require(castBox.hit&&std::abs(castBox.distance-3.75)<1e-4,"fixed box hull analytic sweep");auto overlap=world.SphereCast({0,0,0},.1,{0,0,1},0);require(overlap.hit&&overlap.initialOverlap&&overlap.distance==0,"zero distance initial overlap contract");
 PhysicsWorld seam;seam.Init();auto floorAsset=std::make_shared<CollisionAsset>(loaded);auto planeShape=Shape::Cooked(floorAsset,"plane");seam.CreateShape(planeShape,{},false,0,0,0);
 for(auto shape:{Shape::Box({.4,.2,.3}),Shape::Sphere(.2),hull}){double height=shape.type==ShapeType::ConvexHull?1: .2;auto body=seam.CreateShape(shape,{{-3,float(height+.001),0},{1,0,0,0}},true,1,0,0);seam.SetLinearVelocity(body,{4,0,0});double minimum=4,maximumImpulse=0,penetration=0;
  for(int i=0;i<90;++i){seam.ApplyLinearAcceleration(body,{0,-9.81,0},1.f/60);seam.Step(1.f/60);minimum=std::min(minimum,double(seam.GetLinearVelocity(body).x));for(auto& contact:seam.LastStepContacts()){penetration=std::max(penetration,double(contact.penetration));}for(auto& event:seam.LastStepTouchEvents())if(event.impulseAvailable)maximumImpulse=std::max(maximumImpulse,double(event.normalImpulse));}
  std::cout<<"SEAM shape="<<int(shape.type)<<" minimum_speed="<<minimum<<" max_impulse="<<maximumImpulse<<" penetration="<<penetration<<"\n";
  require(minimum>3.8,"no artificial flat diagonal barrier / speed loss");require(seam.GetTransform(body).position.x>2.8,"crosses flat diagonal without assistance");require(std::abs(seam.GetTransform(body).position.y-height)<.04,"stable rest height across shared edge");seam.DestroyBody(body);
 }
 auto alternate=plane;alternate.indices={0,3,1,1,3,2};CollisionAsset alternateAsset;require(CookCollision(alternate,settings,alternateAsset,error),"alternative diagonal cook");PhysicsWorld alt;alt.Init();alt.CreateShape(Shape::Cooked(std::make_shared<CollisionAsset>(alternateAsset),"alternate"),{},false,0,0,0);auto bx=alt.CreateDynamicBox({-3,.201,0},{.4,.2,.3},1,0,0);alt.SetLinearVelocity(bx,{4,0,0});for(int i=0;i<90;++i){alt.ApplyLinearAcceleration(bx,{0,-9.81,0},1.f/60);alt.Step(1.f/60);}require(std::abs(alt.GetLinearVelocity(bx).x-4)<.05,"retriangulation preserves flat slide");
 CompoundBox child;child.localCenter={1,0,0};child.halfExtents={1,.2,.3};child.rotation=glm::angleAxis(.7f,glm::vec3(0,0,1));child.key=17;CompoundBox ball;ball.type=ShapeType::Sphere;ball.radius=.3;ball.localCenter={-1,0,0};ball.key=22;CompoundBox convex;convex.type=ShapeType::ConvexHull;convex.asset=shared;convex.assetId="fixture";convex.localCenter={0,2,0};convex.key=31;auto compound=Shape::Compound({child,ball,convex});auto mass=ShapeMassProperties(compound);require(mass.volume>8&&glm::determinant(mass.inertia)>0,"oriented compound real mass tensor");PhysicsWorld parts;parts.Init();auto partBody=parts.CreateShape(compound,{{10,0,0},{1,0,0,0}},true,2,0,0);auto partHit=parts.Raycast({11,0,5},{0,0,-1},10);require(partHit.hit&&partHit.childKey==17,"rotated child ray returns stable key");auto pc=parts.ClosestPoint({9,0,.5},2);require(pc.hit&&pc.childKey==22&&std::abs(pc.distance-.2)<1e-5,"sphere child closestPoint exact");auto bounds=ShapeAabb(compound,{10,0,0},{1,0,0,0});require(bounds.max.y>2.99&&bounds.min.x<8.71,"compound bounds contain rotated and convex children");
 auto orientation=glm::angleAxis(.8f,glm::normalize(glm::vec3(1,2,3)));PhysicsWorld oblique;oblique.Init();oblique.CreateShape(planeShape,{{0,0,0},orientation},false,0,0,0);auto result=oblique.Raycast(orientation*glm::vec3(2,3,2),orientation*glm::vec3(0,-1,0),10);require(result.hit&&glm::length(result.normal-orientation*glm::vec3(0,1,0))<1e-5&&std::abs(result.distance-3)<1e-5,"arbitrary orientation same physical query");CharacterMotor motor;motor.Reset(orientation*glm::vec3(-2,.92,0),orientation);UniformGravity gravity(orientation*glm::vec3(0,-9.81,0));for(int i=0;i<90;++i){motor.velocity=orientation*glm::vec3(2,0,0);oblique.Step(1.f/60);motor.Step(oblique,gravity,1.f/60);}require(motor.result.supported&&glm::length(motor.result.supportNormal-orientation*glm::vec3(0,1,0))<.01,"CharacterMotor supports rotated real mesh");require((glm::inverse(orientation)*motor.position).x>.8,"motor crosses internal diagonal");
 world.DestroyBody(h);auto replacement=world.CreateShape(hull,{},false,0,0,0);require(replacement.id!=h.id&&!world.IsBodyEnabled(h),"destroyed cooked handle cannot alias reused slot");
 // Import/cook transactions, independent analytic tetrahedron and topology policy.
 CollisionCookSettings convexSettings;convexSettings.convex=true;
 MeshData tetra;for(auto p:{glm::vec3(0,0,0),glm::vec3(1,0,0),glm::vec3(0,1,0),glm::vec3(0,0,1)}){MeshVertex v;v.position=p;tetra.vertices.push_back(v);}tetra.indices={0,2,1,0,1,3,0,3,2,1,2,3};CollisionAsset tetraAsset;
 require(CookCollision(tetra,convexSettings,tetraAsset,error)&&std::abs(tetraAsset.volume-1./6)<1e-8&&glm::length(tetraAsset.centerOfMass-glm::dvec3(.25))<1e-8,"analytic tetra volume / COM");require(std::abs(tetraAsset.unitInertia[0][0]-.0125)<1e-8,"analytic tetra COM inertia");
 auto dirty=plane;dirty.indices.insert(dirty.indices.end(),{0,2,1,0,0,0});CollisionAsset cleaned;require(CookCollision(dirty,settings,cleaned,error)&&cleaned.faces.size()==2&&!cleaned.warnings.empty()&&cleaned.faces[0].source==0,"duplicate/degenerate cleanup and source feature map");
 auto junction=plane;MeshVertex extra;extra.position={0,0,-10};junction.vertices.push_back(extra);junction.indices.insert(junction.indices.end(),{0,4,3});require(!CookCollision(junction,settings,cleaned,error),"ambiguous T-junction diagnosed");
 const std::string source=file("judas-m64-source.obj"),cooked=file("judas-m64-source.judascollision");
 {std::ofstream f(source);f<<"o chosen\nv 0 0 0\nv 2 0 0\nv 0 0 2\nf 1 3 2\no separate\nv 20 0 0\nv 22 0 0\nv 20 0 2\nf 4 6 5\n";}
 require(CookCollisionFile(source,"original-test",settings,cooked,cleaned,error)&&cleaned.maximum.x==2,"explicit OBJ primitive selection");require(!CollisionAssetStale(cleaned,source,error),"current source/settings cook identity");
 std::string accepted;{std::ifstream f(cooked);accepted.assign(std::istreambuf_iterator<char>(f),{});}auto absent=settings;absent.primitive=99;require(!CookCollisionFile(source,"original-test",absent,cooked,cleaned,error),"invalid source selection cook fails");std::string preserved;{std::ifstream f(cooked);preserved.assign(std::istreambuf_iterator<char>(f),{});}require(preserved==accepted,"failed replacement preserves previous good asset byte for byte");
 {std::ofstream f(source,std::ios::app);f<<"# change\n";}require(CollisionAssetStale(cleaned,source,error),"source change diagnosed stale");
 // Actual embedded GLB source selection preserves node TRS and excludes other nodes.
 std::string json=R"({"asset":{"version":"2.0"},"buffers":[{"byteLength":44}],"bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36},{"buffer":0,"byteOffset":36,"byteLength":6}],"accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3","min":[0,0,0],"max":[1,0,1]},{"bufferView":1,"componentType":5123,"count":3,"type":"SCALAR"}],"meshes":[{"primitives":[{"attributes":{"POSITION":0},"indices":1}]}],"nodes":[{"mesh":0,"translation":[4,0,0],"scale":[2,1,3]},{"mesh":0,"translation":[20,0,0]}],"scenes":[{"nodes":[0,1]}],"scene":0})";
 while(json.size()%4)json+=' ';const std::string glb=file("judas-m64-selected.glb");
 {std::ofstream file(glb,std::ios::binary);auto word=[&](uint32_t n){for(unsigned k=0;k<4;++k)file.put(char(n>>(8*k)));};word(0x46546c67);word(2);word(12+8+json.size()+8+44);word(json.size());word(0x4e4f534a);file.write(json.data(),json.size());word(44);word(0x004e4942);float vertices[]={0,0,0,1,0,0,0,0,1};file.write(reinterpret_cast<char*>(vertices),36);uint16_t indices[]={0,2,1,0};file.write(reinterpret_cast<char*>(indices),8);}
 CollisionAsset glbCook;require(CookCollisionFile(glb,"GLB-test",settings,file("judas-m64-glb.judascollision"),glbCook,error)&&glbCook.vertices.size()==3&&std::abs(glbCook.minimum.x-4)<1e-6&&std::abs(glbCook.maximum.x-6)<1e-6&&std::abs(glbCook.maximum.z-3)<1e-6,"GLB selected node nonuniform TRS is baked once");
 auto secondNode=settings;secondNode.primitive=1;require(CookCollisionFile(glb,"GLB-test",secondNode,file("judas-m64-glb2.judascollision"),glbCook,error)&&glbCook.minimum.x==20&&glbCook.maximum.x==21,"GLB explicit selection does not concatenate the whole file");
 // Two disconnected patches: a nearby parallel patch is NOT a separating plane
 // for a later intersected patch. This independently fixes a concave sweep miss.
 MeshData disconnected;for(auto p:{glm::vec3(-5,0,-2),glm::vec3(5,0,-2),glm::vec3(0,0,2),glm::vec3(3,.2,-2),glm::vec3(3,4,-2),glm::vec3(3,.2,2)}){MeshVertex v;v.position=p;disconnected.vertices.push_back(v);}disconnected.indices={0,2,1,3,5,4};auto twoSided=settings;twoSided.twoSided=true;CollisionAsset patches;require(CookCollision(disconnected,twoSided,patches,error),"disconnected patches with physical boundaries");PhysicsWorld concave;concave.Init();concave.CreateShape(Shape::Cooked(std::make_shared<CollisionAsset>(patches),"patches"),{},false,0,0,0);auto patchHit=concave.SphereCast({0,1,0},.2,{1,0,0},5);require(patchHit.hit&&std::abs(patchHit.distance-2.8)<1e-4,"nonapproaching near sheet cannot mask farther shape-cast hit");
 auto edge=world.ClosestPoint({0,-3,0},4);require(edge.hit,"open sheet nearest geometry bounded");
 auto buildCurve=[&](unsigned segments){MeshData m;auto vertex=[&](double x,double y,double z){MeshVertex v;v.position={x,y,z};m.vertices.push_back(v);};vertex(-12,0,-2);vertex(-12,0,2);for(unsigned i=0;i<=segments;++i){double a=1.5707963267948966*i/segments;vertex(6*std::sin(a),6*(1-std::cos(a)),-2);vertex(6*std::sin(a),6*(1-std::cos(a)),2);}for(unsigned i=0;i<=segments;++i){unsigned a=2*i;m.indices.insert(m.indices.end(),{a,a+1,a+3,a,a+3,a+2});}return m;};
 for(unsigned resolution:{16u,32u,64u})for(unsigned kind=0;kind<3;++kind){CollisionAsset curve;require(CookCollision(buildCurve(resolution),settings,curve,error),"curved physical source cooks");PhysicsWorld ride;ride.Init();ride.CreateShape(Shape::Cooked(std::make_shared<CollisionAsset>(curve),"curve"),{},false,0,0,0);Shape shape=kind==0?Shape::Box({.3,.15,.2}):kind==1?Shape::Sphere(.2):hull;double height=kind==0?.151:kind==1?.201:1.001;auto moving=ride.CreateShape(shape,{{-2,float(height),0},{1,0,0,0}},true,1,0,0);ride.SetLinearVelocity(moving,{8,0,0});double progress=-2,maxImpulse=0,maxPen=0,initialEnergy=32+9.81*height,endEnergy=0;for(unsigned step=0;step<180;++step){ride.ApplyLinearAcceleration(moving,{0,-9.81,0},1.f/60);ride.Step(1.f/60);auto t=ride.GetTransform(moving);progress=std::max(progress,double(t.position.x));for(auto& event:ride.LastStepTouchEvents())if(event.impulseAvailable)maxImpulse=std::max(maxImpulse,double(event.normalImpulse));for(auto& contact:ride.LastStepContacts())maxPen=std::max(maxPen,double(contact.penetration));auto v=ride.GetLinearVelocity(moving),w=ride.GetAngularVelocity(moving);endEnergy=.5*glm::dot(v,v)+.5*glm::dot(w,ride.GetInertiaWorld(moving)*w)+9.81*t.position.y;}
 std::cout<<"CURVE unassisted resolution="<<resolution<<" kind="<<kind<<" max_progress="<<progress<<" max_impulse="<<maxImpulse<<" penetration="<<maxPen<<" initial_energy="<<initialEnergy<<" final_energy="<<endEnergy<<"\n";require(progress>1,"unassisted primitive progresses into real curve without seam wall");require(maxPen<.15,"curved contact bounded penetration");}
 // M62 uses the same rigid-contact seam; no hidden primitive fallback.
 PhysicsWorld clothWorld;clothWorld.Init();clothWorld.CreateShape(planeShape,{},false,0,0,0);DeformableInstance drape;auto sheet=std::make_shared<DeformableAsset>(MakeDeformableSheet(4,4,2,2));DeformableSettings clothSettings;clothSettings.selfContact=false;auto placement=glm::translate(glm::dmat4(1),glm::dvec3(0,1,0))*glm::mat4_cast(glm::angleAxis(-1.5707963267948966,glm::dvec3(1,0,0)));drape.Initialize(sheet,clothSettings,placement,1);UniformGravity down({0,-9.81,0});unsigned clothContacts=0;for(int i=0;i<90;++i){drape.Step(1./60,clothWorld,down,{});clothContacts+=drape.stats.contacts;}require(drape.error.empty()&&clothContacts>0&&drape.Minimum().y>-.1,"M62 cloth contacts actual mesh without fallback boxes");
 DeformableInstance soft;auto solid=std::make_shared<DeformableAsset>(MakeDeformableBlock({2,2,2},{1,1,1}));soft.Initialize(solid,clothSettings,glm::translate(glm::dmat4(1),glm::dvec3(3,2,0)),2);unsigned softContacts=0;for(int i=0;i<90;++i){soft.Step(1./60,clothWorld,down,{});softContacts+=soft.stats.contacts;}require(soft.error.empty()&&softContacts>0&&soft.Minimum().y>-.1,"M62 soft block contacts actual mesh");
 // Radial field has no geometry-type branch; equivalent local tangent placement.
 PhysicsWorld radialWorld;radialWorld.Init();radialWorld.CreateShape(planeShape,{{0,50,0},orientation},false,0,0,0);auto radialBody=radialWorld.CreateShape(hull,{{0,52,0},orientation},true,1,0,0);RadicalGravity radial({0,0,0},9.81);for(int i=0;i<60;++i){radialWorld.ApplyLinearAcceleration(radialBody,radial.Sample(radialWorld.GetTransform(radialBody).position),1.f/60);radialWorld.Step(1.f/60);}require(radialWorld.GetTransform(radialBody).position.y>48,"hull responds to actual radial gravity and oblique surface");
 auto hugePose=PrimitiveAt(planeShape,RigidBody{},0);const glm::dvec3 fixedOrigin(1e12,-2e12,3e12);hugePose.parentPosition=glm::vec3(fixedOrigin-fixedOrigin);auto precise=PointGeometry(fixedOrigin+glm::dvec3(2,3,2)-fixedOrigin,hugePose,4);require(precise.valid&&std::abs(precise.gap-3)<1e-8,"geometry subtracts precise large local origin before evaluation");


 // Events are body-pair observations, independent of triangle/manifold churn.
 PhysicsWorld pairs;pairs.Init();auto pairFloor=pairs.CreateShape(planeShape,{},false,0,0,0);
 auto pairBody=pairs.CreateDynamicBox({-3,.201,0},{.3,.2,.3},1,0,0);pairs.SetLinearVelocity(pairBody,{4,0,0});
 unsigned enters=0,stays=0,exits=0;for(int i=0;i<90;++i){pairs.ApplyLinearAcceleration(pairBody,{0,-9.81,0},1.f/60);pairs.Step(1.f/60);
  for(const auto& e:pairs.LastStepTouchEvents()){enters+=e.phase==PhysicsWorld::TouchPhase::Enter;stays+=e.phase==PhysicsWorld::TouchPhase::Stay;exits+=e.phase==PhysicsWorld::TouchPhase::Exit;}
 }
 require(enters==1&&stays==89&&exits==0,"M42 one enter/stay pair across mesh triangles");
 pairs.DestroyBody(pairFloor);pairs.Step(1.f/60);require(pairs.LastStepTouchEvents().size()==1&&pairs.LastStepTouchEvents()[0].phase==PhysicsWorld::TouchPhase::Exit,"mesh destruction emits one exit, no ghost pair");
 PhysicsWorld stack;stack.Init();stack.CreateShape(planeShape,{},false,0,.5,0);std::vector<BodyHandle> stacked;
 for(int i=0;i<3;++i)stacked.push_back(stack.CreateShape(hull,{{0,1.f+2.01f*i,0},{1,0,0,0}},true,1,.5,0));
 for(int i=0;i<180;++i){for(auto b:stacked)stack.ApplyLinearAcceleration(b,{0,-9.81,0},1.f/60);stack.Step(1.f/60);}
 for(int i=0;i<3;++i){auto t=stack.GetTransform(stacked[i]);require(std::abs(t.position.y-(1+2*i))<.15&&std::abs(t.position.x)<.1,"modest hull stack rests with normal contacts");}
 PhysicsWorld fast;fast.Init();fast.CreateShape(planeShape,{},false,0,0,0);auto fastBody=fast.CreateDynamicBox({0,5,0},{.25,.25,.25},1,0,0);fast.SetLinearVelocity(fastBody,{0,-100,0});fast.Step(.1f);
 require(fast.GetTransform(fastBody).position.y>=.24,"bounded fast box approach uses existing impact path for mesh");
 require(std::abs(parts.GetBodySupportDistance(partBody,{0,1,0})-float(bounds.max.y-mass.center.y))<1e-4,"compound directional support includes hull vertices and COM");
 CollisionAsset cubeMesh;require(CookCollision(cube(),settings,cubeMesh,error),"closed triangle fixture cooks with physical convex corners");PhysicsWorld corner;corner.Init();corner.CreateShape(Shape::Cooked(std::make_shared<CollisionAsset>(cubeMesh),"cube surface"),{},false,0,0,0);
 auto cornerHit=corner.SphereCast({3,3,3},.2,glm::normalize(glm::vec3(-1)),5);require(cornerHit.hit&&std::abs(cornerHit.distance-(2*std::sqrt(3.)-.2))<2e-4,"real convex corner retains geometric sweep barrier");
 auto corrupt=*floorAsset;corrupt.faces[0].adjacent[0]=-1;require(!SaveCollisionAsset(file("judas-m64-corrupt.judascollision"),corrupt,error),"malformed adjacency cannot replace accepted cook");
 // Two-sided geometry is invariant under reversing authored winding. Backside
 // convex/concave crease classification must follow the side being contacted.
 MeshData valley;for(auto p:{glm::vec3(-2,1,-2),glm::vec3(-2,1,2),glm::vec3(0,0,-2),glm::vec3(0,0,2),glm::vec3(2,1,-2),glm::vec3(2,1,2)}){MeshVertex v;v.position=p;valley.vertices.push_back(v);}valley.indices={0,1,3,0,3,2,2,3,5,2,5,4};
 auto reversedValley=valley;for(unsigned i=0;i<reversedValley.indices.size();i+=3)std::swap(reversedValley.indices[i+1],reversedValley.indices[i+2]);CollisionAsset frontValley,backValley;
 require(CookCollision(valley,twoSided,frontValley,error)&&CookCollision(reversedValley,twoSided,backValley,error),"two-sided crease winding fixtures cook");
 PrimitivePose valleyA,valleyB,under;valleyA.shape=Shape::Cooked(std::make_shared<CollisionAsset>(frontValley),"valley");valleyB.shape=Shape::Cooked(std::make_shared<CollisionAsset>(backValley),"reversed valley");under.shape=Shape::Box({.4,.2,.3});under.parentPosition={-.4,-.2,0};under.parentOrientation=glm::angleAxis(.2f,glm::normalize(glm::vec3(1,2,3)));
 auto frontContact=CookedContacts(under,valleyA,.001),backContact=CookedContacts(under,valleyB,.001);
 require(frontContact.count&&backContact.count,"two-sided backside crease produces real contact");
 require(glm::length(frontContact.points[0].preciseNormal-backContact.points[0].preciseNormal)<1e-7,"reversed winding preserves backside physical crease normal");
 require(std::abs(frontContact.points[0].signedSeparation-backContact.points[0].signedSeparation)<1e-7,"reversed winding preserves backside separation");
 // Large mesh locality and primitive reference: each workload uses the same query count.
 MeshData grid;constexpr unsigned n=81;for(unsigned z=0;z<n;++z)for(unsigned x=0;x<n;++x){MeshVertex v;v.position={float(x)-40,0,float(z)-40};grid.vertices.push_back(v);}
 for(unsigned z=0;z<n-1;++z)for(unsigned x=0;x<n-1;++x){unsigned a=z*n+x;grid.indices.insert(grid.indices.end(),{a,a+n,a+1,a+1,a+n,a+n+1});}
 auto begin=std::chrono::steady_clock::now();CollisionAsset large;require(CookCollision(grid,settings,large,error),"representative 12800 triangle source cooks");double cookMs=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-begin).count();require(SaveCollisionAsset(file("judas-m64-large.judascollision"),large,error),"large cook safely saved");begin=std::chrono::steady_clock::now();CollisionAsset cold;require(LoadCollisionAsset(file("judas-m64-large.judascollision"),cold,error),"cold BVH decode without geometry recooking");double loadMs=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-begin).count();
 std::cout<<"COOK triangles="<<large.faces.size()<<" nodes="<<large.nodes.size()<<" ms="<<cookMs<<" cold_load_ms="<<loadMs<<" bytes="<<std::filesystem::file_size(file("judas-m64-large.judascollision"))<<"\n";
 for(bool useMesh:{false,true}){PhysicsWorld measured;measured.Init();if(useMesh)measured.CreateShape(Shape::Cooked(std::make_shared<CollisionAsset>(large),"large"),{},false,0,0,0);else measured.CreateStaticBox({0,-.1,0},{1,0,0,0},{40,.1,40},0,0);
  for(unsigned kind=0;kind<5;++kind){ResetCollisionGeometryStats();begin=std::chrono::steady_clock::now();unsigned found=0;for(unsigned i=0;i<200;++i){glm::vec3 q(-35+float(i%20)*3.5f,3,-35+float(i/20)*7.f);
   if(kind==0)found+=measured.Raycast(q,{0,-1,0},6).hit;
   if(kind==1)found+=measured.SphereCast(q,.2,{0,-1,0},6).hit;
   if(kind==2)found+=measured.CapsuleCast({q,{1,0,0,0}},.2,.4,{0,-1,0},6).hit;
   if(kind==3)found+=measured.BoxCast({q,{1,0,0,0}},{.2,.4,.2},{0,-1,0},6).hit;
   if(kind==4)found+=measured.ClosestPoint(q,4).hit;
  }auto counters=GetCollisionGeometryStats();double us=std::chrono::duration<double,std::micro>(std::chrono::steady_clock::now()-begin).count();require(found==200,"representative workload returns real geometry for every expected query");if(useMesh)require(counters.triangles<200*large.faces.size()/10,"BVH rejects most park triangles rather than full scan");std::cout<<"QUERY mesh="<<useMesh<<" kind="<<kind<<" count=200 us="<<us<<" nodes="<<counters.nodes<<" triangles="<<counters.triangles<<"\n";}
 }

 // Modest rigid workload, matching primitive-only reference and rotated compounds.
 for(unsigned variant=0;variant<3;++variant){PhysicsWorld run;run.Init();if(variant==0)run.CreateStaticBox({0,-.1,0},{1,0,0,0},{40,.1,40},.5,0);else run.CreateShape(Shape::Cooked(std::make_shared<CollisionAsset>(large),"large"),{},false,0,.5,0);
  std::vector<BodyHandle> bodies;for(int i=0;i<12;++i)bodies.push_back(run.CreateShape(variant==2?compound:Shape::Box({.3,.2,.3}),{{float(i*6-33),variant==2?4.f:.201f,0},{1,0,0,0}},true,2,.5,0));
  std::vector<double> times;for(unsigned i=0;i<180;++i){for(auto b:bodies)run.ApplyLinearAcceleration(b,{0,-9.81,0},1.f/60);auto t=std::chrono::steady_clock::now();run.Step(1.f/60);if(i>30)times.push_back(std::chrono::duration<double,std::micro>(std::chrono::steady_clock::now()-t).count());}
  std::sort(times.begin(),times.end());std::cout<<"CONTACT_PERF variant="<<variant<<" bodies=12 median_us="<<times[times.size()/2]<<" p95_us="<<times[times.size()*95/100]<<" max_us="<<times.back()<<"\n";
 }

 ResetCollisionGeometryStats();auto start=std::chrono::steady_clock::now();for(int i=0;i<1000;++i)world.Raycast({5,0,5},{0,-1,0},10);auto stats=GetCollisionGeometryStats();std::cout<<"PERF 1000 rays us="<<std::chrono::duration<double,std::micro>(std::chrono::steady_clock::now()-start).count()<<" BVH_nodes="<<stats.nodes<<" triangles="<<stats.triangles<<"\n";
 std::cout<<checks<<" collision geometry checks passed\n";return 0;
 }catch(const std::exception& e){std::cerr<<"FAIL after "<<checks<<": "<<e.what()<<"\n";return 1;}}
