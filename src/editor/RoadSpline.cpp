#include "RoadSpline.h"
#include "RoadGeometry.h"
#include "AssetCook.h"
#include "AssetDatabase.h"
#include "CollisionAsset.h"
#include "DebugDraw.h"
#include "EditorContext.h"
#include "EditorDocument.h"
#include "EditorPanels.h"
#include "Project.h"
#include "SceneFingerprint.h"
#include "imgui.h"
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>

namespace RoadSpline {
namespace fs=std::filesystem;
namespace {
std::string Recipe(const Draft& d) {
    std::ostringstream s;
    s.imbue(std::locale::classic());
    s<<"JudasRoad 1 two-lane "<<std::setprecision(9)<<d.width<<' '<<d.points.size()<<'\n';
    for(auto p:d.points) s<<p.x<<' '<<p.y<<' '<<p.z<<'\n';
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
bool Original(const SceneObject* o,const std::string& mesh) {
    return o && !o->parent && !o->prefabRoot && o->render && o->render->meshAsset==mesh &&
        o->body && o->body->shape==SceneShape::TriangleMesh && o->body->motion==SceneBodyMotion::Static &&
        o->transform.rotation==glm::quat(1,0,0,0) && o->transform.scale==glm::vec3(1);
}
}

bool Load(Draft& d,EditorContext& c) {
    auto* o=c.document.SelectedObject();
    if(!o || !o->render || !Original(o,o->render->meshAsset)) return false;
    auto mesh=o->render->meshAsset;
    auto record=c.assets.Find(mesh);
    if(!record)return false;
    auto folder=fs::path(c.project.RootDir())/record->relativePath;
    std::ifstream in(folder.parent_path()/"route.roadsource");
    in.imbue(std::locale::classic());
    Draft edit;
    std::string magic,profile;
    unsigned version,count;
    if(!(in>>magic>>version>>profile>>edit.width>>count) || magic!="JudasRoad" || version!=1 ||
        profile!="two-lane" || count<2 || count>256)return false;
    edit.points.resize(count);
    for(auto& p:edit.points) if(!(in>>p.x>>p.y>>p.z))return false;
    if(Id(Recipe(edit))!=mesh)return false;
    for(auto& p:edit.points)p+=o->transform.position;
    if(o->render->materials.size()==7) {
        edit.asphalt=o->render->materials[0].asset;
        edit.paint=o->render->materials[1].asset;
        if(edit.asphalt==Id("asphalt:"+mesh))edit.asphalt.clear();
        if(edit.paint==Id("paint:"+mesh))edit.paint.clear();
    }
    edit.object=o->id;
    edit.mesh=mesh;
    edit.scene=c.document.Path();
    edit.elevation=edit.points.back().y;
    d=std::move(edit);
    return true;
}

bool Apply(Draft& draft,EditorContext& c,std::string& error) {
    auto& doc=c.document;
    auto* o=doc.GetScene().Find(draft.object);
    if(!c.project.IsLoaded() || doc.EditInProgress() ||
       (draft.object && (!Original(o,draft.mesh) || draft.scene!=doc.Path()))) {
        error="Open a project and reload the selected road before applying.";return false;
    }
    Draft local=draft;
    const auto origin=draft.object?o->transform.position:(draft.points.empty()?glm::vec3(0):draft.points.front());
    for(auto& p:local.points)p-=origin;
    Bend bend;
    if(!Generate(local.points,local.width,bend,error))return false;
    const auto recipe=Recipe(local), mesh=Id(recipe), collider=Id("surface:"+recipe);
    const std::string defaults[]={Id("asphalt:"+mesh),Id("paint:"+mesh)};
    const std::string slots[]={draft.asphalt.empty()?defaults[0]:draft.asphalt,
                               draft.paint.empty()?defaults[1]:draft.paint};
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
            for(int i=0;i<2;++i) {
                std::string name=i?"paint.judasmat":"asphalt.judasmat";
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
    }catch(const std::exception& e){
        if(staging){std::error_code ec;fs::remove_all(stage,ec);}
        error=e.what();return false;
    }
    doc.BeginEdit();
    if(!draft.object) {
        o=&doc.GetScene().CreateObject("Two-lane road");
        o->transform.position=origin;
        o->render.emplace();
        o->render->color=glm::vec3(1);
        o->body.emplace();
        o->body->friction=1;
        o->body->restitution=0;
    }
    o->render->shape=SceneShape::Mesh;
    o->render->meshAsset=mesh;
    o->render->materials.resize(7);
    for(size_t i=0;i<7;++i)o->render->materials[i].asset=slots[i%2];
    o->body->shape=SceneShape::TriangleMesh;
    o->body->collisionAsset=collider;
    auto id=o->id;
    doc.CommitEdit();
    if(!doc.ValidationError().empty()){error=doc.ValidationError();return false;}
    doc.Select(id);
    draft.object=id;draft.mesh=mesh;draft.scene=doc.Path();
    return true;
}

bool Tool(Draft& d,EditorContext& c,DebugLineList& lines,bool canPick,glm::vec3 origin,glm::vec3 ray) {
    bool& open=c.panels.showRoadSpline;
    if(!open){d.dragging=false;return false;}
    if(d.scene!=c.document.Path()){d=Draft{};d.scene=c.document.Path();}
    ImGui::SetNextWindowSize({340,0},ImGuiCond_FirstUseEver);
    bool visible=ImGui::Begin("Road spline",&open,ImGuiWindowFlags_AlwaysAutoResize);
    if(visible){
        ImGui::TextUnformatted("Two lanes   /   Asphalt + solid markings");
        if(ImGui::Button("New road")){d=Draft{};d.scene=c.document.Path();}
        ImGui::SameLine();
        if(ImGui::Button("Edit selected road")&&!Load(d,c))
            d.message="Select an unscaled, unrotated road root.";
        ImGui::TextUnformatted("Click to extend. Drag a point to move it.");
        ImGui::TextUnformatted("Apply before saving or entering Play.");
        ImGui::SetNextItemWidth(145);
        ImGui::DragFloat("Road width (m)",&d.width,.05f,4,16);
        ImGui::SetNextItemWidth(145);
        ImGui::DragFloat("New point Y (m)",&d.elevation,.02f);
        auto choose=[&](const char* label,std::string& id) {
            auto* record=c.assets.Find(id);
            ImGui::SetNextItemWidth(202);
            if(ImGui::BeginCombo(label,id.empty()?"Default":record?record->relativePath.c_str():"Missing")){
                if(ImGui::Selectable("Default",id.empty()))id.clear();
                for(auto& [key,asset]:c.assets.Records())
                    if(asset.type==AssetType::Material && !asset.missing && asset.source!="Road spline" &&
                       ImGui::Selectable(asset.relativePath.c_str(),key==id))id=key;
                ImGui::EndCombo();
            }
        };
        choose("Asphalt",d.asphalt);
        choose("Markings",d.paint);
        if(d.selected>=0){
            ImGui::Text("Point %d of %d",d.selected+1,int(d.points.size()));
            ImGui::SetNextItemWidth(295);
            ImGui::DragFloat3("##point",&d.points[d.selected].x,.05f);
            if(ImGui::Button("Insert after") && d.selected+1<int(d.points.size()) && d.points.size()<256){
                auto mid=(d.points[d.selected]+d.points[d.selected+1])*.5f;
                d.points.insert(d.points.begin()+d.selected+1,mid);
                ++d.selected;
            }
            ImGui::SameLine();
            if(ImGui::Button("Remove point")){
                d.points.erase(d.points.begin()+d.selected);
                d.selected=-1;
            }
        }
        if(ImGui::Button(d.object?"Apply changes":"Create road")){
            std::string error;
            d.message=Apply(d,c,error)?"Mesh and collider ready. Save the scene.":error;
        }
        if(!d.message.empty())ImGui::TextWrapped("%s",d.message.c_str());
    }
    ImGui::End();
    if(!visible || !open || ImGui::IsKeyPressed(ImGuiKey_Escape)){
        d.dragging=false;
        if(visible)open=false;
        return false;
    }
    if(canPick && ImGui::IsMouseClicked(0)){
        int hit=-1;
        float nearest=1e9f;
        for(size_t i=0;i<d.points.size();++i){
            auto v=d.points[i]-origin;
            float t=glm::dot(ray,v);
            if(t>0 && t<nearest && glm::length(v-ray*t)<std::max(.18f,.016f*t)){
                nearest=t;hit=int(i);
            }
        }
        if(hit>=0){d.selected=hit;d.dragging=true;}
        else if(std::abs(ray.y)>.0001f && d.points.size()<256){
            float t=(d.elevation-origin.y)/ray.y;
            if(t>0){d.selected=int(d.points.size());d.points.push_back(origin+t*ray);}
        }
        d.message.clear();
    }
    if(!ImGui::IsMouseDown(0))d.dragging=false;
    if(d.dragging && d.selected>=0 && canPick && std::abs(ray.y)>.0001f){
        auto& p=d.points[d.selected];
        float t=(p.y-origin.y)/ray.y;
        if(t>0 && ImGui::IsMouseDragging(0))p=origin+t*ray;
    }
    for(size_t i=0;i<d.points.size();++i)
        lines.Sphere(d.points[i],std::max(.12f,.009f*glm::distance(origin,d.points[i])),
                     int(i)==d.selected?glm::vec3(1,.6f,0):glm::vec3(.2f,1,.9f),12);
    Bend bend;
    std::string reason;
    if(Generate(d.points,d.width,bend,reason,true)){
        for(size_t i=1;i<bend.rows.size();++i){
            auto& a=bend.rows[i-1];auto& b=bend.rows[i];
            for(float x:{-.5f*d.width,0.f,.5f*d.width})
                lines.Line(a.center+x*a.right,b.center+x*b.right,x==0?glm::vec3(1,.9f,.4f):glm::vec3(.2f,1,.8f));
        }
    }else for(size_t i=1;i<d.points.size();++i)
        lines.Line(d.points[i-1],d.points[i],{1,.2f,.1f});
    return true;
}
}
