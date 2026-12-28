#pragma once
#include "EditorDocument.h"
#include "TerrainRevision.h"
#include "terrain/TerrainAsset.h"
#include "terrain/TerrainPlanetBinding.h"
#include <map>
#include "../PlanetPaint.h"

// Geographic edits change the provider, independently of render leaves.
// Legacy provider revisions and local page digests both bind native rims.
namespace PlanetStamp {
// Evaluate one swept brush per sample. Dwelling and retracing within a
// gesture never accumulates strength. Each segment follows a great-circle arc.
struct Stroke {
    const std::vector<glm::dvec3> &path;
    double radius, width;

    double Weight(glm::dvec3 d) const {
        return PlanetBrushWeight(path,radius,width,d);
    }

    // Encode a drag as one ordinary provider patch. Compensate the provider's
    // smooth boundary window inside the padded footprint.
    bool Raster(PlanetHeightPatch &patch, double elevation, const PlanetSurface *smooth = nullptr) const {
        const auto n = path.front();
        const auto x = glm::normalize(glm::cross(std::abs(n.y)<.8 ? glm::dvec3(0,1,0) : glm::dvec3(1,0,0),n));
        const auto y = glm::cross(n,x);
        double reach = 0;
        for (auto d : path) reach = std::max(reach, glm::length(d-n)*radius);
        patch.extent = 2*(reach+width);
        if (patch.extent >= radius || patch.extent > 16*width) return false;
        patch.resolution = 1 + 2*unsigned(std::ceil(6*patch.extent/width));
        // A linear chord through inverse-window samples overshoots the
        // convex inverse between vertices. Bound its interpolation error
        // by h^2 max(g'')/8 on both adjacent intervals, per axis.
        auto correction = [&](double u) {
            const double step = 2./(patch.resolution-1);
            const double b = std::abs(u)+step;
            if (b>=1.) return 0.;
            const double a = std::max(0.,std::abs(u)-step);
            const double relative = .5*step*step*(1+5*b*b)*std::pow(1-a*a,2)/std::pow(1-b*b,4);
            return 1./((1+relative)*std::pow(1-u*u,2));
        };
        patch.heights.clear();
        for (unsigned j=0; j<patch.resolution; ++j)
            for (unsigned i=0; i<patch.resolution; ++i) {
                const double u=2.*i/(patch.resolution-1)-1, v=2.*j/(patch.resolution-1)-1;
                const auto d = glm::normalize(n*radius + (x*u+y*v)*patch.extent);
                const double weight = Weight(d)*correction(u)*correction(v);
                double delta = elevation;
                if (smooth && weight > 0) {
                    // A fixed ring in the local tangent plane samples the immutable
                    // provider across face edges, independent of raster traversal.
                    const auto a = glm::normalize(glm::cross(d,x));
                    const auto b = glm::cross(d,a);
                    double sum = 0;
                    for (int k=0; k<8; ++k) {
                        const double angle = k * glm::pi<double>() / 4;
                        sum += smooth->HeightAt(glm::normalize(d*radius +
                            (a*std::cos(angle)+b*std::sin(angle))*(width*.5)));
                    }
                    delta = .5*(sum/8 - smooth->HeightAt(d));
                }
                patch.heights.push_back(delta*weight);
            }
        return true;
    }
};

inline bool Paint(std::map<SceneObjectId, TerrainV2::Source> &sources, const Stroke &stroke,
                  int layer, std::string &error) {
    std::map<PlanetTileKey, SceneObjectId> tiles;
    for (const auto &[id,s] : sources) tiles.emplace(s.chart->tile,id);
    auto refuse = [&] {
        error = "Keep the brush inside connected planet terrain with matching resolution and material layers.";
        return false;
    };
    if (tiles.empty()) return refuse();
    const auto start = std::find_if(tiles.begin(), tiles.end(), [&](const auto &entry) {
        return entry.first == PlanetSurface::Locate(stroke.path.front(),entry.first.level);
    });
    if (start==tiles.end()) return refuse();
    const auto first = start->first;
    std::map<std::pair<uint64_t,uint64_t>,glm::vec4> edges;
    const auto &base = sources.at(tiles.at(first));
    const unsigned n = base.samplesX-1;

    std::vector<SceneObjectId> untouched;
    for (auto &[id,s] : sources) {
        bool touched = false;
        const auto key = s.chart->tile;
        const double count = double(1u<<key.level);
        const unsigned cells = s.samplesX-1;
        for (unsigned z=0; z<=cells; ++z)
            for (unsigned x=0; x<=cells; ++x) {
                const auto d = PlanetSurface::Direction(key.face,2*(key.x+double(x)/cells)/count-1,
                                                        2*(key.y+1-double(z)/cells)/count-1);
                const float strength = float(stroke.Weight(glm::normalize(d)));
                if (strength <= 0) continue;
                if (key.level != first.level || key.face != first.face || cells!=n ||
                    s.materialDetail != base.materialDetail || s.layerTextures!=base.layerTextures || s.layerColours!=base.layerColours ||
                    s.layerSurfaces!=base.layerSurfaces) return refuse();
                // Every painted edge and corner must have all its owners.
                for (int dz = z==cells ? -1 : 0; dz <= (z==0 ? 1 : 0); ++dz)
                    for (int dx = x==0 ? -1 : 0; dx <= (x==cells ? 1 : 0); ++dx)
                        if (!tiles.count({key.face,key.level,key.x+dx,key.y+dz})) return refuse();
                glm::vec4 target(0);
                target[layer] = 1;
                auto &w = s.weights[size_t(z)*s.samplesX+x];
                if (!x || !z || x==cells || z==cells) {
                    const auto sample = std::make_pair(uint64_t(key.x)*cells+x,uint64_t(key.y)*cells+cells-z);
                    auto [it,inserted] = edges.emplace(sample,w);
                    if (!inserted && it->second!=w) {
                        error = "Existing paint differs across this seam. Match the edge weights first.";
                        return false;
                    }
                }
                const auto next = glm::mix(w,target,strength);
                touched |= next != w;
                w = next;
            }
        if (!touched) untouched.push_back(id);
    }
    for (auto id : untouched) sources.erase(id);
    if (sources.empty()) {
        error = "No layer weights changed. Try a wider brush or another layer.";
        return false;
    }
    return true;
}

// A planet has one global palette. Validate the external rim before
// transitioning from local-only paint. Native interior detail stays local.
inline bool PaintGlobe(std::map<SceneObjectId, TerrainV2::Source> &sources, PlanetSettings &settings,
                       const PlanetPaintStroke &stroke, std::string &error,
                       const std::string *texture = nullptr, bool paged = false) {
    std::map<PlanetTileKey, SceneObjectId> tiles;
    for (const auto &[id,s] : sources) tiles.emplace(s.chart->tile,id);
    std::map<std::tuple<unsigned,unsigned,uint64_t,uint64_t>,glm::vec4> rims;
    if (!PlanetGeography::Painted(settings)) {
        if(!sources.empty())settings.palette=sources.begin()->second.layerColours;
        else if(paged)settings.palette[0]={.24f,.43f,.31f};
    }
    PlanetSettings result=settings;
    if(paged) {
        // A newly adopted native palette can contain texture IDs. They
        // become valid on the planet only once a paint layer exists.
        if(!PlanetGeography::Painted(settings))result.paintTextures={};
        if(!PlanetGeography::Edit(result,stroke,PlanetGeography::Brush::Paint,0,error))return false;
        result.paintTextures=settings.paintTextures;
    }
    std::vector<SceneObjectId> untouched;
    for (auto &[id,s] : sources) {
        if (s.layerTextures != settings.paintTextures || s.layerColours != settings.palette ||
            s.materialDetail != TerrainV2::MaterialDetail{}) {
            error = "Globe paint needs one matching layer palette and default detail across attached terrain.";
            return false;
        }
        const auto key = s.chart->tile;
        const unsigned n = s.samplesX-1;
        const double count = double(1u<<key.level);
        bool changed = texture && s.layerTextures[stroke.layer] != *texture;
        if (changed) s.layerTextures[stroke.layer] = *texture;
        for (unsigned z=0;z<=n;++z)
            for (unsigned x=0;x<=n;++x) {
                const auto d = PlanetSurface::Direction(key.face,2*(key.x+double(x)/n)/count-1,
                                                        2*(key.y+1-double(z)/n)/count-1);
                auto &w = s.weights[size_t(z)*s.samplesX+x];
                if (!x || !z || x==n || z==n) {
                    auto point=std::make_tuple(key.face,key.level,uint64_t(key.x)*n+x,uint64_t(key.y)*n+n-z);
                    auto [it,inserted]=rims.emplace(point,w);
                    if (!inserted && it->second!=w) {
                        error = "Attached terrain has inconsistent edge paint. Match the shared weights first.";
                        return false;
                    }
                }
                const bool exposed=(!x && !tiles.count({key.face,key.level,key.x-1,key.y})) ||
                    (x==n && !tiles.count({key.face,key.level,key.x+1,key.y})) ||
                    (!z && !tiles.count({key.face,key.level,key.x,key.y+1})) ||
                    (z==n && !tiles.count({key.face,key.level,key.x,key.y-1}));
                if(exposed) {
                    if (glm::length(w-PlanetPaintWeights(settings,d))>1e-5f) {
                        error = "Outer terrain paint differs from the globe. Restore the edge before painting.";
                        return false;
                    }
                }
                // The geographic page owns the outer edge. Preserve any
                // independently painted detail in the native interior.
                const auto next = paged && exposed ?
                    PlanetPaintWeights(result,d) : BlendPlanetPaint(w,stroke,settings.radius,d);
                changed |= next != w;
                w = next;
            }
        if (!changed) untouched.push_back(id);
    }
    for (auto id : untouched) sources.erase(id);
    if(paged)settings=std::move(result);
    else settings.paint.push_back(stroke);
    if (texture) settings.paintTextures[stroke.layer]=*texture;
    return ValidatePlanetSettings(settings,error);
}

inline std::string BedKey(SceneObjectId id, const PlanetSettings& settings) {
    return "globe-"+std::to_string(id)+"-"+TerrainV2::PlanetGeometryFingerprint(settings);
}
inline bool HasPatchBed(EditorContext& ctx, const SceneObject& owner) {
    auto folder=std::filesystem::path(ctx.project.RootDir())/"Authoring"/"Lakes";
    for(const auto& tile:ctx.document.GetScene().Objects())
        if(tile.landscape && tile.landscape->planet==owner.id &&
           std::filesystem::exists(folder/(tile.landscape->asset+".lake")))return true;
    return false;
}

inline bool HasBed(EditorContext& ctx, const SceneObject& owner) {
    auto folder=std::filesystem::path(ctx.project.RootDir())/"Authoring"/"Lakes";
    return std::filesystem::exists(folder/(BedKey(owner.id,*owner.planet)+".lake")) || HasPatchBed(ctx,owner);
}

inline bool Rebind(EditorContext &ctx, const SceneObject &parent, const PlanetSurface &before,
                   const PlanetSettings &settings, std::map<SceneObjectId,TerrainV2::Source> &updated,
                   std::string &error, bool globe, bool paint, bool requireProvider) {
        const auto *owner=&parent;
        const auto id=owner->id;
        const auto &scene=ctx.document.GetScene();
        const PlanetSurface after(settings);

        size_t cells = 0, chunks = 0;
        for (const auto &o : scene.Objects()) {
            if (!o.landscape || o.landscape->planet != id) continue;
            const auto *asset = ctx.assets.Find(o.landscape->asset);
            TerrainV2::AssetPages pages;
            if (!o.body || !o.render || !asset || asset->missing || !pages.Open(asset->path, error)) {
                error = "Restore the missing planet terrain or collider on " + o.name + " first.";
                return false;
            }
            const auto &m = pages.Index().metadata;
            if (!m.chart || !TerrainV2::ValidatePlanetBinding(o, m, owner, scene.Settings().worldOrigin, error))
                return false;
            if(!paint && !requireProvider &&
               m.chart->surfaceFingerprint==TerrainV2::PlanetGeometryFingerprint(settings,m.chart->tile))
                continue;
            cells += size_t(m.samplesX - 1) * (m.samplesZ - 1);
            chunks += m.ChunksX() * m.ChunksZ();
            if (cells > 524288 || chunks > 1024 || !m.edits.empty()) {
                error = "Planet stamps support up to 524288 attached cells and 1024 chunks without volume edits.";
                return false;
            }
            auto &s = updated[o.id];
            if (!pages.ReadAll(s, error) || !TerrainV2::Validate(s, error)) return false;
            if (globe && o.render->color != glm::vec3(1)) {
                error = "Globe paint requires white terrain object tint.";
                return false;
            }
            if (paint) continue;
            const auto key = s.chart->tile;
            TerrainV2::Source oldGrid, newGrid;
            TerrainV2::PlanetChart oldChart, newChart;
            const unsigned n = s.samplesX - 1;
            if (!TerrainV2::CreatePlanetChart(before, key, n, oldGrid, oldChart, error) ||
                !TerrainV2::CreatePlanetChart(after, key, n, newGrid, newChart, error)) return false;
            if (requireProvider && s.heights!=oldGrid.heights) {
                error = "Local sculpt offsets need a separate grade. Use provider-only patches.";
                return false;
            }
            // Keep local sculpt residuals, paint and the original chart frame.
            // Provider samples at a shared rim have zero residual by contract.
            for (size_t i = 0; i < s.heights.size(); ++i)
                s.heights[i] = newGrid.heights[i] + (s.heights[i] - oldGrid.heights[i]);
            s.chart->rim = newChart.rim;
            s.chart->surfaceFingerprint = newChart.surfaceFingerprint;
            if (!TerrainV2::Validate(s, error)) return false;
        }
        return true;
}

inline bool Apply(EditorContext &ctx, SceneObjectId id, glm::dvec3 direction, double width,
                  double elevation, std::string &error,
                  const std::vector<glm::dvec3> &path = {}, int layer = -1, bool globe = false, const std::string *texture = nullptr, bool smooth = false, bool flatten = false, bool preview = false) {
    auto &doc = ctx.document;
    const auto &scene = doc.GetScene();
    const auto *owner = scene.Find(id);
    if (!owner || !owner->planet || doc.EditInProgress() || ctx.phase != EditorPanelPhase::Edit ||
        owner->prefabRoot || owner->parent || !ctx.project.IsLoaded()) {
        error = "Select a scene planet in Edit and finish the current edit first.";
        return false;
    }
    if(HasBed(ctx,*owner)){
        error="This planet has a Water Brush bed. Undo the bed before changing the provider.";
        return false;
    }
    auto settings = *owner->planet;
    if (!(width >= 2 * settings.collisionSpacing && width < settings.radius &&
          std::isfinite(elevation) && elevation != 0 && glm::length(direction) > 0)) {
        error = "Use a nonzero rise or drop and a half width of at least two collision spacings, below the radius.";
        return false;
    }
    if (((smooth || flatten) && (path.empty() || layer!=-1 || globe || (smooth && flatten))) || path.size()>128 || layer < -1 || layer>3 || (layer>=0 && path.empty())) {
        error = "Invalid planet brush or stroke too long. Try a shorter stroke.";
        return false;
    }
    for (auto d : path)
        if (!(std::abs(glm::length(d)-1)<1e-6 && glm::dot(d,path.front())>.5)) {
            error = "Keep the stroke within the local hemisphere.";
            return false;
        }
    try {
        const PlanetSurface before(settings);
        const Stroke stroke{path,settings.radius,width};
        PlanetHeightPatch patch;
        patch.direction = glm::normalize(direction);
        patch.extent = width;
        patch.heights.assign(4, elevation);
        // Preserve the procedural broad and sub-sample brush on older
        // planets. Local footprints live in immutable ground pages.
        const bool paged=settings.geography || flatten ||
                         (width>=.5 && width<=128 && settings.radius<=536870912.);
        if(layer<0 && paged) {
            using Brush=PlanetGeography::Brush;
            auto route=path;
            if(route.empty())route.push_back(patch.direction);
            if(!PlanetGeography::Edit(settings,{0,width,route},
                flatten?Brush::Flatten:smooth?Brush::Smooth:Brush::Height,elevation,error))return false;
        } else if (layer < 0) {
            if ((smooth || path.size()>1) && !stroke.Raster(patch,elevation,smooth ? &before : nullptr)) {
                error = "Stroke spans too far. Use a shorter stroke or wider brush.";
                return false;
            }
            settings.patches.push_back(patch);
        }
        if (!ValidatePlanetSettings(settings, error)) return false;
        std::map<SceneObjectId, TerrainV2::Source> updated;
        if (!Rebind(ctx,*owner,before,settings,updated,error,globe,layer>=0,false)) return false;
        if (globe) {
            if (!PlanetGeography::Painted(settings) && !updated.empty())
                settings.paintTextures = updated.begin()->second.layerTextures;
            auto validTexture = [&](const std::string &id) {
                if (id.empty()) return true;
                const auto *asset = ctx.assets.Find(id);
                return asset && !asset->missing && asset->type==AssetType::Texture;
            };
            auto requested = settings.paintTextures;
            if (texture && layer>=0) requested[layer]=*texture;
            if (!std::all_of(requested.begin(),requested.end(),validTexture)) {
                error = "Restore missing globe textures or select a valid texture asset.";
                return false;
            }
            if (layer<0 || !PaintGlobe(updated,settings,{unsigned(layer),width,path},error,texture,paged)) return false;
        } else if (layer>=0 && !Paint(updated,stroke,layer,error)) return false;
        if(preview)return true;
        Scene candidate = scene;
        candidate.Find(id)->planet = settings;
        for (const auto &[tile, source] : updated) {
            TerrainRevision::Products products;
            if (!TerrainRevision::Cook(source, ctx, products, "planet-", error)) return false;
            TerrainRevision::Install(candidate.Find(tile), products);
        }
        if (!TerrainV2::ValidatePlanetTerrains(candidate, &ctx.assets, error)) return false;
        doc.BeginEdit();
        doc.GetScene() = std::move(candidate);
        doc.CommitEdit();
        error = doc.ValidationError();
        return error.empty();
    } catch (const std::exception &e) {
        if (doc.EditInProgress()) doc.CancelEdit();
        error = e.what();
        return false;
    }
}

// Intersect the selected reference sphere in double precision. Other planets
// and objects never acquire ownership just because they lie on the same ray.
inline bool Pick(const PlanetSettings &p, glm::dvec3 eye, glm::dvec3 ray, glm::dvec3 &direction) {
    const auto offset = eye - p.center;
    ray = glm::normalize(ray);
    const double along = -glm::dot(offset, ray);
    const auto closest = offset + along * ray;
    const auto h2 = p.radius * p.radius - glm::dot(closest, closest);
    if (!(along > 0 && h2 > 0)) return false;
    direction = glm::inverse(glm::normalize(p.rotation)) *
                glm::normalize(closest - ray * std::sqrt(h2));
    return true;
}
} // namespace PlanetStamp
