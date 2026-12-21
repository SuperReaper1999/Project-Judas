#include "RoadSpline.h"
#include "RoadGeometry.h"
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
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>

namespace RoadSpline {
namespace fs=std::filesystem;
namespace {
constexpr const char* kinds[]={"Two-lane road","Single-lane road","Highway (4 lanes)","Pavement","Railway"};
std::string Recipe(const Draft& d,bool legacy=false) {
    std::ostringstream s;
    s.imbue(std::locale::classic());
    s<<std::setprecision(9);
    if(legacy)s<<"JudasRoad 1 two-lane "<<d.width;
    else s<<"JudasRoad 2 "<<ProfileText(d)<<' '<<d.loop<<' '<<std::quoted(d.modelHash);
    s<<' '<<d.points.size()<<'\n';
    for(size_t i=0;i<d.points.size();++i){
        auto p=d.points[i];
        s<<p.x<<' '<<p.y<<' '<<p.z;
        if(!legacy)s<<' '<<d.sections[i].scale<<' '<<d.sections[i].bank;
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
    if(!(in>>magic>>version) || magic!="JudasRoad")return false;
    if(version==1){
        if(!(in>>profile>>edit.width) || profile!="two-lane")return false;
    }else if(version!=2 || !ReadProfile(in,edit) || !(in>>edit.loop>>std::quoted(edit.modelHash)))return false;
    if(!(in>>count) || count<2 || count>256)return false;
    edit.points.resize(count);
    edit.sections.resize(count);
    for(unsigned i=0;i<count;++i){
        auto& p=edit.points[i];
        if(!(in>>p.x>>p.y>>p.z))return false;
        if(version==2 && !(in>>edit.sections[i].scale>>edit.sections[i].bank))return false;
    }
    if(Id(Recipe(edit,version==1))!=mesh)return false;
    for(auto& p:edit.points)p+=o->transform.position;
    if(version==1 && o->render->materials.size()==7) {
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
    if(!Generate(local.points,local.width,bend,error,false,&local,local.loop,local.sections,
                 local.model.empty()?nullptr:&repeated))return false;
    const auto recipe=Recipe(local), mesh=Id(recipe), collider=Id("surface:"+recipe);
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
    }catch(const std::exception& e){
        if(staging){std::error_code ec;fs::remove_all(stage,ec);}
        error=e.what();return false;
    }
    doc.BeginEdit();
    if(!draft.object) {
        o=&doc.GetScene().CreateObject(kinds[draft.kind]);
        o->transform.position=origin;
        o->render.emplace();
        o->render->color=glm::vec3(1);
        o->body.emplace();
        o->body->friction=1;
        o->body->restitution=0;
    }
    o->render->shape=SceneShape::Mesh;
    o->render->meshAsset=mesh;
    o->render->materials.resize(bend.visual.primitives.size());
    for(size_t i=0;i<bend.visual.primitives.size();++i)
        o->render->materials[i].asset=slots[bend.visual.primitives[i].material];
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
    ImGui::SetNextWindowSizeConstraints({300,100},{680,std::max(100.f,ImGui::GetIO().DisplaySize.y-90)});
    bool visible=ImGui::Begin("Road spline",&open,ImGuiWindowFlags_AlwaysAutoResize);
    if(visible){
        d.sections.resize(d.points.size());
        if(ImGui::Button("New road")){d=Draft{};d.scene=c.document.Path();}
        ImGui::SameLine();
        if(ImGui::Button("Edit selected road")&&!Load(d,c))
            d.message="Select an unscaled, unrotated road root.";
        ImGui::TextUnformatted("Click to extend. Drag a point to move it.");
        ImGui::TextUnformatted("Apply before saving or entering Play.");
        ImGui::SetNextItemWidth(145);
        if(ImGui::Combo("Section",&d.kind,kinds,5)){
            const float widths[]={7,3.5f,14,2,3};
            d.width=widths[d.kind];
            d.spacing=d.kind==Profile::Rail?.6f:4.f;
            d.walk=0;
        }
        ImGui::Checkbox("Closed loop",&d.loop);
        ImGui::DragFloat("Width (m)",&d.width,.05f,2,32);
        ImGui::DragFloat("Pavement each side (m)",&d.walk,.05f,0,6);
        if(d.walk>0)ImGui::DragFloat("Kerb height (m)",&d.kerb,.005f,0,.4f);
        if(c.project.IsLoaded() && ImGui::CollapsingHeader("Project profiles")){
            auto dir=fs::path(c.project.AssetsDir())/"RoadProfiles";
            ImGui::InputText("Name",d.preset,sizeof(d.preset));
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
                if(ImGui::BeginCombo("Load copy","Select profile")){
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

        ImGui::SetNextItemWidth(145);
        ImGui::DragFloat("New point Y (m)",&d.elevation,.02f);
        auto choose=[&](const char* label,std::string& id,AssetType type=AssetType::Material) {
            auto* record=c.assets.Find(id);
            ImGui::SetNextItemWidth(202);
            if(ImGui::BeginCombo(label,id.empty()?"Default":record?record->relativePath.c_str():"Missing")){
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
        choose("Repeat mesh",d.model,AssetType::Mesh);
        choose("Prop / sleeper",d.prop);
        if(d.kind==Profile::Rail || !d.model.empty()){
            ImGui::DragFloat("Spacing (m)",&d.spacing,.05f,.25f,100);
            ImGui::DragFloat("Offset (m)",&d.offset,.05f,-25,25);
        }
        if(d.selected>=0){
            ImGui::Text("Point %d of %d",d.selected+1,int(d.points.size()));
            ImGui::SetNextItemWidth(295);
            auto& section=d.sections[d.selected];
            ImGui::DragFloat("Width multiplier",&section.scale,.01f,.5f,2);
            ImGui::DragFloat("Bank (degrees)",&section.bank,.1f,-35,35);
            ImGui::DragFloat3("##point",&d.points[d.selected].x,.05f);
            if(ImGui::Button("Insert after") && d.selected+1<int(d.points.size()) && d.points.size()<256){
                auto mid=(d.points[d.selected]+d.points[d.selected+1])*.5f;
                d.points.insert(d.points.begin()+d.selected+1,mid);
                auto next=d.sections[d.selected+1];
                Section key{(section.scale+next.scale)/2,(section.bank+next.bank)/2};
                d.sections.insert(d.sections.begin()+d.selected+1,key);
                ++d.selected;
            }
            ImGui::SameLine();
            if(ImGui::Button("Remove point")){
                d.sections.erase(d.sections.begin()+d.selected);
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
            if(t>0){d.selected=int(d.points.size());d.points.push_back(origin+t*ray);d.sections.emplace_back();}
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
    if(Generate(d.points,d.width,bend,reason,true,&d,d.loop,d.sections)){
        for(size_t i=1;i<bend.rows.size();++i){
            auto& a=bend.rows[i-1];auto& b=bend.rows[i];
            if(d.walk>0)for(float sign:{-1.f,1.f})
                lines.Line(a.center+sign*(.5f*d.width*a.scale+d.walk)*a.right+d.kerb*a.up,
                           b.center+sign*(.5f*d.width*b.scale+d.walk)*b.right+d.kerb*b.up,{.8f,.8f,.8f});
            if(d.kind==Profile::Rail)for(float x:{-.75f,.75f})
                lines.Line(a.center+x*a.right+.28f*a.up,b.center+x*b.right+.28f*b.up,{1,.7f,.2f});
            for(float x:{-.5f*d.width,0.f,.5f*d.width})
                lines.Line(a.center+x*a.scale*a.right,b.center+x*b.scale*b.right,x==0?glm::vec3(1,.9f,.4f):glm::vec3(.2f,1,.8f));
        }
    }else for(size_t i=1;i<d.points.size();++i)
        lines.Line(d.points[i-1],d.points[i],{1,.2f,.1f});
    return true;
}
}
