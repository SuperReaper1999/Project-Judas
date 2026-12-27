#include "PlanetEarthworks.h"
#include "PlanetConstruction.h"
#include "PlanetRoad.h"
#include "WorldDraftControls.h"
#include "WorldSketch.h"
#include "LandscapeFootprint.h"
#include "road/RoadDeckClearance.h"
#include "InspectorFieldLabel.h"
#include "RoadSpline.h"
#include "RoadGradePair.h"
#include "RoadClearance.h"
#include "RoadJunction.h"
#include "../../third_party/nlohmann/json.hpp"
#include "TerrainV2Editor.h"
#include "TerrainRevision.h"
#include "terrain/TerrainAsset.h"
#include "terrain/TerrainCook.h"
#include "authoring/AuthoringDocument.h"
#include "AssetCook.h"
#include "ModelLoader.h"
#include "AssetDatabase.h"
#include "CollisionAsset.h"
#include "DebugDraw.h"
#include "EditorContext.h"
#include "EditorDocument.h"
#include "EditorPanels.h"
#include "Project.h"
#include "SceneFingerprint.h"
#include "imgui.h"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <functional>
#include <set>

namespace RoadSpline {
namespace fs=std::filesystem;
namespace {
constexpr const char* kinds[]={"Two-lane road","Single-lane road","Highway (4 lanes)","Pavement","Railway"};
std::string Recipe(const Draft& d,unsigned version=0) {
    if(!version)version=d.frame.arcRadius?6:d.links[0].node || d.links[1].node?5:4;
    std::ostringstream s;
    s.imbue(std::locale::classic());
    s<<std::setprecision(9);
    if(version==1)s<<"JudasRoad 1 two-lane "<<d.width;
    else s<<"JudasRoad "<<version<<' '<<ProfileText(d)<<' '<<d.loop<<' '<<std::quoted(d.modelHash);
    if(version>=3)s<<' '<<d.shoulder<<' '<<d.clearance;
    if(version>=4)s<<' '<<d.layout;
    if(version>=5)for(auto link:d.links)s<<' '<<link.node<<' '<<link.layout<<' '<<link.port;
    if(version>=6)s<<' '<<std::setprecision(17)<<d.frame.arcRadius<<std::setprecision(9)
                   <<' '<<d.arcStart.x<<' '<<d.arcStart.y<<' '<<d.arcStart.z;
    s<<' '<<d.points.size()<<'\n';
    for(size_t i=0;i<d.points.size();++i){
        auto p=d.points[i];
        s<<p.x<<' '<<p.y<<' '<<p.z;
        if(version>=2)s<<' '<<d.sections[i].scale<<' '<<d.sections[i].bank;
        if(version>=3)s<<' '<<d.sections[i].bridge;
        s<<'\n';
    }
    return s.str();
}
std::string Id(const std::string& text) {return SceneFingerprintSha256(text).substr(0,32);}
void Write(const fs::path& path,std::string_view bytes) {
    std::ofstream out;
    out.exceptions(std::ios::failbit|std::ios::badbit);
    out.open(path,std::ios::binary);
    out.write(bytes.data(),bytes.size());
    out.close();
}
bool Original(const SceneObject* o,const std::string& mesh,bool geographic=false) {
    return o && !o->parent && !o->prefabRoot && o->render && o->render->meshAsset==mesh &&
        o->body && o->body->shape==SceneShape::TriangleMesh && o->body->motion==SceneBodyMotion::Static &&
        (geographic || o->transform.rotation==glm::quat(1,0,0,0)) && o->transform.scale==glm::vec3(1);
}
}

static bool ReadObject(Draft& d,EditorContext& c,const SceneObject* o) {
    if(!o || !o->render)return false;
    const SceneObject *root=nullptr;
    auto feature=PlanetGeography::Find(c.document.GetScene(),o->id,root);
    if(!Original(o,o->render->meshAsset,feature!=nullptr) || (feature && feature->mesh!=o->render->meshAsset)) return false;
    auto mesh=o->render->meshAsset;
    auto record=c.assets.Find(mesh);
    if(!record)return false;
    auto folder=fs::path(c.project.RootDir())/record->relativePath;
    std::ifstream in(folder.parent_path()/"route.roadsource");
    in.imbue(std::locale::classic());
    Draft edit;
    std::string magic,profile;
    unsigned version,count;
    if(!(in>>magic>>version) || magic!="JudasRoad")return false;
    if(version==1){
        if(!(in>>profile>>edit.width) || profile!="two-lane")return false;
    }else if((version<2 || version>6) || !ReadProfile(in,edit) || !(in>>edit.loop>>std::quoted(edit.modelHash)))return false;
    if(version>=3 && !(in>>edit.shoulder>>edit.clearance))return false;
    if(version>=4 && (!(in>>edit.layout) || edit.layout<0 || edit.layout>Turnout))return false;
    if(version>=5)for(auto& link:edit.links)
        if(!(in>>link.node>>link.layout>>link.port) || link.layout<0 || link.layout>Turnout ||
           link.port>3 || bool(link.node)!=bool(link.layout))return false;
    if(version==6) {
        if(!feature || !feature->frame.arcRadius ||
           !(in>>edit.frame.arcRadius>>edit.arcStart.x>>edit.arcStart.y>>edit.arcStart.z) ||
           edit.frame.arcRadius!=feature->frame.arcRadius || edit.arcStart!=feature->local)return false;
    }else if(feature && feature->frame.arcRadius)return false;
    if(!(in>>count) || count<2 || count>256)return false;
    edit.points.resize(count);
    edit.sections.resize(count);
    for(unsigned i=0;i<count;++i){
        auto& p=edit.points[i];
        if(!(in>>p.x>>p.y>>p.z))return false;
        if(version>=2 && !(in>>edit.sections[i].scale>>edit.sections[i].bank))return false;
        if(version>=3 && !(in>>edit.sections[i].bridge))return false;
    }
    if(Id(Recipe(edit,version))!=mesh)return false;
    if(feature) {
        edit.geographic=true;
        edit.landscape=root->id;
        edit.frame=feature->frame;
        edit.earthwork=feature->revision;
        edit.gradeOnApply=!feature->nodes.empty();
    }
    for(auto& p:edit.points)p+=feature?feature->local:o->transform.position;
    if(version==1 && o->render->materials.size()==7) {
        edit.asphalt=o->render->materials[0].asset;
        edit.paint=o->render->materials[1].asset;
        if(edit.asphalt==Id("asphalt:"+mesh))edit.asphalt.clear();
        if(edit.paint==Id("paint:"+mesh))edit.paint.clear();
    }
    edit.followTerrain=false;
    edit.object=o->id;
    edit.mesh=mesh;
    edit.scene=c.document.Path();
    edit.elevation=edit.points.back().y;
    d=std::move(edit);
    return true;
}

bool Load(Draft& d,EditorContext& c,unsigned long long owner) {
    return ReadObject(d,c,owner?c.document.GetScene().Find(owner):c.document.SelectedObject());
}

namespace {
bool Describe(const Draft& d,Network& graph,std::string& error){
    if(d.layout)return Junction(d,graph,nullptr,error);
    Bend bend;
    if(!Generate(d.points,d.width,bend,error,true,&d,d.loop,d.sections))return false;
    Movement path{0,d.loop?0u:1u,{}};
    for(const auto& row:bend.rows)path.path.push_back(row.center);
    if(!d.loop){
        for(size_t i:{size_t(0),d.points.size()-1}){
            auto delta=d.points[i]-d.points[i?i-1:1];
            graph.ports.push_back({d.points[i],glm::vec3(glm::normalize(glm::dvec3(delta))),d.width*d.sections[i].scale,d.kind});
        }
    }else graph.ports.push_back({d.points.front(),{},d.width,d.kind});
    graph.moves.push_back(path);
    std::swap(path.from,path.to);
    std::reverse(path.path.begin(),path.path.end());
    graph.moves.push_back(std::move(path));
    return true;
}
}

bool Join(Draft& d,EditorContext& c,std::string& message){
    if(d.layout || d.loop || d.points.size()<2 || d.selected<0 ||
       (d.selected!=0 && size_t(d.selected)!=d.points.size()-1)){
        message="Select the first or last point of an open spline.";return false;
    }
    size_t i=size_t(d.selected),j=i?i-1:1;
    if(d.sections.size()!=d.points.size() || d.links[i?1:0].node){
        message="Disconnect this end before joining again.";return false;
    }
    if(d.sections[i?j:0].bridge){message="Keep the connected span outside a bridge.";return false;}
    float nearest=5;
    EndLink link;
    bool ambiguous=false;
    Port match{};
    PlanetFrame target=d.frame;
    const auto *planet=d.geographic?c.document.GetScene().Find(d.landscape):nullptr;
    if(d.geographic && (!planet || !planet->planet || !d.frame)){message="Restore the road’s planet first.";return false;}
    auto reframe=[&](const PlanetFrame &to,glm::vec3 p) {
        if(!d.geographic || d.frame==to)return p;
        // Convert through the planet model, never through a rounded world transform.
        const auto r=planet->planet->radius;
        const auto q=d.frame.Basis()*(d.frame.Embed(p)+glm::dvec3(0,r+d.frame.altitude,0));
        return glm::vec3(to.Coordinates(glm::transpose(to.Basis())*q-glm::dvec3(0,r+to.altitude,0)));
    };
    for(const auto& object:c.document.GetScene().Objects()){
        if(object.id==d.object)continue;
        Draft other;
        Network graph;
        if(!ReadObject(other,c,&object) || !other.layout || !Describe(other,graph,message))continue;
        if(d.geographic!=other.geographic || (d.geographic && (other.landscape!=d.landscape ||
           bool(other.frame.arcRadius)!=bool(d.frame.arcRadius) || glm::dot(d.frame.axis,other.frame.axis)<.86)))continue;
        const auto tip=reframe(other.frame,d.points[i]);
        for(const auto& port:graph.ports){
            float distance=glm::distance(port.position,tip);
            if(distance>=5 || port.kind!=d.kind || std::abs(port.width-d.width*d.sections[i].scale)>=.001f)continue;
            if(std::abs(distance-nearest)<.001f && link.node){ambiguous=true;continue;}
            if(distance<nearest){
                ambiguous=false;
                link={object.id,other.layout,unsigned(&port-graph.ports.data())};
                match=port;nearest=distance;target=other.frame;
            }
        }
    }
    if(ambiguous){message="Two matching junction mouths are equally close. Move the endpoint closer.";return false;}
    if(nearest>=5){message="No matching junction within 5 m. Check the section and end width.";return false;}
    if(d.geographic && target!=d.frame && d.links[i?0:1].node) {
        message="This road already follows another junction frame. Start both junctions in the same network.";return false;
    }
    auto points=d.points;
    for(auto &p:points)p=reframe(target,p);
    points[i]=match.position;
    // A short lead-in makes the final cross-section parallel to the mouth.
    auto delta=points[j]-points[i];
    float length=glm::dot(delta,match.outward);
    if(length<1){message="Place the next point outside the junction.";return false;}
    auto keys=d.sections;
    keys[i].bank=0;
    // Give this end a dedicated tangent handle. Never commandeer an author's
    // existing control, even when the original approach happens to be straight.
    {
        if(points.size()>=256){message="No room for an alignment handle.";return false;}
        size_t at=i?i:1;
        Section key=keys[i];
        key.bridge=false;
        keys.insert(keys.begin()+at,key);
        points.insert(points.begin()+at,match.position+match.outward*(length/3.f));
    }
    Bend check;
    if(!Generate(points,d.width,check,message,true,&d,false,keys))return false;
    d.frame=target;d.dragSurface.reset();
    d.points=std::move(points);d.sections=std::move(keys);
    d.links[i?1:0]=link;
    d.selected=i?int(d.points.size()-1):0;
    message="Aligned to junction. Apply to save this connection.";
    return true;
}

bool CheckPlanetRoads(EditorContext &c,const PlanetSettings &s,const PlanetFeature &target,std::string &error){
    if(!s.geography)return true;
    for(const auto &[id,p]:s.geography->Features()){
        if(p->mesh.empty() || glm::dot(target.frame.axis,p->frame.axis)<.7)continue;
        Draft road;
        if(!ReadObject(road,c,c.document.GetScene().Find(id))) {
            error="Restore the authored road source to check the crossing.";
            return false;
        }
        Bend bend;
        Network graph;
        if(road.layout){
            if(!Junction(road,graph,&bend,error))return false;
        }else if(!Generate(road.points,road.width,bend,error,true,&road,road.loop,road.sections))return false;
        if(!PlanetRoad::Crossing(s,road.frame,bend,{},road.width,road.walk,target,error))return false;
    }
    return true;
}

bool ExportGraph(EditorContext& c,std::string& message){
    using Json=nlohmann::json;
    auto xyz=[](glm::vec3 p){return Json::array({p.x,p.y,p.z});};
    Json nodes=Json::array(),links=Json::array();
    std::vector<Port> ports;
    std::vector<size_t> owners;
    std::vector<EndLink> mouths,bindings;
    std::vector<bool> used;
    for(const auto& object:c.document.GetScene().Objects()){
        Draft d;
        Network graph;
        if(!ReadObject(d,c,&object))continue;
        if(d.geographic) {
            message="A planetary road has its own local frame. A planar route graph cannot describe it.";
            return false;
        }
        if(!Describe(d,graph,message))return false;
        size_t base=ports.size();
        Json paths=Json::array();
        for(auto& move:graph.moves){
            Json line=Json::array();
            for(auto p:move.path)line.push_back(xyz(p));
            paths.push_back({{"from",base+move.from},{"to",base+move.to},{"points",line}});
        }
        Json ends=Json::array();
        for(auto& port:graph.ports){
            size_t id=ports.size();
            ends.push_back({{"id",id},{"position",xyz(port.position)},{"out",xyz(port.outward)},{"width",port.width}});
            const unsigned ordinal=unsigned(id-base);
            mouths.push_back(d.layout?EndLink{d.object,d.layout,ordinal}:EndLink{});
            bindings.push_back(d.layout?EndLink{}:d.links.at(ordinal));
            used.push_back(false);
            for(size_t k=0;k<id;++k){
                if(owners[k]==nodes.size() || !Connectable(ports[k],port))continue;
                if(mouths[k].node && mouths[k]!=bindings[id])continue;
                if(mouths[id].node && mouths[id]!=bindings[k])continue;
                if(used[k] || used[id]){message="Ambiguous junction. Remove overlapping ends.";return false;}
                links.push_back({k,id});
                used[k]=used[id]=true;
            }
            ports.push_back(port);owners.push_back(nodes.size());
        }
        nodes.push_back({{"object",std::to_string(object.id)},{"mesh",d.mesh},{"section",kinds[d.kind]},
                         {"layout",layouts[d.layout]},{"ports",ends},{"movements",paths}});
    }
    for(size_t k=0;k<used.size();++k)if(bindings[k].node && !used[k]){
        message="Unresolved road connection. Restore the junction or disconnect the end.";return false;
    }
    if(nodes.empty()){message="Apply a road before exporting.";return false;}
    auto root=fs::path(c.project.RootDir())/"Authoring"/"RoadNetworks";
    auto data=Json{{"version",1},{"nodes",nodes},{"joins",links}}.dump(2);
    auto path=root/(Id(data)+".json");
    try{
        fs::create_directories(root);
        if(!fs::exists(path))Write(path,data);
        message=std::to_string(nodes.size())+" pieces, "+std::to_string(links.size())+
                " joins in Authoring/RoadNetworks/"+path.filename().string();
        return true;
    }catch(const std::exception& e){message=e.what();return false;}
}

namespace {
bool Eligible(const SceneObject& o){
    return o.landscape && !o.landscape->planet && !o.parent && !o.prefabRoot && o.body && o.render &&
           o.transform.scale==glm::vec3(1) &&
           glm::distance(o.transform.rotation*glm::vec3(0,1,0),glm::vec3(0,1,0))<=.00001f;
}
void ChooseLandscape(Draft& d,EditorContext& c){
    if(d.object || d.landscape || !d.followTerrain)return;
    const auto& scene=c.document.GetScene();
    auto* selected=scene.Find(c.document.Selected());
    if(selected && selected->planet){
        d.landscape=selected->id;
        d.geographic=!PlanetStamp::HasBed(c,*selected);
        return;
    }
    if(selected && selected->landscape && selected->landscape->planet){
        d.landscape=selected->landscape->planet;
        return;
    }
    if(selected && Eligible(*selected)){
        d.landscape=selected->id;
        if(const auto* other=LandscapeScope::Partner(c.document,selected->id))d.gradeNeighbour=other->id;
        return;
    }
    SceneObjectId candidate=0;
    for(const auto& o:scene.Objects())if(Eligible(o)){
        if(candidate){
            if(!d.points.empty()){d.message="Choose a landscape before retargeting an existing draft.";return;}
            std::vector<SceneObjectId> owners;
            if(!LandscapeScope::DiscoverPlanar(scene,*scene.Find(candidate),[](const auto&){return true;},
                                               owners,d.message))return;
            for(const auto& tile:scene.Objects())
                if(Eligible(tile) && std::find(owners.begin(),owners.end(),tile.id)==owners.end()){
                    d.message="Choose which separate landscape the road starts on.";return;
                }
            break;
        }
        candidate=o.id;
    }
    d.landscape=candidate;
}
bool Landscape(const Draft& d,EditorContext& c,TerrainV2::Source& source,std::string& error){
    auto* o=c.document.GetScene().Find(d.landscape);
    if(!o || !Eligible(*o)){
        error="Choose an upright, unscaled, root, non-planet landscape.";return false;
    }
    auto* asset=c.assets.Find(o->landscape->asset);
    if(!asset || asset->missing || asset->type!=AssetType::Terrain){
        error="Missing native landscape.";return false;
    }
    TerrainV2::AssetPages pages;
    if(!pages.Open(asset->path,error))return false;
    auto& meta=pages.Index().metadata;
    if(meta.chart || meta.samplesX>513 || meta.samplesZ>513){
        error="Road tool supports planar tiles up to 513 x 513 samples.";return false;
    }
    return pages.ReadAll(source,error);
}
using TerrainRevision::Products;
struct GradePlan {
    std::map<SceneObjectId,TerrainV2::Source> changed;
    std::map<SceneObjectId,Products> cooked;
    Earthworks stats;
    PlanetEarthworks::Revision planet;
    TerrainV2::Source shaped;
    glm::vec3 offset{0};
    std::vector<unsigned char> footprint;
};
struct RoadTile {
    SceneObjectId id;
    glm::vec3 position;
    LandscapeScope::Patch patch;
};

// One coordinate frame for pointer hits, snap, deck clearance and earthworks.
// Keep an explicit pair as a restricted scope for older workflows.
bool DrawingSurface(const Draft& d,EditorContext& c,TerrainV2::Source& grid,glm::vec3& pivot,
                    std::string& error,std::vector<RoadTile>* capture=nullptr){
    const auto& scene=c.document.GetScene();
    const auto* seed=scene.Find(d.landscape);
    if(seed && seed->planet){
        if(d.gradeNeighbour || seed->transform.rotation!=glm::quat(1,0,0,0)){
            error="Use the geographic orientation on the planet provider.";return false;
        }
        if(d.geographic) {
            double extent=0;
            pivot={};
            if(d.frame.arcRadius && !d.layout && !d.points.empty()){
                auto low=d.points.front(),high=low;
                for(auto p:d.points){low=glm::min(low,p);high=glm::max(high,p);}
                pivot=glm::round(low+high)*.5f;
                pivot.y=0;
            }
            for(auto p:d.points)extent=std::max(extent,double(std::max(std::abs(p.x-pivot.x),std::abs(p.z-pivot.z))));
            const double pad=d.width+d.walk+d.shoulder+4;
            return PlanetConstruction::Grid(*seed->planet,d.frame,extent+pad,grid,error,pivot);
        }
        if(PlanetGeography::HasFeatures(*seed->planet)){error="Select the planet to draw on its local surface.";return false;}
        return PlanetEarthworks::Grid(scene,*seed->planet,grid,pivot,error);
    }
    if(!seed || !Eligible(*seed)){error="Choose a starting landscape.";return false;}
    pivot=seed->transform.position;
    std::vector<SceneObjectId> ids;
    if(d.gradeNeighbour)ids={d.landscape,d.gradeNeighbour};
    else if(!LandscapeScope::DiscoverPlanar(scene,*seed,[](const auto&){return true;},ids,error))return false;
    if(ids.size()==1)return Landscape(d,c,grid,error);
    std::vector<RoadTile> tiles;
    size_t cells=0,chunks=0;
    Draft target;
    for(auto id:ids){
        const auto* o=scene.Find(id);
        if(!o || !Eligible(*o) || o->transform.rotation!=glm::quat(1,0,0,0) ||
           !o->body->enabled || !o->renderVisible || !o->render->visible){
            error="Use visible, unrotated ground with collision enabled.";return false;
        }
        target.landscape=id;
        tiles.push_back({id,o->transform.position,{}});
        auto& source=tiles.back().patch.original;
        if(!Landscape(target,c,source,error))return false;
        if(o->render->halfExtents.x!=(source.samplesX-1)*source.spacing*.5f ||
           o->render->halfExtents.z!=(source.samplesZ-1)*source.spacing*.5f){
            error="Update the terrain bounds on "+o->name+" first.";return false;
        }
        cells+=size_t(source.samplesX-1)*(source.samplesZ-1);
        chunks+=source.ChunksX()*source.ChunksZ();
        if(cells>524288 || chunks>1024){
            error="Road preview exceeds 524288 cells or 1024 chunks. Choose a smaller scope.";return false;
        }
    }
    if(!LandscapeScope::Assemble(tiles,pivot,grid,error,true))return false;
    if(capture)*capture=std::move(tiles);
    return true;
}

bool PlanGrade(const Draft& d,EditorContext& c,const Bend& bend,glm::vec3 origin,
               GradePlan& plan,std::string& error,bool checkOnly){
    TerrainV2::Source grid;
    glm::vec3 pivot;
    std::vector<RoadTile> tiles;
    if(!DrawingSurface(d,c,grid,pivot,error,&tiles))return false;
    const auto& scene=c.document.GetScene();
    const auto inverse=glm::inverse(scene.Find(d.landscape)->transform.rotation);
    if(d.layout){
        if(d.layout>Circle){error="Grade the approaches separately for a fork or railway switch.";return false;}
        // Flatten the *support footprint* of the island only. Its upstanding
        // kerb and raised top stay in the visual and the collision meshes.
        auto deck=bend.surface;
        std::vector<unsigned> faces;
        for(auto& v:deck.vertices){
            v.position.y=bend.surface.vertices.front().position.y;
            v.position=inverse*v.position;
        }
        for(size_t i=0;i<deck.indices.size();i+=3){
            auto a=deck.indices[i],b=deck.indices[i+1],e=deck.indices[i+2];
            auto p=deck.vertices[a].position;
            auto up=glm::cross(deck.vertices[b].position-p,deck.vertices[e].position-p).y;
            if(d.layout==Circle && std::abs(up)<1e-8f)continue; // vertical island kerb
            faces.insert(faces.end(),{a,b,e});
        }
        deck.indices=std::move(faces);
        auto translation=inverse*(origin-pivot);
        if(!grid.edits.empty()){error="Keep a graded junction on ground without caves or rock edits.";return false;}
        auto initial=grid.heights;
        if(!GradePlanarDeck(grid,deck,translation,d.shoulder,d.clearance,error,d.geographic?&plan.footprint:nullptr))return false;
        for(size_t i=0;i<initial.size();++i){
            plan.stats.fill+=grid.heights[i]>initial[i];
            plan.stats.cut+=grid.heights[i]<initial[i];
        }
    }else{
        Bend local;
        local.rows=bend.rows;
        for(auto& row:local.rows){
            row.center=inverse*(row.center+origin-pivot);
            row.right=inverse*row.right;
        }
        if(!d.gradeNeighbour && !tiles.empty()){
            const glm::vec2 half=glm::vec2(grid.samplesX-1,grid.samplesZ-1)*(.5f*grid.spacing);
            for(const auto& v:bend.surface.vertices){
                const auto p=v.position+origin-pivot;
                if(glm::any(glm::greaterThan(glm::abs(glm::vec2(p.x,p.z)),half))){
                    error="Keep the road deck on connected terrain or apply without grading.";return false;
                }
            }
        }
        if(!Grade(grid,local,d,d.shoulder,d.clearance,plan.stats,error,d.geographic?&plan.footprint:nullptr))return false;
    }
    if(!TerrainV2::Validate(grid,error))return false;
    const auto* parent=scene.Find(d.landscape);
    if(parent->planet){
        if(d.geographic) {
            for(auto &v:bend.surface.vertices) {
                const auto p=v.position+origin-pivot;
                if(std::max(std::abs(p.x),std::abs(p.z))>=(grid.samplesX-1)*.25f-1) {
                    error="The deck exceeds the local ground grid. Split the road.";return false;
                }
            }
            plan.offset=pivot;
            plan.shaped=std::move(grid);
            return true;
        }
        for(const auto& v:bend.surface.vertices){
            auto p=v.position+origin-pivot;
            if(std::hypot(p.x,p.z)>26){error="Keep the full deck within 26 m of the world-up pole.";return false;}
        }
        return plan.planet.Prepare(c,*parent,*parent->planet,grid,error,0,checkOnly);
    }
    if(tiles.empty())plan.changed.emplace(d.landscape,std::move(grid));
    for(const auto& tile:tiles){
        const auto& patch=tile.patch;
        auto next=patch.original;
        patch.Samples(grid,[&](unsigned i,unsigned k){next.heights[i]=grid.heights[k];});
        if(next.heights==patch.original.heights)continue;
        if(!TerrainV2::Validate(next,error))return false;
        plan.changed.emplace(tile.id,std::move(next));
    }
    if(d.gradeNeighbour){
        if(plan.changed.size()!=2){error="Only one tile changes. Use automatic scope.";return false;}
        if(!LandscapeScope::ProtectPair(c,d.landscape,d.gradeNeighbour,plan.changed.at(d.landscape),
                                        plan.changed.at(d.gradeNeighbour),error))return false;
    }
    for(const auto& [id,next]:plan.changed){
        const auto& tile=*scene.Find(id);
        if(fs::exists(fs::path(c.project.RootDir())/"Authoring"/"Lakes"/(tile.landscape->asset+".lake"))){
            error="Grading would replace a water bed. Grade before adding water.";return false;
        }
        if(!d.gradeNeighbour && !tiles.empty()){
            for(const auto& o:scene.Objects()){
                if(!LandscapeScope::Tile(&o))continue;
                auto delta=glm::abs(o.transform.position-tile.transform.position);
                auto span=o.render->halfExtents+tile.render->halfExtents;
                if(delta.x==span.x && delta.z==span.z &&
                   std::none_of(tiles.begin(),tiles.end(),[&](const auto& t){return t.id==o.id;})){
                    error="Connect the diagonal neighbour by an edge before grading.";return false;
                }
            }
        }
    }
    return true;
}
}

// The terrain is piecewise linear between grid and diagonal crossings.
// Test in ray order so a ridge cannot be skipped by a coarse marching step.
static bool SurfaceHit(const TerrainV2::Source& s,glm::vec3 eye,glm::vec3 ray,glm::vec3& hit){
    const float x=(s.samplesX-1)*s.spacing*.5f,z=(s.samplesZ-1)*s.spacing*.5f;
    float near=0,far=std::numeric_limits<float>::max();
    auto clip=[&](float p,float v,float lo,float hi){
        if(std::abs(v)<1e-8f)return p>=lo && p<=hi;
        float a=(lo-p)/v,b=(hi-p)/v;
        near=std::max(near,std::min(a,b));far=std::min(far,std::max(a,b));
        return near<=far;
    };
    if(!clip(eye.x,ray.x,-x,x)||!clip(eye.z,ray.z,-z,z)||!clip(eye.y,ray.y,s.bottom,s.top))
        return false;
    std::vector<float> cuts{near,far};
    auto grid=[&](float p,float v,float extent,unsigned count){
        if(std::abs(v)<1e-8f)return;
        for(unsigned i=1;i+1<count;++i){
            float t=(i*s.spacing-extent-p)/v;
            if(t>near && t<far)cuts.push_back(t);
        }
    };
    grid(eye.x,ray.x,x,s.samplesX);
    grid(eye.z,ray.z,z,s.samplesZ);
    grid(eye.x+eye.z,ray.x+ray.z,x+z,s.samplesX+s.samplesZ-1);
    std::sort(cuts.begin(),cuts.end());
    auto gap=[&](float t){auto p=eye+t*ray;return p.y-TerrainV2::Height(s,p.x,p.z);};
    float before=gap(near);
    for(size_t i=1;i<cuts.size();++i){
        float after=gap(cuts[i]);
        if(before>=0 && after<=0 && before>after){
            hit=eye+glm::mix(cuts[i-1],cuts[i],before/(before-after))*ray;
            return true;
        }
        before=after;
    }
    return false;
}

bool PlacePoint(Draft& d,EditorContext& c,glm::vec3 origin,glm::vec3 ray,bool moving,TerrainV2Editor* terrain){
    if(moving && (d.selected<0 || size_t(d.selected)>=d.points.size()))return false;
    if(!moving && d.points.size()>=(d.layout?2u:256u))return false;
    if(!moving && d.links[1].node){
        d.message="Disconnect the last point before extending this road.";return false;
    }
    ChooseLandscape(d,c);
    const size_t i=moving?size_t(d.selected):d.points.size();
    const bool bridge=(i<d.sections.size() && d.sections[i].bridge) ||
        (i && i<=d.sections.size() && d.sections[i-1].bridge) ||
        (!i && d.loop && !d.sections.empty() && d.sections.back().bridge);
    glm::vec3 point;
    const bool heading=d.layout && i==1;
    if(d.followTerrain && !heading && !bridge && d.landscape){
        if(terrain && !terrain->Guard(c.panels)){
            d.message="Publish or discard landscape edits before snapping.";return false;
        }
        if(d.geographic){
            const auto *root=c.document.GetScene().Find(d.landscape);
            if(!d.frame || !root || !root->planet)return false;
            const auto &settings=*root->planet;
            const auto rotation=d.frame.Rotation(settings);
            const auto anchor=d.frame.Origin(settings,{});
            PlanetFrame hit;
            if(!PlanetConstruction::Pick(settings,anchor+rotation*glm::dvec3(origin),rotation*glm::dvec3(ray),hit,d.message))return false;
            point=glm::vec3(d.frame.Coordinates(glm::transpose(rotation)*(hit.Origin(settings,{})-anchor)));
            point.y+=d.clearance;
        }else{
        if(!moving || !d.dragSurface){
            auto source=std::make_shared<TerrainV2::Source>();
            if(!DrawingSurface(d,c,*source,d.dragOrigin,d.message))return false;
            d.dragSurface=source;
        }
        const auto* tile=c.document.GetScene().Find(d.landscape);
        if(!tile || (!tile->planet && !Eligible(*tile)))return false;
        const auto& t=tile->transform;
        auto inverse=glm::inverse(t.rotation);
        glm::vec3 local;
        const auto& surface=*d.dragSurface;
        const auto pivot=d.dragOrigin;
        if(!SurfaceHit(surface,inverse*(origin-pivot),inverse*ray,local)){
            d.message="Outside the target. Turn off Follow landscape for manual height.";return false;
        }
        for(const auto& edit:surface.edits)
            if(glm::distance(glm::vec2(local.x,local.z),glm::vec2(edit.point.x,edit.point.z))<=edit.radius+1.5f*surface.spacing){
                d.message="Volume edit under point. Use manual placement.";return false;
            }
        point=pivot+t.rotation*local;
        point.y+=d.clearance;
        }
    }else{
        if(d.followTerrain && !heading && !bridge){
            for(const auto& o:c.document.GetScene().Objects())if(Eligible(o))return false;
        }
        float elevation=heading?d.points[0].y:moving?d.points[i].y:d.elevation;
        if(d.frame.arcRadius) {
            auto v=glm::normalize(glm::dvec3(ray));
            auto p=glm::dvec3(origin)+glm::dvec3(0,d.frame.arcRadius,0);
            double height=d.frame.arcRadius+elevation,b=glm::dot(p,v);
            double det=b*b-glm::dot(p,p)+height*height;
            if(det<=0 || -b<=std::sqrt(det))return false;
            point=glm::vec3(d.frame.Coordinates(glm::dvec3(origin)+v*(-b-std::sqrt(det))));
        }else{
            if(std::abs(ray.y)<.0001f)return false;
            float distance=(elevation-origin.y)/ray.y;
            if(distance<=0)return false;
            point=origin+distance*ray;
        }
    }
    if(moving){
        if(d.layout && i==0 && d.points.size()==2)d.points[1]+=point-d.points[0];
        if(heading){
            point.y=d.points[0].y;
            const auto delta=point-d.points[0];
            if(glm::length(delta)<.02f)return false;
            const auto minimum=d.width*(d.layout==Circle?2.1f:d.layout>=Merge?3.f:1.1f);
            point=d.points[0]+glm::normalize(delta)*std::clamp(glm::length(delta),minimum+.01f,249.99f);
        }
        d.points[i]=point;
    }else{
        d.selected=int(i);
        d.points.push_back(point);
        if(!i && d.layout){
            // A complete, level junction in one placement. The second handle
            // remains the ordinary direction/length control in the recipe.
            const float length=d.width*(d.layout==Circle?2.4f:d.layout>=Merge?3.4f:1.5f);
            d.points.push_back(point+glm::vec3(0,0,-length));
        }
        d.sections.resize(d.points.size());
        d.dragSurface.reset();
    }
    d.message.clear();
    return true;
}

bool Snap(Draft& d,EditorContext& c,bool selectedOnly,std::string& error){
    TerrainV2::Source source;
    glm::vec3 pivot;
    if(!DrawingSurface(d,c,source,pivot,error))return false;
    auto& transform=c.document.GetScene().Find(d.landscape)->transform;
    auto points=d.points;
    bool snapped=false;
    for(size_t i=0;i<points.size();++i){
        if(selectedOnly && int(i)!=d.selected)continue;
        if(d.sections.size()==points.size() &&
           (d.sections[i].bridge || ((i || d.loop) && d.sections[(i+points.size()-1)%points.size()].bridge)))continue;
        auto local=glm::inverse(transform.rotation)*(points[i]-pivot);
        if(std::abs(local.x)>(source.samplesX-1)*source.spacing*.5f ||
           std::abs(local.z)>(source.samplesZ-1)*source.spacing*.5f){
            error="Point outside landscape. Snap an individual point instead.";return false;
        }
        for(auto& edit:source.edits)
            if(glm::distance(glm::vec2(local.x,local.z),glm::vec2(edit.point.x,edit.point.z))<=edit.radius+1.5f*source.spacing){
                error="Point crosses a volume edit. Protect this span first.";return false;
            }
        points[i].y=pivot.y+TerrainV2::Height(source,local.x,local.z)+d.clearance;
        snapped=true;
    }
    if(!snapped){error="Select a point outside protected spans.";return false;}
    d.points=std::move(points);
    return true;
}

// The preview and the user-requested lift measure the same collision deck.
// A read-only query never writes control points. Only Apply can bake a road.
static bool Clearance(Draft& d,EditorContext& c,std::string& message,double* previewGap){
    if(d.layout>Circle || d.points.size()<2 || !(d.clearance>=.02f && d.clearance<=1)){
        message="Use a route with at least two points and valid clearance.";return false;
    }
    for(const auto& section:d.sections)if(section.bridge){
        message="Lifting would move a protected span. Split off the approaches first.";return false;
    }
    TerrainV2::Source source;
    glm::vec3 center;
    if(!DrawingSurface(d,c,source,center,message))return false;
    const auto& tile=c.document.GetScene().Find(d.landscape)->transform;
    auto* owner=c.document.GetScene().Find(d.object);
    if(d.object && (!Original(owner,d.mesh,d.geographic) || d.scene!=c.document.Path())){
        message="Reload the selected road before lifting.";return false;
    }
    auto points=d.points;
    auto sections=d.sections;
    sections.resize(points.size());
    auto measure=[&](double& gap){
        auto local=points;
        const auto origin=owner && !d.geographic?owner->transform.position:points.front();
        for(auto& point:local)point-=origin;
        Bend bend;
        if(d.layout){
            Draft junction=d;
            junction.points=std::move(local);
            Network network;
            if(!Junction(junction,network,&bend,message))return false;
        }else if(!Generate(local,d.width,bend,message,false,&d,d.loop,sections))return false;
        return MinimumGap(source,bend.surface,origin-center,glm::inverse(tile.rotation),gap,message);
    };
    double gap;
    if(!measure(gap))return false;
    if(previewGap){*previewGap=gap;return true;}
    std::ostringstream result;
    result<<std::fixed<<std::setprecision(3);
    if(gap>=d.clearance){
        result<<"Already clear. Minimum gap "<<gap<<" m.";
    }else{
        // Rebuild after float rounding. Never accept a lift that still intersects.
        const float lift=float(d.clearance-gap+.0001);
        for(auto& p:points)p.y+=lift;
        double after;
        if(!measure(after))return false;
        if(after<d.clearance){message="Cannot represent this clearance accurately. Move closer to the origin.";return false;}
        d.points=std::move(points);
        result<<"Draft raised "<<lift<<" m. Clearance now "<<after<<" m. Ground unchanged. Apply or Undo.";
    }
    message=result.str();
    return true;
}

void CheckGround(Draft& d,EditorContext& c){
    d.groundWarning.clear();
    if(!d.landscape || d.points.size()<2 || d.layout>Circle)return;
    double gap=0;
    std::string reason;
    if(!Clearance(d,c,reason,&gap)){
        d.groundWarning=reason;
        return;
    }
    if(gap<=0){
        std::ostringstream out;
        if(gap<-.01)out<<"Ground covers the road by up to "<<std::fixed<<std::setprecision(2)<<-gap<<" m.";
        else out<<"The road touches the ground.";
        d.groundWarning=out.str();
    }
}

bool Lift(Draft& d,EditorContext& c,std::string& message){
    if(d.links[0].node || d.links[1].node){
        message="Lifting would move a joined end. Disconnect the approach first.";
        return false;
    }
    return Clearance(d,c,message,nullptr);
}

struct Installs : std::vector<std::function<void()>> {
    // Reconnecting a junction prepares N+1 immutable objects. Each bake
    // sees all earlier staged revisions, before the single document swap.
    std::map<SceneObjectId,PlanetSettings> planets;
};
static bool Bake(Draft& draft,EditorContext& c,std::string& error,bool grade,Installs& installs,bool checkOnly) {
    GradePlan plan;
    auto& doc=c.document;
    auto* o=doc.GetScene().Find(draft.object);
    if(!c.project.IsLoaded() || doc.EditInProgress() ||
       (draft.object && (!Original(o,draft.mesh,draft.geographic) || draft.scene!=doc.Path()))) {
        error="Open a project and reload the selected road before applying.";return false;
    }
    Draft local=draft;
    // Keep both sides of a curved network mouth in one float transform.
    // Independent origins lose a few ULPs when a camera-origin shift is
    // combined with the planet rotation. That can expose ground pixels.
    const bool network=draft.frame.arcRadius && (draft.layout || draft.links[0].node || draft.links[1].node);
    const auto origin=network || draft.points.empty()?glm::vec3(0):
                      draft.object && !draft.geographic?o->transform.position:draft.points.front();
    for(auto& p:local.points)p-=origin;
    Bend bend;
    local.sections.resize(local.points.size());
    MeshData repeated;
    local.modelHash.clear();
    if(!local.model.empty()){
        auto* record=c.assets.Find(local.model);
        if(!record || record->missing || record->type!=AssetType::Mesh){
            error="Repeated mesh unavailable";return false;
        }
        auto path=fs::path(c.project.RootDir())/record->relativePath;
        if(!SceneFingerprintSha256File(path.string(),local.modelHash,error))return false;
        if(!LoadModelMesh(path.string(),repeated,error))return false;
        if(repeated.skeletal || !repeated.skinVertices.empty()){error="Use a static repeated mesh.";return false;}
    }
    if(local.layout){
        Network graph;
        if(!Junction(local,graph,&bend,error))return false;
    }else if(!Generate(local.points,local.width,bend,error,false,&local,local.loop,local.sections,
                 local.model.empty()?nullptr:&repeated))return false;
    if(grade && !PlanGrade(draft,c,bend,origin,plan,error,checkOnly))return false;
    if(draft.geographic) {
        const auto *root=doc.GetScene().Find(draft.landscape);
        if(root && root->planet && root->planet->geography)
            for(auto &[_,p]:root->planet->geography->Features())
                if(p->mesh.empty() && !PlanetRoad::Crossing(*root->planet,draft.frame,bend,origin,
                                               draft.width,draft.walk,*p,error))return false;
    }
    if(draft.frame.arcRadius){
        local.arcStart=origin;
        if(draft.layout)PlanetRoad::ClosePaintEdges(bend.visual);
        if(!PlanetRoad::Project(bend.visual,draft.frame,origin,false,error) ||
           !PlanetRoad::Project(bend.surface,draft.frame,origin,true,error))return false;
    }
    const auto recipe=Recipe(local), mesh=Id(recipe), collider=Id("surface:"+recipe);
    if(draft.geographic){
        const auto &scene=doc.GetScene();
        const auto *root=scene.Find(draft.landscape);
        if(!root || !root->planet || !draft.frame || draft.gradeNeighbour) {
            error="Restore the original planet for this route.";return false;
        }
        auto *prior=PlanetGeography::Find(*root->planet,draft.object);
        if(draft.object && (!prior || prior->revision!=draft.earthwork)){
            error="The geographic road changed. Reopen it to edit this revision.";return false;
        }
        if(prior && !prior->nodes.empty() && !grade) {
            error="Apply with grading to move this road and its existing earthworks together.";return false;
        }
        PlanetFeature feature;
        feature.id=draft.object?draft.object:scene.NextId();
        feature.frame=draft.frame;
        feature.local=origin;
        feature.mesh=mesh;
        feature.collider=collider;
        auto staged=*root;
        auto it=installs.planets.find(root->id);
        if(it!=installs.planets.end())staged.planet=it->second;
        if(!PlanetConstruction::Prepare(c,staged,feature,draft.earthwork,plan.shaped,plan.footprint,
                                        plan.planet.settings,error,plan.offset))return false;
        installs.planets[root->id]=plan.planet.settings;
        plan.planet.owner=root->id;
    }
    if(checkOnly)return true;
    const std::string defaults[]={Id("asphalt:"+mesh),Id("paint:"+mesh),Id("trim:"+mesh),Id("prop:"+mesh)};
    std::string slots[]={draft.asphalt,draft.paint,draft.trim,draft.prop};
    for(int i=0;i<4;++i)if(slots[i].empty())slots[i]=defaults[i];
    const auto root=fs::path(c.project.AssetsDir())/"Roads";
    const auto folder=root/mesh;
    const auto stage=root/(mesh+".tmp");
    bool staging=false;
    try {
        std::vector<uint8_t> bytes;
        AssetCookSettings settings;
        settings.lodLevels=1;
        CollisionCookSettings collisionSettings;
        CollisionAsset shape;
        if(!CookMeshAsset(bend.visual,settings,SceneFingerprintSha256(recipe),bytes,error) ||
           !CookCollision(bend.surface,collisionSettings,shape,error))return false;
        shape.sourceAsset=mesh;
        shape.sourceFingerprint=SceneFingerprintSha256({reinterpret_cast<const char*>(bytes.data()),bytes.size()});
        shape.settingsFingerprint=CollisionSettingsFingerprint(collisionSettings);
        fs::create_directories(root);
        if(!fs::exists(folder)){
            staging=fs::create_directory(stage);
            if(!staging)throw std::runtime_error("Road staging folder busy");
            Write(stage/"route.roadsource",recipe);
            // Legacy scenes do not consume implicit mesh materials. Bind real
            // material assets so authoring never changes scene-wide lighting.
            const char* names[]={"asphalt","paint","trim","prop"};
            for(int i=0;i<4;++i) {
                std::string name=std::string(names[i])+".judasmat";
                Write(stage/name,SerializeMaterial(bend.visual.materials[i]));
                Write(stage/(name+".judasmeta"),"JudasAssetMeta 1\nid \""+defaults[i]+"\"\ntype material\nsource \"Road spline\"\n");
            }
            Write(stage/"road.judasmesh",{reinterpret_cast<const char*>(bytes.data()),bytes.size()});
            Write(stage/"road.judasmesh.judasmeta","JudasAssetMeta 1\nid \""+mesh+"\"\ntype mesh\nsource \"Road spline\"\n");
            if(!SaveCollisionAsset((stage/"surface.judascollision").string(),shape,error))
                throw std::runtime_error(error);
            Write(stage/"surface.judascollision.judasmeta","JudasAssetMeta 1\nid \""+collider+"\"\ntype collision\nsource \"Road spline\"\n");
            fs::rename(stage,folder);
            staging=false;
        }
        // Immutable revisions let scene undo recover both products atomically.
        std::string hash;
        CollisionAsset restored;
        if(!SceneFingerprintSha256File((folder/"road.judasmesh").string(),hash,error) ||
           hash!=shape.sourceFingerprint ||
           !LoadCollisionAsset((folder/"surface.judascollision").string(),restored,error) ||
           restored.sourceFingerprint!=hash)throw std::runtime_error("Damaged road revision: "+error);
        c.assets.Scan(c.project.RootDir(),c.project.AssetsDir());
        for(const auto& id:slots) {
            auto* record=c.assets.Find(id);
            if(!record || record->missing || record->type!=AssetType::Material)
                throw std::runtime_error("Road material unavailable");
        }
        if(!c.assets.Find(mesh)||!c.assets.Find(collider))throw std::runtime_error("Unable to register road assets");
        if(grade){
            for(const auto& [id,edited]:plan.changed)
                if(!TerrainRevision::Cook(edited,c,plan.cooked[id],"grade-",error))return false;
            error="Graded samples: "+std::to_string(plan.stats.cut)+" cut, "+std::to_string(plan.stats.fill)+" filled.";
        }
    }catch(const std::exception& e){
        if(staging){std::error_code ec;fs::remove_all(stage,ec);}
        error=e.what();return false;
    }
    std::vector<std::string> materials;
    for(const auto& part:bend.visual.primitives)materials.push_back(slots[part.material]);
    installs.emplace_back([&doc,&draft,origin,mesh,collider,materials=std::move(materials),
                           grade,plan=std::move(plan)]{
        auto* o=doc.GetScene().Find(draft.object);
        if(grade || draft.geographic){
            plan.planet.Install(doc.GetScene());
            for(const auto& [id,products]:plan.cooked)
                TerrainRevision::Install(doc.GetScene().Find(id),products);
        }
        if(!draft.object) {
            o=&doc.GetScene().CreateObject(draft.layout?layouts[draft.layout]:kinds[draft.kind]);
            o->transform.position=origin;
            o->render.emplace();
            o->render->color=glm::vec3(1);
            o->body.emplace();
            o->body->friction=1;
            o->body->restitution=0;
        }
        if(draft.geographic) {
            const auto &s=plan.planet.settings;
            const PlanetConstruction::Space space(s,draft.frame,doc.GetScene().Settings().worldOrigin);
            o->transform.position=space.Point(origin);
            o->transform.rotation=glm::quat(glm::quat_cast(space.rotation));
            draft.earthwork=PlanetGeography::Find(s,o->id)->revision;
        }
        o->render->shape=SceneShape::Mesh;
        o->render->meshAsset=mesh;
        o->render->materials.resize(materials.size());
        for(size_t i=0;i<materials.size();++i)
            o->render->materials[i].asset=materials[i];
        o->body->shape=SceneShape::TriangleMesh;
        o->body->collisionAsset=collider;
        auto id=o->id;
        draft.followTerrain=false;
        draft.object=id;draft.mesh=mesh;draft.scene=doc.Path();
    });
    return true;
}

// The authored link is a scene object ID plus layout and port ordinal.
// Coincidence is never evidence of a persistent edit relationship.
static bool CheckEnd(const Draft& route,unsigned end,const Draft& node,Port& port,std::string& error){
    const auto link=route.links[end];
    Network network;
    if(route.loop || route.layout || route.points.size()!=route.sections.size() ||
       route.points.size()<size_t(2+bool(route.links[0].node)+bool(route.links[1].node)) ||
       route.geographic!=node.geographic || (route.geographic && (route.landscape!=node.landscape || route.frame!=node.frame)) ||
       node.layout!=link.layout || !Junction(node,network,nullptr,error) || link.port>=network.ports.size()){
        error="Junction layout or alignment handle changed. Disconnect and rejoin.";return false;
    }
    port=network.ports[link.port];
    size_t i=end?route.points.size()-1:0,j=end?i-1:1;
    const auto delta=route.points[j]-route.points[i];
    if(route.kind!=port.kind || std::abs(route.width*route.sections[i].scale-port.width)>=.001f ||
       route.sections[i].bank!=0 || route.sections[end?j:0].bridge ||
       glm::distance(route.points[i],port.position)>=.001f || glm::length(delta)<.25f ||
       glm::dot(glm::normalize(delta),port.outward)<.99999f){
        error="Connected end must match the junction position, direction, width and level bank. Disconnect first.";
        return false;
    }
    return true;
}

bool Apply(Draft& draft,EditorContext& c,std::string& error,bool grade){
    auto& doc=c.document;
    auto& scene=doc.GetScene();
    Draft next=draft,old;
    if(next.object && !ReadObject(old,c,scene.Find(next.object))){
        error="The original road is missing or has changed. Restore the road or discard these edits.";return false;
    }
    if(next.object && old.geographic!=next.geographic){error="Reopen this road on its original surface.";return false;}
    const bool moving=old.layout!=0;
    std::vector<Draft> approaches;
    std::set<std::pair<SceneObjectId,unsigned>> occupied;
    auto claim=[&](EndLink link){
        if(occupied.emplace(link.node,link.port).second)return true;
        error="Two approaches claim the same junction port. Disconnect one end.";return false;
    };
    if(moving || next.links[0].node || next.links[1].node){
        for(const auto& object:scene.Objects()){
            if(object.id==next.object || !object.render)continue;
            auto* asset=c.assets.Find(object.render->meshAsset);
            if(!asset || asset->source!="Road spline")continue;
            Draft route;
            if(!ReadObject(route,c,&object)){
                error="Cannot check road links on "+object.name+". Restore its road source and root transform.";return false;
            }
            bool changed=false;
            for(unsigned end=0;end<2;++end){
                auto link=route.links[end];
                if(!link.node)continue;
                if(!moving || link.node!=next.object){
                    if((next.links[0].node==link.node || next.links[1].node==link.node) && !claim(link))return false;
                    continue;
                }
                Port from;
                if(!claim(link) || !CheckEnd(route,end,old,from,error))return false;
                Network network;
                if(next.layout!=link.layout || !Junction(next,network,nullptr,error) || link.port>=network.ports.size()){
                    error="Disconnect approaches before changing the junction layout. Check the two handles.";return false;
                }
                const auto& to=network.ports[link.port];
                if(to.kind!=from.kind || std::abs(to.width-from.width)>=.001f){
                    error="Disconnect approaches before changing the junction profile.";return false;
                }
                if(to.position==from.position && to.outward==from.outward)continue;
                for(auto& key:route.sections)if(key.bridge){
                    error="A connected approach contains a protected span. Split it or disconnect first.";return false;
                }
                const size_t i=end?route.points.size()-1:0,j=end?i-1:1;
                const float lead=glm::distance(route.points[i],route.points[j]);
                route.points[i]=to.position;
                route.points[j]=to.position+lead*to.outward;
                if(!CheckEnd(route,end,next,from,error))return false;
                changed=true;
            }
            if(changed)approaches.push_back(std::move(route));
        }
    }
    for(unsigned end=0;end<2;++end)if(auto link=next.links[end];link.node){
        Draft node;
        Port port;
        if(!ReadObject(node,c,scene.Find(link.node))){
            error="Missing junction. Undo its deletion or disconnect the end.";return false;
        }
        if(!claim(link) || !CheckEnd(next,end,node,port,error))return false;
    }
    Installs installs;
    if(!approaches.empty()){
        Installs preflight;
        if(!Bake(next,c,error,grade,preflight,true))return false;
        for(auto& route:approaches)if(!Bake(route,c,error,route.gradeOnApply,preflight,true))return false;
    }
    if(!Bake(next,c,error,grade,installs,false))return false;
    for(auto& route:approaches)if(!Bake(route,c,error,route.gradeOnApply,installs,false))return false;
    doc.BeginEdit();
    for(auto& install:installs)install();
    // Rename the generated label with its shape, never a custom name.
    if(old.object && (old.layout!=next.layout || old.kind!=next.kind)){
        auto* owner=scene.Find(next.object);
        if(owner->name==(old.layout?layouts[old.layout]:kinds[old.kind]))
            owner->name=next.layout?layouts[next.layout]:kinds[next.kind];
    }
    doc.CommitEdit();
    if(!doc.ValidationError().empty()){error=doc.ValidationError();return false;}
    draft=std::move(next);
    doc.Select(draft.object);
    return true;
}

void Footer(Draft &d, EditorContext &c, TerrainV2Editor *terrain) {
    auto &session = c.panels.session;
    if (d.object && !c.document.GetScene().Find(d.object)) return;
    const bool canGrade = d.landscape && d.layout <= Circle && d.points.size() >= 2;
    if (canGrade) {
        ImGui::Checkbox(d.gradeNeighbour ? "Grade both tiles" : "Grade ground under road", &d.gradeOnApply);
        ImGui::SetItemTooltip("Cut and fill beneath this road with a blended shoulder. Undo restores road and ground together.");
    }
    const bool grade = canGrade && d.gradeOnApply;
    const auto choice = WorldDraft::Actions(grade ? "Apply & grade" : d.layout ? "Apply junction" : "Apply road",
                                            unsigned(d.points.size()), 2, session.roadDirty);
    if (choice == WorldDraft::Choice::Discard) {
        d = Draft{};
        session.resetRoad = true;
        session.active = EditorToolSession::Select;
        c.panels.showRoadSpline = session.reviewPlay;
        c.panels.status = "Road draft discarded. Scene unchanged.";
        return;
    }
    if (choice != WorldDraft::Choice::Apply) return;
    std::string error;
    if (grade && terrain && !terrain->Guard(c.panels))
        d.message = "Update the landscape first.";
    else if (Apply(d, c, error, grade)) {
        session.resetRoad = true;
        session.active = EditorToolSession::Select;
        d.gradeOnApply = d.geographic && grade;
        d.groundWarning.clear();
        d.message = grade ? (error.empty() ? "Road and ground updated." : error) :
                            "Road ready. Ground unchanged.";
    } else d.message = error;
    c.panels.status = d.message;
}

void Controls(Draft& d, EditorContext& c, TerrainV2Editor* terrain) {
    if(d.scene!=c.document.Path()){
        d=Draft{};
        d.scene=c.document.Path();
    }
    ChooseLandscape(d,c);
    auto &session=c.panels.session;
    {
        d.sections.resize(d.points.size());
        const auto* target=c.document.GetScene().Find(d.object?d.object:d.landscape);
        const bool drawing=session.active==EditorToolSession::Route;
        if(WorldDraft::Draw(d.object && d.layout ? "Edit junction" : "Draw road",drawing))
            session.active=drawing?EditorToolSession::Select:EditorToolSession::Route;
        WorldDraft::Target(d.object && target ? target->name.c_str() : nullptr,unsigned(d.points.size()),session.roadDirty,c.document.IsDirty());
        const auto& scene=c.document.GetScene();
        const auto* ground=scene.Find(d.landscape);
        if(d.geographic)ImGui::TextWrapped("Planet road · Points and height follow local up");
        else if(ground && ground->planet)ImGui::TextWrapped("Projected grade · Within 26 m of the world-up pole");
        else if(!d.gradeNeighbour && ground && std::any_of(scene.Objects().begin(),scene.Objects().end(),
                [&](const auto& o){return LandscapeScope::Edge(*ground,o)!=nullptr;}))
            ImGui::TextWrapped("Connected ground from %s",ground->name.c_str());
        else WorldDraft::Ground(c.document.GetScene(),d.landscape,d.gradeNeighbour);
        // A scene undo can remove the applied road while the Inspector still
        // owns edits. Never retarget them to the selection or recreate it silently.
        if(d.object && !c.document.GetScene().Find(d.object)){
            ImGui::TextWrapped("This road is no longer in the scene. Restore it with scene history or keep the points as a new draft.");
            if(ImGui::Button("Keep points as new draft")){
                d.object=0;
                d.mesh.clear();
                d.message="New draft. Check the connections before creating it.";
            }
            if(ImGui::Button("Discard draft",{-1,0})){
                d=Draft{};
                session.resetRoad=true;
                session.active=EditorToolSession::Select;
            }
            return;
        }
        const auto startRoad=[&]{
            auto ground=d.landscape, other=d.gradeNeighbour;
            auto localFrame=d.geographic;
            auto anchor=d.frame.arcRadius?d.frame:PlanetFrame{};
            d=Draft{};
            d.frame=anchor;
            d.scene=c.document.Path();
            d.landscape=ground;d.gradeNeighbour=other;d.geographic=localFrame;
            ChooseLandscape(d,c);
            session.active=EditorToolSession::Route;
            session.resetRoad=true;
        };
        // Never reinterpret a long bend as two junction handles, or remove a
        // connection when browsing layouts. A new piece is a separate draft.
        const bool connected=d.links[0].node || d.links[1].node;
        auto setShape=[&](int layout){
            session.active=EditorToolSession::Route;
            if(layout==d.layout)return;
            d.layout=layout;
            d.kind=layout==Turnout?Profile::Rail:layout>=Merge?Profile::Single:Profile::Two;
            d.width=d.kind==Profile::Rail?3:d.kind==Profile::Single?3.5f:7;
            d.spacing=d.kind==Profile::Rail?.6f:4.f;
            d.model.clear();d.loop=false;d.walk=0;d.message.clear();
            d.gradeOnApply=false;
            if(layout && !d.points.empty()){
                auto direction=glm::vec3(0,0,-1);
                const float minimum=d.width*(layout==Circle?2.1f:layout>=Merge?3.f:1.1f);
                float length=minimum*1.22f;
                if(d.points.size()==2){
                    auto delta=d.points.back()-d.points.front();delta.y=0;
                    if(glm::length(delta)>.001f){
                        direction=glm::normalize(delta);
                        length=std::clamp(glm::length(delta),minimum+.01f,249.99f);
                    }
                }
                d.points.resize(2);
                d.points[1]=d.points.front()+direction*length;
            }
            d.sections.assign(d.points.size(),Section{});
        };
        if(d.object && !session.roadDirty && ImGui::Button("Start another road or junction",{-1,0}))startRoad();
        const bool protectedSpan=std::any_of(d.sections.begin(),d.sections.end(),[](const auto &s){return s.bridge;});
        if(d.points.size()<=2 && !connected && !d.loop && !protectedSpan){
            const auto available=ImGui::GetContentRegionAvail().x;
            const auto half=(available-ImGui::GetStyle().ItemSpacing.x)*.5f;
            const bool row=half>=ImGui::CalcTextSize("Roundabout").x+2*ImGui::GetStyle().FramePadding.x+4;
            const char *labels[]={"Road","T-junction","Crossroads","Roundabout"};
            for(int i=0;i<4;++i){
                if(row && (i&1))ImGui::SameLine();
                if(WorldDraft::ShapeButton(labels[i],WorldDraft::Shape(i),d.layout==i,row?half:available))
                    setShape(i);
            }
        }
        if(d.layout>Circle)ImGui::TextWrapped("%s",layouts[d.layout]);
        if(!d.message.empty())ImGui::TextWrapped("%s",d.message.c_str());
        if(!d.gradeOnApply && !d.groundWarning.empty()){
            ImGui::PushStyleColor(ImGuiCol_Text,ImVec4(1,.8f,.43f,1));
            ImGui::TextWrapped("%s",d.groundWarning.c_str());
            ImGui::PopStyleColor();
        }
        if(session.active==EditorToolSession::Route){
            if(d.layout)ImGui::TextWrapped("%s",d.points.empty()?"Click to place. Drag to aim the arms.":
                                           "Drag the centre to move, the outer handle to turn or resize.");
            else ImGui::TextWrapped("%s",d.points.empty()?"Click in Scene to start a road.":
                 d.points.size()==1?"Click where the road should go next.":"Click to extend. Drag a point to bend.");
        }
        if(!d.layout){
            if(ImGui::Combo(InspectorFieldLabel("Section"),&d.kind,kinds,5)){
                const float widths[]={7,3.5f,14,2,3};
                d.width=widths[d.kind];
                d.spacing=d.kind==Profile::Rail?.6f:4.f;
                d.walk=0;
            }
        }
        const bool fork=d.layout>=Merge;
        WorldDraft::Distance("Width (m)", d.width, .05f, !d.layout?2.f:fork?2.6f:5.f,
                             !d.layout?32.f:fork?6.f:12.f, ImGuiSliderFlags_AlwaysClamp);
        if(EditorDesign::Toggle("Follow landscape",&d.followTerrain) && d.followTerrain)ChooseLandscape(d,c);
        ImGui::SetItemTooltip("New points follow the ground. Apply with grading to cut and fill under the full width.");
        if((!d.layout || d.points.empty()) && (!d.followTerrain || !d.landscape))
            WorldDraft::Distance("New point height (m)", d.elevation, .05f);
        auto targets=[&]{
            if(d.geographic)return;
            if(WorldDraft::LandscapeTargets(c.document.GetScene(),d.landscape,&d.gradeNeighbour,Eligible,"Automatic")){
                d.dragSurface.reset();d.message.clear();d.gradeOnApply=false;
            }
        };
        if(!d.landscape)targets();
        const bool endpoint=d.points.size()>=2 && !d.layout && !d.loop && d.selected>=0 &&
                            (d.selected==0 || size_t(d.selected)+1==d.points.size());
        if(endpoint){
            if(d.links[d.selected?1:0].node){
                if(ImGui::Button("Disconnect selected end",{-1,0})){
                    d.links[d.selected?1:0]={};
                    d.message="Geometry kept. Apply to disconnect.";
                }
            }else{
                // Keep connection tools out of a new map until it contains
                // another authored road piece. Join verifies its actual ports.
                const auto &objects=c.document.GetScene().Objects();
                const bool piece=std::any_of(objects.begin(),objects.end(),[&](const auto &o){
                    if(o.id==d.object || !o.render || o.render->meshAsset.empty())return false;
                    const auto* asset=c.assets.Find(o.render->meshAsset);
                    return asset && asset->source=="Road spline";
                });
                if(piece){
                    if(ImGui::Button("Join end to junction",{-1,0}))Join(d,c,d.message);
                    ImGui::SetItemTooltip("Place the end within 5 m of a matching junction entrance, then join it.");
                }
            }
        }
        if(d.landscape && d.layout<=Circle && d.points.size()>=2 && !protectedSpan && !connected && !d.gradeOnApply){
            const char *lift="Lift clear of ground";
            if(d.groundWarning.empty()?ImGui::Button(lift,{-1,0}):EditorDesign::HighlightButton(lift,{-1,0})) {
                std::string why;
                if(!terrain || terrain->Guard(c.panels)){Lift(d,c,why);d.message=why;}
            }
            ImGui::SetItemTooltip("Raise the whole road over high spots without changing the ground.");
        }
        ImGui::Separator();
        if(!EditorDesign::Disclosure("Advanced road settings",false,0,0,true))return;
        ImGui::BeginDisabled(session.roadDirty);
        if(!d.object && ImGui::Button("New road"))startRoad();
        if(ImGui::Button("Edit selected road")){
            if(Load(d,c)){session.resetRoad=true;session.active=EditorToolSession::Route;} else
            d.message="Select an unscaled, unrotated road root.";
        }
        ImGui::EndDisabled();
        if(d.landscape)targets();
        ImGui::BeginDisabled(d.points.size()>2 || connected || protectedSpan || d.loop);
        int selectedLayout=d.layout;
        if(ImGui::Combo(InspectorFieldLabel("Layout"),&selectedLayout,layouts,7))setShape(selectedLayout);
        ImGui::EndDisabled();
        if(!d.layout){
            ImGui::Checkbox("Closed loop",&d.loop);
            for(unsigned end=0;end<2;++end)if(auto link=d.links[end];link.node){
                auto* node=c.document.GetScene().Find(link.node);
                ImGui::TextWrapped("%s: %s / port %u",end?"End":"Start",node?node->name.c_str():"Missing junction",link.port+1);
            }
        }
        if(ImGui::Button("Export applied network"))ExportGraph(c,d.message);
        if(!d.layout)ImGui::DragFloat(InspectorFieldLabel("Pavement each side (m)"),&d.walk,.05f,0,6);
        if(d.walk>0)ImGui::DragFloat(InspectorFieldLabel("Kerb height (m)"),&d.kerb,.005f,0,.4f);
        if(!d.layout && c.project.IsLoaded() && ImGui::CollapsingHeader("Project profiles")){
            auto dir=fs::path(c.project.AssetsDir())/"RoadProfiles";
            ImGui::InputText(InspectorFieldLabel("Name"),d.preset,sizeof(d.preset));
            try{
                if(ImGui::Button("Save as new profile")){
                    std::string name=d.preset;
                    if(name.empty() || name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_ ")!=std::string::npos)
                        throw std::runtime_error("Use letters, numbers, spaces, dash or underscore.");
                    fs::create_directories(dir);
                    auto path=dir/(name+".roadprofile");
                    if(fs::exists(path))throw std::runtime_error("Choose a new profile name.");
                    Write(path,ProfileText(d));
                    d.message="Profile saved.";
                }
                if(InspectorFieldLabel caption("Load copy"); ImGui::BeginCombo(caption,"Select profile")){
                    std::error_code ec;
                    for(fs::directory_iterator it(dir,ec),end; !ec && it!=end;it.increment(ec)){
                        auto path=it->path();
                        if(path.extension()==".roadprofile" && ImGui::Selectable(path.stem().string().c_str())){
                            std::ifstream file(path);
                            file.imbue(std::locale::classic());
                            Profile profile;
                            if(ReadProfile(file,profile))static_cast<Profile&>(d)=profile;
                            else d.message="Cannot read profile.";
                        }
                    }
                    ImGui::EndCombo();
                }
            }catch(const std::exception& e){d.message=e.what();}
        }


        if(!d.layout && d.followTerrain && !d.landscape)
            ImGui::TextWrapped("Select a landscape for snapping or turn off Follow landscape for manual height.");
        if(ImGui::CollapsingHeader("Materials and repeated models")){
            auto choose=[&](const char* label,std::string& id,AssetType type=AssetType::Material) {
                auto* record=c.assets.Find(id);

                if(InspectorFieldLabel caption(label); ImGui::BeginCombo(caption,id.empty()?"Default":record?record->relativePath.c_str():"Missing")){
                    if(ImGui::Selectable("Default",id.empty()))id.clear();
                    for(auto& [key,asset]:c.assets.Records())
                        if(asset.type==type && !asset.missing && asset.source!="Road spline" &&
                           ImGui::Selectable(asset.relativePath.c_str(),key==id))id=key;
                    ImGui::EndCombo();
                }
            };
            choose(d.kind==Profile::Rail?"Ballast":"Asphalt",d.asphalt);
            choose("Markings",d.paint);
            choose("Kerb / rails",d.trim);
            if(!d.layout)choose("Repeat mesh",d.model,AssetType::Mesh);
            choose("Prop / sleeper",d.prop);
            if(d.kind==Profile::Rail || !d.model.empty()){
                ImGui::DragFloat(InspectorFieldLabel("Spacing (m)"),&d.spacing,.05f,.25f,100);
                if(!d.layout)ImGui::DragFloat(InspectorFieldLabel("Offset (m)"),&d.offset,.05f,-25,25);
            }
        }
        if(d.selected>=0 && ImGui::CollapsingHeader("Point, bank and bridge")){
            ImGui::Text("Point %d of %d",d.selected+1,int(d.points.size()));

            auto& section=d.sections[d.selected];
            if(!d.layout)ImGui::DragFloat(InspectorFieldLabel("Width multiplier"),&section.scale,.01f,.5f,2);
            if(!d.layout)ImGui::DragFloat(InspectorFieldLabel("Bank (degrees)"),&section.bank,.1f,-35,35);
            if(!d.layout && (section.bridge || d.loop || d.selected+1<int(d.points.size())))
                ImGui::Checkbox("Bridge to next point",&section.bridge);
            if(ImGui::DragFloat3(InspectorFieldLabel("##point"),&d.points[d.selected].x,.05f) && d.layout && d.points.size()==2)
                d.points[1-d.selected].y=d.points[d.selected].y;
            // Keep the identity of both endpoints and their dedicated lead controls.
            const auto index=size_t(d.selected);
            const bool first=d.links[0].node && index<2;
            const bool last=d.links[1].node && index+2>=d.points.size();
            ImGui::BeginDisabled((first && !index) || last);
            if(!d.layout && ImGui::Button("Insert after") && d.selected+1<int(d.points.size()) && d.points.size()<256){
                auto mid=(d.points[d.selected]+d.points[d.selected+1])*.5f;
                d.points.insert(d.points.begin()+d.selected+1,mid);
                auto next=d.sections[d.selected+1];
                Section key{(section.scale+next.scale)/2,(section.bank+next.bank)/2,section.bridge};
                d.sections.insert(d.sections.begin()+d.selected+1,key);
                ++d.selected;
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            ImGui::BeginDisabled(first || last);
            if(!d.layout && ImGui::Button("Remove point")){
                d.sections.erase(d.sections.begin()+d.selected);
                d.points.erase(d.points.begin()+d.selected);
                d.selected=-1;
            }
            ImGui::EndDisabled();
            if(first || last)ImGui::TextWrapped("Joined endpoint and tangent. Disconnect the end to remove these controls.");
        }
        if(d.layout<=Circle && ImGui::CollapsingHeader("Snap and grade terrain")){
            ImGui::DragFloat(InspectorFieldLabel("Blend (m)"),&d.shoulder,.1f,0,20,"%.2f",ImGuiSliderFlags_AlwaysClamp);
            ImGui::DragFloat(InspectorFieldLabel("Clearance (m)"),&d.clearance,.005f,.02f,1,"%.3f",ImGuiSliderFlags_AlwaysClamp);
            ImGui::TextWrapped("Uses saved terrain. Grade makes an editable copy. Undo restores both.");
            if(d.layout)return;
            std::string why;
            auto ready=[&]{
                if(!terrain || terrain->Guard(c.panels))return true;
                d.message="Save or discard terrain edits and wait for the terrain cook first.";
                return false;
            };
            if(ImGui::Button("Snap selected") && ready())d.message=Snap(d,c,true,why)?"Point snapped.":why;
            ImGui::SameLine();
            if(ImGui::Button("Snap all") && ready())d.message=Snap(d,c,false,why)?"Route snapped.":why;

        }
        if(d.layout){
            ImGui::TextWrapped("Apply updates explicitly joined approaches. Edit the two handles here, not the object transform.");
            Network preview;
            std::string why;
            if(!Junction(d,preview,nullptr,why))ImGui::TextWrapped("%s",why.c_str());
        }

    }
}

bool Tool(Draft& d,EditorContext& c,DebugLineList& lines,bool canPick,glm::vec3 origin,glm::vec3 ray,TerrainV2Editor* terrain,WorldSketch& sketch) {
    auto& session=c.panels.session;
    auto& open=c.panels.showRoadSpline;
    if(!open || (!ImGui::GetIO().WantTextInput && ImGui::IsKeyPressed(ImGuiKey_Escape))){
        d.dragging=false;
        open=false;
        return false;
    }
    const bool drawing=session.active==EditorToolSession::Route;
    if(!drawing)d.dragging=false;
    if(!drawing && !(session.active==EditorToolSession::Select && session.roadDirty))return false;
    canPick=canPick && drawing;
    if(session.resetRoad){d.dragging=false;return false;}
    if(canPick && ImGui::IsMouseClicked(0)){
        int hit=-1;
        float nearest=1e9f;
        for(size_t i=0;i<d.points.size();++i){
            auto v=glm::vec3(d.frame.Embed(d.points[i]))-origin;
            float t=glm::dot(ray,v);
            if(t>0 && t<nearest && glm::length(v-ray*t)<std::max(.18f,.016f*t)){
                nearest=t;hit=int(i);
            }
        }
        if(hit>=0){d.selected=hit;d.dragging=true;d.dragSurface.reset();d.message.clear();}
        else if(PlacePoint(d,c,origin,ray,false,terrain) && d.layout){
            d.selected=1;
            d.dragging=true;
        }
    }
    if(!ImGui::IsMouseDown(0)){
        d.dragging=false;
        if(!d.layout || !d.points.empty() || !canPick)d.dragSurface.reset();
    }
    if(d.dragging && canPick && ImGui::IsMouseDragging(0))
        PlacePoint(d,c,origin,ray,true,terrain);
    // Show a full-size preview on the cursor, including the arms and
    // orientation. Placement still re-reads the current surface on click.
    if(canPick && d.layout && d.points.empty()){
        auto plane=d.elevation;
        bool valid=std::abs(ray.y)>.0001f && (plane-origin.y)/ray.y>0;
        glm::vec3 p=valid ? origin+ray*((plane-origin.y)/ray.y) : glm::vec3(0);
        if(d.followTerrain && d.landscape){
            std::string why;
            if(!d.dragSurface){
                auto surface=std::make_shared<TerrainV2::Source>();
                if(DrawingSurface(d,c,*surface,d.dragOrigin,why))d.dragSurface=surface;
            }
            const auto* tile=c.document.GetScene().Find(d.landscape);
            valid=tile && d.dragSurface && (!d.gradeNeighbour || c.document.GetScene().Find(d.gradeNeighbour));
            if(valid){
                auto pivot=d.dragOrigin;
                auto inverse=glm::inverse(tile->transform.rotation);
                glm::vec3 local;
                valid=SurfaceHit(*d.dragSurface,inverse*(origin-pivot),inverse*ray,local);
                if(valid)p=pivot+tile->transform.rotation*local+glm::vec3(0,d.clearance,0);
            }
        }
        if(valid){
            Draft hover=d;
            hover.points={p,p+glm::vec3(0,0,-d.width*(d.layout==Circle?2.4f:d.layout>=Merge?3.4f:1.5f))};
            Network network;
            std::string why;
            if(Junction(hover,network,nullptr,why,&sketch.faces)){
                sketch.ghost=true;
                for(const auto& edge:network.outline)lines.Line(edge.first,edge.second,{.25f,1,.76f});
            }
        }
        return drawing;
    }
    sketch.warning=!d.gradeOnApply && !d.groundWarning.empty();
    sketch.handles=d.points;
    sketch.selected=d.selected;
    for(size_t i=0;i<d.points.size();++i)
        lines.Sphere(d.points[i],std::max(.12f,.009f*glm::distance(origin,d.points[i])),
                     int(i)==d.selected?glm::vec3(1,.6f,0):glm::vec3(.2f,1,.9f),12);
    Bend bend;
    std::string reason;
    if(d.layout){
        Network preview;
        if(Junction(d,preview,nullptr,reason,&sketch.faces)){
            for(auto& edge:preview.outline)lines.Line(edge.first,edge.second,{.2f,1,.8f});
            for(auto& port:preview.ports)lines.Arrow(port.position,port.position+port.outward,{1,.75f,.1f});
        }
    }else if(Generate(d.points,d.width,bend,reason,true,&d,d.loop,d.sections)){
        for(size_t i=1;i<bend.rows.size();++i){
            auto& a=bend.rows[i-1];auto& b=bend.rows[i];
            auto span=[&](const auto& row){return (.5f*d.width*row.scale+d.walk)*row.right;};
            sketch.Quad(a.center-span(a),b.center-span(b),b.center+span(b),a.center+span(a));
            if(!b.skipGrade && d.landscape && d.gradeOnApply)for(float sign:{-1.f,1.f})
                lines.Line(a.center+sign*(.5f*d.width*a.scale+d.walk+d.shoulder)*a.right,
                           b.center+sign*(.5f*d.width*b.scale+d.walk+d.shoulder)*b.right,{.45f,.82f,.26f});
            if(d.walk>0)for(float sign:{-1.f,1.f})
                lines.Line(a.center+sign*(.5f*d.width*a.scale+d.walk)*a.right+d.kerb*a.up,
                           b.center+sign*(.5f*d.width*b.scale+d.walk)*b.right+d.kerb*b.up,{.8f,.8f,.8f});
            if(d.kind==Profile::Rail)for(float x:{-.75f,.75f})
                lines.Line(a.center+x*a.right+.28f*a.up,b.center+x*b.right+.28f*b.up,{1,.7f,.2f});
            for(float x:{-.5f*d.width,0.f,.5f*d.width})
                lines.Line(a.center+x*a.scale*a.right,b.center+x*b.scale*b.right,x==0?(b.skipGrade?glm::vec3(1,.3f,.1f):glm::vec3(1,.9f,.4f)):glm::vec3(.2f,1,.8f));
        }
    }else for(size_t i=1;i<d.points.size();++i)
        lines.Line(d.points[i-1],d.points[i],{1,.2f,.1f});
    return drawing;
}
}
