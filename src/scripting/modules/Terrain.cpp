#include "../../AssetDatabase.h"
#include "../../ResourceManager.h"
#include "../../RuntimeWorld.h"
#include "../BindingContext.h"
#include "../BindingRegistry.h"
#include "../BindingValues.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <set>
#include <sstream>
#include <stdexcept>
#include <tuple>

#include "../../PlanetTiles.h"
#include "../../terrain/TerrainSource.h"
#include "../../terrain/TerrainBrush.h"

using namespace ScriptBindingValues;
namespace ScriptBindings {
namespace {
JSValue HandleTerrain(BindingContext &context, const std::string &op, int argc,
                      JSValueConst *argv) {
    auto *s = &context;
    auto *c = context.js;
    auto &world = *s->world;
    auto arg = [&](int i) { return i < argc ? argv[i] : JS_UNDEFINED; };
    auto doubleVector = [&](JSValueConst value, glm::dvec3 &p) {
        for (int i = 0; i < 3; ++i) {
            auto n = JS_GetPropertyStr(c, value, i == 0 ? "x" : i == 1 ? "y" : "z");
            bool ok = JS_IsNumber(n) && JS_ToFloat64(c, &p[i], n) == 0 && std::isfinite(p[i]);
            JS_FreeValue(c, n);
            if (!ok)
                return false;
        }
        return true;
    };

    auto preciseVector = [&](glm::dvec3 p) {
        auto o = JS_NewObject(c);
        JS_SetPropertyStr(c, o, "x", JS_NewFloat64(c, p.x));
        JS_SetPropertyStr(c, o, "y", JS_NewFloat64(c, p.y));
        JS_SetPropertyStr(c, o, "z", JS_NewFloat64(c, p.z));
        return o;
    };

    if (op == "terrainRoad" || op == "terrainState" || op == "terrainBrush" || op == "terrainLandscape" || op == "terrainSurface") {
        EntityId owner = 0;
        try {
            auto identity = String(c, arg(1));
            if (identity.empty() || identity.find_first_not_of("0123456789") != std::string::npos)
                throw std::invalid_argument("identity");
            owner = std::stoull(identity);
        } catch (...) {
            return JS_ThrowReferenceError(c, "invalid terrain owner");
        }
        if (!world.RuntimeDefinition(owner))
            return JS_ThrowReferenceError(c, "stale terrain owner");
        if (op == "terrainState") {
            auto *state = world.LiveTerrain().Status(owner);
            if (!state)
                return JS_NULL;
            auto result = JS_NewObject(c);
            for (auto [key, value] : {std::pair<const char *, bool>{"ready", state->ready},
                                      {"busy", state->busy},
                                      {"navigation", state->navigation}})
                JS_SetPropertyStr(c, result, key, JS_NewBool(c, value));
            for (auto [key, value] :
                 {std::pair<const char *, double>{"revision", double(state->revision)},
                  {"samples", double(state->samples)},
                  {"triangles", double(state->triangles)},
                  {"bytes", double(state->bytes)},
                  {"chunks", double(state->chunks)},
                  {"volumeChunks", double(state->volumeChunks)},
                  {"pendingChunks", double(state->pendingChunks)},
                  {"sourcePageBytes", double(state->sourcePageBytes)},
                  {"sourcePageBudget", double(state->sourcePageBudget)},
                  {"sourcePages", double(state->sourcePages)},
                  {"sourceEvictions", double(state->sourceEvictions)},
                  {"collisionPageBytes", double(state->collisionPageBytes)},
                  {"collisionPageBudget", double(state->collisionPageBudget)},
                  {"collisionPages", double(state->collisionPages)},
                  {"collisionEvictions", double(state->collisionEvictions)},
                  {"gpuPageBytes", double(state->gpuPageBytes)},
                  {"gpuPageBudget", double(state->gpuPageBudget)},
                  {"gpuPages", double(state->gpuPages)},
                  {"gpuEvictions", double(state->gpuEvictions)},
                  {"pagePrepareMs", state->pagePrepareMs},
                  {"worstPagePrepareMs", state->worstPagePrepareMs},
                  {"prepareMs", state->prepareMs},
                  {"publishMs", state->publishMs}})
                JS_SetPropertyStr(c, result, key, JS_NewFloat64(c, value));
            JS_SetPropertyStr(c, result, "error", JS_NewString(c, state->error.c_str()));
            return result;
        }
        std::string error;
        if(op=="terrainRoad"){
            const auto list=arg(2);
            double width=0;
            if(!JS_IsArray(list) || !JS_IsNumber(arg(3)) || JS_ToFloat64(c,&width,arg(3)) ||
               !(width>=4 && width<=16))
                return JS_ThrowTypeError(c,"setRoad expects a point array and width in metres (4-16)");
            auto length=JS_GetPropertyStr(c,list,"length");
            uint32_t count=0;
            bool valid=JS_ToUint32(c,&count,length)==0 && count>=2 && count<=32;
            JS_FreeValue(c,length);
            if(!valid)return JS_ThrowTypeError(c,"setRoad requires 2-32 local points");
            std::vector<glm::vec3> points;
            std::vector<float> banks;
            for(uint32_t index=0;index<count;++index){
                auto item=JS_GetPropertyUint32(c,list,index);
                glm::dvec3 p;
                valid=JS_IsObject(item) && doubleVector(item,p) && glm::length(p)<100000;
                double bank=0;
                if(valid){
                    auto field=JS_GetPropertyStr(c,item,"bank");
                    valid=JS_IsUndefined(field) || (JS_IsNumber(field) && JS_ToFloat64(c,&bank,field)==0 &&
                                                   std::abs(bank)<=35);
                    JS_FreeValue(c,field);
                }
                JS_FreeValue(c,item);
                if(!valid)return JS_ThrowTypeError(c,"Expected a finite local road point with bank in degrees (-35 to 35)");
                banks.push_back(float(bank));
                points.emplace_back(p);
            }
            TerrainV2::RoadGrade grade;
            using TerrainV2::RoadLayout;
            auto roadLayout=RoadLayout::Strip;
            const auto options=arg(4);
            if(!JS_IsUndefined(options)){
                if(s->inPresentation || world.NetworkClient())
                    return JS_ThrowTypeError(c,"Road options require authoritative gameplay");
                if(!JS_IsObject(options))return JS_ThrowTypeError(c,"Expected road options");
                auto field=JS_GetPropertyStr(c,options,"junction");
                const bool junction=!JS_IsUndefined(field);
                const auto layout=JS_IsString(field)?String(c,field):std::string{};
                JS_FreeValue(c,field);
                if(layout=="T")roadLayout=RoadLayout::Tee;
                else if(layout=="X")roadLayout=RoadLayout::Crossroads;
                else if(junction)return JS_ThrowTypeError(c,"Use junction T or X");
                if(!(junction ? KnownOptions(c,options,{"junction","landscape","neighbour","shoulder","clearance"}) :
                                KnownOptions(c,options,{"landscape","neighbour","shoulder","clearance"})))
                    return JS_ThrowTypeError(c,"Expected road grade settings");
                auto identity=[&](const char* key,uint64_t& id,bool optional){
                    auto field=JS_GetPropertyStr(c,options,key);
                    bool absent=JS_IsUndefined(field);
                    auto text=JS_IsString(field)?String(c,field):std::string{};
                    JS_FreeValue(c,field);
                    if(absent)return optional;
                    if(text.empty() || text.find_first_not_of("0123456789")!=std::string::npos)return false;
                    try{id=std::stoull(text);}catch(...){return false;}
                    return id && id!=owner && world.RuntimeDefinition(id);
                };
                auto dimension=[&](const char* key,float& out){
                    auto field=JS_GetPropertyStr(c,options,key);
                    double value=out;
                    bool valid=JS_IsUndefined(field) || (JS_IsNumber(field) &&
                        JS_ToFloat64(c,&value,field)==0 && std::isfinite(value) && std::abs(value)<=20);
                    JS_FreeValue(c,field);
                    if(valid)out=float(value);
                    return valid;
                };
                if(!identity("landscape",grade.landscape,junction) ||
                   (!grade.landscape && !KnownOptions(c,options,{"junction"})) ||
                   !identity("neighbour",grade.neighbour,true) ||
                   (grade.neighbour && (!grade.landscape || grade.landscape==grade.neighbour)) ||
                   !dimension("shoulder",grade.shoulder) ||
                   !dimension("clearance",grade.clearance))
                    return JS_ThrowTypeError(c,"Invalid grading owner or dimensions");
                if((grade.landscape && world.RuntimeTerrainBusy(grade.landscape)) ||
                   (grade.neighbour && world.RuntimeTerrainBusy(grade.neighbour)))return JS_FALSE;
            }
            if(!world.LiveTerrain().SetRoad(owner,points,float(width),error,grade.landscape?&grade:nullptr,banks,roadLayout))
                return JS_ThrowTypeError(c,"%s",error.c_str());
            return JS_TRUE;
        }
        if (op == "terrainSurface") {
            TerrainV2::SurfaceBrush brush;
            glm::vec3 point;
            const auto options = arg(3);
            auto kind = JS_GetPropertyStr(c, options, "kind");
            const auto name = String(c, kind);
            JS_FreeValue(c, kind);
            const std::array<const char *, 5> names = {"raise", "lower", "flatten", "smooth", "paint"};
            const auto found = std::find(names.begin(), names.end(), name);
            if (found == names.end())
                return JS_ThrowTypeError(c, "surface brush kind must be raise/lower/flatten/smooth/paint");
            brush.kind = TerrainV2::SurfaceBrush::Kind(found - names.begin());
            if (!ReadVec(c, arg(2), point) || !Number(c, options, "radius", brush.radius))
                return JS_ThrowTypeError(c, "finite surface brush point and radius required");
            for (const auto field : {"strength", "height", "layer"}) {
                auto value = JS_GetPropertyStr(c, options, field);
                const bool absent = JS_IsUndefined(value);
                JS_FreeValue(c, value);
                if (absent)
                    continue;
                float number = 0;
                if (!Number(c, options, field, number))
                    return JS_ThrowTypeError(c, "finite surface brush %s required", field);
                if (std::string(field) == "layer") {
                    if (number < 0 || number > 3 || number != std::floor(number))
                        return JS_ThrowTypeError(c, "surface material layer must be an integer 0..3");
                    brush.layer = unsigned(number);
                } else if (std::string(field) == "height")
                    brush.height = number;
                else
                    brush.strength = number;
            }
            const auto *state = world.LiveTerrain().Status(owner);
            if (state && state->busy)
                return JS_FALSE;
            auto neighbour = JS_GetPropertyStr(c, options, "neighbour");
            if (!JS_IsUndefined(neighbour)) {
                const auto id = String(c, neighbour);
                JS_FreeValue(c, neighbour);
                try {
                    if (id.empty() || id.find_first_not_of("0123456789") != std::string::npos)
                        throw std::invalid_argument("identity");
                    brush.neighbour = std::stoull(id);
                } catch (...) {
                    return JS_ThrowTypeError(c,"neighbour must be a landscape entity ID");
                }
                if (!brush.neighbour || brush.neighbour==owner || !world.RuntimeDefinition(brush.neighbour))
                    return JS_ThrowReferenceError(c,"choose a different live terrain neighbour");
                const auto* peer=world.LiveTerrain().Status(brush.neighbour);
                if (peer && peer->busy)return JS_FALSE;
            } else JS_FreeValue(c, neighbour);
            auto connected = JS_GetPropertyStr(c, options, "connected");
            const bool valid = JS_IsUndefined(connected) || JS_IsBool(connected);
            brush.connected = JS_IsBool(connected) && JS_ToBool(c, connected);
            JS_FreeValue(c, connected);
            if (!valid || (brush.connected && brush.neighbour))
                return JS_ThrowTypeError(c, "connected must be boolean and cannot select a neighbour");
            if (brush.connected && (s->inPresentation || world.NetworkClient()))
                return JS_ThrowTypeError(c, "Connected terrain edits require authoritative gameplay");
            bool busy = false;
            if (!world.LiveTerrain().Surface(owner, point, brush, error, &busy)) {
                if (busy) return JS_FALSE;
                return JS_ThrowTypeError(c, "%s", error.c_str());
            }
            return JS_TRUE;
        }
        if (op == "terrainLandscape") {
            TerrainV2::Source source;
            if (!JS_IsString(arg(2)) || !TerrainV2::Parse(String(c, arg(2)), source, error))
                return JS_ThrowTypeError(c, "invalid landscape source: %s", error.c_str());
            if (!world.LiveTerrain().CreateLandscape(owner, std::move(source), error))
                return JS_ThrowTypeError(c, "%s", error.c_str());
            return JS_TRUE;
        }
        glm::vec3 point;
        float radius = 0;
        auto options = arg(3);
        auto kind = JS_GetPropertyStr(c, options, "kind");
        auto name = String(c, kind);
        JS_FreeValue(c, kind);
        TerrainV2::Edit brush;
        if (name == "remove")
            brush.kind = TerrainV2::Edit::Kind::Remove;
        else if (name == "add")
            brush.kind = TerrainV2::Edit::Kind::Add;
        else
            return JS_ThrowTypeError(c, "excavation brush kind must be add/remove; use surfaceBrush for smoothing");
        if (!ReadVec(c, arg(2), point) || !Number(c, options, "radius", radius))
            return JS_ThrowTypeError(c, "finite terrain brush point/radius required");
        brush.radius = radius;
        const auto *state = world.LiveTerrain().Status(owner);
        if (state && state->busy)
            return JS_FALSE;
        if (!world.LiveTerrain().Brush(owner, point, brush, error))
            return JS_ThrowTypeError(c, "%s", error.c_str());
        return JS_TRUE;
    }

    if (op == "planetInfo" || op == "planetSample" || op == "planetCollision" ||
        op == "planetClear") {
        EntityId id = 0;
        try {
            id = std::stoull(String(c, arg(1)));
        } catch (...) {
            return JS_ThrowReferenceError(c, "invalid planet entity");
        }
        auto *planet = world.Planet(id);
        if (!planet)
            return JS_ThrowReferenceError(c, "stale entity or missing planet terrain");
        if (op == "planetClear") {
            world.ClearPlanetCollision(id);
            return JS_TRUE;
        }
        if (op == "planetSample" || op == "planetCollision") {
            glm::dvec3 point;
            if (!doubleVector(arg(2), point) ||
                glm::length(point - planet->surface.settings.center) < 1e-10)
                return JS_ThrowTypeError(c, "finite absolute surface point required");
            if (op == "planetCollision") {
                std::string error;
                bool ready = world.PlanetCollision(id, point, error);
                if (!ready && !error.empty())
                    return JS_ThrowTypeError(c, "%s", error.c_str());
                return JS_NewBool(c, ready);
            }
            auto sample = planet->surface.Sample(point);
            auto o = JS_NewObject(c);
            JS_SetPropertyStr(c, o, "position", preciseVector(sample.point));
            JS_SetPropertyStr(c, o, "normal", preciseVector(sample.normal));
            JS_SetPropertyStr(c, o, "height", JS_NewFloat64(c, sample.height));
            JS_SetPropertyStr(c, o, "distance", JS_NewFloat64(c, sample.distance));
            return o;
        }
        const auto &stats = planet->State();
        auto o = JS_NewObject(c);
        for (const auto &entry : std::vector<std::pair<const char *, double>>{
                 {"radius", planet->surface.settings.radius},
                 {"leaves", stats.leaves},
                 {"resident", stats.resident},
                 {"triangles", stats.triangles},
                 {"colliders", stats.colliders},
                 {"maximumPixelError", stats.maximumPixelError},
                 {"prepareMs", stats.prepareMs},
                 {"collisionMs", stats.collisionMs}})
            JS_SetPropertyStr(c, o, entry.first, JS_NewFloat64(c, entry.second));
        JS_SetPropertyStr(c, o, "center", preciseVector(planet->surface.settings.center));
        JS_SetPropertyStr(c, o, "collisionReady", JS_NewBool(c, stats.collisionReady));
        JS_SetPropertyStr(c, o, "viewSettled", JS_NewBool(c, stats.viewSettled));
        JS_SetPropertyStr(c, o, "budgetLimited", JS_NewBool(c, stats.budgetLimited));
        JS_SetPropertyStr(c, o, "error", JS_NewString(c, stats.error.c_str()));
        return o;
    }
    return JS_ThrowTypeError(c, "unhandled Terrain operation");
}
} // namespace
void RegisterTerrainBindings(BindingRegistry &registry) {
    registry.Add("Terrain",
                 {"terrainRoad", "terrainState", "terrainLandscape", "terrainBrush", "terrainSurface", "planetInfo", "planetSample",
                  "planetCollision", "planetClear"},
                 HandleTerrain);
}
} // namespace ScriptBindings
