#include "PlanetEarthworks.h"
#include "PlanetConstruction.h"
#include "LandscapeFootprint.h"
#include <map>
#include "WorldDraftControls.h"
#include "WorldSketch.h"
#include "LandscapeScope.h"
#include "EditorCreationMenu.h"
#include "InspectorFieldLabel.h"
#include "CoastBrush.h"
#include "RiverTiles.h"
#include "BrushGrid.h"
#include "TerrainRevision.h"
#include "TerrainV2Editor.h"
#include "EditorDocument.h"
#include "SceneFingerprint.h"
#include "terrain/TerrainAsset.h"
#include "DebugDraw.h"
#include "imgui.h"
#include <fstream>
#include <iomanip>

namespace LakeBrush {
namespace fs=std::filesystem;
namespace {
fs::path Folder(EditorContext& c){
    return fs::path(c.project.RootDir())/"Authoring"/"Lakes";
}
bool Fail(std::string& error,const char* message){
    error=message;
    return false;
}
bool ReadBase(const Draft& d,EditorContext& c,TerrainV2::Source& source,std::string& error){
    const auto* o=c.document.GetScene().Find(d.terrain);
    if(!o || !o->landscape || o->landscape->planet || !o->render || !o->body || o->parent ||
       o->prefabRoot || o->transform.rotation!=glm::quat(1,0,0,0) || o->transform.scale!=glm::vec3(1))
        return Fail(error,"Select an upright, unrotated planar landscape.");
    auto* asset=c.assets.Find(o->landscape->asset);
    if(!asset || asset->missing || asset->type!=AssetType::Terrain)
        return Fail(error,"Missing landscape asset.");
    TerrainV2::AssetPages pages;
    if(!pages.Open(asset->path,error))return false;
    const auto& meta=pages.Index().metadata;
    if(meta.chart || meta.samplesX>513 || meta.samplesZ>513 || !meta.edits.empty())
        return Fail(error,"Use a planar landscape up to 513 x 513 samples without volume edits.");
    if(!d.water){
        if(fs::exists(Folder(c)/(o->landscape->asset+".lake")))
            return Fail(error,"This landscape already has water. Edit it instead.");
        return pages.ReadAll(source,error);
    }
    auto* water=c.document.GetScene().Find(d.water);
    if(!water || (!water->basicWater && !water->fluidVolume) || water->parent || water->prefabRoot ||
       water->transform.rotation!=glm::quat(1,0,0,0) || d.revision!=o->landscape->asset)
        return Fail(error,"Lake changed. Reload the water before applying.");
    std::ifstream recipe(Folder(c)/(d.revision+".lake"));
    unsigned long long id=0;
    std::string base,product;
    if(!(recipe>>id>>base>>product) || id!=d.water || base!=d.original ||
       base.size()!=64 || base.find_first_not_of("0123456789abcdef")!=std::string::npos ||
       pages.Index().fingerprint!=product)
        return Fail(error,"Bed changed outside the brush. Refusing to overwrite terrain edits.");
    const auto file=Folder(c)/(base+".base");
    std::string digest;
    if(!SceneFingerprintSha256File(file.string(),digest,error) || digest!=base)
        return Fail(error,"The original terrain snapshot is missing or damaged.");
    std::ifstream input(file,std::ios::binary);
    return TerrainV2::Parse(std::string(std::istreambuf_iterator<char>(input),{}),source,error);
}

// Both revision keys carry the same spline, section digest and ordered owners.
// Only the base and cooked fingerprints in the first line are tile-specific.
bool PairOwners(Draft& d,EditorContext& c,std::istream& in,std::string& error){
    const auto selected=d.terrain;
    std::string digest;
    if(!(in>>digest))return Fail(error,"Missing river section digest.");
    std::string common;
    for(int i=0;i<2;++i){
        auto& id=i?d.second:d.terrain;
        auto& base=i?d.secondOriginal:d.original;
        auto& revision=i?d.secondRevision:d.revision;
        glm::vec3 pos;
        if(!(in>>id>>base>>revision>>pos.x>>pos.y>>pos.z))
            return Fail(error,"Missing river landscape binding.");
        auto* o=c.document.GetScene().Find(id);
        if(!o || !o->landscape || o->landscape->asset!=revision || o->transform.position!=pos ||
           revision.size()!=32 || revision.find_first_not_of("0123456789abcdef")!=std::string::npos)
            return Fail(error,"Both river landscapes must retain their position and revision.");
        std::ifstream file(Folder(c)/(revision+".lake"));
        unsigned long long water=0;
        std::string original,product;
        if(!(file>>water>>original>>product) || water!=d.water || original!=base)
            return Fail(error,"Missing or stale paired river recipe.");
        std::string suffix(std::istreambuf_iterator<char>(file),{});
        if(!i)common=std::move(suffix);
        else if(common!=suffix)return Fail(error,"The two river recipes disagree.");
    }
    if(d.terrain==d.second || (selected!=d.terrain && selected!=d.second))
        return Fail(error,"Invalid paired river ownership.");
    return true;
}

struct Bed {
    SceneObjectId id{};
    glm::vec3 position{};
    LandscapeScope::Patch patch;
    std::string base, fingerprint;
    TerrainRevision::Products products;
    bool previous=false, touched=false;
};

// A suffix after the section digest binds every affected revision to the same
// body. Old single-tile recipes end at the digest and need no migration.
bool Bindings(const Draft& d,EditorContext& c,std::map<SceneObjectId,Draft>& old,std::string& error){
    if(!d.water)return true;
    std::ifstream in(Folder(c)/(d.revision+".lake"));
    std::string line,digest;
    std::getline(in,line);
    std::getline(in,digest);
    in>>std::ws;
    if(in.eof()){old.emplace(d.terrain,d);return true;}
    unsigned count;
    std::string tag,common;
    if(!(in>>tag>>count) || tag!="beds1" || !count || count>1024)
        return Fail(error,"Invalid water bed list.");
    for(unsigned i=0;i<count;++i){
        Draft owner;
        owner.water=d.water;
        glm::vec3 pos;
        if(!(in>>owner.terrain>>owner.original>>owner.revision>>pos.x>>pos.y>>pos.z))
            return Fail(error,"Incomplete water bed list.");
        const auto* o=c.document.GetScene().Find(owner.terrain);
        if(!LandscapeScope::Tile(o) || o->landscape->asset!=owner.revision || o->transform.position!=pos ||
           owner.revision.size()!=32 || owner.revision.find_first_not_of("0123456789abcdef")!=std::string::npos ||
           !old.emplace(owner.terrain,owner).second)
            return Fail(error,"Water bed missing, moved or changed. Restore the original tiles first.");
        std::ifstream file(Folder(c)/(owner.revision+".lake"));
        std::string prefix;
        if(!(file>>prefix>>prefix>>prefix))return Fail(error,"Missing water bed recipe.");
        std::string rest(std::istreambuf_iterator<char>(file),{});
        if(!i)common=rest;
        else if(rest!=common)return Fail(error,"Water bed recipes disagree.");
    }
    if(!old.count(d.terrain) || old.at(d.terrain).original!=d.original || (in>>tag))
        return Fail(error,"Stale water ownership.");
    return true;
}

bool JoinedBeds(const Draft& d,EditorContext& c,const std::vector<Reach>& reaches,std::vector<Bed>& beds,glm::vec3& position,
                TerrainV2::Source& source,std::string& error){
    std::map<SceneObjectId,Draft> old;
    if(!Bindings(d,c,old,error))return false;
    const auto& scene=c.document.GetScene();
    std::vector<SceneObjectId> ids;
    // Include the previous footprint so that moving the water restores every
    // vacated sample. Coastlines explicitly run to the outer edge of the block.
    auto lo=glm::vec2(position.x,position.z),hi=lo;
    for(const auto& it:old){
        const auto p=scene.Find(it.first)->transform.position;
        lo=glm::min(lo,glm::vec2(p.x,p.z));
        hi=glm::max(hi,glm::vec2(p.x,p.z));
    }
    const float rim=2*source.spacing;
    for(auto p:d.points){
        lo=glm::min(lo,p-rim);
        hi=glm::max(hi,p+rim);
    }
    for(size_t i=0;i<reaches.size();++i){
        glm::vec2 p,h;
        BankBounds(d,glm::vec3(0),reaches,i,p,h);
        lo=glm::min(lo,p-h-rim);
        hi=glm::max(hi,p+h+rim);
    }
    auto intersects=[&](const SceneObject& tile){
        if(d.shape==Draft::Coastline)return true;
        const auto p=tile.transform.position,h=tile.render->halfExtents;
        return p.x+h.x>lo.x && p.x-h.x<hi.x && p.z+h.z>lo.y && p.z-h.z<hi.y;
    };
    if(!LandscapeScope::DiscoverPlanar(scene,*scene.Find(d.terrain),intersects,ids,error))return false;
    for(const auto& it:old)if(std::find(ids.begin(),ids.end(),it.first)==ids.end())
        return Fail(error,"Reconnect the original water beds before applying.");
    if(d.shape==Draft::Coastline){
        for(auto id:ids)for(const auto& other:scene.Objects()){
            if(!LandscapeScope::Tile(&other) || std::find(ids.begin(),ids.end(),other.id)!=ids.end())continue;
            const auto& a=*scene.Find(id);
            const auto dist=glm::abs(a.transform.position-other.transform.position);
            const auto span=a.render->halfExtents+other.render->halfExtents;
            if(dist.x==span.x && dist.z==span.z)
                return Fail(error,"Connect the diagonal terrain corner before shaping a coast.");
        }
    }
    if(ids.size()==1)return true;
    size_t cells=0,chunks=0;
    for(auto id:ids){
        const auto& tile=*scene.Find(id);
        auto& b=beds.emplace_back();
        b.id=id;b.position=tile.transform.position;b.previous=old.count(id);
        auto& s=b.patch.original;
        Draft fresh;
        fresh.terrain=id;
        if(id==d.terrain)s=std::move(source);
        else if(!ReadBase(b.previous?old.at(id):fresh,c,s,error))return false;
        const auto h=tile.render->halfExtents;
        if(!tile.body->enabled || !tile.renderVisible || !tile.render->visible ||
           h.x!=(s.samplesX-1)*s.spacing*.5f || h.z!=(s.samplesZ-1)*s.spacing*.5f)
            return Fail(error,"Check terrain bounds, visibility and collision before shaping water.");
        cells+=size_t(s.samplesX-1)*(s.samplesZ-1);
        chunks+=s.ChunksX()*s.ChunksZ();
        if(cells>524288 || chunks>1024)return Fail(error,"Water preview exceeds 524288 cells or 1024 chunks.");
    }
    return LandscapeScope::Assemble(beds,position,source,error,true);
}

bool SaveBase(const fs::path& folder,const std::string& hash,const std::string& bytes,std::string& error){
    auto original=folder/(hash+".base");
    if(!ValidateTerrainWritePath(original.string(),error))return false;
    if(!fs::exists(original))
        return PublishAuthoringOutputs(folder.string(),{{original.string(),bytes,{},false}},error);
    std::string digest;
    return (SceneFingerprintSha256File(original.string(),digest,error) && digest==hash) ||
           Fail(error,"Invalid base snapshot.");
}

std::string SectionState(const SceneObject& o){
    auto p=o.transform.position;
    std::ostringstream text;
    text<<std::setprecision(9)<<o.id<<' '<<p.x<<' '<<p.y<<' '<<p.z<<' ';
    if(o.basicWater)text<<EncodeBasicWater(*o.basicWater);
    if(o.fluidVolume){
        auto& g=*o.fluidVolume;
        text<<"grid "<<g.spacing<<' '<<g.countX<<' '<<g.countY<<' '<<g.countZ<<' '<<g.fillHeight<<' '<<g.seaEdge;
        for(auto point:g.fillOutline)text<<' '<<point.x<<' '<<point.y;
    }
    return text.str();
}

bool PondOutline(const Draft& d,glm::vec3& center,BasicWaterSettings& lake,std::string& error){
    if(d.points.size()<3 || d.points.size()>16)return Fail(error,"Use 3–16 points around the pond.");
    auto lo=d.points.front(),hi=lo;
    float area=0;
    for(size_t i=0;i<d.points.size();++i){
        auto a=d.points[i];
        lo=glm::min(lo,a);hi=glm::max(hi,a);
    }
    auto origin=(lo+hi)*.5f;
    center={origin.x,d.level,origin.y};
    lake.footprint.clear();
    glm::vec2 half(0);
    for(auto p:d.points){
        lake.footprint.push_back(p-origin);
        half=glm::max(half,glm::abs(p-origin));
    }

    for(size_t i=0;i<lake.footprint.size();++i){
        auto a=lake.footprint[i],b=lake.footprint[(i+1)%lake.footprint.size()];
        area+=a.x*b.y-b.x*a.y;
    }
    if(area<0)std::reverse(lake.footprint.begin(),lake.footprint.end());
    lake.halfExtents={half.x,d.depth,half.y};
    lake.waveAmplitude=0;
    return ValidateBasicWater(lake,error);
}

bool Shape(const Draft& d,glm::vec3 terrain,glm::vec3& center,BasicWaterSettings& lake,
           TerrainV2::Source& source,std::string& error,std::vector<unsigned char> *footprint=nullptr){
    if(!(d.depth>=.25f && d.depth<=50 && d.bank>=source.spacing && d.bank<=100 && std::isfinite(d.level)))
        return Fail(error,"Use a depth of 0.25–50 m and a bank at least one cell wide.");
    if(!PondOutline(d,center,lake,error))return false;
    const glm::vec2 origin(center.x,center.z), half(lake.halfExtents.x,lake.halfExtents.z);
    glm::vec2 span=glm::vec2(source.samplesX-1,source.samplesZ-1)*(.5f*source.spacing);
    glm::vec2 offset=origin-glm::vec2(terrain.x,terrain.z);
    const float rim=2*source.spacing;
    if(glm::any(glm::greaterThan(glm::abs(offset)+half+rim,span)))
        return Fail(error,"Move the pond inward or make it smaller to leave room for its banks.");
    const float line=d.level-terrain.y;
    bool bottom=false;
    if(footprint)footprint->assign(source.heights.size(),0);
    // A signed distance ramp crosses zero on the drawn boundary. Beyond
    // the dry rim, blend back to the captured source, never the last carve.
    std::vector<glm::vec3> planes;
    for(size_t i=0;i<d.points.size();++i)planes.push_back(lake.EdgePlane(i));
    for(unsigned z=0;z<source.samplesZ;++z)for(unsigned x=0;x<source.samplesX;++x){
        auto p=glm::vec2(x,z)*source.spacing-span-offset;
        float distance=std::numeric_limits<float>::max();
        for(auto plane:planes)distance=std::min(distance,glm::dot(plane,glm::vec3(p,1)));
        if(distance<=-rim)continue;
        if(footprint)(*footprint)[size_t(z)*source.samplesX+x]=1;
        auto& height=source.heights[size_t(z)*source.samplesX+x];
        float target=line-d.depth*glm::clamp(distance/d.bank,-.25f,1.f);
        bottom|=distance>=d.bank;
        height=glm::mix(target,height,glm::smoothstep(source.spacing,rim,-distance));
    }
    if(!bottom)return Fail(error,"Widen the lake or reduce the bank width to reach the chosen depth.");
    return TerrainV2::Validate(source,error);
}
}

bool ReadFreshBed(unsigned long long id,EditorContext& c,TerrainV2::Source& source,std::string& error){
    Draft d; d.terrain=id;
    return ReadBase(d,c,source,error);
}

bool Load(Draft& d,EditorContext& c,std::string& error,unsigned long long owner){
    const auto selected=owner?owner:c.document.Selected();
    auto& scene=c.document.GetScene();
    const SceneObject *root=nullptr;
    if(auto *p=PlanetGeography::Find(scene,selected,root)){
        if(p->foundation || !p->mesh.empty() || !PlanetGeography::ValidateOwners(scene,error))return false;
        Draft next;
        next.terrain=root->id;
        next.frame=p->frame;
        next.geographic=true;
        if(p->ocean)next.shape=Draft::Coastline;
        if(p->cell) {
            next.mode=Draft::Mode::Advanced;
            next.cell=p->cell;
            next.windResponse=scene.Find(selected)->fluidVolume->windResponse;
        }
        next.water=selected;
        next.reaches={selected};
        next.revision=p->revision;
        next.bank=p->bank;
        next.level=p->ocean?float(p->frame.altitude):p->local.y;
        next.depth=p->halfExtents.y;
        next.scene=c.document.Path();
        for(auto v:p->footprint)next.points.push_back(v+glm::vec2(p->local.x,p->local.z));
        d=std::move(next);
        return true;
    }
    for(const auto& o:scene.Objects())if(o.landscape || o.planet){
        Draft next;
        next.terrain=o.id;
        next.revision=o.planet?PlanetStamp::BedKey(o.id,*o.planet):o.landscape->asset;
        // A freshly cooked patch has an immutable revision per edit. Prefer
        // it over an older Basic recipe keyed only by the planet geometry.
        if(o.planet && PlanetStamp::HasPatchBed(c,o))continue;
        std::ifstream in(Folder(c)/(next.revision+".lake"));
        std::string fingerprint;
        if(!(in>>next.water>>next.original>>fingerprint>>next.bank))continue;
        auto* w=scene.Find(next.water);
        if(!w)continue;
        std::string type;
        in>>type;
        // Optional prefix keeps the response when switching temporarily to
        // Basic. Direct edits on a live grid remain the source of truth.
        if(type=="wind1" && (!(in>>next.windResponse>>type) ||
           !(next.windResponse>=0 && next.windResponse<=1)))continue;
        if(type=="surf1" && (!(in>>next.runup>>type) ||
           !(next.runup>0 && next.runup<=100)))continue;
        if(w->fluidVolume)next.windResponse=w->fluidVolume->windResponse;
        next.linked=type=="net1" || type=="net2";
        next.confluence=next.linked || type=="join1" || type=="join2";
        next.headwater=type=="head1" || type=="head2";
        if(next.headwater || type=="body2" || type=="coast2" || type=="river2" || next.confluence){
            int shape,advanced;
            unsigned count,slots;
            if(!(in>>shape>>advanced>>next.cell>>next.edge>>next.width>>next.current>>next.level>>next.depth>>count)
               || shape<0 || shape>2 || advanced<0 || advanced>1 || next.edge<0 || next.edge>3 ||
               count<2 || count>16 || bool(w->fluidVolume)!=bool(advanced) || bool(w->basicWater)==bool(advanced))continue;
            next.mode=advanced?Draft::Mode::Advanced:Draft::Mode::Basic;
            next.shape=Draft::Shape(shape);
            if(next.runup>0 && next.shape!=Draft::Coastline)continue;
            next.points.resize(count);
            for(auto& p:next.points)in>>p.x>>p.y;
            if(!(in>>slots) || !slots || slots>24)continue;
            if(next.confluence && (shape!=Draft::River || count!=(next.linked?6:4) || slots!=(next.linked?7:4)))continue;
            next.reaches.resize(slots);
            for(auto& id:next.reaches)in>>id;
            if(!in || next.reaches.front()!=next.water)continue;
            if(next.headwater && (shape!=Draft::River || count>9 || slots!=3*(count-1) ||
               !(in>>next.fall) || !(next.fall>=0 && next.fall<=50)))continue;
            if(type=="coast2" && (shape!=Draft::Coastline || !(in>>next.shelf) ||
               !(next.shelf>0 && next.shelf<next.bank)))continue;
        }else if(!w->basicWater || w->basicWater->footprint.empty())continue;
        else if(!type.empty()){
            unsigned count;
            if(type=="river1"){
                if(!(in>>next.width>>next.current>>count) || count<2 || count>9)continue;
                next.shape=Draft::River;
            }else if(type=="coast1"){
                if(!(in>>next.edge>>count) || next.edge<0 || next.edge>3 || count<2 || count>16)continue;
                next.shape=Draft::Coastline;
            }else continue;
            next.points.resize(count);
            for(auto& p:next.points)in>>p.x>>p.y;
            next.reaches.resize((next.shape==Draft::River?3:1)*(count-1));
            for(auto& id:next.reaches)in>>id;
            if(!in || next.reaches.front()!=next.water)continue;
        }
        const auto planet=o.planet?o.id:o.landscape->planet;
        const auto* target=scene.Find(selected);
        const bool sameSite=planet && (planet==selected ||
            (target && target->landscape && target->landscape->planet==planet));
        if(!sameSite && std::find(next.reaches.begin(),next.reaches.end(),selected)==next.reaches.end() &&
           selected!=next.water && selected!=next.terrain)continue;
        next.scene=c.document.Path();
        if(type=="head2" || type=="river2" || type=="join2" || type=="net2"){
            if(next.shape!=Draft::River || (!next.confluence && (next.points.size()>9 ||
               next.reaches.size()!=3*(next.points.size()-1))) ||
               !PairOwners(next,c,in,error))return false;
        }else if(type!="body2" && type!="coast2" && !next.headwater && !next.confluence){
            next.level=w->transform.position.y;
            next.depth=w->basicWater->halfExtents.y;
            if(next.shape==Draft::Lake)for(auto p:w->basicWater->footprint)
                next.points.push_back(p+glm::vec2(w->transform.position.x,w->transform.position.z));
        }
        if(!next.second && type!="river1" && type!="coast1" && !type.empty()){
            std::map<SceneObjectId,Draft> owners;
            if(!Bindings(next,c,owners,error))return false;
        }
        d=std::move(next);
        return true;
    }
    return Fail(error,"Select brush water or its landscape.");
}

static bool Ocean(const Draft &d) { return d.geographic && d.shape==Draft::Coastline; }

static bool ApplyOcean(Draft& d,EditorContext& c,std::string& error) {
    auto &doc=c.document;
    const auto &scene=doc.GetScene();
    auto *host=scene.Find(d.terrain);
    if(!host || !host->planet || d.mode!=Draft::Mode::Basic || !d.points.empty() || d.second ||
       PlanetStamp::HasBed(c,*host))
        return Fail(error,"Use Basic ocean on a planet without a projected final bed.");
    const auto &s=*host->planet;
    if(d.water) {
        auto *old=PlanetGeography::Find(s,d.water);
        if(!old || !old->ocean || !scene.Find(d.water) || !PlanetGeography::ValidateOwners(scene,error))
            return Fail(error,"Reopen the current ocean before applying.");
    }
    PlanetFeature sea;
    sea.id=d.water?d.water:scene.NextId();
    sea.ocean=true;
    sea.frame={{0,1,0},d.level};
    sea.halfExtents={1,d.depth,1};
    Scene candidate=scene;
    if(!PlanetGeography::Replace(*candidate.Find(d.terrain)->planet,sea,d.revision,error))return false;
    auto &body=d.water?*candidate.Find(d.water):candidate.CreateObject("Planet ocean");
    if(!body.basicWater)body.basicWater.emplace();
    body.basicWater->halfExtents=sea.halfExtents;
    body.basicWater->waveAmplitude=0;
    body.transform.position=sea.Position(s,scene.Settings().worldOrigin);
    body.transform.rotation=glm::quat(glm::quat_cast(sea.frame.Rotation(s)));
    if(!PlanetGeography::ValidateOwners(candidate,error))return false;
    doc.BeginEdit();
    doc.GetScene()=std::move(candidate);
    doc.CommitEdit();
    if(!doc.ValidationError().empty())return Fail(error,doc.ValidationError().c_str());
    d.water=sea.id;
    d.frame=sea.frame;
    d.scene=doc.Path();
    d.reaches={sea.id};
    d.revision=PlanetGeography::Find(*doc.GetScene().Find(d.terrain)->planet,sea.id)->revision;
    doc.Select(sea.id);
    return true;
}

static bool ApplyPond(Draft& d,EditorContext& c,std::string& error) {
    auto &doc=c.document;
    const auto &scene=doc.GetScene();
    auto *parent=scene.Find(d.terrain);
    if(!parent || !parent->planet || !d.frame ||
       d.shape!=Draft::Lake || d.second || d.confluence || d.headwater || d.runup ||
       d.linked || d.points.size()<3 || d.points.size()>16)
        return Fail(error,"Choose a planet and draw a pond.");
    const auto &s=*parent->planet;
    BasicWaterSettings lake;
    if(d.water) {
        auto w=scene.Find(d.water);
        auto saved=PlanetGeography::Find(s,d.water);
        if(!w || !saved || saved->ocean || saved->frame!=d.frame || saved->revision!=d.revision ||
           (!w->basicWater && !w->fluidVolume) || !PlanetGeography::ValidateOwners(scene,error))
            return Fail(error,"The pond changed. Reopen it before applying this outline.");
        if(w->basicWater) lake=*w->basicWater;
        else {
            lake.density=w->fluidVolume->density;
            lake.color=w->fluidVolume->color;
            lake.opacity=w->fluidVolume->opacity;
        }
    }
    double extent=0;
    for(auto v:d.points) {
        if(!std::isfinite(glm::length(v)))return Fail(error,"Use finite pond coordinates.");
        extent=std::max(extent,double(glm::max(std::abs(v.x),std::abs(v.y))));
    }
    TerrainV2::Source grid;
    std::vector<unsigned char> covered;
    PlanetFeature p;
    p.id=d.water?d.water:scene.NextId();
    p.frame=d.frame;
    p.bank=d.bank;
    if(!PlanetConstruction::Grid(s,d.frame,extent+3,grid,error) ||
       !Shape(d,{},p.local,lake,grid,error,&covered))return false;
    p.halfExtents=lake.halfExtents;
    p.footprint=lake.footprint;
    SceneFluidVolumeComponent fluid;
    if(d.mode==Draft::Mode::Advanced) {
        glm::vec3 centre;
        if(!BuildGrid(d,{{p.local,lake}},scene,fluid,centre,error))return false;
        p.cell=d.cell;
    }
    PlanetSettings result;
    if(!PlanetConstruction::Prepare(c,*parent,p,d.revision,grid,covered,result,error))return false;
    const PlanetConstruction::Space space(s,d.frame,scene.Settings().worldOrigin);
    Scene candidate=scene;
    candidate.Find(parent->id)->planet=std::move(result);
    auto &body=d.water?*candidate.Find(d.water):candidate.CreateObject("Pond "+std::to_string(p.id));
    if(p.cell) {
        body.basicWater.reset();
        body.fluidVolume=std::move(fluid);
    }else {
        body.fluidVolume.reset();
        body.basicWater=std::move(lake);
    }
    body.transform.position=p.Position(s,scene.Settings().worldOrigin);
    body.transform.rotation=glm::quat(glm::quat_cast(space.rotation));
    if(!PlanetGeography::ValidateOwners(candidate,error))return false;
    doc.BeginEdit();
    doc.GetScene()=std::move(candidate);
    doc.CommitEdit();
    if(!doc.ValidationError().empty())return Fail(error,doc.ValidationError().c_str());
    d.water=p.id;
    d.reaches={p.id};
    d.scene=doc.Path();
    d.revision=PlanetGeography::Find(*scene.Find(d.terrain)->planet,p.id)->revision;
    doc.Select(p.id);
    return true;
}

bool Apply(Draft& d,EditorContext& c,std::string& error,bool preview){
    if(preview && (d.geographic || d.water || d.shape!=Draft::Lake || d.mode!=Draft::Mode::Basic))
        return Fail(error,"Preview requires a new Basic pond.");
    auto& doc=c.document;
    if(!c.project.IsLoaded() || doc.EditInProgress() || (d.water && d.scene!=doc.Path()))
        return Fail(error,"Open the project and finish the active edit first.");
    bool advanced=d.mode==Draft::Mode::Advanced;
    if(advanced && !c.project.Settings().advancedFluidDynamics)
        return Fail(error,"Enable Advanced Fluid Dynamics in Project Settings first.");
    if(!advanced && !c.project.Settings().basicWater)return Fail(error,"Enable Basic Water in Project Settings first.");
    try{
        if(Ocean(d))return ApplyOcean(d,c,error);
        if(d.geographic)return ApplyPond(d,c,error);
        if(!(d.windResponse>=0 && d.windResponse<=1))return Fail(error,"Choose a wind response from 0 to 1.");
        if(!(d.runup>=0 && d.runup<=100) || (d.runup>0 && d.shape!=Draft::Coastline))
            return Fail(error,"Run-up room needs a coast and a distance of 0–100 m.");
        if(d.headwater && d.shape!=Draft::River)return Fail(error,"Headwater release needs a river.");
        if(d.linked && !d.confluence)return Fail(error,"Linked joins require a river network.");
        if(d.confluence && d.shape!=Draft::River)
            return Fail(error,"Y junctions require a river.");
        if(d.second && (d.shape!=Draft::River || d.second==d.terrain))
            return Fail(error,"Choose a river and two different landscapes.");
        TerrainV2::Source source,other;
        const auto* anchor=doc.GetScene().Find(d.terrain);
        const auto* planet=anchor && anchor->landscape && anchor->landscape->planet ?
            doc.GetScene().Find(anchor->landscape->planet):(anchor && anchor->planet ? anchor : nullptr);
        PlanetSettings dry;
        glm::vec3 pole;
        if(planet && planet->planet){
            if(PlanetGeography::HasFeatures(*planet->planet))
                return Fail(error,"This planet has independent works. Choose Basic pond on the planet surface.");
            if(d.second || d.shape==Draft::Coastline)
                return Fail(error,"Draw one pond or river on the planet. Projected patches join automatically.");
            dry=*planet->planet;
            auto revision=anchor->planet?PlanetStamp::BedKey(anchor->id,dry):anchor->landscape->asset;
            if(d.water){
                auto* w=doc.GetScene().Find(d.water);
                std::ifstream recipe(Folder(c)/(revision+".lake"));
                SceneObjectId id=0;
                std::string base,signature;
                if(!w || (!w->basicWater && !w->fluidVolume) || d.revision!=revision || !(recipe>>id>>base>>signature) ||
                   id!=d.water || base!=d.original || dry.patches.empty() ||
                   signature!=SceneFingerprintSha256(EncodePlanetSettings(dry)))
                    return Fail(error,"Planet bed changed. Reload the original water before editing.");
                if(!PlanetGeography::ProjectedBed(dry,nullptr,error))return false;
                if(SceneFingerprintSha256(EncodePlanetSettings(dry))!=base)
                    return Fail(error,"Original planet provider does not match this water.");
            }else if(PlanetStamp::HasBed(c,*planet))
                return Fail(error,"Edit the existing planetary water body.");
            if(!PlanetEarthworks::Grid(doc.GetScene(),dry,source,pole,error))return false;
        }else if(!ReadBase(d,c,source,error))return false;
        const auto bytes=planet?EncodePlanetSettings(dry):TerrainV2::Serialize(source);
        const auto hash=SceneFingerprintSha256(bytes);
        const auto folder=Folder(c);
        auto& scene=doc.GetScene();
        std::string otherBytes,otherHash;
        if(d.second){
            Draft peer=d;
            peer.terrain=d.second;peer.revision=d.secondRevision;peer.original=d.secondOriginal;
            if(!ReadBase(peer,c,other,error))return false;
            otherBytes=TerrainV2::Serialize(other);
            otherHash=SceneFingerprintSha256(otherBytes);
        }
        BasicWaterSettings lake;
        if(d.water){
            const auto* owner=scene.Find(d.water);
            if(owner->basicWater)lake=*owner->basicWater;
            else{
                auto& g=*owner->fluidVolume;
                lake.color=g.color;lake.opacity=g.opacity;lake.density=g.density;
            }
        }
        glm::vec3 center;
        std::vector<Reach> reaches;
        auto position=planet?pole:scene.Find(d.terrain)->transform.position;
        std::vector<Bed> beds;
        if(d.shape==Draft::River && !Ribbon(d,lake,reaches,error))return false;
        if(!planet && !d.second && !JoinedBeds(d,c,reaches,beds,position,source,error))return false;
        if(d.shape!=Draft::Lake){
            if(d.shape==Draft::Coastline){
                if(!Coast(d,position,source,lake,reaches,error))return false;
            }else{
                if(d.second){
                    if(!PairChannel(d,position,scene.Find(d.second)->transform.position,
                                    source,other,reaches,error))return false;
                    if(!LandscapeScope::ProtectPair(c,d.terrain,d.second,source,other,error))return false;
                }else if(!Channel(d,position,source,reaches,error))return false;
            }
            if(!TerrainV2::Validate(source,error))return false;
        }else{
            if(!Shape(d,position,center,lake,source,error))return false;
            reaches.push_back({center,lake});
        }
        if(d.water && !d.reaches.empty()){
            if(d.reaches.size()!=reaches.size())return Fail(error,"Keep the original number of controls.");
            std::ifstream saved(Folder(c)/(d.revision+".lake"));
            std::string line;
            std::getline(saved,line);
            std::string expected;
            std::getline(saved,expected);
            const bool linked=line.find(" net1 ")!=std::string::npos || line.find(" net2 ")!=std::string::npos;
            const bool fork=linked || line.find(" join1 ")!=std::string::npos || line.find(" join2 ")!=std::string::npos;
            const bool paired=line.find(" head2 ")!=std::string::npos || line.find(" river2 ")!=std::string::npos || line.find(" join2 ")!=std::string::npos ||
                              line.find(" net2 ")!=std::string::npos;
            if(d.linked!=linked || d.confluence!=fork || paired!=bool(d.second))
                return Fail(error,"Reload the original river topology and tile selection.");
            if(paired){
                Draft owners=d;
                std::istringstream tail(expected+" "+std::string(std::istreambuf_iterator<char>(saved),{}));
                if(!PairOwners(owners,c,tail,error))return false;
                if(owners.terrain!=d.terrain || owners.second!=d.second)
                    return Fail(error,"River landscape selection changed.");
            }
            std::ostringstream state;
            for(auto id:d.reaches){
                auto* o=scene.Find(id);
                if(!o || o->transform.scale!=glm::vec3(1) || o->parent || o->prefabRoot || o->transform.rotation!=glm::quat(1,0,0,0))
                    return Fail(error,"Water section missing or transformed.");
                state<<SectionState(*o);
            }
            if(SceneFingerprintSha256(state.str())!=expected)
                return Fail(error,"Generated water changed outside the brush.");
        }
        SceneFluidVolumeComponent grid;
        glm::vec3 gridPosition{};
        if(advanced && !BuildGrid(d,reaches,scene,grid,gridPosition,error))return false;
        if(preview)return true;
        if((!planet && beds.empty() && !SaveBase(folder,hash,bytes,error)) ||
           (d.second && !SaveBase(folder,otherHash,otherBytes,error)))return false;
        TerrainRevision::Products products,peerProducts;
        auto cook=[&](const TerrainV2::Source& input,TerrainRevision::Products& out,std::string& fingerprint){
            if(!TerrainRevision::Cook(input,c,out,"lake-",error))return false;
            TerrainV2::AssetPages pages;
            if(!pages.Open(c.assets.Find(out.terrain)->path,error))return false;
            fingerprint=pages.Index().fingerprint;
            return true;
        };
        std::string fingerprint,peerFingerprint;
        Bed* first=nullptr;
        unsigned touched=0;
        for(auto& b:beds){
            auto next=b.patch.original;
            b.patch.Samples(source,[&](unsigned i,unsigned k){
                b.touched|=next.heights[i]!=source.heights[k];
                next.heights[i]=source.heights[k];
            });
            if(!b.touched && !b.previous)continue;
            if(b.touched){
                if(!first)first=&b;
                ++touched;
                auto dry=TerrainV2::Serialize(b.patch.original);
                b.base=SceneFingerprintSha256(dry);
                if(!SaveBase(folder,b.base,dry,error))return false;
            }
            if(!cook(next,b.products,b.fingerprint))return false;
        }
        if(!beds.empty() && !first)return Fail(error,"No terrain samples changed. Check water depth and placement.");
        PlanetEarthworks::Revision geographic;
        if(planet){
            const PlanetWater::Bounds domain(gridPosition,grid);
            if(!geographic.Prepare(c,*planet,dry,source,error,d.terrain,false,advanced?&domain:nullptr))return false;
            if(geographic.waterTile)products=geographic.products.at(geographic.waterTile);
            else if(anchor->planet)products.terrain=PlanetStamp::BedKey(anchor->id,geographic.settings);
            else products=geographic.products.at(d.terrain);
            fingerprint=SceneFingerprintSha256(EncodePlanetSettings(geographic.settings));
        }
        if((!planet && beds.empty() && !cook(source,products,fingerprint)) ||
           (d.second && !cook(other,peerProducts,peerFingerprint)))return false;
        doc.BeginEdit();
        if(planet)geographic.Install(scene);
        else if(!first)TerrainRevision::Install(scene.Find(d.terrain),products);
        for(auto& b:beds)if(b.previous || b.touched)TerrainRevision::Install(scene.Find(b.id),b.products);
        if(d.second)TerrainRevision::Install(scene.Find(d.second),peerProducts);
        std::vector<unsigned long long> ids;
        std::ostringstream state;
        for(size_t i=0;i<reaches.size();++i){
            auto existing=i<d.reaches.size()?d.reaches[i]:(i?0:d.water);
            auto& w=existing?*scene.Find(existing):scene.CreateObject(
                d.shape==Draft::Lake?"Water lake":(d.shape==Draft::River?"Water river ":"Water coast ")+std::to_string(i+1));
            w.basicWater.reset();
            w.fluidVolume.reset();
            w.transform.position=reaches[i].center;
            if(!advanced)w.basicWater=std::move(reaches[i].water);
            else if(!i){
                w.fluidVolume=grid;
                w.transform.position=gridPosition;
            }
            ids.push_back(w.id);
            state<<SectionState(w);
        }
        auto id=ids.front();
        std::ostringstream recipe;
        recipe<<' '<<std::setprecision(9)<<d.bank;
        if(d.windResponse>0)recipe<<" wind1 "<<d.windResponse;
        if(d.runup>0)recipe<<" surf1 "<<d.runup;
        const bool shelf=d.shape==Draft::Coastline && d.shelf>0;
        const char* kind=d.headwater?(d.second?" head2 ":" head1 "):shelf?" coast2 ":d.linked?(d.second?" net2 ":" net1 "):
                         d.confluence?(d.second?" join2 ":" join1 "):(d.second?" river2 ":" body2 ");
        recipe<<kind<<int(d.shape)<<' '<<advanced<<' '<<d.cell<<' '<<d.edge<<' '
              <<d.width<<' '<<d.current<<' '<<d.level<<' '<<d.depth<<' '<<d.points.size();
        for(auto p:d.points)recipe<<' '<<p.x<<' '<<p.y;
        recipe<<' '<<ids.size();
        for(auto section:ids)recipe<<' '<<section;
        if(shelf)recipe<<' '<<d.shelf;
        if(d.headwater)recipe<<' '<<d.fall;
        recipe<<'\n'<<SceneFingerprintSha256(state.str())<<'\n';
        if(d.second || first){
            auto binding=[&](auto tile,const auto& base,const auto& revision){
                auto p=scene.Find(tile)->transform.position;
                recipe<<tile<<' '<<base<<' '<<revision<<' '<<p.x<<' '<<p.y<<' '<<p.z<<'\n';
            };
            if(first){
                recipe<<"beds1 "<<touched<<'\n';
                for(auto& b:beds)if(b.touched)binding(b.id,b.base,b.products.terrain);
            }else{
                binding(d.terrain,hash,products.terrain);
                binding(d.second,otherHash,peerProducts.terrain);
            }
        }
        std::vector<AuthoringOutput> outputs;
        auto publish=[&](const auto& revision,const auto& base,const auto& product){
            auto target=folder/(revision+".lake");
            outputs.push_back({target.string(),std::to_string(id)+" "+base+" "+product+recipe.str(),{},false});
        };
        if(!first)publish(products.terrain,hash,fingerprint);
        for(auto& b:beds)if(b.touched)publish(b.products.terrain,b.base,b.fingerprint);
        if(d.second)publish(peerProducts.terrain,otherHash,peerFingerprint);
        if(!PublishAuthoringOutputs(folder.string(),outputs,error)){
            doc.CancelEdit();return false;
        }
        doc.CommitEdit();
        if(!doc.ValidationError().empty()){error=doc.ValidationError();return false;}
        d.reaches=std::move(ids);
        d.water=id;d.original=hash;d.revision=products.terrain;d.scene=doc.Path();
        if(geographic.waterTile)d.terrain=geographic.waterTile;
        if(first){d.terrain=first->id;d.original=first->base;d.revision=first->products.terrain;}
        if(d.second){d.secondOriginal=otherHash;d.secondRevision=peerProducts.terrain;}
        doc.Select(id);
        return true;
    }catch(const std::exception& e){
        if(doc.EditInProgress())doc.CancelEdit();
        error=e.what();return false;
    }
}

static unsigned PointLimit(const Draft& d){
    if(d.shape!=Draft::River)return 16;
    return d.linked?6:d.confluence?4:9;
}

void Footer(Draft &d, EditorContext &c, TerrainV2Editor *terrain) {
    auto &session = c.panels.session;
    if (!d.terrain) return;
    const unsigned minimum = Ocean(d) ? 0 : d.shape == Draft::Lake ? 3 :
        d.shape == Draft::River && d.confluence ? (d.linked ? 6 : 4) : 2;
    const auto choice = WorldDraft::Actions("Apply", unsigned(d.points.size()), minimum, session.waterDirty);
    if (choice == WorldDraft::Choice::Discard) {
        d = Draft{};
        session.resetWater = true;
        session.active = EditorToolSession::Select;
        c.panels.showLakeBrush = session.reviewPlay;
        c.panels.status = "Water draft discarded. Scene unchanged.";
        return;
    }
    if (choice != WorldDraft::Choice::Apply) return;
    std::string why;
    if (terrain && !terrain->Guard(c.panels)) d.message = "Save or discard pending terrain edits first.";
    else if (!Apply(d, c, why)) d.message = why;
    else {
        session.resetWater = true;
        session.active = EditorToolSession::Select;
        d.message = Ocean(d) ? "Sea level updated. Terrain unchanged." : "Water and bed updated.";
        if (auto &f = c.document.GetScene().Find(d.water)->fluidVolume)
            d.message += " " + std::to_string(f->countX * f->countY * f->countZ) + " cells.";
    }
    c.panels.status = d.message;
}

void Controls(Draft& d, EditorContext& c) {

    const auto &scene=c.document.GetScene();
    auto reset=[&]{
        d={};d.scene=c.document.Path();
        const auto* target=c.document.SelectedObject();
        if(target && (target->planet || (target->landscape && target->landscape->planet))){
            const auto* parent=target->planet?target:scene.Find(target->landscape->planet);
            if(parent && parent->planet){
                d.terrain=target->id;
                d.geographic=bool(target->planet) && !PlanetStamp::HasBed(c,*parent);
                if(!d.geographic)d.level=float(PlanetEarthworks::Origin(scene,*parent->planet).y);
            }
            return;
        }
        if(!LandscapeScope::Tile(target)){
            target=nullptr;
            for(const auto& o:scene.Objects())if(LandscapeScope::Tile(&o)){
                if(target)return; // With no selection, only infer an unambiguous target.
                target=&o;
            }
        }
        if(!target)return;
        d.terrain=target->id;
        d.level=target->transform.position.y;
        if(const auto *other=LandscapeScope::Partner(c.document,d.terrain)){
            d.second=other->id;
            d.shape=Draft::River;
        }
    };
    if(d.scene!=c.document.Path() || !d.terrain)reset();
    auto &session=c.panels.session;
    if(!d.terrain) {
        if(std::any_of(scene.Objects().begin(),scene.Objects().end(),[](const auto& o){return LandscapeScope::Tile(&o);})){
            ImGui::TextWrapped("Where should the water go?");
            if(WorldDraft::LandscapeTargets(scene,d.terrain,nullptr))
                d.level=scene.Find(d.terrain)->transform.position.y;
        }else{
            ImGui::TextWrapped("Select a landscape or an attached planetary patch.");
            if(ImGui::Button("Create landscape...",{-1,0}))
                RequestEditorCreation(c.panels,c.requests,"open.landscape");
        }
    }
    if(d.terrain){
        auto* ground=scene.Find(d.terrain);
        const bool site=ground && (ground->planet || (ground->landscape && ground->landscape->planet));
        const auto &settings=c.project.Settings();
        const bool globe=ground && ground->planet;
        if(!Ocean(d) && WorldDraft::Draw("Draw water",session.active==EditorToolSession::Body))
            session.active=session.active==EditorToolSession::Body?EditorToolSession::Select:EditorToolSession::Body;
        const auto* body=scene.Find(d.water);
        if(!Ocean(d))WorldDraft::Target(body?body->name.c_str():nullptr,unsigned(d.points.size()),session.waterDirty,c.document.IsDirty());
        if(Ocean(d)) {
            ImGui::TextWrapped("%s  /  %s",body?body->name.c_str():"Planet ocean",
                session.waterDirty?"Draft":!body?"New":c.document.IsDirty()?"Applied, scene unsaved":"Saved");
        }else if(d.geographic) {
            ImGui::TextWrapped("Planet pond · Waterline relative to the first point");
            if(d.water && !session.waterDirty && ImGui::Button("Draw another pond",{-1,0})){
                c.document.Select(d.terrain);
                reset();
                session.active=EditorToolSession::Body;
                session.resetWater=true;
            }
        }else if(site) ImGui::TextWrapped("Projected bed · Within 26 m of the world-up pole");
        else if(!d.second)
            ImGui::TextWrapped(d.shape==Draft::Coastline?"Coast extends to connected outer edges":"Banks follow connected terrain");
        else WorldDraft::Ground(scene,d.terrain,d.second);
        const auto space=ImGui::GetContentRegionAvail().x, gap=ImGui::GetStyle().ItemSpacing.x;
        if(!d.water && d.points.empty()){
            const char* labels[]={"Pond","River",globe?"Ocean":"Coast"};
            const auto third=(space-gap*2)/3;
            const bool row=third>=ImGui::CalcTextSize("River").x+2*ImGui::GetStyle().FramePadding.x;
            for(int i=0;i<3;++i){
                if(row && i)ImGui::SameLine();
                ImGui::BeginDisabled((d.second && i!=Draft::River) || (site && !globe && i==Draft::Coastline) ||
                    (globe && PlanetGeography::HasFeatures(*ground->planet) && i==Draft::River));
                if(WorldDraft::ShapeButton(labels[i],WorldDraft::Shape(int(WorldDraft::Shape::Pond)+i),d.shape==i,row?third:space)){
                    session.active=EditorToolSession::Body;
                    if(d.shape!=i){
                        if(Ocean(d))d.depth=Draft{}.depth;
                        d.shape=Draft::Shape(i);
                        if(ground && ground->planet) {
                            d.geographic=d.shape==Draft::Coastline || (d.shape==Draft::Lake && !PlanetStamp::HasBed(c,*ground));
                            d.frame={};
                            d.level=d.geographic?0.f:float(PlanetEarthworks::Origin(scene,*ground->planet).y);
                        }
                        d.shelf=0;d.runup=0;d.headwater=false;
                        d.confluence=d.linked=false;
                        d.message.clear();
                        if(Ocean(d)){
                            d.mode=Draft::Mode::Basic;
                            d.depth=50;
                            if(auto &g=ground->planet->geography)for(auto &[id,p]:g->Features())if(p->ocean){
                                if(Load(d,c,d.message,id))session.resetWater=true;
                                break;
                            }
                        }
                    }
                }
                ImGui::EndDisabled();
            }
            if(d.second && ImGui::Button("Use one tile for pond or coast",{-1,0}))d.second=0;
        }
        if(Ocean(d)){
            session.waterLabel="ocean";
            ImGui::TextWrapped("Basic water around the whole planet. Land above sea level stays dry. Applying leaves the ground unchanged.");
            WorldDraft::Distance("Sea level (m)",d.level,.05f);
            WorldDraft::Distance("Depth (m)",d.depth,.1f,.1f,100000,ImGuiSliderFlags_AlwaysClamp);
            ImGui::TextWrapped("Level is relative to the planet radius. Use a local Advanced pond for physical flow.");
            if(!d.message.empty())ImGui::TextWrapped("%s",d.message.c_str());
            return;
        }
        session.waterLabel=d.shape==Draft::Lake?"pond":d.shape==Draft::River?"river":"coast";
        const bool drawing=session.active==EditorToolSession::Body;
        if(!d.water && !d.second && !d.points.empty() && d.shape==Draft::Lake && !drawing)
            ImGui::TextWrapped("Resume drawing to move the pond.");
        // A pond's local Y and depth are relative to its first ground
        // point. Warn while shaping it, before the authoritative Apply.
        const PlanetFeature *sea = nullptr;
        if (d.geographic && d.frame && d.shape == Draft::Lake && !d.points.empty() &&
            ground && ground->planet && ground->planet->geography)
            for (const auto &[id,feature] : ground->planet->geography->Features())
                if (feature->ocean) { sea = feature.get(); break; }
        const double aboveSea = sea ? d.frame.altitude+d.level-sea->frame.altitude : 0;
        if (sea && aboveSea <= d.depth) {
            ImGui::PushStyleColor(ImGuiCol_Text,ImVec4(1,.8f,.43f,1));
            if (aboveSea <= .25) ImGui::TextWrapped("Too close to the sea. Discard and start on higher ground.");
            else ImGui::TextWrapped("Pond bed meets the ocean. Use a depth below %.2f m or start higher.",aboveSea);
            ImGui::PopStyleColor();
        } else if(d.edgeGuide.outside){
            ImGui::PushStyleColor(ImGuiCol_Text,ImVec4(1,.8f,.43f,1));
            ImGui::TextWrapped("Move or shrink the %s inside the orange line. Leave %.3g m for the bank.",
                               d.shape==Draft::Lake?"pond":"river",d.edgeGuide.inset);
            ImGui::PopStyleColor();
        }else if(!d.message.empty())ImGui::TextWrapped("%s",d.message.c_str());
        const float half=(space-gap)*.5f;
        const bool pair=half>=ImGui::CalcTextSize("Advanced").x+2*ImGui::GetStyle().FramePadding.x;
        if(WorldDraft::Option("Basic",d.mode==Draft::Mode::Basic,pair?half:space))d.mode=Draft::Mode::Basic;
        if(pair)ImGui::SameLine();
        if(WorldDraft::Option("Advanced",d.mode==Draft::Mode::Advanced,pair?half:space))d.mode=Draft::Mode::Advanced;
        if(d.mode==Draft::Mode::Advanced){
            WorldDraft::Distance("Cell size (m)", d.cell, .025f, .05f, 10, ImGuiSliderFlags_AlwaysClamp);
            if(d.shape==Draft::Coastline){
                bool room=d.runup>0;
                if(ImGui::Checkbox("Allow wave run-up",&room))d.runup=room?2*d.cell:0;
                if(room)ImGui::TextWrapped("Run-up space %.3g m. Adjust under More water settings.",d.runup);
            }
            bool wind=d.windResponse>0;
            if(ImGui::Checkbox("Wind from weather",&wind))d.windResponse=wind?1.f:0.f;
            if(wind)ImGui::TextWrapped("Needs local weather. Upwind obstacles shelter the water.");
            if(d.geographic)ImGui::TextWrapped("Closed lake. Use radial gravity. Water rests when no bodies are nearby.");
            else if(site)ImGui::TextWrapped("Cover the grid with planet patches. Use radial gravity centred on the planet.");
            else ImGui::TextWrapped("One grid across terrain seams / 262144 cells per scene");
            if(!c.project.Settings().advancedFluidDynamics)ImGui::TextWrapped("Enable Advanced Fluid Dynamics in Project Settings.");
            if(d.shape==Draft::River)ImGui::TextWrapped("Advanced uses simulated flow. Authored current is retained for Basic.");
        }
        const bool basic=d.mode==Draft::Mode::Basic;
        ImGui::PushItemWidth(ImGui::GetContentRegionAvail().x*.5f);
        if(d.shape==Draft::Coastline){
            ImGui::Combo(InspectorFieldLabel("Sea edge"),&d.edge,"North (-Z)\0South (+Z)\0West (-X)\0East (+X)\0");

            ImGui::TextWrapped(d.edge<2?"Draw across X. Ends snap to sides.":"Draw across Z. Ends snap to sides.");
        }else if(d.shape==Draft::River){
            {
                int topology=d.linked?2:d.confluence?1:0;
                ImGui::BeginDisabled(d.water || !d.points.empty());
                if(ImGui::Combo(InspectorFieldLabel("River layout"),&topology,
                                "Single spline\0Y junction (two inlets)\0Linked joins (three inlets)\0")){
                    d.confluence=topology!=0;
                    if(d.confluence)d.headwater=false;
                    d.linked=topology==2;
                }
                ImGui::EndDisabled();
            }
            if(d.confluence){
                ImGui::TextWrapped(d.linked?"Place two inlets, both joins, the third inlet, then the outlet. Drag either join to reconnect.":
                                            "Place two upstream ends, the shared join, then the downstream end. Drag the join to reconnect all arms.");
                const char* names[]={"First inlet","Second inlet",d.linked?"First join":"Shared join",
                                     d.linked?"Second join":"Outlet","Third inlet","Outlet"};
                const int count=d.linked?6:4;
                if(int(d.points.size())<count)ImGui::Text("Next: %s",names[d.points.size()]);
                else if(d.selected>=0 && d.selected<count)ImGui::Text("Editing: %s",names[d.selected]);
            }else ImGui::TextWrapped("Place points from upstream to downstream.");
            WorldDraft::Distance("Width (m)", d.width, .1f, 1, 200, ImGuiSliderFlags_AlwaysClamp);
            if(basic){
                WorldDraft::Distance("Current (m/s)",d.current,.05f,0,20,ImGuiSliderFlags_AlwaysClamp);
                if(d.headwater)ImGui::TextWrapped("Basic levels the bed. Switch back to Advanced to restore the fall.");
            }else if(!d.confluence){
                ImGui::Checkbox("Headwater release",&d.headwater);
                if(d.headwater){
                    WorldDraft::Distance("Bed fall (m)",d.fall,.025f,0,50,ImGuiSliderFlags_AlwaysClamp);
                    ImGui::TextWrapped("The first third starts full. The bed then falls to the outlet. Water settles without a supply.");
                }
            }
        }else{
            if(drawing)ImGui::TextWrapped("%s",d.points.empty()?"Drag out a round pond, or click to trace its shore.":
                d.points.size()<3?"Add at least three corners around the shore.":"Drag the centre to move or an edge point to reshape.");
        }
        WorldDraft::Distance(d.geographic?"Waterline (m)":d.Release()?"Inlet level Y (m)":"Waterline Y (m)", d.level, .025f);
        WorldDraft::Distance("Depth (m)", d.depth, .025f, .25f, 50, ImGuiSliderFlags_AlwaysClamp);
        ImGui::PopItemWidth();
        ImGui::TextWrapped("Apply reshapes the bed and water together.");
        if(basic && !settings.basicWater)ImGui::TextWrapped("Enable Basic water before applying.");
        if(!settings.waterSwimming)ImGui::TextWrapped("Swimming queries are off.");
        if(!settings.waterSwimming || !(basic?settings.basicWater:settings.advancedFluidDynamics)){
            if(ImGui::Button("Water settings")){
                c.panels.showProjectSettings=true;
                c.panels.projectSettingsPage=8;
                c.panels.focusCommandWindow="Project Settings";
            }
        }
        if(!EditorDesign::Disclosure("More water settings",false,0,0,true))return;
        if(!site && !d.water && WorldDraft::LandscapeTargets(scene,d.terrain,d.shape==Draft::River?&d.second:nullptr,nullptr,"Automatic"))
            d.message.clear();
        ImGui::TextWrapped("Target, bank and outline");
        ImGui::BeginDisabled(session.waterDirty);
        if(ImGui::Button("New water body")){session.active=EditorToolSession::Body;session.resetWater=true;reset();}
        if(ImGui::Button("Edit selected")){
            std::string why;
            if(!Load(d,c,why))d.message=why;
            else {session.resetWater=true;session.active=EditorToolSession::Body;}
        }
        ImGui::EndDisabled();
        ImGui::DragFloat(InspectorFieldLabel("Bank width (m)"),&d.bank,.05f,.125f,100,"%.2f",ImGuiSliderFlags_AlwaysClamp);
        if(!basic && d.windResponse>0)
            WorldDraft::Distance("Wind response",d.windResponse,.01f,.01f,1,ImGuiSliderFlags_AlwaysClamp);
        if(!basic && d.shape==Draft::River)
            WorldDraft::Distance("Basic current (m/s)",d.current,.05f,0,20,ImGuiSliderFlags_AlwaysClamp);
        if(d.shape==Draft::Coastline){
            WorldDraft::Distance("Wading shelf (m)",d.shelf,.05f,0,d.bank,ImGuiSliderFlags_AlwaysClamp);
            ImGui::TextWrapped("Distance from shore to the steeper slope. Zero keeps a straight bank.");
            if(!basic && d.runup>0){
                WorldDraft::Distance("Run-up room (m)",d.runup,.1f,.05f,100,ImGuiSliderFlags_AlwaysClamp);
                ImGui::TextWrapped("Leave dry land for waves to climb. Uses extra grid cells without raising the sea.");
            }
        }
        if(!d.points.empty() && ImGui::CollapsingHeader("Move or resize outline")){
            glm::vec2 center(0);
            for(auto p:d.points)center+=p;
            center/=float(d.points.size());
            auto pos=center;
            if(ImGui::DragFloat2(InspectorFieldLabel("Move X/Z"),&pos.x,.05f))
                for(auto& p:d.points)p+=pos-center;
            if(ImGui::Button("Shrink 10%"))for(auto& p:d.points)p=center+.9f*(p-center);
            ImGui::SameLine();
            if(ImGui::Button("Grow 10%"))for(auto& p:d.points)p=center+1.1f*(p-center);
        }
        if(d.selected>=0){
            ImGui::DragFloat2(InspectorFieldLabel("Point X/Z"),&d.points[d.selected].x,.025f);
            if(!(d.shape!=Draft::Lake && d.water) && (!d.linked || d.selected+1==int(d.points.size())) && ImGui::Button("Remove point")){
                d.points.erase(d.points.begin()+d.selected);d.selected=-1;
            }
        }

    }
}

// Use the outer limits of the joined terrain, never the seam. Apply still
// validates the actual data, revisions and chart before publishing anything.
static void CheckEdges(Draft& d,EditorContext& c,WorldSketch& sketch,
                       const std::vector<Reach>& preview){
    auto& g=d.edgeGuide;
    const auto& scene=c.document.GetScene();
    const auto* tile=scene.Find(d.terrain);
    if(!LandscapeScope::Tile(tile))return;
    if(g.asset!=tile->landscape->asset){
        g={};
        g.asset=tile->landscape->asset;
        const auto* asset=c.assets.Find(g.asset);
        TerrainV2::AssetPages pages;
        std::string why;
        if(!asset || asset->missing || !pages.Open(asset->path,why))return;
        const auto& meta=pages.Index().metadata;
        if(meta.chart)return;
        g.inset=2*meta.spacing;
        g.half=glm::vec2(meta.samplesX-1,meta.samplesZ-1)*(.5f*meta.spacing);
    }
    if(g.inset<=0)return;
    auto center=tile->transform.position;
    auto span=g.half;
    if(!d.second){
        std::vector<SceneObjectId> ids;
        std::string why;
        if(!LandscapeScope::DiscoverPlanar(scene,*tile,[](const auto&){return true;},ids,why))return;
        auto lo=glm::vec2(center.x,center.z)-span,hi=lo+span*2.f;
        for(auto id:ids){
            const auto p=scene.Find(id)->transform.position;
            lo=glm::min(lo,glm::vec2(p.x,p.z)-span);
            hi=glm::max(hi,glm::vec2(p.x,p.z)+span);
        }
        span=(hi-lo)*.5f;
        center.x=lo.x+span.x;center.z=lo.y+span.y;
    }
    if(d.second){
        const auto* other=scene.Find(d.second);
        if(!other || !LandscapeScope::Edge(*tile,*other))return;
        const auto delta=.5f*(other->transform.position-center);
        span+=glm::abs(glm::vec2(delta.x,delta.z));
        center+=delta;
    }
    for(size_t i=0;i<preview.size();++i){
        glm::vec2 origin,half;
        BankBounds(d,center,preview,i,origin,half);
        if(glm::any(glm::greaterThan(glm::abs(origin)+(half+g.inset),span))){
            g.outside=sketch.warning=true;
            auto room=glm::max(span-g.inset,glm::vec2(0));
            auto at=[&](float x,float z){return glm::vec3(center.x+x*room.x,d.level,center.z+z*room.y);};
            sketch.limit={at(-1,-1),at(1,-1),at(1,1),at(-1,1)};
            break;
        }
        if(d.confluence)break;
    }
}

bool Tool(Draft& d,EditorContext& c,DebugLineList& lines,bool canPick,glm::vec3 eye,
          glm::vec3 ray,TerrainV2Editor*,WorldSketch& sketch){
    auto& session=c.panels.session;
    auto& open=c.panels.showLakeBrush;
    if(!ImGui::GetIO().WantTextInput && ImGui::IsKeyPressed(ImGuiKey_Escape)) open=false;
    const bool drawing=session.active==EditorToolSession::Body;
    d.edgeGuide.outside=false;
    if(!open || !drawing || !ImGui::IsMouseDown(0) || !d.terrain || session.resetWater)
        d.dragging=d.creatingPond=d.movingPond=false;
    if(!open || !d.terrain || session.resetWater || Ocean(d))return false;
    if(!drawing && !(session.active==EditorToolSession::Select && session.waterDirty))return false;
    auto point=[&](glm::vec2 p){return glm::vec3(p.x,d.level,p.y);};
    auto middle=[&]{
        glm::vec2 p(0);
        for(auto v:d.points)p+=v;
        return p/float(d.points.size());
    };
    if(canPick && drawing && std::abs(ray.y)>.0001f && (d.level-eye.y)/ray.y>0){
        const auto cursor=eye+ray*((d.level-eye.y)/ray.y);
        const glm::vec2 p(cursor.x,cursor.z);
        if(ImGui::IsMouseClicked(0)){
            d.selected=-1;d.message.clear();
            d.creatingPond=d.shape==Draft::Lake && d.points.empty();
            d.movingPond=false;
            d.start=p;
            float best=std::max(.18f,glm::distance(eye,cursor)*.016f);
            if(d.shape==Draft::Lake && d.points.size()>=3 && glm::distance(middle(),p)<best){
                best=glm::distance(middle(),p);
                d.movingPond=true;
            }
            for(size_t i=0;i<d.points.size();++i){
                const float distance=glm::distance(d.points[i],p);
                if(distance<best){
                    d.selected=int(i);
                    best=distance;
                    d.movingPond=false;
                }
            }
            if(!d.movingPond && d.selected<0 && d.points.size()<PointLimit(d) && !(d.shape!=Draft::Lake && d.water)){
                d.selected=int(d.points.size());d.points.push_back(p);
            }
            d.dragging=true;
        }
        if(d.dragging && ImGui::IsMouseDragging(0)){
            if(d.creatingPond){
                // A drag is a shortcut to an ordinary editable, convex outline.
                d.points.resize(12);
                const glm::vec2 v=p-d.start;
                for(size_t i=0;i<d.points.size();++i){
                    const float angle=6.2831853f*float(i)/float(d.points.size());
                    d.points[i]=d.start+std::cos(angle)*v+std::sin(angle)*glm::vec2(-v.y,v.x);
                }
            }else if(d.movingPond){
                for(auto& v:d.points)v+=p-d.start;
                d.start=p;
            }else if(d.selected>=0)d.points[d.selected]=p;
        }
    }
    sketch.water=true;
    for(auto p:d.points)sketch.handles.push_back(point(p));
    sketch.selected=d.selected;
    if(d.shape==Draft::Lake && d.points.size()>=3){
        if(d.movingPond)sketch.selected=int(sketch.handles.size());
        const auto center=point(middle());
        sketch.handles.push_back(center);
        glm::vec3 offset;
        BasicWaterSettings water;
        std::string why;
        if(PondOutline(d,offset,water,why)){
            if(!d.geographic)CheckEdges(d,c,sketch,{{offset,water}});
            for(size_t i=0;i<d.points.size();++i)
                sketch.faces.push_back({center,point(d.points[i]),point(d.points[(i+1)%d.points.size()])});
        }
    }
    for(size_t i=0;i<d.points.size();++i){
        auto a=point(d.points[i]),b=point(d.points[(i+1)%d.points.size()]);
        if(d.shape==Draft::Lake)lines.Line(a,b,{.15f,.8f,1});
        lines.Sphere(a,std::max(.12f,glm::distance(eye,a)*.009f),
                     int(i)==d.selected?glm::vec3(1,.7f,.2f):glm::vec3(.15f,.8f,1),12);
    }
    if(d.shape==Draft::Coastline && d.points.size()>1){
        auto* tile=c.document.GetScene().Find(d.terrain);
        if(tile && tile->render){
            auto sea=SeaDirection(d.edge);
            glm::vec2 along(sea.y,-sea.x);
            auto h=tile->render->halfExtents;
            auto pos=tile->transform.position;
            if(!d.second){
                std::vector<SceneObjectId> ids;
                std::string error;
                const auto& scene=c.document.GetScene();
                if(!LandscapeScope::DiscoverPlanar(scene,*tile,[](const auto&){return true;},ids,error))return drawing;
                auto lo=pos-h,hi=pos+h;
                for(auto id:ids){
                    auto p=scene.Find(id)->transform.position;
                    lo=glm::min(lo,p-h);
                    hi=glm::max(hi,p+h);
                }
                pos=(lo+hi)*.5f;
                h=(hi-lo)*.5f;
            }
            float extent=std::abs(glm::dot(along,glm::vec2(h.x,h.z)));
            auto path=d.points;
            if(glm::dot(path.back()-path.front(),along)<0)std::reverse(path.begin(),path.end());
            float center=glm::dot(along,glm::vec2(pos.x,pos.z));
            path.front()+=along*(center-extent-glm::dot(path.front(),along));
            path.back()+=along*(center+extent-glm::dot(path.back(),along));
            if(d.mode==Draft::Mode::Advanced && d.runup>0 && d.cell>0){
                const float offshore=glm::dot(sea,glm::vec2(pos.x,pos.z))+std::abs(glm::dot(sea,glm::vec2(h.x,h.z)));
                float distance=0;
                for(auto p:path)distance=std::max(distance,offshore-glm::dot(p,sea));
                const auto landward=sea*(offshore-d.cell*std::ceil((distance+d.runup)/d.cell));
                lines.Line(point(landward+along*(center-extent)),point(landward+along*(center+extent)),{1,.76f,.23f});
            }
            for(size_t i=1;i<path.size();++i){
                lines.Line(point(path[i-1]),point(path[i]),{.15f,.8f,1});
                const auto outer=[&](glm::vec2 p) {
                    const float reach=std::abs(glm::dot(sea,glm::vec2(h.x,h.z)));
                    return p+sea*(reach-glm::dot(p-glm::vec2(pos.x,pos.z),sea));
                };
                sketch.Quad(point(path[i-1]),point(path[i]),point(outer(path[i])),point(outer(path[i-1])));
                auto mid=(path[i-1]+path[i])*.5f;
                lines.Line(point(mid),point(mid+sea*d.bank),{.5f,.9f,1});
            }
        }
    }
    if(d.shape==Draft::River){
        if(d.confluence){
            if(d.points.size()>=3)for(size_t i=0;i<d.points.size();++i)
                if(i!=2)lines.Line(point(d.points[i]),point(d.points[i>3?3:2]),{.15f,.8f,1});
        }else{
            auto path=Curve(d);
            for(size_t i=1;i<path.size();++i)lines.Line(point(path[i-1]),point(path[i]),{.15f,.8f,1});
        }
        std::vector<Reach> preview;
        std::string why;
        if(!Ribbon(d,{},preview,why))return drawing;
        CheckEdges(d,c,sketch,preview);
        RiverRun run(d);
        for(size_t i=0;i<preview.size();++i){
            auto& reach=preview[i];
            auto& p=reach.water.footprint;
            auto at=[&](unsigned j){return reach.center+glm::vec3(p[j].x,0,p[j].y);};
            if(d.Release()){
                float part=run.InitialPart(i);
                if(part>0){
                    auto a=at(0),b=glm::mix(a,at(1),part),c=at(3),e=glm::mix(c,at(2),part);
                    sketch.faces.push_back({a,b,e});sketch.faces.push_back({a,e,c});
                }
                for(unsigned side:{0u,3u}){
                    auto a=at(side),b=at(side==0?1:2);
                    auto mid=glm::mix(a,b,part);
                    if(part>0)lines.Line(a,mid,{.5f,.9f,1});
                    if(part<1){
                        mid.y-=d.fall*run.Drop(i,part);
                        b.y-=d.fall*run.Drop(i,1);
                        lines.Line(mid,b,{1,.73f,.26f});
                    }
                }
                continue;
            }
            for(size_t j=2;j<p.size();++j)sketch.faces.push_back({at(0),at(j-1),at(j)});
            if(p.size()!=4)continue;
            for(unsigned j:{0u,2u})lines.Line(at(j),at(j+1),{.5f,.9f,1});
        }
    }
    return drawing;
}
}
