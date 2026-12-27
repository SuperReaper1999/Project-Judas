#include "planet/PlanetGeography.h"
#include "editor/PlanetRoad.h"
#include "PlanetTiles.h"
#include "PlanetPaint.h"
#include "terrain/TerrainPlanetChart.h"
#include "terrain/TerrainPlanetVolume.h"
#include "terrain/TerrainPlanetBinding.h"
#include "RuntimeWorld.h"
#include "SceneSerialization.h"
#include "SceneFingerprint.h"
#include "WorldPersistence.h"
#include "Project.h"
#include "fluid/GameWaterRuntime.h"
#include "fluid/GameWaterBudget.h"

#include <glm/gtc/matrix_transform.hpp>
#include <cstdio>
#include <stdexcept>

namespace {
using V=glm::dvec3;
std::string error;
unsigned checks=0;
void require(bool valid,const char *why) {
    if(!valid)throw std::runtime_error(std::string(why)+" ["+error+"]");
    ++checks;
}
PlanetSettings world() {
    PlanetSettings s;
    s.radius=16384;
    s.center={120.082,521.25,1307.195};
    s.rotation=glm::angleAxis(.58,glm::normalize(V(1,3,-2)));
    s.collisionSpacing=.5;
    s.collisionRadius=8;
    return s;
}
PlanetFeature make(const PlanetSettings &s,uint64_t id,V direction) {
    PlanetFeature p;
    p.frame={glm::normalize(direction),0};
    p.id=id;
    p.halfExtents={5,3,5};
    p.footprint={{-5,-5},{5,-5},{5,5},{-5,5}};
    p.bank=2;
    require(PlanetGeography::Raster(s,p,7,[](V,float &h){h=-3;return true;},error),"bounded local bed");
    return p;
}
void put(PlanetSettings &s,PlanetFeature p,std::string revision={}) {
    require(PlanetGeography::Replace(s,std::move(p),revision,error),"publish bed");
}
uint64_t addPond(Scene &scene,uint64_t root,V axis) {
    auto id=scene.CreateObject("Pond").id;
    auto &s=*scene.Find(root)->planet;
    auto p=make(s,id,axis);
    auto &body=*scene.Find(id);
    body.transform.position=p.Position(s,scene.Settings().worldOrigin);
    body.transform.rotation=glm::quat(glm::quat_cast(p.frame.Rotation(s)));
    body.basicWater.emplace();
    body.basicWater->footprint=p.footprint;
    body.basicWater->halfExtents=p.halfExtents;
    put(s,std::move(p));
    return id;
}
void continuity() {
    auto s=world();
    for(int a:{-1,1})for(int b:{-1,1})for(int c:{-1,1}){
        const V corner(a,b,c);
        auto p=make(s,7,corner);
        std::set<unsigned> faces;
        for(auto &n:p.nodes)faces.insert(n.face);
        require(faces.size()==3,"three incident cube faces");
        auto local=s;
        put(local,p);
        const PlanetSurface surface(local);
        for(unsigned i=0;i<3;++i) {
            auto v=corner;
            v[i]*=1.000001;
            require(std::abs(surface.HeightAt(v)+3)<1e-10,"shared source at each incident corner");
            const auto pos=surface.Point(v);
            require(std::abs(surface.Sample(pos).height+3)<1e-9,"rotated off-axis provider agrees");
        }
        // Occupancy includes identical zero samples and adjacent interpolation cells.
        auto overlap=p;
        overlap.id=8;
        overlap.nodes={p.nodes.front()};
        overlap.nodes.front().delta=0;
        auto previous=local.geography;
        require(!PlanetGeography::Replace(local,overlap,"",error) && error.find("overlap")!=std::string::npos &&
                local.geography==previous,"occupied feature rejection leaves all pages intact");
    }
    for(int i=0;i<3;++i)for(int a:{-1,1})for(int b:{-1,1}){
        V edge(0);edge[i]=a;edge[(i+1)%3]=b;
        auto p=make(s,11,edge);
        auto local=s;
        put(local,p);
        for(double scale:{1.00001,1.,.99999}){
            auto v=edge;v[i]*=scale;
            require(std::abs(PlanetSurface(local).HeightAt(v)+3)<1e-10,"reversed and ordinary face coordinates agree");
        }
    }
}
void revisionTests() {
    auto s=world();
    auto first=make(s,1,{1,0,1});
    auto second=make(s,2,{-.1,-.5,-.869});
    put(s,first);put(s,second);
    const auto before=s;
    const auto old=PlanetGeography::Find(s,1);
    const auto distant=PlanetGeography::Find(s,2);
    auto change=make(s,1,{1,.002,1});
    require(!PlanetGeography::Replace(s,change,"old",error) && before.geography==s.geography,"stale replacement rejected");
    put(s,change,old->revision);
    const auto changed=PlanetGeography::Changes(before,s);
    require(!changed.empty(),"changed pages reported");
    for(const auto &k:changed)require(k.face==0||k.face==4,"unrelated -Z pages retained");
    require(PlanetGeography::Find(s,2)==distant,"untouched source retained by identity");
    const PlanetSurface edited(s);
    require(edited.HeightAt(first.frame.axis)==0 && edited.HeightAt(change.frame.axis)==-3 &&
            edited.HeightAt(second.frame.axis)==-3,"erased margin, replacement and distant bed");
    auto text=EncodePlanetSettings(s);
    PlanetSettings r;
    require(DecodePlanetSettings(text,r,error) && EncodePlanetSettings(r)==text,"canonical geographic source round trip");
    auto rec=PlanetGeography::Find(r,2);
    require(rec && rec->source==distant->source && rec->revision==distant->revision,"distant source and revision identical");
    const auto stored=r.geography;
    text[text.find(rec->revision)]='!';
    require(!DecodePlanetSettings(text,r,error) && r.geography==stored,"damaged feature rejected atomically");
    r.radius++;
    require(!ValidatePlanetSettings(r,error),"geographic base is locked");
    auto invalid=make(s,41,{0,0,1});
    invalid.nodes.back().delta=std::numeric_limits<float>::infinity();
    auto original=s.geography;
    require(!PlanetGeography::Replace(s,invalid,"",error) && s.geography==original,"non-finite edit rejected");
    require(!PlanetGeography::Raster(s,invalid,1000,[](V,float&){return false;},error) &&
            error.find("budget")!=std::string::npos && s.geography==original,"local work bound before mutation");
    require(PlanetGeography::Remove(s,1,error) && PlanetGeography::Find(s,2)==distant &&
            PlanetSurface(s).HeightAt(change.frame.axis)==0,"delete only the selected bed");
    require(PlanetGeography::Remove(s,2,error) && !s.geography && EncodePlanetSettings(s)==EncodePlanetSettings(world()),
            "remove final bed restores exact unmodified descriptor");
}
void rebase(Scene &scene,uint64_t root,uint64_t distant) {
    auto initial=*scene.Find(root)->planet;
    const auto &other=*PlanetGeography::Find(initial,distant);
    auto verify=[&](const SceneObject *planet,const SceneObject *feature,V origin) {
        require(planet && planet->planet && feature,"all geographic owners are present");
        auto p=PlanetGeography::Find(*planet->planet,distant);
        require(p && p->revision==other.revision && p->source==other.source,"rebase leaves distant source bytes unchanged");
        require(feature->transform.position==other.Position(initial,origin),"reprojected position is canonical at current origin");
    };
    RuntimeWorld w;
    require(w.Build(scene,nullptr,error),"runtime uses the same descriptors");
    auto start=scene.Settings().worldOrigin;
    for(unsigned i=0;i<12;++i) {
        auto target=start+V(i%2?0:1024,0,i%3?512:-512);
        require(w.RequestOrigin(target,error) && w.CommitOrigin(),"commit origin transaction");
        verify(w.RuntimeDefinition(root),w.RuntimeDefinition(distant),w.Settings().worldOrigin);
    }
    auto shifted=w.RuntimeDefinition(distant)->transform;
    shifted.position.x+=2;
    require(!w.SetRuntimeTransform(distant,shifted),"cannot move the water separately");
    auto wrong=*w.RuntimeDefinition(distant)->basicWater;
    wrong.halfExtents.y+=1;
    require(!w.SetBasicWater(distant,wrong) && !w.RemoveBasicWater(distant) && !w.DestroyEntity(distant) &&
            !w.DestroyEntity(root),"independent component removal, reshape and host retirement refused");
    std::map<std::string,SaveChunk> chunks;
    require(WorldPersistence::Capture(w,chunks,error),"capture rebased runtime");
    Scene snapshot;
    require(WorldPersistence::SceneFrom(chunks,snapshot,error),"decode saved geographic scene");
    verify(snapshot.Find(root),snapshot.Find(distant),snapshot.Settings().worldOrigin);
    RuntimeWorld resumed;
    require(resumed.Build(snapshot,nullptr,error,nullptr,nullptr,true) && WorldPersistence::Prepare(resumed,error) &&
            WorldPersistence::Restore(resumed,chunks,error),"cold resume after repeated shifts");
    verify(resumed.RuntimeDefinition(root),resumed.RuntimeDefinition(distant),resumed.Settings().worldOrigin);
}
void groundTests() {
    using Brush=PlanetGeography::Brush;
    auto s=world();
    auto bed=make(s,88,{1,0,1});
    put(s,bed);
    const auto harbour=s.geography;
    auto source=PlanetGeography::Find(s,88);
    auto edit=[&](V p,Brush b,double v=1.) {
        auto d=glm::normalize(p);
        return PlanetGeography::Edit(s,{1,5,{d,d}},b,v,error);
    };
    require(!edit(bed.frame.axis,Brush::Height) && s.geography==harbour && error.find("bed")!=std::string::npos,
            "authoring refuses editing through a protected bed");
    const auto untouched=TerrainV2::PlanetGeometryFingerprint(s,{2,7,64,64});
    const auto changed=TerrainV2::PlanetGeometryFingerprint(s,{2,7,127,0});
    for(int a:{1,-1})for(int b:{1,-1})for(int c:{1,-1}) {
        V corner(a,b,c);
        require(edit(corner,Brush::Height,2),"raise through all faces");
        require(edit(corner,Brush::Height,-.5),"lower through all faces");
        auto raised=s;
        require(std::abs(PlanetSurface(s).HeightAt(corner)-1.5)<1e-6,"retrace within stroke has no second debit");
        require(edit(corner,Brush::Smooth),"smooth through corner");
        auto newHeight=PlanetSurface(s).HeightAt(corner);
        require(newHeight<1.4 && newHeight>0 && PlanetSurface(raised).HeightAt(corner)>1.49,"immutable smooth input");
        auto heightHash=s.geography->GroundRevision({a>0?0u:1u,0,0,0});
        require(edit(corner,Brush::Paint),"paint three faces");
        require(s.geography->GroundRevision({a>0?0u:1u,0,0,0})==heightHash,"paint leaves height revision alone");
        for(int j=0;j<3;++j) {
            auto dir=corner;
            dir[j]*=1.0000000001;
            auto color=PlanetPaintWeights(s,glm::normalize(dir));
            require(color.y>.99999 && std::abs(PlanetSurface(s).HeightAt(dir)-newHeight)<1e-5,
                    "height and pigment continuous on every incident face");
        }
        V axis=glm::normalize(corner);
        const V low=glm::normalize(axis*s.radius+PlanetFrame{axis,0}.Basis()[0]*8.);
        require(PlanetGeography::Edit(s,{0,3,{low,axis}},Brush::Flatten,1,error),
                "flatten crosses pages");
        require(std::abs(PlanetSurface(s).HeightAt(axis))<1e-5,"flatten samples first radial altitude");
    }
    require(TerrainV2::PlanetGeometryFingerprint(s,{2,7,64,64})==untouched &&
            TerrainV2::PlanetGeometryFingerprint(s,{2,7,127,0})!=changed,"regional chart dependency");
    require(PlanetGeography::Find(s,88)==source,"independent bed retained");
    auto old=s;
    require(!PlanetGeography::Edit(s,{2,500,{glm::normalize(V(0,1,0))}},Brush::Paint,0,error) &&
            s.geography==old.geography && error.find("budget")!=std::string::npos,"oversized stroke refused before publication");
    V centre(0,0,-1);
    require(edit(centre,Brush::Height,.125),"new region");
    auto pages=s.geography->GroundPages();
    for(unsigned i=0;i<96;++i)require(edit(centre,Brush::Height,.125),"repeat ground passes");
    require(s.geography->GroundPages()==pages && s.patches.empty() &&
            std::abs(PlanetSurface(s).HeightAt(centre)-12.125)<1e-6,"97 strokes reuse same storage");
    for(auto k:PlanetGeography::Changes(old,s))require(k.face==5,"only touched pages replaced");
    auto text=EncodePlanetSettings(s);
    PlanetHeightPatch legacy;
    legacy.extent=10;legacy.direction={0,1,0};legacy.heights.assign(4,-2);
    require(!PlanetGeography::ProjectedBed(s,&legacy,error) && text==EncodePlanetSettings(s),
            "legacy bed cannot overwrite independent features");
    PlanetSettings decoded;
    require(DecodePlanetSettings(text,decoded,error) && EncodePlanetSettings(decoded)==text &&
            PlanetSurface(decoded).HeightAt(centre)==PlanetSurface(s).HeightAt(centre),"ground cold round trip");
    auto corrupt=text;
    auto begin=corrupt.find(" G ");
    require(begin!=std::string::npos,"source digest recorded");
    corrupt[begin+100]=corrupt[begin+100]=='f'?'a':'f';
    require(!DecodePlanetSettings(corrupt,decoded,error),"corrupt page refused");
    require(PlanetGeography::Remove(s,88,error) && s.geography && s.geography->GroundPages()==pages,
            "removing final construction preserves sculpt and pigment");
    require(DecodePlanetSettings(EncodePlanetSettings(s),decoded,error) &&
            PlanetPaintWeights(decoded,glm::normalize(V(1,1,1))).y>.999f,
            "ground-only save reopens without feature records");
    text=EncodePlanetSettings(s);
    require(PlanetGeography::ProjectedBed(s,&legacy,error) &&
            std::abs(PlanetSurface(s).HeightAt({0,1,0})+2)<1e-6 &&
            PlanetGeography::ProjectedBed(s,nullptr,error) && text==EncodePlanetSettings(s),
            "removing projected bed returns original ground pages and source");
}

void construction() {
    PlanetFrame frame{glm::normalize(V(0,1,1)),0,1024};
    for(double x:{-129.,0.,57.2})for(double z:{-64.,0.,118.}){
        V p(x,1.2,z);
        auto q=frame.Embed(p);
        require(glm::length(frame.Coordinates(q)-p)<1e-10,"arc placement round trip");
        const auto basis=frame.Differential(p);
        require(std::abs(glm::length(q+V(0,1024,0))-1025.2)<1.e-10 &&
                glm::length(basis[1]-glm::normalize(q+V(0,1024,0)))<1.e-10,"height and bank use local up");
        for(int i=0;i<3;++i) {
            V delta(0);delta[i]=.001;
            require(glm::length(basis[i]-(frame.Embed(p+delta)-frame.Embed(p-delta))/.002)<1e-8,
                    "normal transform agrees with curved surface");
        }
    }
    MeshData paint;
    for(auto v:{V(-2,0,0),V(2,0,0),V(2,0,1),V(0,0,0),V(0,0,-1)})
        paint.vertices.push_back({glm::vec3(v),{0,1,0}});
    paint.indices={0,1,2,0,3,4,4,3,1};
    paint.primitives={{0,3,0},{3,6,1}};
    PlanetRoad::ClosePaintEdges(paint);
    require(paint.primitives[0].count==12 && paint.primitives[1].first==12 &&
            paint.primitives[1].count==6 && paint.indices.size()==18,
            "paint edge vertex subdivides asphalt without moving the material boundary");
    MeshData deck;
    for(float z:{-41.f,41.f})for(float x:{-4.f,4.f})deck.vertices.push_back({{x,0,z},{0,1,0}});
    deck.indices={0,2,1,2,3,1};
    deck.primitives={{0,3,0},{3,3,1}};
    require(PlanetRoad::Project(deck,frame,V(0),false,error) && deck.indices.size()>6 &&
            deck.primitives[0].count==deck.primitives[1].first &&
            deck.primitives[1].first+deck.primitives[1].count==deck.indices.size(),"deck cut consistently across materials");
    for(size_t i=0;i<deck.indices.size();i+=3) {
        V middle(0);
        for(int j=0;j<3;++j)middle+=V(deck.vertices[deck.indices[i+j]].position)/3.;
        require(std::abs(glm::length(middle+V(0,1024,0))-1024)<.004,"bounded sag between computed samples");
    }
    require(!PlanetRoad::Project(deck,frame,V(300,0,0),false,error),"reject overlong arc before cooking");

    PlanetSettings s0=world();s0.radius=1024;
    auto pond=make(s0,11,frame.axis);
    RoadSpline::Bend span;
    for(float z:{-7.f,7.f})span.rows.push_back({{0,.6f,z},{1,0,0},0});
    require(!PlanetRoad::Crossing(s0,frame,span,{},7,0,pond,error),"ordinary road cannot pave over water");
    span.rows[1].skipGrade=true;
    require(PlanetRoad::Crossing(s0,frame,span,{},7,0,pond,error),"protected bridge clears water");
    span.rows[1].right.y=.25f;
    require(!PlanetRoad::Crossing(s0,frame,span,{},7,0,pond,error),"banked edge lacks clearance");
    require(PlanetRoad::Crossing(s0,frame,span,{14,0,0},7,0,pond,error),"nearby shore unaffected");

    Scene scene;
    auto root=scene.CreateObject("World").id;
    auto &pad=scene.CreateObject("House base");
    auto &planet=scene.Find(root)->planet;
    planet=world();
    PlanetFeature p;
    p.id=pad.id;
    p.halfExtents={3,.15f,5};
    p.foundation=true;
    p.frame={glm::normalize(V(1,1,-1)),0,0,.7};
    p.local.y=.15f;
    auto home=p.frame.Origin(*planet,{});
    scene.Settings().worldOrigin=home;
    pad.transform.position=p.Position(*planet,home);
    pad.transform.rotation=glm::quat(glm::quat_cast(p.frame.Rotation(*planet)));
    pad.render.emplace();pad.body.emplace();
    pad.render->halfExtents=pad.body->halfExtents=p.halfExtents;
    put(*planet,p);
    auto id=pad.id;
    auto &house=scene.CreateObject("Building");
    house.parent=id;
    house.transform.position={0,2,0};
    house.render.emplace();
    uint64_t child=house.id;
    std::string text;
    Scene loaded;
    require(SaveSceneToString(scene,text) && LoadSceneFromString(text,loaded,error) &&
          ScenesEqual(scene,loaded),"ungraded structure, bearing and child reopen");
    auto s=*loaded.Find(root)->planet;
    auto old=PlanetGeography::Find(s,id)->revision;
    RuntimeWorld w;
    require(w.Build(loaded,nullptr,error),"ordinary structure with child builds");
    for(int i=0;i<20;++i){
        V target=home+(i%2?V(0):V(1024,230,4087));
        require(w.RequestOrigin(target,error) && w.CommitOrigin(),"building rebase");
        auto &a=w.RuntimeDefinition(id)->transform;
        require(a.position==p.Position(s,w.Settings().worldOrigin) && PlanetGeography::Find(*w.RuntimeDefinition(root)->planet,id)->revision==old,
                "building placement and revision unchanged");
        require(glm::distance(w.RuntimeDefinition(child)->transform.position,a.position+a.rotation*glm::vec3(0,2,0))<.003f,
                "child still aligned with anchored base");
    }
    const auto antipode=s.center-(home-s.center);
    const auto handle=w.RuntimeBody(id);
    auto occupied=[&](RuntimeWorld &local,bool expected){
        auto h=local.RuntimeBody(id);
        auto centre=p.Position(s,local.Settings().worldOrigin);
        const glm::vec3 up=p.frame.Rotation(s)[1];
        auto hit=local.Physics().Raycast(centre+up*4.f,-up,8);
        require(local.Physics().IsBodyEnabled(h)==expected && hit.hit==expected &&
                (!expected || hit.body.id==h.id),"only the local building pad is solid");
        require(local.RuntimeDefinition(id)->transform.position==centre &&
                local.Physics().GetTransform(h).position==centre,"geographic activation uses the original anchor");
        require(glm::distance(local.RuntimeDefinition(child)->transform.position,centre+
                    local.RuntimeDefinition(id)->transform.rotation*glm::vec3(0,2,0))<.003f,
                "house and foundation travel together");
    };
    occupied(w,true);
    for(int i=0;i<6;++i){
        require(w.RequestOrigin(antipode,error) && w.CommitOrigin(),"unoccupied anchored construction can leave the active chart");
        occupied(w,false);
        require(w.RuntimeBody(id).id==handle.id && w.RuntimeDefinition(id)->body->enabled,
                "inactive chart keeps stable identity and configured collision");
        if(!i) {
            std::map<std::string,SaveChunk> chunks;
            require(WorldPersistence::Capture(w,chunks,error),"save from opposite shore");
            Scene snapshot;
            RuntimeWorld resumed;
            require(WorldPersistence::SceneFrom(chunks,snapshot,error) && snapshot.Find(id)->body->enabled &&
                    resumed.Build(snapshot,nullptr,error,nullptr,nullptr,true) && WorldPersistence::Prepare(resumed,error) &&
                    WorldPersistence::Restore(resumed,chunks,error),"restore the inactive pad");
            occupied(resumed,false);
            require(resumed.RequestOrigin(home,error) && resumed.CommitOrigin(),"cold revisit");
            occupied(resumed,true);
        }
        require(w.RequestOrigin(home,error) && w.CommitOrigin(),"revisit same anchored building");
        occupied(w,true);
    }
    require(w.SetColliderEnabled(id,false) && w.RequestOrigin(antipode,error) && w.CommitOrigin() &&
            w.RequestOrigin(home,error) && w.CommitOrigin(),"preserve a game-disabled collider");
    occupied(w,false);
    require(w.SetColliderEnabled(id,true),"game enables local collider");
    occupied(w,true);
    require(w.RequestOrigin(antipode,error),"queue distant chart");
    auto late=w.Physics().CreateStaticBox(w.RuntimeDefinition(id)->transform.position,glm::vec3(1),.1f,.1f);
    const auto before=w.Settings().worldOrigin;
    require(!w.CommitOrigin() && before==w.Settings().worldOrigin && w.Physics().IsBodyEnabled(handle),
            "late unrelated body prevents travel before changing the active chart");
    w.Physics().DestroyBody(late);
    require(w.CommitOrigin(),"retry prior request after retiring unrelated owner");
    occupied(w,false);
    // The centre can be outside while one edge still supports an actor
    // inside. Reject both an outgoing and an incoming solid in that case.
    auto &edgeSettings=*loaded.Find(root)->planet;
    edgeSettings.center={.1,0,0};
    edgeSettings.rotation=glm::dquat(1,0,0,0);
    p.frame.axis=V(1,0,0);
    edgeSettings.geography.reset();
    put(edgeSettings,p);
    loaded.Settings().worldOrigin=V(s.radius,0,0);
    auto &padPose=loaded.Find(id)->transform;
    padPose.position=p.Position(edgeSettings,loaded.Settings().worldOrigin);
    padPose.rotation=glm::quat(glm::quat_cast(p.frame.Rotation(edgeSettings)));
    RuntimeWorld edge;
    require(edge.Build(loaded,nullptr,error),"edge fixture");
    auto &physics=edge.Physics();
    const V boundary(8192,0,0);
    auto block=[&](V target){
        auto centre=edge.RuntimeDefinition(id)->transform.position;
        auto actor=physics.CreateDynamicSphere(centre-glm::vec3(.5f,0,0),.35f,60,.5f,0);
        require(!edge.RequestOrigin(target,error) && error.find("Clear moving")!=std::string::npos &&
                !edge.OriginPending(),"occupied edge blocks a change to collision residency");
        physics.DestroyBody(actor);
        require(edge.RequestOrigin(target,error) && edge.CommitOrigin(),"clear edge admits travel");
    };
    block(boundary);
    require(!physics.IsBodyEnabled(edge.RuntimeBody(id)) && edge.SetColliderEnabled(id,true) &&
            !physics.IsBodyEnabled(edge.RuntimeBody(id)),"remote enable cannot publish collision out of chart");
    block(loaded.Settings().worldOrigin);
    require(physics.IsBodyEnabled(edge.RuntimeBody(id)),"incoming pad follows game intent");
    loaded.Find(id)->body->halfExtents.x+=.1;
    require(!PlanetGeography::ValidateOwners(loaded,error),"changed foundation collision rejected");
    PlanetFeature route;
    route.id=13;route.frame=frame;
    route.mesh=route.collider=std::string(32,'c');
    require(!PlanetGeography::Replace(s,route,"",error),"baked to a different planet scale");
}

void physicalBasins() {
    JudasWater::DomainBudget budget;
    require(budget.Admit(196608,true,error) && budget.Admit(196608,true,error) &&
            !budget.Admit(196608,true,error) && error.find("64 MiB")!=std::string::npos,
            "distinct active-cell and aggregate state reservations");
    JudasWater::DomainBudget ordinary;
    for(int i=0;i<8;++i)require(ordinary.Admit(8,false,error),"eight ordinary tanks");
    require(!ordinary.Admit(8,false,error),"the ninth always-on tank remains unsupported");
    Scene scene;
    const auto root=scene.CreateObject("World").id;
    const auto s=world();
    scene.Find(root)->planet=s;
    auto origin=PlanetSurface(s).Point({1,0,1});
    scene.Settings().worldOrigin=origin;
    auto &g=scene.CreateObject("Down");
    g.gravity.emplace().regionRadius=25000;
    g.transform.position=glm::vec3(s.center-origin);
    auto basin=[&](V dir,float floor) {
        auto &o=scene.CreateObject("Basin");
        auto id=o.id;
        auto p=make(s,id,dir);
        if(floor>-3)for(auto &n:p.nodes)n.delta=floor;
        p.cell=1;
        o.transform.position=p.Position(s,origin);
        o.transform.rotation=glm::quat(glm::quat_cast(p.frame.Rotation(s)));
        auto &v=o.fluidVolume.emplace();
        v.spacing=1;v.countX=v.countZ=10;v.countY=4;v.fillHeight=3;
        for(auto x:p.footprint)v.fillOutline.push_back(x+glm::vec2(5));
        put(*scene.Find(root)->planet,p);
        return id;
    };
    const auto a=basin({1,0,1},-3),b=basin({0,-.5,-1},-1);
    for(int i=1;i<=8;++i)basin({0,-.5+.01*i,-1},-1);
    std::string text;
    Scene reopened;
    require(PlanetGeography::ValidateOwners(scene,error) && SaveSceneToString(scene,text) &&
            LoadSceneFromString(text,reopened,error) && ScenesEqual(scene,reopened),"geographic grid round trip");
    scene.Find(a)->fluidVolume->fillOutline.front().x+=.001f;
    require(!PlanetGeography::ValidateOwners(scene,error),"cannot silently move the physical seed");
    scene=reopened;
    scene.Find(a)->fluidVolume->spacing=.75f;
    require(!PlanetGeography::ValidateOwners(scene,error),"cannot silently resize the physical grid");
    scene=reopened;
    scene.Find(a)->fluidVolume->seaEdge=0;
    require(!PlanetGeography::ValidateOwners(scene,error),"cannot connect an external reservoir");
    ProjectSettings enabled;
    enabled.advancedFluidDynamics=true;
    RuntimeWorld w;
    w.ConfigureProject(enabled);
    require(w.Build(reopened,nullptr,error) && w.GridWater() && w.GridWater()->Owners().size()==10,"physical globe with ten waters");
    auto &system=*w.GridWater();
    const auto &lake=*system.Find(a);
    const auto &pool=*system.Find(b);
    const double one=lake.Quantity(),two=pool.Quantity();
    std::printf("Bed volumes %.7f %.7f\n",one,two);
    require(one>298 && one<=300 && two>98 && two<=100,"physical solids match the two beds with no ring");
    for(auto *g:{&lake,&pool})
        require(g->StaticOpening(g->Index(4,2,5),g->Index(5,2,5))==1,
                "open water over the bed uses the same coordinates for faces and cells");
    const auto center=lake.ToWorld({5,2,5});
    auto right=lake.Configuration().rotation*glm::vec3(1,0,0);
    require(system.AddImpulse(a,center,right*3000.f,1.6f) && system.Step(1.f/60,error),"apply basin impulse");
    std::printf("Impulse %.9g m/s energy %.9g J\n",glm::dot(lake.Velocity(center),right),lake.Stats().kineticEnergy);
    require(glm::dot(lake.Velocity(center),right)>.001 && lake.Stats().kineticEnergy>1,"impulse moves water in the authored frame");
    for(auto id:system.Owners())
        require(system.SimulationSuspended(id)==(id!=a),"only impulse target wakes on empty planet");
    require(system.SetSimulationSuspended(a,true),"explicit rest");
    auto speed=lake.Velocity(center);
    for(int i=0;i<5;++i)
        require(system.Step(1.f/60,error) && system.SimulationSuspended(a) && lake.Velocity(center)==speed,
                "no damping or catch-up while away");
    require(w.PlanetCollision(root,origin,error) || error.empty(),"request physical ring");
    require(system.SetSimulationSuspended(a,false) && system.Step(1.f/60,error) &&
            system.Stats(a).geometryBakes==1 && lake.Velocity(center)!=speed,"ring did not replace the sampled bed");
    for(int i=0;i<4;++i) {
        require(w.RequestOrigin(origin+V(1024*i,0,-512*i),error) && w.CommitOrigin() &&
                system.Step(1.f/60,error),"rebase two physical owners");
        require(std::abs(lake.Quantity()-one)<1e-7 && std::abs(pool.Quantity()-two)<1e-7 &&
                system.Stats(a).geometryBakes==1 && system.Stats(b).geometryBakes==1,"no ring bake or fluid creation");
    }
    std::map<std::string,SaveChunk> chunks;
    require(WorldPersistence::Capture(w,chunks,error),"capture physical ponds");
    Scene snapshot;
    RuntimeWorld cold;
    cold.ConfigureProject(enabled);
    require(WorldPersistence::SceneFrom(chunks,snapshot,error) && cold.Build(snapshot,nullptr,error,nullptr,nullptr,true) &&
            WorldPersistence::Prepare(cold,error) && WorldPersistence::Restore(cold,chunks,error),"cold rotated basins");
    auto *rest=cold.GridWater();
    require(rest && rest->SetSimulationSuspended(a,false),"reapply explicit always-active policy");
    for(unsigned i=0;i<15;++i){
        require(rest->Step(1.f/60,error) && system.Step(1.f/60,error),"step both basins");
        for(auto id:{a,b}) {
            auto &r=*rest->Find(id),&l=*system.Find(id);
            auto p=l.ToWorld({5,2,5});
            require(l.Quantity()==r.Quantity() && l.Velocity(p)==r.Velocity(p) &&
                    l.Stats().kineticEnergy==r.Stats().kineticEnergy,"identical water continuation");
        }
    }
}
void ocean() {
    Scene scene;
    const auto root=scene.CreateObject("World").id;
    auto &o=scene.CreateObject("Ocean");
    auto &s=scene.Find(root)->planet.emplace(world());
    const auto origin=PlanetSurface(s).Point({1,0,1});
    scene.Settings().worldOrigin=origin;
    PlanetFeature p;
    p.id=o.id;p.ocean=true;
    p.frame={{0,1,0},-5};
    p.halfExtents={1,20,1};
    o.transform.position=p.Position(s,origin);
    o.transform.rotation=glm::quat(glm::quat_cast(p.frame.Rotation(s)));
    o.basicWater.emplace().halfExtents=p.halfExtents;
    o.basicWater->waveAmplitude=0;
    put(s,p);
    auto revision=PlanetGeography::Find(s,p.id)->revision;
    require(!s.geography->Pages() && !revision.empty(),"ocean leaves the height provider alone");
    auto invalid=p;
    invalid.id=100;
    require(!PlanetGeography::Replace(s,invalid,"",error),"no second ocean");
    invalid=p;invalid.halfExtents.y=50000;
    require(!PlanetGeography::Replace(s,invalid,revision,error),"no negative internal radius");
    auto pond=make(s,200,{1,0,-1});
    put(s,pond);
    auto original=s.geography;
    invalid=p;invalid.frame.altitude=-2;
    require(!PlanetGeography::Replace(s,invalid,revision,error) && s.geography==original,
            "reject rising sea overlapping an independent pond without publishing");
    require(PlanetGeography::Remove(s,pond.id,error),"remove test pond");
    Scene restored;
    std::string text;
    require(PlanetGeography::ValidateOwners(scene,error) && SaveSceneToString(scene,text) &&
        LoadSceneFromString(text,restored,error) && ScenesEqual(scene,restored),"ocean cold round trip");
    o.basicWater->halfExtents.y+=1;
    require(!PlanetGeography::ValidateOwners(scene,error),"stale ocean geometry");
    RuntimeWorld w;
    w.ConfigureProject(ProjectSettings{});
    require(w.Build(restored,nullptr,error),"rotated ocean host");
    const auto waters=w.BasicWaters();
    const double r=s.radius-5;
    require(waters.size()==1 && waters[0].oceanRadius==r,"authoritative water radius");
    for(V radial:{V(1,0,1),V(-1,0,-1),V(0,1,0),V(1,1,1),V(0,0,-1)}) {
        auto up=s.rotation*glm::normalize(radial);
        auto where=[&](double h){return glm::vec3(s.center-origin+(r+h)*up);};
        auto wet=[&](double h){return w.SampleWater(where(h),glm::vec3(up),.4f,.1f).immersion;};
        require(wet(1)==0 && wet(-1)==1 && wet(-19)==1 && wet(-21)==0 &&
                (wet(0)==8.f/17 || wet(0)==9.f/17),
                "sea between top and bottom on every bearing");
        glm::dvec3 surface;
        auto basis=waters.front().SeaFrame(where(3),surface);
        require(glm::length(surface-V(where(0)))<.01 && glm::dot(up,basis[1])>.9999999,"local sea frame");
        // Short camera-local rays retain precision far from the scene origin.
        auto relative=waters;
        relative[0].oceanCenter=-up*r;
        auto ray=[&](float h,float direction){
            auto eye=glm::vec3(up)*h;
            auto view=glm::lookAt(eye,eye+glm::vec3(up)*direction,glm::vec3(basis[0]));
            return BasicWaterOpticalPaths(relative,view,glm::perspective(1.f,1.f,.1f,60.f),1,1).at(0);
        };
        auto path=ray(2,-1);
        require(std::abs(path.x-1.9f)<.001f && std::abs(path.y-21.9f)<.001f,"above to sea floor");
        require(std::abs(ray(-2,1).y-1.9f)<.001f && ray(1,1)==glm::vec2(0),"underwater exit and dry ray");
        require(std::abs(ray(-22,1).x-1.9f)<.001f,"from underneath the shell");
    }
}
void sceneTest() {
    Scene scene;
    auto &host=scene.CreateObject("World");
    auto root=host.id;
    host.planet=world();
    scene.Settings().worldOrigin=PlanetSurface(*host.planet).Point({1,0,1});
    auto a=addPond(scene,root,{1,0,1});
    auto b=addPond(scene,root,{1,.003,1});
    auto c=addPond(scene,root,{-.00000378,-.5,-.866});
    std::string text;
    Scene reopened;
    require(SaveSceneToString(scene,text) && LoadSceneFromString(text,reopened,error) &&
            ScenesEqual(scene,reopened),"scene reopens with independent ponds");
    rebase(reopened,root,c);
    auto &s=*scene.Find(root)->planet;
    auto keep=PlanetGeography::Find(s,b);
    auto other=PlanetGeography::Find(s,c);
    require(scene.DestroyObject(a) && PlanetGeography::ValidateOwners(scene,error),"scene deletion removes its own recipe");
    require(PlanetGeography::Find(s,b)==keep && PlanetGeography::Find(s,c)==other,"remaining independent features retained");
    scene.Find(c)->transform.position.x+=.01f;
    require(!PlanetGeography::ValidateOwners(scene,error),"detached shape rejected");
}
void excavation() {
    using namespace TerrainV2;
    namespace volume=TerrainV2::PlanetVolume;
    PlanetSettings s;
    s.radius=1024; s.collisionSpacing=.5; s.collisionRadius=9;
    s.maxLevel=10; s.maxTiles=512; s.maxResident=1024;
    PlanetSurface surface(s);
    // At a cube corner the metric of a legacy local chart is less than
    // half its face-centre pitch. Common pitch must be applied before
    // spacing validation, even on dense planets.
    Source fine;
    require(volume::NewPatch(surface,{2,8,0,0},fine,error) && fine.spacing==.125f,
            "finest supported common pitch at a cube corner");
    size_t pairs=0;
    double worst=0;
    auto inspect=[&](V axis,unsigned expected) {
        volume::Journals cuts;
        axis=glm::normalize(axis);
        require(volume::Plan(surface,{axis},2.347,4.137,Edit::Kind::Remove,0,cuts,error),"volume plan");
        require(cuts.size()==expected && volume::Complete(s,cuts,error),"all and only neighbouring faces");
        std::map<unsigned,std::vector<std::pair<V,V>>> sides;
        std::vector<PlanetTerrainCutout> coverage;
        for(auto &[tile,edits]:cuts) {
            Source a;
            require(volume::NewPatch(surface,tile,a,error),"exact-pitch source");
            a.edits=edits;
            const auto &e=a.edits.front();
            require(Validate(a,error) && Density(a,e.point)>2.3,"physical cut");
            auto bad=a;
            bad.edits[0].point.x+=.001f;
            require(!Validate(bad,error),"reject detached local centre");
            bad.edits=a.edits;
            bad.edits[0].sequence=0;
            bad.edits[0].model=V(0);
            require(!Validate(bad,error),"ordinary authoring retains its protected rim");
            Source copy;
            require(Parse(Serialize(a),copy,error) && volume::SameHistory(a,copy),"round trip in model coordinates");
            bad=a;
            auto fill=e; fill.sequence++;fill.kind=Edit::Kind::Add;
            bad.edits.push_back(fill);
            require(Validate(bad,error) && Density(bad,e.point)<-2.3 && !volume::SameHistory(bad,a),"fill solid with distinct journal");
            std::swap(bad.edits[0],bad.edits[1]);
            require(!Validate(bad,error),"reject reordered cut");
            unsigned level=0;
            require(PlanetTerrainBoundaryLevel(s,a,level,error),"physical face level");
            coverage.push_back({tile,level});
            const auto &chart=*a.chart;
            auto point=[&](const Chunk &c,unsigned i){
                return chart.ModelOrigin()+chart.ModelRotation()*(V(c.anchor)+V(c.mesh.vertices[i].position));
            };
            for(auto k:Affected(a,e)){
                Chunk c;
                require(BuildChunk(a,k,c,error),"cross-face cave triangles");
                require(c.anchor==glm::vec3(0),"one draw and collision frame across internal cave chunks");
                const auto &tri=c.mesh.indices;
                for(size_t i=0;i<tri.size();i+=3)for(size_t edge=0;edge<3;++edge) {
                    V p=point(c,tri[i+edge]),q=point(c,tri[i+(edge+1)%3]);
                    if(glm::length(p)>s.radius-1 || glm::length(q)>s.radius-1)continue;
                    auto u=PlanetSurface::FaceCoordinates(tile.face,p);
                    auto v=PlanetSurface::FaceCoordinates(tile.face,q);
                    // Both ends must lie on the same cube rim. A triangle
                    // cutting across a corner also has two boundary vertices.
                    auto same=[](double a,double b){
                        return (a>=1.-6.e-8 && b>=1.-6.e-8) || (a<=-1.+6.e-8 && b<=-1.+6.e-8);
                    };
                    if((same(u.x,v.x)||same(u.y,v.y)) && glm::length(p-q)>.0001)
                        sides[tile.face].emplace_back(p,q);
                }
            }
        }
        std::vector<PlanetTileKey> pins;
        require(PreparePlanetCoverage(surface,coverage,pins,error),"protected neighbours across face edge");
        require(sides.size()==expected,"each face owns tunnel wall segments");
        for(auto &[face,eg]:sides){
            require(eg.size()>8,"actual seam tessellation");
            for(auto &[p,q]:eg) {
                double best=INFINITY;
                for(auto &[other,list]:sides)if(other!=face)
                    for(auto &[r,t]:list)
                        best=std::min(best,std::max(glm::length(p-t),glm::length(q-r)));
                worst=std::max(worst,best);
                if(best>=.0001)std::fprintf(stderr,"wall mismatch %u faces %u at %.6f %.6f %.6f gap %.7f m\n",
                                            expected,face,p.x,p.y,p.z,best);
                if(best>=.0001) {
                    std::fprintf(stderr,"second %.8f %.8f %.8f\n",q.x,q.y,q.z);
                    for(auto &[other,list]:sides)if(other!=face)for(auto &[r,t]:list)
                        if(glm::length(t-p)<.015 || glm::length(r-q)<.015)
                            std::fprintf(stderr,"other face %u reverse %.8f %.8f %.8f to %.8f %.8f %.8f\n",other,t.x,t.y,t.z,r.x,r.y,r.z);
                }
                require(best<.0001,"opposite winding edge and matching endpoints below 0.1 mm");
                ++pairs;
            }
        }
        auto missing=cuts;
        missing.erase(missing.begin());
        require(!volume::Complete(s,missing,error),"missing neighbouring excavation rejected");
        cuts.begin()->second.front().kind=Edit::Kind::Add;
        require(!volume::Complete(s,cuts,error),"mismatched fill rejected");
    };
    for(int i=0;i<3;++i)for(double a:{-1.,1.})for(double b:{-1.,1.}){
        V d(.140625);d[(i+1)%3]=a;d[(i+2)%3]=b;inspect(d,2);
    }
    for(double a:{-1.,1.})for(double b:{-1.,1.})for(double c:{-1.,1.})inspect({a,b,c},3);
    std::printf("CAVE %zu matched oriented edges, maximum gap %.9f m\n",pairs,worst);
}
} // namespace

int main() {
    try {
        continuity();
        construction();
        excavation();
        revisionTests();
        sceneTest();
        physicalBasins();
        ocean();
        groundTests();
        std::printf("PASS %u geographic source, conflict, hierarchy and continuation checks\n",checks);
        return 0;
    }catch(const std::exception &e) {
        std::fprintf(stderr,"FAIL after %u checks: %s\n",checks,e.what());
        return 1;
    }
}
