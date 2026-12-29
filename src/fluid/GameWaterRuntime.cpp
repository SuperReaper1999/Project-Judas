#include "GameWaterCoupling.h"
#include "GameWaterBudget.h"
#include "GameWaterRuntimeInternal.h"
#include "Renderer.h"
#include "ResourceManager.h"
#include "RuntimeWorld.h"
#include "PlanetTiles.h"
#include "planet/PlanetGeography.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>

namespace JudasWater {
namespace {
bool RadialSource(const RuntimeWorld &world, const Scene &scene, const SceneObject &object,
                  glm::vec3 centre) {
    if (const auto &selection = object.gravitySelection) {
        if (selection->mode != GravitySelection::Mode::Field) return false;
        const auto *field = scene.Find(selection->source);
        return field && field->gravity && field->gravity->kind == SceneGravityKind::Radial;
    }
    GravityEquilibrium field;
    return world.Gravity().Equilibrium(centre, field) && field.kind == GravityEquilibrium::Kind::Radius;
}
bool Overlaps(const Grid &a, const Grid &b) {
    const auto &aa = a.Configuration(), &bb = b.Configuration();
    const auto ah = glm::vec3(aa.cells) * aa.cellSize * .5f,
               bh = glm::vec3(bb.cells) * bb.cellSize * .5f;
    const glm::mat3 ar = glm::mat3_cast(aa.rotation), br = glm::mat3_cast(bb.rotation);
    const auto delta = b.ToWorld(bh) - a.ToWorld(ah);
    auto separated = [&](glm::vec3 axis) {
        if (glm::length(axis) < 1e-6f)
            return false;
        axis = glm::normalize(axis);
        float ra = 0, rb = 0;
        for (int i = 0; i < 3; ++i) {
            ra += ah[i] * std::abs(glm::dot(axis, ar[i]));
            rb += bh[i] * std::abs(glm::dot(axis, br[i]));
        }
        return std::abs(glm::dot(axis, delta)) >= ra + rb - 1e-5f;
    };
    for (int i = 0; i < 3; ++i) {
        if (separated(ar[i]) || separated(br[i]))
            return false;
        for (int j = 0; j < 3; ++j)
            if (separated(glm::cross(ar[i], br[j])))
                return false;
    }
    return true;
}
} // namespace
WorldSystem::WorldSystem(RuntimeWorld &world) : world_(world) {}
WorldSystem::~WorldSystem() {
    if (auto *resources = world_.Resources())
        if (auto *renderer = resources->GetRenderer())
            for (auto &[_, region] : regions_)
                for(auto mesh:region->meshes)if(mesh.IsValid())renderer->DestroyMesh(mesh);
}
bool WorldSystem::Build(const Scene &scene, std::string &error) {
    std::map<std::uint64_t, std::unique_ptr<Region>> staged;
    DomainBudget budget;
    for (const auto &object : scene.Objects()) {
        if (!object.fluidVolume)
            continue;
        const auto &component = *object.fluidVolume;
        if (!(component.windResponse >= 0 && component.windResponse <= 1)) {
            error = "grid-water wind response must be in the range 0–1";
            return false;
        }
        if (!std::isfinite(component.fillHeight) || component.fillHeight < 0 ||
            component.fillHeight > component.spacing * component.countY) {
            error = "grid-water region needs a fill height inside its domain and no "
                    "particle emitter; use scripted volume sources";
            return false;
        }
        if ((object.body && object.body->motion != SceneBodyMotion::Static) ||
            object.characterMotor || object.ragdoll) {
            error = "grid-water domain must be stationary; put moving colliders "
                    "inside it, not on "
                    "its owner";
            return false;
        }
        const auto scale = object.transform.scale;
        if (scale.x <= 0 || std::abs(scale.x - scale.y) > 1e-5f ||
            std::abs(scale.x - scale.z) > 1e-5f) {
            error = "grid-water domain requires positive uniform scale; use cell "
                    "dimensions for "
                    "its shape";
            return false;
        }
        Settings settings;
        settings.cells = {component.countX, component.countY, component.countZ};
        settings.cellSize = component.spacing * scale.x;
        const SceneObject *parent = nullptr;
        const auto *feature = PlanetGeography::Find(scene, object.id, parent);
        const bool geographic = feature && feature->cell;
        if (!budget.Admit(std::int64_t(component.countX) * component.countY * component.countZ,
                          geographic, error))
            return false;
        settings.rotation = object.transform.rotation;
        settings.origin =
            object.transform.position -
            settings.rotation * glm::vec3(.5f * settings.cells.x * settings.cellSize, 0,
                                          .5f * settings.cells.z * settings.cellSize);
        settings.density = component.density;
        const auto centre = settings.origin + settings.rotation * (glm::vec3(settings.cells) *
                                                                   settings.cellSize * .5f);
        settings.gravity = world_.SampleEntityGravity(object.id, centre);
        // Initialize and save a chart-aligned reference for a closed radial
        // basin. At an offset from the pole even the centre has a lateral
        // component. RefreshGravity below samples the actual vector in every
        // cell and still rejects excessive curvature. External ports and
        // uniform fields keep their original alignment requirements.
        if (!component.ConnectedTank() && component.seaEdge < 0 &&
            RadialSource(world_, scene, object, centre)) {
            const auto rotation = glm::normalize(settings.rotation);
            settings.gravity = rotation * glm::vec3(0, -glm::length(settings.gravity), 0);
        }
        auto region = std::make_unique<Region>();
        region->owner = object.id;
        if (geographic) {
            if (!RadialSource(world_, scene, object, centre) || glm::length(settings.gravity) < 1.e-5f) {
                error = "Give the planet a radial gravity region that covers the physical pond.";
                return false;
            }
            region->planet = parent->id;
            region->suspendRequested = true;
        }
        region->authored = component;
        if (!region->grid.Initialize(settings, error) ||
            !region->RefreshGravity(world_, region->grid, error))
            return false;
        for (const auto &[other, existing] : staged)
            if (Overlaps(region->grid, existing->grid)) {
                error = "grid-water domains overlap (" + std::to_string(other) + ", " +
                        std::to_string(object.id) +
                        "); use one connected domain; independent grids do not "
                        "exchange water";
                return false;
            }
        std::vector<SolidBox> solids;
        std::vector<BodyHandle> moving;
        if (!region->PrepareGeometry(world_, region->grid, solids, moving, error))
            return false;
        region->statics.swap(region->pendingStatics);
        region->terrains.swap(region->pendingTerrains);
        region->grid.FillLocal([&](glm::vec3 local) {
            const auto q=(region->planet ? local : region->grid.ToLocal(region->grid.ToWorld(local)))/scale.x;
            if(q.y>=component.fillHeight)return false;
            const auto& loop=component.fillOutline;
            if(loop.empty())return true;
            bool inside=false;
            auto a=loop.back();
            for(auto b:loop){
                if((a.y>q.z)!=(b.y>q.z) && q.x<(b.x-a.x)*(q.z-a.y)/(b.y-a.y)+a.x)
                    inside=!inside;
                a=b;
            }
            return inside;
        });
        staged.emplace(object.id, std::move(region));
    }
    std::vector<Grid*> legacy;
    std::vector<Grid::Link> links;
    for(const auto& [_,region]:staged){
        const auto& tank=region->authored;
        if(!tank.ConnectedTank())continue;
        if(tank.seaEdge!=-1 || !tank.fillOutline.empty() || tank.finiteFaces<0 ||
           tank.finiteFaces>15 || (tank.finiteLink && tank.finiteFaces)){
            error="Choose a rectangular tank with either individual faces or a legacy pair.";
            return false;
        }
        if(tank.finiteLink)legacy.push_back(&region->grid);
        for(int bit=0;bit<4;++bit){
            if(!(tank.finiteFaces & (1<<bit)))continue;
            const int axis=bit<2?0:2;
            Grid* peer=nullptr;
            for(const auto& [id,other]:staged){
                if(region==other || !(other->authored.finiteFaces & (1<<(bit^1))))continue;
                if(!(bit%2?other->grid.MatchesFace(region->grid,axis):
                           region->grid.MatchesFace(other->grid,axis)))continue;
                if(peer){error="More than one neighbour on a water face.";return false;}
                peer=&other->grid;
            }
            if(!peer){
                const char* side[]={"+X","-X","+Z","-Z"};
                error="Tank "+std::to_string(region->owner)+" "+side[bit]+
                    " needs a matching opposite face. Check alignment, spacing, density and gravity.";
                return false;
            }
            if(bit%2==0)links.push_back({&region->grid,peer,axis});
        }
    }
    if(!legacy.empty()){
        if(legacy.size()!=2 || (!legacy[0]->MatchesPositiveX(*legacy[1]) &&
                               !legacy[1]->MatchesPositiveX(*legacy[0]))){
            error="Connect exactly two legacy tanks at matching local X faces.";
            return false;
        }
        if(!legacy[0]->MatchesPositiveX(*legacy[1]))std::swap(legacy[0],legacy[1]);
        links.push_back({legacy[0],legacy[1],0});
    }
    if (auto *resources = world_.Resources())
        if (auto *renderer = resources->GetRenderer())
            for (auto &[_, region] : regions_)
                for(auto mesh:region->meshes)if(mesh.IsValid())renderer->DestroyMesh(mesh);
    regions_ = std::move(staged);
    links_=std::move(links);
    error_.clear();
    error.clear();
    return true;
}
bool WorldSystem::Region::AwaitingInterest(RuntimeWorld &world) {
    if (!suspendRequested || wakeForMutation || authored.ConnectedTank() || seaLevel)
        return false;
    auto [lo, hi] = WorldBounds(grid);
    if (planet) {
        // Pre-wake before a swimmer reaches the water. Never suspend a
        // loaded body. Camera cuts and ring changes are not physical interest.
        const auto margin = glm::vec3(2.f * grid.Configuration().cellSize);
        lo -= margin;
        hi += margin;
    }
    const auto &physics = world.Physics();
    physics.QueryBodiesInAabbInto(lo, hi, activityBodies);
    return std::none_of(activityBodies.begin(), activityBodies.end(), [&](BodyHandle body) {
        return physics.IsDynamicBody(body) || physics.IsKinematicBody(body) ||
               physics.IsQueryOnlyBody(body);
    });
}

bool WorldSystem::Step(float seconds, std::string &error) {
    // Reserve before advancing even the first solver. A second focus may
    // require more than the combined active budget. Never advance a prefix.
    std::size_t cells = 0;
    for (auto &[id, owner] : regions_) {
        if (owner->paused || !world_.IsPublished(id) || !world_.RuntimeDefinition(id))
            continue;
        owner->restNextStep = owner->AwaitingInterest(world_);
        if (!owner->restNextStep) cells += owner->grid.Cells().size();
    }
    if (cells > DomainBudget::ActiveCells) {
        error = "Active water exceeds 262144 cells. Reduce concurrent regions or increase cell size.";
        return false;
    }
    std::vector<Grid*> ready;
    for (auto &[id, owner] : regions_) {
        auto &region = *owner;
        if (region.paused || !world_.IsPublished(id) || !world_.RuntimeDefinition(id))
            continue;
        region.suspended = region.restNextStep;
        if (region.suspended) {
            if (region.planet && !region.staging.Cells().empty()) region.staging = Grid{};
            region.runtimeMs = region.preparationMs = region.couplingMs = 0;
            continue;
        }
        region.wakeForMutation = false;
        // Reused staging arrays make failed updates transactional. Both buffer
        // owners retain capacity; this is not a fresh graph allocation per tick.
        const auto begin = std::chrono::steady_clock::now();
        auto elapsed = [](auto since) {
            return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() -
                                                             since)
                .count();
        };
        region.staging = region.grid;
        std::vector<SolidBox> solids;
        std::vector<BodyHandle> moving;
        if (!region.RefreshGravity(world_, region.staging, error) ||
            !region.PrepareGeometry(world_, region.staging, solids, moving, error)) {
            region.error = error;
            region.paused = true;
            error_ = "water region " + std::to_string(id) + ": " + error;
            return false;
        }
        region.preparationMs = elapsed(begin);
        if(region.authored.seaEdge>=0)
            region.staging.ExchangeSea(region.authored.seaEdge,
                region.seaLevel.value_or(region.authored.fillHeight) *
                    region.staging.Configuration().cellSize / region.authored.spacing, seconds);
        if (region.authored.windResponse > 0) {
            const auto up = region.staging.Configuration().rotation * glm::vec3(0,1,0);
            region.staging.ApplyWind(seconds, [&](glm::vec3 position, glm::vec3 current) -> glm::vec3 {
                auto air = world_.SampleWeather(world_.Settings().worldOrigin + glm::dvec3(position));
                if (!air.active || air.airDensity <= 0)
                    return {};
                const glm::dvec3 normal(up);
                air.wind -= normal * glm::dot(air.wind, normal);
                if (glm::length(air.wind) < 1e-5)
                    return {};
                // Use the same 12 m upwind test as rigid weather response.
                // Probe above the interface so surface-level banks don't
                // shadow the entire pool when the water is just below its rim.
                const auto incoming = glm::vec3(glm::normalize(air.wind));
                if (world_.Physics().Raycast(position + .35f*up, -incoming, 12.f).hit)
                    return {};
                WeatherResponseSettings response;
                response.dragCoefficient = .08; // effective game-scale surface drag
                response.maxAcceleration = 200; // N/m² cap at unit area and reference mass
                const auto drift = current - up * glm::dot(current, up);
                return glm::vec3(WeatherDragForce(air, glm::dvec3(drift), 1., response,
                                                  region.authored.windResponse));
            });
        }
        auto *jobs = world_.Resources() ? world_.Resources()->Jobs() : nullptr;
        if (!region.staging.Step(seconds, error, jobs)) {
            region.error = error;
            region.paused = true;
            error_ = "water region " + std::to_string(id) + ": " + error;
            return false;
        }
        std::swap(region.grid, region.staging);
        region.statics.swap(region.pendingStatics);
        region.terrains.swap(region.pendingTerrains);
        ++region.revision;
        const auto coupling = std::chrono::steady_clock::now();
        for (auto body : moving)
            ApplyBodyLoad(region.grid, world_.Physics(), body, seconds);
        region.couplingMs = elapsed(coupling);
        region.runtimeMs = elapsed(begin);
        if(region.authored.ConnectedTank())ready.push_back(&region.grid);
    }
    if(!links_.empty()){
        auto active=[&](Grid* grid){return std::find(ready.begin(),ready.end(),grid)!=ready.end();};
        std::vector<Grid::Link> batch;
        for(auto link:links_)if(active(link.low) && active(link.high))batch.push_back(link);
        Grid::ExchangeNetwork(std::move(batch),seconds);
    }
    error.clear();
    return true;
}
void WorldSystem::ShiftOrigin(glm::dvec3 delta) {
    for (auto &[_, region] : regions_) {
        auto shift = delta;
        if (const auto *tiles = region->planet ? world_.Planet(region->planet) : nullptr) {
            const auto &s = tiles->surface.settings;
            if (auto *p = PlanetGeography::Find(s, region->owner)) {
                const auto &c = region->grid.Configuration();
                const auto pos = p->Position(s, world_.Settings().worldOrigin + delta);
                const glm::quat rot(glm::quat_cast(p->frame.Rotation(s)));
                const auto origin = pos - rot * glm::vec3(.5f * c.cells.x * c.cellSize, 0,
                                                            .5f * c.cells.z * c.cellSize);
                shift = glm::dvec3(c.origin) - glm::dvec3(origin);
            }
        }
        region->grid.ShiftOrigin(shift);
        region->staging = Grid{};
        region->gravitySignature.clear();
        region->statics.clear();
        region->pendingStatics.clear();
        region->terrains.clear();
        region->pendingTerrains.clear();
        ++region->revision;
    }
}
const Grid *WorldSystem::Find(std::uint64_t id) const {
    auto it = regions_.find(id);
    return it == regions_.end() ? nullptr : &it->second->grid;
}
std::vector<std::uint64_t> WorldSystem::Owners() const {
    std::vector<std::uint64_t> result;
    for (const auto &[id, _] : regions_)
        result.push_back(id);
    return result;
}
bool WorldSystem::Paused(std::uint64_t id) const {
    auto it = regions_.find(id);
    return it != regions_.end() && it->second->paused;
}
bool WorldSystem::SetPaused(std::uint64_t id, bool paused) {
    auto it = regions_.find(id);
    if (it == regions_.end())
        return false;
    it->second->paused = paused;
    if (!paused) {
        it->second->error.clear();
        it->second->gravitySignature.clear();
    }
    error_.clear();
    for (const auto &[owner, region] : regions_)
        if (!region->error.empty()) {
            error_ = "water region " + std::to_string(owner) + ": " + region->error;
            break;
        }
    return true;
}
bool WorldSystem::SetSimulationSuspended(std::uint64_t id, bool suspended) {
    auto it = regions_.find(id);
    if (it == regions_.end())
        return false;
    it->second->suspendRequested = suspended;
    return true;
}
bool WorldSystem::SimulationSuspended(std::uint64_t id) const {
    auto it = regions_.find(id);
    return it != regions_.end() && it->second->suspended;
}
bool WorldSystem::SeaLevel(std::uint64_t id, float &level, bool &controlled, float &maximum) const {
    auto it = regions_.find(id);
    if (it == regions_.end() || it->second->authored.seaEdge < 0 ||
        it->second->authored.seaEdge > 3)
        return false;
    const auto &region = *it->second;
    level = region.seaLevel.value_or(region.authored.fillHeight);
    controlled = region.seaLevel.has_value();
    maximum = region.authored.spacing * region.authored.countY;
    return true;
}
bool WorldSystem::SetSeaLevel(std::uint64_t id, std::optional<float> level) {
    auto it = regions_.find(id);
    if (it == regions_.end() || it->second->authored.seaEdge < 0 ||
        it->second->authored.seaEdge > 3)
        return false;
    auto &region = *it->second;
    const float maximum = region.authored.spacing * region.authored.countY;
    if (level && (!std::isfinite(*level) || *level < 0 || *level > maximum))
        return false;
    if (region.seaLevel != level) {
        region.seaLevel = level;
        region.wakeForMutation = true;
    }
    return true;
}
bool WorldSystem::AddImpulse(std::uint64_t id, glm::vec3 point, glm::vec3 impulse, float radius) {
    auto it = regions_.find(id);
    if (it == regions_.end() || !std::isfinite(glm::dot(point, point)) ||
        !std::isfinite(glm::dot(impulse, impulse)) || !std::isfinite(radius) || radius < 0)
        return false;
    it->second->grid.AddImpulse(point, impulse, radius);
    it->second->wakeForMutation = true;
    return true;
}
WorldSystem::RuntimeStats WorldSystem::Stats(std::uint64_t id) const {
    const auto it = regions_.find(id);
    if (it == regions_.end())
        return {};
    const auto &r = *it->second;
    return {r.runtimeMs,     r.preparationMs,
            r.couplingMs,    r.grid.Stats().bytes + r.staging.Stats().bytes,
            r.geometryBakes, r.error};
}
double WorldSystem::ChangeWater(std::uint64_t id, glm::vec3 point, float radius,
                                double cubicMetres) {
    auto it = regions_.find(id);
    if (it == regions_.end())
        return 0;
    auto &region = *it->second;
    auto *jobs = world_.Resources() ? world_.Resources()->Jobs() : nullptr;
    const double result = region.grid.ChangeWater(point, radius, cubicMetres, jobs);
    if (result != 0) {
        ++region.revision;
        region.wakeForMutation = true;
    }
    return result;
}
} // namespace JudasWater

bool RuntimeWorld::BuildGridWater(const Scene &scene, std::string &error) {
    m_gridWater.reset();
    if (!m_advancedFluids)
        return true;
    if (!std::any_of(scene.Objects().begin(), scene.Objects().end(), [](const auto &object) {
            return object.fluidVolume;
        }))
        return true;
    auto candidate = std::make_unique<JudasWater::WorldSystem>(*this);
    if (!candidate->Build(scene, error))
        return false;
    m_gridWater = std::move(candidate);
    return true;
}
void RuntimeWorld::UpdateGridWater(float dt) {
    if (!m_gridWater)
        return;
    std::string error;
    if (!m_gridWater->Step(dt, error))
        std::fprintf(stderr, "Grid water paused: %s\n", error.c_str());
}
