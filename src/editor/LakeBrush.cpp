#include "LakeBrush.h"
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
            return Fail(error,"This landscape already has a lake. Edit it instead.");
        return pages.ReadAll(source,error);
    }
    auto* water=c.document.GetScene().Find(d.water);
    if(!water || !water->basicWater || water->parent || water->prefabRoot ||
       water->transform.rotation!=glm::quat(1,0,0,0) || d.revision!=o->landscape->asset)
        return Fail(error,"Lake changed. Reload the lake before applying.");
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

bool Shape(const Draft& d,glm::vec3 terrain,glm::vec3& center,BasicWaterSettings& lake,
           TerrainV2::Source& source,std::string& error){
    if(d.points.size()<3 || d.points.size()>16 || !(d.depth>=.25f && d.depth<=50 &&
       d.bank>=source.spacing && d.bank<=100 && std::isfinite(d.level)))
        return Fail(error,"Use 3–16 points, a depth of 0.25–50 m and a bank at least one cell wide.");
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
    if(!ValidateBasicWater(lake,error))return false;
    glm::vec2 span=glm::vec2(source.samplesX-1,source.samplesZ-1)*(.5f*source.spacing);
    glm::vec2 offset=origin-glm::vec2(terrain.x,terrain.z);
    const float rim=2*source.spacing;
    if(glm::any(glm::greaterThan(glm::abs(offset)+half+rim,span)))
        return Fail(error,"Leave at least two terrain cells around the lake.");
    const float line=d.level-terrain.y;
    bool bottom=false;
    // A signed distance ramp crosses zero on the drawn boundary. Beyond
    // the dry rim, blend back to the captured source, never the last carve.
    std::vector<glm::vec3> planes;
    for(size_t i=0;i<d.points.size();++i)planes.push_back(lake.EdgePlane(i));
    for(unsigned z=0;z<source.samplesZ;++z)for(unsigned x=0;x<source.samplesX;++x){
        auto p=glm::vec2(x,z)*source.spacing-span-offset;
        float distance=std::numeric_limits<float>::max();
        for(auto plane:planes)distance=std::min(distance,glm::dot(plane,glm::vec3(p,1)));
        if(distance<=-rim)continue;
        auto& height=source.heights[size_t(z)*source.samplesX+x];
        float target=line-d.depth*glm::clamp(distance/d.bank,-.25f,1.f);
        bottom|=distance>=d.bank;
        height=glm::mix(target,height,glm::smoothstep(source.spacing,rim,-distance));
    }
    if(!bottom)return Fail(error,"Widen the lake or reduce the bank width to reach the chosen depth.");
    return TerrainV2::Validate(source,error);
}
}

bool Load(Draft& d,EditorContext& c,std::string& error){
    auto& scene=c.document.GetScene();
    for(const auto& o:scene.Objects())if(o.landscape){
        Draft next;
        next.terrain=o.id;
        next.revision=o.landscape->asset;
        std::ifstream in(Folder(c)/(next.revision+".lake"));
        std::string fingerprint;
        if(!(in>>next.water>>next.original>>fingerprint>>next.bank))continue;
        auto* w=scene.Find(next.water);
        if(!w || !w->basicWater || w->basicWater->footprint.empty())continue;
        if(c.document.Selected()!=next.water && c.document.Selected()!=next.terrain)continue;
        next.scene=c.document.Path();
        next.level=w->transform.position.y;
        next.depth=w->basicWater->halfExtents.y;
        for(auto p:w->basicWater->footprint)
            next.points.push_back(p+glm::vec2(w->transform.position.x,w->transform.position.z));
        d=std::move(next);
        return true;
    }
    return Fail(error,"Select a brush lake or its landscape.");
}

bool Apply(Draft& d,EditorContext& c,std::string& error){
    auto& doc=c.document;
    if(!c.project.IsLoaded() || doc.EditInProgress() || (d.water && d.scene!=doc.Path()))
        return Fail(error,"Open the project and finish the active edit first.");
    if(!c.project.Settings().basicWater)return Fail(error,"Enable Basic Water in Project Settings first.");
    try{
        TerrainV2::Source source;
        if(!ReadBase(d,c,source,error))return false;
        const auto bytes=TerrainV2::Serialize(source);
        const auto hash=SceneFingerprintSha256(bytes);
        const auto folder=Folder(c);
        auto& scene=doc.GetScene();
        auto lake=d.water?*scene.Find(d.water)->basicWater:BasicWaterSettings{};
        glm::vec3 center;
        if(!Shape(d,scene.Find(d.terrain)->transform.position,center,lake,source,error))return false;
        auto original=folder/(hash+".base");
        if(!ValidateTerrainWritePath(original.string(),error))return false;
        if(!fs::exists(original)){
            if(!PublishAuthoringOutputs(folder.string(),{{original.string(),bytes,{},false}},error))return false;
        }else{
            std::string digest;
            if(!SceneFingerprintSha256File(original.string(),digest,error) || digest!=hash)
                return Fail(error,"Invalid base snapshot.");
        }
        TerrainRevision::Products products;
        if(!TerrainRevision::Cook(source,c,products,"lake-",error))return false;
        TerrainV2::AssetPages pages;
        if(!pages.Open(c.assets.Find(products.terrain)->path,error))return false;
        doc.BeginEdit();
        TerrainRevision::Install(scene.Find(d.terrain),products);
        auto& w=d.water?*scene.Find(d.water):scene.CreateObject("Basic Water lake");
        w.basicWater=std::move(lake);
        w.transform.position=center;
        auto id=w.id;
        std::ostringstream recipe;
        recipe<<id<<' '<<hash<<' '<<pages.Index().fingerprint<<' '<<std::setprecision(9)<<d.bank<<'\n';
        auto target=folder/(products.terrain+".lake");
        if(!PublishAuthoringOutputs(folder.string(),{{target.string(),recipe.str(),{},false}},error)){
            doc.CancelEdit();return false;
        }
        doc.CommitEdit();
        if(!doc.ValidationError().empty()){error=doc.ValidationError();return false;}
        d.water=id;d.original=hash;d.revision=products.terrain;d.scene=doc.Path();
        doc.Select(id);
        return true;
    }catch(const std::exception& e){
        if(doc.EditInProgress())doc.CancelEdit();
        error=e.what();return false;
    }
}

bool Tool(Draft& d,EditorContext& c,DebugLineList& lines,bool canPick,glm::vec3 eye,
          glm::vec3 ray,TerrainV2Editor* terrain){
    auto& open=c.panels.showLakeBrush;
    auto reset=[&]{
        d={};d.scene=c.document.Path();
        for(auto& o:c.document.GetScene().Objects())if(o.landscape && !o.landscape->planet){
            d.terrain=o.id;
            d.level=o.transform.position.y;
            if(c.document.Selected()==o.id)break;
        }
    };
    if(d.scene!=c.document.Path() || !d.terrain)reset();
    ImGui::SetNextWindowSize({350,0},ImGuiCond_FirstUseEver);
    bool visible=ImGui::Begin("Water Brush",&open,ImGuiWindowFlags_AlwaysAutoResize);
    if(visible){
        ImGui::TextUnformatted("Basic Water  /  Lake");
        if(ImGui::Button("New lake"))reset();
        ImGui::SameLine();
        if(ImGui::Button("Edit selected")){
            std::string why;
            if(!Load(d,c,why))d.message=why;
        }
        auto* current=c.document.GetScene().Find(d.terrain);
        ImGui::BeginDisabled(d.water!=0);
        if(ImGui::BeginCombo("Landscape",current?current->name.c_str():"Choose landscape")){
            for(const auto& o:c.document.GetScene().Objects())if(o.landscape && !o.landscape->planet){
                ImGui::PushID(std::to_string(o.id).c_str());
                if(ImGui::Selectable(o.name.c_str(),d.terrain==o.id))d.terrain=o.id;
                ImGui::PopID();
            }
            ImGui::EndCombo();
        }
        ImGui::EndDisabled();
        ImGui::TextUnformatted("Click around the shore in order. Drag to reshape.");
        ImGui::Text("Convex outline   %u / 16",unsigned(d.points.size()));
        ImGui::DragFloat("Waterline Y (m)",&d.level,.025f);
        ImGui::DragFloat("Depth (m)",&d.depth,.025f,.25f,50,"%.2f",ImGuiSliderFlags_AlwaysClamp);
        ImGui::DragFloat("Bank width (m)",&d.bank,.05f,.125f,100,"%.2f",ImGuiSliderFlags_AlwaysClamp);
        if(!d.points.empty()){
            glm::vec2 center(0);
            for(auto p:d.points)center+=p;
            center/=float(d.points.size());
            auto pos=center;
            if(ImGui::DragFloat2("Move X/Z",&pos.x,.05f))
                for(auto& p:d.points)p+=pos-center;
            if(ImGui::Button("Shrink 10%"))for(auto& p:d.points)p=center+.9f*(p-center);
            ImGui::SameLine();
            if(ImGui::Button("Grow 10%"))for(auto& p:d.points)p=center+1.1f*(p-center);
        }
        if(d.selected>=0){
            ImGui::DragFloat2("Point X/Z",&d.points[d.selected].x,.025f);
            if(ImGui::Button("Remove point")){
                d.points.erase(d.points.begin()+d.selected);d.selected=-1;
            }
        }
        if(ImGui::Button("Apply lake and bed")){
            std::string why;
            if(terrain && !terrain->Guard(c.panels))d.message="Save or discard pending terrain edits first.";
            else d.message=Apply(d,c,why)?"Lake and bed updated. Save the scene.":why;
        }
        if(!c.project.Settings().waterSwimming)ImGui::TextUnformatted("Swimming disabled in Project Settings.");
        if(!d.message.empty())ImGui::TextWrapped("%s",d.message.c_str());
    }
    ImGui::End();
    if(ImGui::IsKeyPressed(ImGuiKey_Escape))open=false;
    if(!visible || !open){d.dragging=false;return false;}
    auto point=[&](glm::vec2 p){return glm::vec3(p.x,d.level,p.y);};
    if(!ImGui::IsMouseDown(0))d.dragging=false;
    if(canPick && std::abs(ray.y)>.0001f && (d.level-eye.y)/ray.y>0){
        auto p=eye+ray*((d.level-eye.y)/ray.y);
        if(ImGui::IsMouseClicked(0)){
            d.selected=-1;d.message.clear();
            for(size_t i=0;i<d.points.size();++i)
                if(glm::distance(point(d.points[i]),p)<std::max(.18f,glm::distance(eye,p)*.016f)){
                    d.selected=int(i);break;
                }
            if(d.selected<0 && d.points.size()<16){
                d.selected=int(d.points.size());d.points.emplace_back(p.x,p.z);
            }
            d.dragging=true;
        }
        if(d.dragging && d.selected>=0 && ImGui::IsMouseDragging(0))d.points[d.selected]={p.x,p.z};
    }
    for(size_t i=0;i<d.points.size();++i){
        auto a=point(d.points[i]),b=point(d.points[(i+1)%d.points.size()]);
        lines.Line(a,b,{.15f,.8f,1});
        lines.Sphere(a,std::max(.12f,glm::distance(eye,a)*.009f),
                     int(i)==d.selected?glm::vec3(1,.7f,.2f):glm::vec3(.15f,.8f,1),12);
    }
    return true;
}
}
