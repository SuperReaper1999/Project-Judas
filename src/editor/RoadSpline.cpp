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
#include "RoadConnections.h"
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
#include "imgui_internal.h"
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
    if(!version)version=d.explicitEnds || Connection::Direct(d.links[0]) || Connection::Direct(d.links[1])?7:
                        d.frame.arcRadius?6:d.links[0].node || d.links[1].node?5:4;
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
    }else if((version<2 || version>7) || !ReadProfile(in,edit) || !(in>>edit.loop>>std::quoted(edit.modelHash)))return false;
    if(version>=3 && !(in>>edit.shoulder>>edit.clearance))return false;
    if(version>=4 && (!(in>>edit.layout) || edit.layout<0 || edit.layout>Turnout))return false;
    if(version>=5)for(auto& link:edit.links)
        if(!(in>>link.node>>link.layout>>link.port) || link.layout<0 || link.layout>Turnout ||
           link.port>3 || (!link.node && (link.layout || link.port)) ||
           (Connection::Direct(link) && (version!=7 || link.port>1 || edit.loop || edit.layout || link.node==o->id)))return false;
    edit.explicitEnds=version==7;
    if(version>=6) {
        if(!(in>>edit.frame.arcRadius>>edit.arcStart.x>>edit.arcStart.y>>edit.arcStart.z))return false;
        if(feature && feature->frame.arcRadius) {
            if(edit.frame.arcRadius!=feature->frame.arcRadius || edit.arcStart!=feature->local)return false;
        }else if(version==6 || edit.frame.arcRadius!=0 || edit.arcStart!=glm::vec3(0))return false;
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

namespace {
bool Nearby(const Draft& d,const Draft& other){
    return other.object!=d.object && d.geographic==other.geographic && (!d.geographic ||
           (other.landscape==d.landscape && bool(other.frame.arcRadius)==bool(d.frame.arcRadius) &&
            glm::dot(d.frame.axis,other.frame.axis)>.86));
}
// Convert through the planet model, never through a rounded world transform.
glm::vec3 Reframe(const PlanetFrame& from,const PlanetFrame& to,glm::vec3 p,double r){
    if(!from || from==to)return p;
    const auto q=from.Basis()*(from.Embed(p)+glm::dvec3(0,r+from.altitude,0));
    return glm::vec3(to.Coordinates(glm::transpose(to.Basis())*q-glm::dvec3(0,r+to.altitude,0)));
}
bool MatchFrame(Draft& d,const Draft& other,double radius,std::string& why){
    if(!d.geographic || d.frame==other.frame)return true;
    if(!radius || d.object || d.links[0].node || d.links[1].node || d.branch.owner)
        return Connection::Fail(why,"Start a fresh approach in the same planet network to connect here.");
    for(auto& p:d.points)p=Reframe(d.frame,other.frame,p,radius);
    d.frame=other.frame;
    d.dragSurface.reset();
    return true;
}
double PlanetRadius(const Draft& d,EditorContext& c){
    const auto *owner=d.geographic?c.document.GetScene().Find(d.landscape):nullptr;
    return owner && owner->planet && d.frame ? owner->planet->radius : 0;
}
}

bool Join(Draft& d,EditorContext& c,std::string& message){
    if(d.layout || d.loop || d.points.size()<2 || d.selected<0 ||
       (d.selected!=0 && size_t(d.selected)!=d.points.size()-1))
        return Connection::Fail(message,"Select the first or last point of an open spline.");
    const unsigned end=d.selected?1:0;
    if(d.links[end].node || (d.branch.owner && d.branch.end==end))
        return Connection::Fail(message,"Disconnect this end before joining again.");
    const double radius=PlanetRadius(d,c);
    if(d.geographic && !radius)return Connection::Fail(message,"Restore the road’s planet first.");
    float nearest=5;
    Draft best;
    unsigned port=0;
    bool ambiguous=false;
    for(const auto& object:c.document.GetScene().Objects()){
        Draft other;
        if(!ReadObject(other,c,&object) || !Nearby(d,other) || other.loop)continue;
        Network graph;
        if(!Describe(other,graph,message))continue;
        auto tip=Reframe(d.frame,other.frame,d.points[d.selected],radius);
        for(unsigned i=0;i<graph.ports.size();++i){
            float distance=glm::distance(graph.ports[i].position,tip);
            if(distance>=5)continue;
            if(std::abs(distance-nearest)<.001f && best.object){ambiguous=true;continue;}
            if(distance<nearest){
                ambiguous=false;
                best=other;port=i;nearest=distance;
            }
        }
    }
    if(ambiguous)return Connection::Fail(message,"Two ends are equally close. Move closer to one.");
    if(!best.object)return Connection::Fail(message,"Drag this point to an open road end or a junction entrance.");
    Draft next=d;
    if(!MatchFrame(next,best,radius,message) || !Connection::Connect(next,end,best,port,message))return false;
    d=std::move(next);
    message=best.layout?"Aligned to junction. Apply to connect.":"Road ends aligned. Apply to connect.";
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
    std::vector<bool> used,explicitEnds;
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
            mouths.push_back({d.object,d.layout,ordinal});
            bindings.push_back(d.layout?EndLink{}:d.links.at(ordinal));
            used.push_back(false);
            explicitEnds.push_back(d.explicitEnds);
            for(size_t k=0;k<id;++k){
                if(owners[k]==nodes.size() || !Connectable(ports[k],port))continue;
                if(bindings[id].node && mouths[k]!=bindings[id])continue;
                if(bindings[k].node && mouths[id]!=bindings[k])continue;
                if((mouths[k].layout && !bindings[id].node) || (mouths[id].layout && !bindings[k].node))continue;
                if(Connection::Direct(bindings[id])!=Connection::Direct(bindings[k]))continue;
                if((explicitEnds[k] || explicitEnds[id]) && !bindings[k].node && !bindings[id].node)continue;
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
// Every connected piece samples the same starting terrain. Prefer a deck
// over a shoulder, and the lower target at equal influence. A shoulder can
// never fill in another approach and no tile is installed more than once.
struct JoinedGrade {
    struct Tile {
        TerrainV2::Source source;
        std::vector<float> original, strength;
    };
    std::map<SceneObjectId,Tile> tiles;
    template<class Visit>
    void Merge(SceneObjectId id,const TerrainV2::Source& before,const TerrainV2::Source& after,
               const std::vector<float>& weights,Visit visit){
        auto& tile=tiles[id];
        if(tile.original.empty()){
            tile.source=before;
            tile.original=before.heights;
            tile.strength.resize(before.heights.size());
        }
        visit([&](size_t i,size_t k){
            const auto w=weights[k];
            auto& height=tile.source.heights[i];
            if(w>tile.strength[i] || (w>0 && w==tile.strength[i] && height>after.heights[k])){
                tile.strength[i]=w;
                height=after.heights[k];
            }
        });
    }
    bool Finish(EditorContext& c,SceneObjectId pair,std::map<SceneObjectId,Products>& cooked,
                std::string& error,bool checkOnly){
        size_t count=0,cut=0,fill=0;
        for(auto& [id,t]:tiles){
            if(t.original==t.source.heights)continue;
            ++count;
            if(!TerrainV2::Validate(t.source,error))return false;
            for(size_t i=0;i<t.original.size();++i){
                cut+=t.source.heights[i]<t.original[i];
                fill+=t.source.heights[i]>t.original[i];
            }
        }
        if(pair){
            if(count!=2 || tiles.size()!=2)return Connection::Fail(error,"Only one tile changes. Use automatic scope.");
            auto a=tiles.begin(), b=std::next(a);
            if(!LandscapeScope::ProtectPair(c,a->first,b->first,a->second.source,b->second.source,error))return false;
        }
        if(checkOnly)return true;
        for(auto& [id,t]:tiles)
            if(t.original!=t.source.heights && !TerrainRevision::Cook(t.source,c,cooked[id],"grade-",error))return false;
        error="Connected grade: "+std::to_string(cut)+" cut, "+std::to_string(fill)+" filled.";
        return true;
    }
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
               GradePlan& plan,std::string& error,bool checkOnly,JoinedGrade* joined){
    TerrainV2::Source grid;
    glm::vec3 pivot;
    std::vector<RoadTile> tiles;
    if(!DrawingSurface(d,c,grid,pivot,error,&tiles))return false;
    const auto& scene=c.document.GetScene();
    const auto inverse=glm::inverse(scene.Find(d.landscape)->transform.rotation);
    auto* mask=d.geographic || joined ? &plan.footprint : nullptr;
    std::vector<float> strength;
    auto* weights=joined ? &strength : nullptr;
    auto original=joined && tiles.empty()?grid:TerrainV2::Source{};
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
        if(!GradePlanarDeck(grid,deck,translation,d.shoulder,d.clearance,error,mask,weights))return false;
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
        if(!Grade(grid,local,d,d.shoulder,d.clearance,plan.stats,error,mask,weights))return false;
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
    if(joined && tiles.empty())
        joined->Merge(d.landscape,original,grid,strength,[&](auto set){
            for(size_t i=0;i<strength.size();++i)set(i,i);
        });
    if(tiles.empty())plan.changed.emplace(d.landscape,std::move(grid));
    for(const auto& tile:tiles){
        const auto& patch=tile.patch;
        if(joined)joined->Merge(tile.id,patch.original,grid,strength,[&](auto set){patch.Samples(grid,set);});
        auto next=patch.original;
        patch.Samples(grid,[&](unsigned i,unsigned k){next.heights[i]=grid.heights[k];});
        if(next.heights==patch.original.heights)continue;
        if(!TerrainV2::Validate(next,error))return false;
        plan.changed.emplace(tile.id,std::move(next));
    }
    if(d.gradeNeighbour && !joined){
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
    const bool prepend=!moving && !d.layout && !d.loop && d.extendStart && !d.points.empty();
    if(!moving && d.links[prepend?0:1].node){
        d.message="Disconnect the last point before extending this road.";return false;
    }
    ChooseLandscape(d,c);
    const size_t i=moving?size_t(d.selected):prepend?0:d.points.size();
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
        if(prepend){
            d.points.insert(d.points.begin(),point);
            d.sections.insert(d.sections.begin(),Section{});
        }else d.points.push_back(point);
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
    JoinedGrade grade;
    bool group=false;
    SceneObjectId created=0;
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
    if(grade && !PlanGrade(draft,c,bend,origin,plan,error,checkOnly,installs.group?&installs.grade:nullptr))return false;
    const auto object=draft.object?draft.object:doc.GetScene().NextId()+installs.created++;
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
        feature.id=object;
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
        if(grade && !installs.group){
            for(const auto& [id,edited]:plan.changed)
                if(!TerrainRevision::Cook(edited,c,plan.cooked[id],"grade-",error))return false;
            error="Graded samples: "+std::to_string(plan.stats.cut)+" cut, "+std::to_string(plan.stats.fill)+" filled.";
        }
    }catch(const std::exception& e){
        if(staging){std::error_code ec;fs::remove_all(stage,ec);}
        error=e.what();return false;
    }
    plan.changed.clear();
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
    if(route.loop || route.layout || route.points.size()!=route.sections.size() ||
       route.points.size()<size_t(2+bool(route.links[0].node)+bool(route.links[1].node)) ||
       route.geographic!=node.geographic || (route.geographic && (route.landscape!=node.landscape || route.frame!=node.frame)) ||
       node.layout!=link.layout || !Connection::ProfileMatch(route,end,node,link.port,port,error)){
        error="Junction layout or alignment handle changed. Disconnect and rejoin.";return false;
    }
    size_t i=end?route.points.size()-1:0,j=end?i-1:1;
    const auto delta=route.points[j]-route.points[i];
    if(route.kind!=port.kind || std::abs(route.width*route.sections[i].scale-port.width)>=.001f ||
       route.sections[i].bank!=Connection::Bank(end,node,link.port) || route.sections[end?j:0].bridge ||
       glm::distance(route.points[i],port.position)>=.001f || glm::length(delta)<.25f ||
       glm::dot(glm::normalize(delta),port.outward)<.99999f){
        error="Match the connected position, direction, width and bank. Disconnect first to change the section.";
        return false;
    }
    return true;
}

// A regular road-to-road connection is reciprocal. Both pieces own a
// dedicated lead, so either side can be selected, moved or disconnected.
using PreservedGround = std::set<SceneObjectId>;
static bool PrepareEnds(Draft& next,const Draft& old,EditorContext& c,
                        std::vector<Draft>& approaches,PreservedGround& preserve,std::string& error){
    using namespace Connection;
    auto& scene=c.document.GetScene();
    const auto self=next.object?next.object:scene.NextId();
    std::map<SceneObjectId,Draft> peers;
    std::set<SceneObjectId> moved;
    auto load=[&](SceneObjectId id)->Draft*{
        if(id==self)return nullptr;
        auto [it,fresh]=peers.try_emplace(id);
        if(fresh && !ReadObject(it->second,c,scene.Find(id)))return nullptr;
        return &it->second;
    };
    for(unsigned end=0;end<2;++end){
        const auto was=old.links[end], now=next.links[end];
        if(!Direct(was))continue;
        const auto back=EndLink{self,Route,end};
        if(!scene.Find(was.node) && was!=now)continue; // Orphan explicitly disconnected.
        auto* peer=load(was.node);
        if(!peer || peer->links[was.port]!=back)
            return Fail(error,"The other connection has changed. Reopen the road or undo the change.");
        if(was!=now){
            peer->links[was.port]={};
            preserve.insert(was.node);
            continue;
        }
        Port previous,current;
        if(!CheckEnd(old,end,*peer,previous,error) ||
           !ProfileMatch(*peer,was.port,next,end,current,error))return false;
        size_t i=Tip(*peer,was.port), j=Lead(*peer,was.port);
        const auto bank=Bank(was.port,next,end);
        auto& points=peer->points;
        if(glm::distance(points[i],current.position)>.00001f ||
           glm::length(glm::normalize(points[j]-points[i])-current.outward)>.00001f ||
           peer->sections[i].bank!=bank){
            if(Protected(*peer))return Fail(error,"Disconnect the approach with a protected span first.");
            const float lead=glm::distance(points[i],points[j]);
            moved.insert(was.node);
            points[i]=current.position;
            points[j]=current.position+lead*current.outward;
            peer->sections[i].bank=bank;
        }
    }
    for(unsigned end=0;end<2;++end){
        auto link=next.links[end];
        if(!Direct(link))continue;
        auto* peer=load(link.node);
        if(!peer || link.port>1)return Fail(error,"The other road is missing. Undo deletion or disconnect.");
        auto back=EndLink{self,Route,end};
        Port p;
        if(old.links[end]!=link){
            if(next.expectedPeer[end]!=peer->mesh || peer->links[link.port].node ||
               peer->layout || peer->loop || Protected(*peer))
                return Fail(error,"Choose an unchanged, open road end without a protected span.");
            if(!CheckEnd(next,end,*peer,p,error))return false;
            // Keep the original end section and derivative on the existing side.
            moved.insert(link.node);
            p.outward=-p.outward;
            if(!Align(*peer,link.port,p,peer->sections[Tip(*peer,link.port)].bank,back,error))return false;
        }
        if(peer->links[link.port]!=back || !CheckEnd(next,end,*peer,p,error) ||
           !CheckEnd(*peer,link.port,next,p,error))return false;
    }
    for(auto& [id,peer]:peers){
        if(moved.count(id))preserve.erase(id);
        if(moved.count(id) || preserve.count(id))approaches.push_back(std::move(peer));
    }
    return true;
}

static bool PrepareBranch(Draft& next,EditorContext& c,std::vector<Draft>& approaches,PreservedGround& preserve,std::string& error){
    using namespace Connection;
    const auto at=next.branch;
    const auto& scene=c.document.GetScene();
    Draft through;
    if(!ReadObject(through,c,scene.Find(at.owner)) || next.object==at.owner || next.points.size()<3 ||
       at.end>1 || next.links[at.end].node || next.geographic!=through.geographic ||
       (next.geographic && (next.frame!=through.frame || next.landscape!=through.landscape)))
        return Fail(error,"Restore the through-road or undo this T connection.");
    Connection::Split cut;
    if(!Divide(through,at,next.points[Lead(next,at.end)],cut,error))return false;
    const auto id=scene.NextId()+!next.object;
    next.links[at.end]={id,Tee,1};
    cut.first.links[1]={id,Tee,cut.firstPort};
    cut.last.links[0]={id,Tee,cut.lastPort};
    Port port;
    if(!CheckEnd(next,at.end,cut.junction,port,error) ||
       !CheckEnd(cut.first,1,cut.junction,port,error) ||
       !CheckEnd(cut.last,0,cut.junction,port,error))return false;
    // Keep the original identity on the first half. A far direct neighbour
    // has to point back to the new second half, even though it did not move.
    if(std::any_of(approaches.begin(),approaches.end(),[&](const Draft& item){
        return item.object==at.owner;
    }))return Fail(error,"Apply the end connection before cutting this same road.");
    for(unsigned end:{0u,1u}){
        const auto link=through.links[end];
        if(!link.node)continue;
        Draft adjacent;
        const auto& half=end?cut.last:cut.first;
        if(!ReadObject(adjacent,c,scene.Find(link.node)) || !CheckEnd(half,end,adjacent,port,error))
            return Fail(error,"Restore both through-road connections before splitting.");
        if(!Direct(link))continue;
        if(adjacent.links[link.port]!=EndLink{through.object,Route,end})
            return Fail(error,"Reconnect the through-road before splitting.");
        if(!end)continue;
        if(adjacent.object==next.object || std::any_of(approaches.begin(),approaches.end(),[&](const Draft& piece){
            return piece.object==adjacent.object;
        }))return Fail(error,"Connect one end at a time around this T.");
        adjacent.links[link.port].node=id+1;
        preserve.insert(adjacent.object);
        approaches.push_back(std::move(adjacent));
    }
    approaches.push_back(std::move(cut.junction));
    approaches.push_back(std::move(cut.first));
    approaches.push_back(std::move(cut.last));
    next.branch={};
    return true;
}

static bool Publish(Draft& next,std::vector<Draft>& approaches,const PreservedGround& preserve,bool grade,EditorContext& c,std::string& error,bool preview=false){
    auto& scene=c.document.GetScene();
    Installs installs;
    std::map<SceneObjectId,Products> cooked;
    auto stage=[&](Installs& batch,bool check){
        batch.group=grade && !approaches.empty() && !next.geographic;
        if(batch.group){
            auto* ground=scene.Find(next.landscape);
            if(!ground || ground->planet)return Connection::Fail(error,"Grade connected roads on a planar landscape.");
        }
        if(!Bake(next,c,error,grade,batch,check))return false;
        for(auto& piece:approaches){
            if(batch.group){
                piece.landscape=next.landscape;
                piece.gradeNeighbour=next.gradeNeighbour;
            }
            const bool touch=(batch.group && !preserve.count(piece.object)) || piece.gradeOnApply;
            if(!Bake(piece,c,error,touch,batch,check))return false;
        }
        return !batch.group || batch.grade.Finish(c,next.gradeNeighbour,cooked,error,check);
    };
    if(preview)return stage(installs,true);
    if(!approaches.empty()){
        Installs check;
        if(!stage(check,true))return false;
    }
    if(!stage(installs,false))return false;
    c.document.BeginEdit();
    for(auto& install:installs)install();
    for(const auto& [id,products]:cooked)TerrainRevision::Install(scene.Find(id),products);
    next.expectedPeer={};
    next.explicitEnds|=Connection::Direct(next.links[0]) || Connection::Direct(next.links[1]);
    next.extendStart=false;
    return true;
}

bool Apply(Draft& draft,EditorContext& c,std::string& error,bool grade,bool preview){
    auto& doc=c.document;
    auto& scene=doc.GetScene();
    Draft next=draft,old;
    next.sections.resize(next.points.size());
    if(next.object && !ReadObject(old,c,scene.Find(next.object))){
        error="The original road is missing or has changed. Restore the road or discard these edits.";return false;
    }
    if(next.object && (old.mesh!=next.mesh || old.scene!=next.scene))
        return Connection::Fail(error,"This road has changed. Reopen it to edit the current version.");
    if(next.object && old.geographic!=next.geographic){error="Reopen this road on its original surface.";return false;}
    const bool moving=old.layout!=0;
    std::vector<Draft> approaches;
    std::set<std::pair<SceneObjectId,unsigned>> occupied;
    auto claim=[&](EndLink link){
        if(occupied.emplace(link.node,link.port).second)return true;
        error="Two approaches claim the same junction port. Disconnect one end.";return false;
    };
    if(moving || next.links[0].layout || next.links[1].layout){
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
                if(!link.layout)continue;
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
    for(unsigned end=0;end<2;++end)if(auto link=next.links[end];link.layout){
        Draft node;
        Port port;
        if(!ReadObject(node,c,scene.Find(link.node))){
            error="Missing junction. Undo its deletion or disconnect the end.";return false;
        }
        if(!claim(link) || !CheckEnd(next,end,node,port,error))return false;
    }
    PreservedGround preserve;
    if(!PrepareEnds(next,old,c,approaches,preserve,error))return false;
    if(next.branch.owner && !PrepareBranch(next,c,approaches,preserve,error))return false;
    if(!Publish(next,approaches,preserve,grade,c,error,preview))return false;
    if(preview)return true;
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

// The scene owns road sources. Read them once per document revision while
// drawing, never on every pointer event. Apply always reloads the source.
struct SnapIndex {
    uint64_t generation;
    std::string path;
    struct Piece { Draft route; Network graph; };
    std::vector<Piece> pieces;
    std::set<std::pair<SceneObjectId,unsigned>> occupied;
    explicit SnapIndex(EditorContext& c) : generation(c.document.Generation()),path(c.document.Path()){
        for(const auto& object:c.document.GetScene().Objects()){
            if(!object.render)continue;
            const auto* asset=c.assets.Find(object.render->meshAsset);
            if(!asset || asset->source!="Road spline")continue;
            Piece part;
            std::string why;
            if(!ReadObject(part.route,c,&object) || part.route.loop || !Describe(part.route,part.graph,why))continue;
            for(auto link:part.route.links)if(link.node)occupied.emplace(link.node,link.port);
            if(object.renderVisible && object.render->visible)pieces.push_back(std::move(part));
        }
    }
};
namespace {
struct Offer {
    const Draft* target=nullptr;
    unsigned port=0;
    Branch split;
    bool busy=false,ambiguous=false;
    glm::vec3 focus{};
};
Offer Hover(const Draft& d,const SnapIndex& index,glm::vec3 eye,glm::vec3 ray,
            double radius,WorldSketch& sketch,bool active){
    Offer end,side;
    float nearest=1e9f,best=1e9f;
    for(const auto& piece:index.pieces){
        const auto& road=piece.route;
        const auto& graph=piece.graph;
        if(!Nearby(d,road))continue;
        auto local=[&](glm::vec3 p){return Reframe(road.frame,d.frame,p,radius);};
        auto relative=[&](glm::vec3 p){return glm::vec3(d.frame.Embed(p))-eye;};
        for(unsigned i=0;i<graph.ports.size();++i){
            const auto& port=graph.ports[i];
            const auto p=local(port.position);
            const auto delta=relative(p);
            float t=glm::dot(ray,delta);
            const bool busy=index.occupied.count({road.object,i}) || (!road.layout && road.links[i].node);
            const bool same=d.kind==port.kind && std::abs(d.width-port.width)<.001f && d.walk==road.walk;
            if(!busy)sketch.magnets.push_back({p,same});
            if(!active || t<=0)continue;
            const auto offset=glm::distance(ray*t,delta);
            if(offset>std::clamp(.025f*t,.17f,3.f))continue;
            const auto score=offset/t;
            if(end.target && std::abs(nearest-score)<.00001f){
                end.ambiguous=true;
            }else if(score<nearest){
                end={&road,i,{},busy,false,p};
                nearest=score;
            }
        }
        if(!active || road.layout || end.target)continue;
        const auto& path=graph.moves.front().path;
        auto a=relative(local(path.front()));
        for(unsigned i=1;i<path.size();++i){
            auto b=relative(local(path[i]));
            // Intersect the deck plane first. A ray-to-centreline tolerance
            // misses the outer lane up close and attracts bare ground at
            // oblique angles. Divide still rejects unsupported slopes/banks.
            const auto start=a;
            a=b;
            const auto edge=b-start;
            const float len=glm::dot(edge,edge);
            if(len<1e-10f)continue;
            const auto up=glm::vec3(0,1,0)-edge*(edge.y/len);
            const float incidence=glm::dot(ray,up);
            if(std::abs(incidence)<.001f)continue;
            const float t=glm::dot(start,up)/incidence;
            if(t<=0)continue;
            const auto delta=ray*t-start;
            const float u=glm::clamp(glm::dot(delta,edge)/len,0.f,1.f);
            const float offset=glm::length(delta-edge*u);
            if(offset>road.width*.5f)continue;
            if(side.target && side.target->object!=road.object && std::abs(best-offset)<.001f){
                side.ambiguous=true;
            }else if(offset<best){
                best=offset;
                side={&road,0,{road.object,i,road.mesh,u,1},false,false,local(glm::mix(path[i-1],path[i],u))};
            }
        }
    }
    return end.target?end:side;
}

bool FinishStart(Draft& d,const SnapIndex& index,std::string& why){
    if(d.points.size()!=2)return true;
    if(d.branch.owner && d.branch.end==0){
        for(const auto& part:index.pieces)if(part.route.object==d.branch.owner){
            Connection::Split split;
            if(!Connection::Divide(part.route,d.branch,d.points.back(),split,why) ||
               !Connection::Align(d,0,split.mouths.ports[1],0,{},why))return false;
            d.selected=int(d.points.size()-1);
            d.message="T ready. Apply connects all three arms.";
            return true;
        }
        return Connection::Fail(why,"The through-road changed. Undo the first point.");
    }
    if(!d.links[0].node)return true;
    const auto link=d.links[0];
    for(auto& part:index.pieces){
        if(part.route.object!=link.node || part.route.mesh!=d.expectedPeer[0])continue;
        d.links[0]={};
        if(!Connection::Connect(d,0,part.route,link.port,why))return false;
        d.selected=int(d.points.size()-1);
        return true;
    }
    return Connection::Fail(why,"The start moved. Undo the first point and try again.");
}

bool ProjectJoin(Draft& next,const Offer& offer,const SnapIndex& index,double radius,
                 bool drag,WorldSketch& sketch,std::string& why){
    using namespace Connection;
    if(offer.ambiguous)return Fail(why,"Choose one end. These targets overlap.");
    if(offer.busy)return Fail(why,"Already connected. Choose a free end.");
    const auto& other=*offer.target;
    const bool first=next.points.empty();
    unsigned end=drag?(next.selected?1:0):(!first && !next.extendStart);
    if(next.links[end].node || (next.branch.owner && next.branch.end==end))
        return Fail(why,"Disconnect this end to join it elsewhere.");
    if(!MatchFrame(next,other,radius,why))return false;
    if(!drag){
        const size_t i=end?next.points.size():0;
        next.points.insert(next.points.begin()+i,glm::vec3(0));
        next.sections.insert(next.sections.begin()+i,Section{});
        next.selected=int(i);
    }
    const auto i=Tip(next,end);
    if(offer.split.owner){
        if(next.branch.owner)return Fail(why,"Apply this T before creating another.");
        if(next.kind!=Profile::Two || std::abs(next.width*next.sections[i].scale-other.width)>=.001f || next.walk ||
           next.sections[end?Lead(next,end):0].bridge)
            return Fail(why,"A T needs matching two-lane widths, no pavement and no bridge.");
        Connection::Split cut;
        if(!Divide(other,offer.split,first?glm::vec3(0):next.points[Lead(next,end)],cut,why))return false;
        if(first){
            next.branch=offer.split;
            next.branch.end=0;
            next.points[0]=cut.junction.points[0];
            next.message="Click away from the road to choose the side of the T.";

            return true;
        }
        const auto& mouth=cut.mouths.ports[1];
        next.points[i]=mouth.position;
        if(!drag && !FinishStart(next,index,why))return false;
        if(!Align(next,end,mouth,0,{},why))return false;
        next.branch=offer.split;
        next.branch.end=end;
        Network graph;
        if(!Junction(cut.junction,graph,nullptr,why,&sketch.faces))return false;
        next.message="T ready. Apply splits the through-road and connects all three arms.";
    }else{
        if(!other.layout && Protected(other))return Fail(why,"Choose a road without a protected span.");
        Port port;
        if(!ProfileMatch(next,end,other,offer.port,port,why))return false;
        next.points[i]=port.position;
        if(first){
            next.links[0]={other.object,other.layout,offer.port};
            next.expectedPeer[0]=other.mesh;
            next.message="Start snapped. Click outside this end to continue.";
        }else{
            if(!drag && !FinishStart(next,index,why))return false;
            if(!Connect(next,end,other,offer.port,why))return false;
            next.message=other.layout?"Junction aligned. Apply to connect.":"Ends aligned. Apply to join both roads.";
        }
    }
    next.dragSurface.reset();
    next.dragging=false;
    next.extendStart=false;
    return true;
}
bool Close(Draft& d,std::string& why){
    if(d.layout || d.links[0].node || d.links[1].node || d.branch.owner || d.points.size()<3)
        return Connection::Fail(why,"Close a loop with at least three points and both ends free.");
    Draft loop=d;
    loop.loop=true;
    loop.extendStart=false;
    if(!Connection::Valid(loop,why))return false;
    d=std::move(loop);
    d.message="Loop closed. Apply to update the road and collision.";
    return true;
}
}

void Footer(Draft &d, EditorContext &c, TerrainV2Editor *terrain) {
    auto &session = c.panels.session;
    if (d.object && !c.document.GetScene().Find(d.object)) return;
    const bool canGrade = d.landscape && d.layout <= Circle && d.points.size() >= 2;
    if (canGrade) {
        ImGui::Checkbox(d.gradeNeighbour ? "Grade both tiles" : "Grade ground under road", &d.gradeOnApply);
        ImGui::SetItemTooltip("%s",d.geographic ? "Keep independently graded planet shoulders separate." :
            "Cut and fill beneath the changed road pieces together. Undo restores all affected ground.");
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
    if(d.object && !d.landscape && !d.geographic && c.panels.session.resetRoad){
        Draft seed;
        ChooseLandscape(seed,c);
        d.landscape=seed.landscape;
    }else ChooseLandscape(d,c);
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
        if(d.geographic)ImGui::TextWrapped("%s",d.links[0].node || d.links[1].node || d.branch.owner ?
            "Planet road · Grade one piece where shoulders meet." : "Planet road · Points and height follow local up");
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
        const bool connected=d.links[0].node || d.links[1].node || d.branch.owner;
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
            else if(!d.loop)ImGui::TextWrapped("%s",d.points.empty()?"Click ground, an end ring or a road to start.":
                 d.object && d.selected<0?"Select an end to extend or disconnect.":
                 d.magnets?"Aim at a ring to join, or a road to add a T.":"Click to extend. Drag a point to bend.");
        }
        if(!d.layout){
            const bool endSelected=d.selected>=0 && !d.points.empty() &&
                (d.selected==0 || size_t(d.selected)+1==d.points.size());
            const unsigned end=d.selected?1:0;
            const bool hooked=endSelected && (d.links[end].node || (d.branch.owner && d.branch.end==end));
            if(!d.loop){
                ImGui::Checkbox("Snap connections",&d.magnets);
                ImGui::SetItemTooltip("Aim at a ring to join an end, or finish on a road to split it with a T. Turn off to draw past it.");
            }
            if(!connected && d.points.size()>=3){
                if(ImGui::Button(d.loop?"Open loop":"Close loop",{-1,0})){
                    if(d.loop){d.loop=false;d.selected=-1;d.message="Loop open. Extend or move either end.";}
                    else Close(d,d.message);
                }
            }
            if(hooked){
                auto* node=scene.Find(d.links[end].node);
                ImGui::TextWrapped("%s joined to %s",end?"End":"Start",node?node->name.c_str():
                    d.branch.owner && d.branch.end==end?"new T-junction":"missing piece");
                if(ImGui::Button("Disconnect selected end",{-1,0})){
                    if(d.branch.owner && d.branch.end==end)d.branch={};
                    d.links[end]={};d.expectedPeer[end].clear();
                    d.message="Geometry kept. Apply to disconnect.";
                }
            }else if(endSelected && !d.loop && d.points.size()>=2){
                if(ImGui::Button(end?"Extend road from end":"Extend road from start",{-1,0})){
                    d.extendStart=!end;
                    session.active=EditorToolSession::Route;
                    d.elevation=d.points[d.selected].y;
                    d.message=end?"Click to extend the last point.":"Click to extend the first point.";
                }
                const auto &objects=scene.Objects();
                if(std::any_of(objects.begin(),objects.end(),[&](const auto &o){
                    if(o.id==d.object || !o.render || o.render->meshAsset.empty())return false;
                    const auto* asset=c.assets.Find(o.render->meshAsset);
                    return asset && asset->source=="Road spline";
                })){
                    if(ImGui::Button("Join nearest end",{-1,0}))Join(d,c,d.message);
                    ImGui::SetItemTooltip("Align the selected point to a road end or junction entrance within 5 m.");
                }
            }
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
            const bool first=(d.links[0].node || (d.branch.owner && !d.branch.end)) && index<2;
            const bool last=(d.links[1].node || (d.branch.owner && d.branch.end)) && index+2>=d.points.size();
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

bool Tool(Draft& d,EditorContext& c,DebugLineList& lines,bool canPick,glm::vec3 origin,glm::vec3 ray,TerrainV2Editor* terrain,WorldSketch& sketch,std::shared_ptr<const SnapIndex>& cache) {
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
    const bool down=ImGui::IsMouseDown(0), click=canPick && ImGui::IsMouseClicked(0);
    int hit=-1;
    if(canPick){
        float nearest=1e9f;
        for(size_t i=0;i<d.points.size();++i){
            auto v=glm::vec3(d.frame.Embed(d.points[i]))-origin;
            float t=glm::dot(ray,v);
            if(t>0 && t<nearest && glm::length(v-ray*t)<std::max(.18f,.016f*t)){
                nearest=t;hit=int(i);
            }
        }
    }
    const bool closing=hit>=0 && !d.layout && !d.loop && d.magnets && d.points.size()>=3 &&
        !d.links[0].node && !d.links[1].node && !d.branch.owner && (!d.object || session.roadDirty) &&
        (d.extendStart?size_t(hit)+1==d.points.size():!hit) &&
        (d.dragging?d.closeClick:d.selected==int(Connection::Tip(d,!d.extendStart)));
    if(closing && !down)ImGui::SetTooltip("Click to close loop  /  Drag to move point");
    else if(!down && !d.layout && !d.loop && hit>=0 && d.points.size()>=2 &&
            (hit==0 || size_t(hit)+1==d.points.size()) && !d.links[hit?1:0].node &&
            !(d.branch.owner && d.branch.end==unsigned(hit!=0)))
        ImGui::SetTooltip("Click to extend from here  /  Drag to move or join");
    const bool moving=d.dragging && ImGui::IsMouseDragPastThreshold(ImGuiMouseButton_Left);
    const bool freeEnd=moving && d.selected>=0 && (d.selected==0 || size_t(d.selected)+1==d.points.size()) &&
                       !d.links[d.selected?1:0].node && !(d.branch.owner && d.branch.end==unsigned(d.selected!=0));
    const auto radius=PlanetRadius(d,c);
    bool snapped=false;
    if(drawing && !d.layout && !d.loop && (!d.geographic || radius)){
        if(!cache || cache->generation!=c.document.Generation() || cache->path!=c.document.Path())
            cache=std::make_shared<SnapIndex>(c);
        if(d.magnets){
            const bool extending=!d.dragging && hit<0 && !d.links[d.extendStart?0:1].node &&
                                 !(d.branch.owner && d.branch.end==unsigned(!d.extendStart));
            auto offer=Hover(d,*cache,origin,ray,radius,sketch,canPick && (freeEnd || extending));
            if(offer.target){
                std::string why;
                auto preview=d;
                bool valid=ProjectJoin(preview,offer,*cache,radius,freeEnd,sketch,why);
                sketch.magnets.push_back({offer.focus,valid,true});
                const auto* title=offer.split.owner?"create T-junction":offer.target->layout?"join junction":
                                  d.points.empty()?"start from road end":"join roads";
                const bool place=click || (freeEnd && !down);
                if(!valid){
                    ImGui::SetTooltip("%s",why.c_str());
                    if(place)d.message=why;
                }else{
                    const auto *target=c.document.GetScene().Find(offer.target->object);
                    ImGui::SetTooltip("%s to %s\n%s",freeEnd?"Release":"Click",title,
                                      target?target->name.c_str():"");
                    if(preview.frame==d.frame){
                        Bend bend;
                        if(Generate(preview.points,preview.width,bend,why,true,&preview,false,preview.sections)){
                            for(size_t i=1;i<bend.rows.size();++i){
                                const auto& a=bend.rows[i-1];
                                const auto& b=bend.rows[i];
                                auto x=a.right*(preview.width*a.scale*.5f+preview.walk);
                                auto y=b.right*(preview.width*b.scale*.5f+preview.walk);
                                sketch.Quad(a.center-x,b.center-y,b.center+y,a.center+x);
                            }
                        }
                        sketch.ghost=true;
                    }
                    if(place)d=std::move(preview);
                }
                snapped=place;
            }
        }
    }
    if(click && !snapped){
        if(hit>=0){d.closeClick=closing;d.selected=hit;d.dragging=true;d.dragSurface.reset();d.message.clear();}
        else if(d.loop)d.message="Drag a point to reshape. Open the loop to extend an end.";
        else if(d.layout){
            if(PlacePoint(d,c,origin,ray,false,terrain)){
                d.selected=1;
                d.dragging=true;
            }
        }else if(d.branch.owner && d.branch.end==unsigned(!d.extendStart))
            d.message="Apply the T first, or extend the other end.";
        else{
            auto next=d;
            std::string why;
            if(!PlacePoint(next,c,origin,ray,false,terrain))d.message=next.message;
            else if(next.points.size()==2 && (next.links[0].node || (next.branch.owner && !next.branch.end)) &&
                    (!cache || !FinishStart(next,*cache,why)))
                d.message=why;
            else d=std::move(next);
        }
    }
    if(!down){
        if(d.dragging && closing && !moving && hit==d.selected)Close(d,d.message);
        else if(d.dragging && !moving && !d.layout && !d.loop && d.points.size()>=2 &&
                hit>=0 && hit==d.selected && (hit==0 || size_t(hit)+1==d.points.size())){
            // A click chooses the working end. Dragging still moves a handle
            // and never redirects the next point to a different end.
            const unsigned end=hit?1:0;
            if(!d.links[end].node && !(d.branch.owner && d.branch.end==end)){
                d.extendStart=!end;
                d.elevation=d.points[hit].y;
                d.message=end?"Extending the last point.":"Extending the first point.";
            }
        }
        d.dragging=false;
        d.closeClick=false;
        if(!d.layout || !d.points.empty() || !canPick)d.dragSurface.reset();
    }
    if(d.dragging && canPick && ImGui::IsMouseDragging(0)){
        if((d.selected==0 || size_t(d.selected)+1==d.points.size()) &&
           (d.links[d.selected?1:0].layout || (d.branch.owner && d.branch.end==unsigned(d.selected!=0))))
            d.message="Move the junction centre after Apply, or disconnect this end.";
        else PlacePoint(d,c,origin,ray,true,terrain);
    }
    if(d.branch.owner && cache && d.points.size()>=3){
        for(const auto& part:cache->pieces)if(part.route.object==d.branch.owner){
            Connection::Split cut;
            std::string why;
            Network graph;
            if(Connection::Divide(part.route,d.branch,d.points[Connection::Lead(d,d.branch.end)],cut,why))
                Junction(cut.junction,graph,nullptr,why,&sketch.faces);
        }
    }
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
