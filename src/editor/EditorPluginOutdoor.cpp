#include "EditorPluginSelection.h"
#include "EditorPluginComponents.h"
#include "LakeBrush.h"
#include "RoadSpline.h"
#include "PlanetStamp.h"
#include "UIAssetEditor.h"
#include "SceneFingerprint.h"
#include "terrain/TerrainBrush.h"
#include <cmath>

std::string EditorPluginSelection::OutdoorAction(EditorContext &c, const JudasOutdoorEdit &e, bool preview) {
    auto &doc=c.document;
    auto &scene=doc.GetScene();
    const auto *o=scene.Find(e.owner);
    if (c.terrainPending) return "Finish terrain editing first.";
    if (c.project.ModSession() || !c.assets.ModCatalog().empty() || !c.assets.Problems().empty())
        return "Use a base project with a clean asset library.";
    if (HasUIDocumentEdits(c.panels)) return "Finish the UI draft first.";
    if (e.kind==JUDAS_ROAD ? e.owner!=0 : (!o || o->parent || o->prefabRoot))
        return "Use an independent scene root or a new world road.";
    if (e.count>16 || !std::isfinite(e.size) || !std::isfinite(e.amount) || !std::isfinite(e.level))
        return "Invalid outdoor parameters.";
    std::vector<glm::vec3> points;
    for (unsigned i=0;i<e.count;++i) {
        for (float x:e.points[i]) if (!(std::abs(x)<=100000)) return "Invalid local site coordinate.";
        points.emplace_back(e.points[i][0],e.points[i][1],e.points[i][2]);
    }
    std::string receipt, error;
    if (!SceneFingerprintSha256File(c.project.ProjectFile(),receipt,error)) return "Reload the project file.";
    receipt+=SceneFingerprintSha256(Project::SerializeToString(c.project.Settings()));
    auto include=[&](const std::string &id){
        std::string dependency;
        if (!PluginComponents::LocalReceipt(c,id,dependency)) return false;
        receipt+="\n"+dependency;
        return true;
    };
    if (e.kind==JUDAS_RAISE || e.kind==JUDAS_POND) {
        if (!o->landscape || o->landscape->planet || !include(o->landscape->asset))
            return "Choose a local planar landscape.";
    } else if (e.kind==JUDAS_PLANET_HEIGHT) {
        if (!o->planet) return "Choose a planet.";
        for (auto &tile:scene.Objects())
            if (tile.landscape && tile.landscape->planet==o->id && !include(tile.landscape->asset))
                return "Restore the projected terrain first.";
    } else if (e.kind==JUDAS_HUD) {
        if (e.ui_asset[32] || !include(e.ui_asset) || c.assets.Find(e.ui_asset)->type!=AssetType::UI)
            return "Choose a registered UI document.";
    }
    if (preview) projectReceipt=receipt;
    else if (projectReceipt!=receipt) return "Project or asset changed. Preview again.";
    auto result=[&](bool ok,const char *description)->std::string {
        if (!ok) return error.empty()?"Specialist rejected this edit.":error;
        message=std::string(preview?"Preview: ":"Applied: ")+description;
        return {};
    };
    switch(e.kind) {
    case JUDAS_ROAD: {
        if (e.count<2 || e.size<1 || e.size>30) return "Use two or more points and a 1–30 m width.";
        RoadSpline::Draft road;
        road.points=points;
        road.width=e.size;
        road.followTerrain=false;
        return result(RoadSpline::Apply(road,c,error,false,preview),"new road and collision at authored heights, no grading");
    }
    case JUDAS_POND: {
        LakeBrush::Draft pond;
        pond.terrain=e.owner;
        pond.level=e.level;
        pond.depth=e.amount;
        pond.bank=e.size;
        for (auto p:points) pond.points.emplace_back(p.x,p.z);
        return result(LakeBrush::Apply(pond,c,error,preview),"carve terrain and create a Basic pond");
    }
    case JUDAS_PLANET_HEIGHT:
        if (e.count!=1 || std::abs(e.amount)>10 || e.size>128) return "Use one bounded radial stamp.";
        return result(PlanetStamp::Apply(c,e.owner,points.front(),e.size,e.amount,error,{},-1,false,nullptr,false,false,preview),
                      "edit radial height and rebind projected patches");
    case JUDAS_RAISE: {
        if (e.count!=1 || e.amount<=0) return "Use one positive raise dab.";
        TerrainV2::Source source;
        if (!LakeBrush::ReadFreshBed(e.owner,c,source,error)) return result(false,"");
        auto p=points.front()-o->transform.position;
        const float margin=e.size+2*source.spacing;
        if (std::abs(p.x)+margin>=(source.samplesX-1)*source.spacing*.5f ||
            std::abs(p.z)+margin>=(source.samplesZ-1)*source.spacing*.5f) return "Keep the dab inside one tile.";
        TerrainV2::SurfaceBrush brush;
        brush.radius=e.size;
        brush.strength=e.amount;
        std::vector<TerrainV2::ChunkKey> dirty;
        if (!TerrainV2::ApplySurfaceBrush(source,p,brush,dirty,error) || dirty.empty())
            return result(false,"");
        if (!preview) {
            TerrainRevision::Products products;
            if (!TerrainRevision::Cook(source,c,products,"raise-",error)) return result(false,"");
            doc.BeginEdit();
            TerrainRevision::Install(scene.Find(e.owner),products);
            doc.CommitEdit();
            if (!doc.ValidationError().empty()) return doc.ValidationError();
        }
        return result(true,"raise interior terrain and replace collision");
    }
    case JUDAS_NAV_LINK:
    case JUDAS_HUD: {
        EditorDocument work;
        work.GetScene()=scene;
        work.BeginEdit();
        auto &object=*work.GetScene().Find(e.owner);
        if (e.kind==JUDAS_NAV_LINK) {
            if (e.count!=2 || object.navigationLink || e.size<.01f || e.size>5 ||
                glm::distance(points[0],points[1])<.01f) return "Choose two distinct local endpoints on an unused owner.";
            auto &link=object.navigationLink.emplace();
            link.start=points[0]; link.end=points[1]; link.radius=e.size;
        } else {
            if (e.count || object.ui) return "Choose an owner without UI.";
            object.ui=SceneUIComponent{e.ui_asset,"ui_"+std::string(e.ui_asset),true};
        }
        work.CommitEdit(false);
        if (!work.ValidationError().empty()) return work.ValidationError();
        if (!preview) {
            doc.BeginEdit();
            scene=std::move(work.GetScene());
            doc.CommitEdit(false);
            if (!doc.ValidationError().empty()) return doc.ValidationError();
        }
        return result(true,e.kind==JUDAS_HUD?"bind runtime UI":"add bidirectional navigation link");
    }
    default: return "Unknown outdoor operation.";
    }
}
