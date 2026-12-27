#include "planet/PlanetGeography.h"
#include "PlanetTiles.h"
#include "RuntimeWorld.h"
#include "SceneSerialization.h"
#include "SceneFingerprint.h"
#include "WorldPersistence.h"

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
} // namespace

int main() {
    try {
        continuity();
        revisionTests();
        sceneTest();
        std::printf("PASS %u geographic source, conflict, hierarchy and continuation checks\n",checks);
        return 0;
    }catch(const std::exception &e) {
        std::fprintf(stderr,"FAIL after %u checks: %s\n",checks,e.what());
        return 1;
    }
}
