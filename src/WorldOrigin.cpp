#include "RuntimeWorld.h"
#include "planet/PlanetResidency.h"
#include "SceneSession.h"
#include "planet/PlanetGeography.h"
#include "PlanetTiles.h"
#include "WorldStreaming.h"
#include "ResourceManager.h"
#include "UniformGravity.h"
#include "RadicalGravity.h"
#include "SphericalVolume.h"
#include "OrientedGravityVolume.h"
#include "OriginTranslation.h"
#include "OriginLimits.h"
#include "fluid/GameWaterRuntime.h"
#include <cmath>
#include <set>
namespace {
bool finite(glm::dvec3 p) {
    return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
}
} // namespace
bool RuntimeWorld::CanChangeOrigin(glm::dvec3 origin, std::string &error) const {
    if (!finite(origin) ||
        glm::any(glm::greaterThan(glm::abs(origin), glm::dvec3(OriginLimits::MaximumComponent)))) {
        error = "origin outside finite absolute precision range";
        return false;
    }

    const auto delta = origin - m_settings.worldOrigin;
    if(!CanShiftParticleOrigin(delta,error))return false;
    if (!OriginLimits::ValidTranslation(delta)) {
        error =
            "origin translation outside finite native precision range; use intermediate chart anchors";
        return false;
    }
    if (m_settings.rectAreaLight) {
        auto shifted = *m_settings.rectAreaLight;
        shifted.centre = glm::vec3(glm::dvec3(shifted.centre) - delta);
        JudasRender::RectFrame frame;
        if (!JudasRender::PrepareRectAreaLight(shifted, frame)) {
            error = "rectangular light outside local chart after origin shift";
            return false;
        }
    }
    // Only registered immutable construction can sleep in place. Derive
    // membership again at commit. A body may have appeared since request.
    std::set<EntityId> construction, outside;
    std::set<unsigned> anchored;
    struct Bounds { glm::vec3 lo,hi; };
    std::vector<Bounds> switching;
    for(const auto &[_,planet]:m_planets) {
        const auto &s=planet->surface.settings;
        if(!s.geography)continue;
        for(const auto &[id,p]:s.geography->Features()) {
            if(!p->foundation && p->mesh.empty())continue;
            const auto *o=RuntimeDefinition(id);
            const auto h=RuntimeBody(id);
            if(!o || !PlanetResidency::StaticFeature(m_planets,*o) || !h.IsValid() ||
               m_physics.IsDynamicBody(h) || m_physics.IsKinematicBody(h)) {
                error="Missing fixed planetary construction owner";
                return false;
            }
            construction.insert(id);
            anchored.insert(h.id);
            const bool local=PlanetResidency::Inside(p->Position(s,origin));
            if(!local)outside.insert(id);
            if(m_physics.IsBodyEnabled(h)!=(local && o->body->enabled)) {
                Bounds b;
                if(!m_physics.GetBodyBroadphaseBounds(h,b.lo,b.hi)) {
                    error="Missing planetary construction bounds";
                    return false;
                }
                switching.push_back(b);
            }
        }
    }
    for (auto body : m_physics.AliveBodies()) {
        if(anchored.count(body.id))continue;
        if (glm::length(glm::dvec3(m_physics.GetTransform(body).position) - delta) > PlanetResidency::ChartRadius) {
            error = "live collision body must be retired before leaving the 8 km physics chart";
            return false;
        }
        if(!switching.empty() && m_physics.IsBodyEnabled(body) &&
           (m_physics.IsDynamicBody(body) || m_physics.IsKinematicBody(body) || m_physics.IsQueryOnlyBody(body))){
            // A deck can reach back inside the chart. Do not disable its
            // support, or publish it through a live actor at the chart edge.
            Bounds actor;
            if(!m_physics.GetBodyBroadphaseBounds(body,actor.lo,actor.hi)) {
                error="Missing live participant bounds";
                return false;
            }
            for(const auto &b:switching) {
                if(glm::all(glm::lessThanEqual(actor.lo,b.hi+1.f)) &&
                   glm::all(glm::greaterThanEqual(actor.hi,b.lo-1.f))) {
                    error="Clear moving bodies from the planetary construction before changing charts";
                    return false;
                }
            }
        }
    }
    // These are ownership restrictions, not a request to silently drop state.
    // Name the actual blocker so projects can retire it before retrying.
    for (const auto &[id, o] : m_scriptDefinitions) {
        if (!RuntimeDefinition(id))
            continue;
        if(o.joint && (outside.count(o.joint->bodyA) || outside.count(o.joint->bodyB))) {
            error="Release construction joint before leaving the local collision chart";
            return false;
        }
        if(construction.count(id))continue;
        if (o.body || o.characterMotor || o.render || o.light || o.renderCamera) {
            // Pure visual children are resolved in their local hierarchy.
            // A separate body or camera still needs its own admission.
            if(!o.body && !o.characterMotor && !o.light && !o.renderCamera && o.parent) {
                auto parent=o.parent;
                while(parent && !construction.count(parent)) {
                    const auto *ancestor=RuntimeDefinition(parent);
                    if(!ancestor || ancestor->body || ancestor->characterMotor)break;
                    parent=ancestor->parent;
                }
                if(construction.count(parent))continue;
            }
            auto p = glm::dvec3(o.transform.position);
            const auto body = RuntimeBody(id);
            if (body.IsValid())
                p = glm::dvec3(m_physics.GetTransform(body).position);
            if (glm::length(p - delta) > PlanetResidency::ChartRadius) {
                error =
                    "spatial entity must be streamed out before leaving the 8 km physics chart: " +
                    std::to_string(id);
                return false;
            }
            for (auto parent = o.parent; parent;) {
                auto *ancestor = RuntimeDefinition(parent);
                if (!ancestor)
                    break;
                if (glm::length(glm::dvec3(ancestor->transform.position) - delta) > PlanetResidency::ChartRadius) {
                    error = "active transform ancestor exceeds local precision chart";
                    return false;
                }
                parent = ancestor->parent;
            }
        }
    }
    for (const auto &[id, record] : m_deformables)
        for (auto point : record.simulation.positions)
            if (glm::length(point - delta) > PlanetResidency::ChartRadius) {
                error =
                    "deformable must remain inside the 8 km physics chart: " + std::to_string(id);
                return false;
            }
    if (m_sceneControl && m_assets)
        if (auto *stream = m_sceneControl->StreamingIfLoaded())
            if (!stream->CanChangeOrigin(error))
                return false;
    error.clear();
    return true;
}
bool RuntimeWorld::RequestOrigin(glm::dvec3 absolute, std::string &error) {
    // Integral power-of-two anchors avoid accumulating sub-ULP shifts. Subtraction
    // is still binary64; a large absolute anchor is never cast to float first.
    auto target = glm::round(absolute / 512.) * 512.;
    if (!CanChangeOrigin(target, error)) {
        m_originError = error;
        return false;
    }
    m_pendingOrigin = target;
    m_originError.clear();
    return true;
}
bool RuntimeWorld::CommitOrigin() {
    if (!m_pendingOrigin)
        return true;
    const auto target = *m_pendingOrigin;
    if (!CanChangeOrigin(target, m_originError))
        return false;
    const auto delta = target - m_settings.worldOrigin;
    if (delta == glm::dvec3(0)) {
        m_pendingOrigin.reset();
        return true;
    }
    const auto shift = [&](glm::vec3 &p) { p = glm::vec3(glm::dvec3(p) - delta); };
    // Prepare every allocation before mutating the active chart. The following
    // translation phase only updates existing storage and publishes owned lists.
    auto regions = m_gravityRegions;
    decltype(m_gravityFields) fields;
    decltype(m_gravityVolumes) volumes;
    GravityContextMap map;
    for (auto &region : regions) {
        shift(region.position);
        const auto &g = region.component;
        std::unique_ptr<GravityField> field;
        if (g.kind == SceneGravityKind::Radial)
            field = std::make_unique<RadicalGravity>(region.position, g.magnitude);
        else
            field =
                std::make_unique<UniformGravity>(region.rotation * glm::vec3(0, -g.magnitude, 0));
        std::unique_ptr<GravityVolume> volume;
        if (g.regionShape == SceneRegionShape::Sphere)
            volume = std::make_unique<SphericalVolume>(region.position, g.regionRadius);
        else
            volume = std::make_unique<OrientedGravityVolume>(region.position, region.rotation,
                                                             g.regionHalfExtents);
        map.AddRegion(*field, *volume);
        fields.push_back(std::move(field));
        volumes.push_back(std::move(volume));
    }
    // Reproject static construction from its double anchor. Subtracting a
    // delta from a prior float pose accumulates drift at distant sites and
    // produces a different bound pose on a cold load.
    std::map<EntityId,glm::vec3> anchors;
    std::vector<std::pair<BodyHandle,glm::vec3>> bodies;
    for(const auto &[_,planet]:m_planets) {
        const auto &s=planet->surface.settings;
        if(!s.geography)continue;
        for(const auto &[id,feature]:s.geography->Features()) {
            const auto p=feature->Position(s,target);
            anchors.emplace(id,p);
            if(const auto h=RuntimeBody(id);h.IsValid())bodies.emplace_back(h,p);
        }
    }
    if (m_runtimeTerrain)
        m_runtimeTerrain->AppendPlanetAnchors(target, anchors, bodies);
    auto shiftOwner=[&](EntityId id,glm::vec3 &position) {
        auto i=anchors.find(id);
        if(i==anchors.end())shift(position);
        else position=i->second;
    };
    m_physics.ShiftOrigin(delta,bodies);
    for(auto &[id,pos]:anchors) {
        const auto *o=RuntimeDefinition(id);
        if(!o || !PlanetResidency::StaticFeature(m_planets,*o))continue;
        m_physics.SetBodyEnabled(RuntimeBody(id),o->body->enabled && PlanetResidency::Inside(pos));
    }
    m_pendingOrigin.reset();
    if(m_gridWater)m_gridWater->ShiftOrigin(delta);
    if (m_atmosphere)
        shift(m_atmosphere->frame.originPosition);
    // Combustion owns thermal scalars and generation-safe body handles, not a
    // second copy of body positions. Those handles survive the physics shift.
    for (auto &[_, o] : m_scriptDefinitions) {
        if (!o.planet)
            shiftOwner(o.id,o.transform.position);
        TranslateOriginIntent(o, delta);
    }
    for (auto &o : m_hierarchy.Objects()) {
        if (!o.parent && !o.planet)
            shiftOwner(o.id,o.transform.position);
        TranslateOriginIntent(o, delta);
    }
    for (auto *collection : {&m_entities, &m_extraEntities})
        for (auto &e : *collection) {
            if (!e.definition.planet) {
                shiftOwner(e.id,e.definition.transform.position);
                shiftOwner(e.id,e.state.position);
            }
            TranslateOriginIntent(e.definition, delta);
        }
    for (auto &body : m_dynamicBodies)
        body.ShiftOrigin(delta);
    for (auto &[_, c] : m_characters) {
        c.motor.ShiftOrigin(delta);
        shift(c.previous.position);
    }
    for (auto &[_, wheel] : m_wheels)
        for (auto *state : {&wheel.state, &wheel.previous}) {
            shift(state->point);
            shift(state->center);
        }
    // Powertrain state is scalar rotational state: no translation or reset.
    m_navigation->ShiftOrigin(delta);
    for (auto &[_, a] : m_animationInstances) {
        for (auto *history : {&a.previousWorld, &a.recentWorld})
            for (auto &matrix : *history)
                TranslateOriginMatrix(matrix, delta);
        if (a.fullBodyIK) {
            auto &ik = *a.fullBodyIK;
            TranslateIKTargets(ik.settings.targets, delta);
            TranslateIKTargets(ik.mapping.settings.targets, delta);
            TranslateIKTargets(ik.sampledTargets, delta);
        }
    }
    for (auto &[_, r] : m_ragdolls) {
        shift(r.reference.position);
        shift(r.previousPresentation.position);
        shift(r.currentPresentation.position);
    }
    for (auto &[_, s] : m_physicalAnimations) {
        for (auto *history : {&s.previousReferenceWorld, &s.recentReferenceWorld})
            for (auto &matrix : *history)
                TranslateOriginMatrix(matrix, delta);
        if (s.pending && s.pending->placement)
            shift(s.pending->placement->position);
    }
    for (auto &[_, balance] : m_balances)
        balance.controller.ShiftOrigin(delta);
    for (auto &[_, record] : m_deformables) {
        record.simulation.ShiftOrigin(delta);
        for (auto &t : record.targets) {
            TranslateOriginMatrix(t.previous, delta);
            TranslateOriginMatrix(t.current, delta);
        }
        ++record.revision;
    }
    ShiftParticleOrigin(delta);
    ShiftHair(delta);
    for (auto &emitter : m_audioEmitters) {
        shift(emitter.transform.position);
        if(emitter.settings.doorway)shift(*emitter.settings.doorway);
        shift(emitter.lastPosition);
    }
    for (auto &zone : m_audioZones)
        shift(zone.transform.position);
    if (m_audioSystem) {
        for (const auto &emitter : m_audioEmitters) {
            AudioVoiceSnapshot voice;
            if (m_audioSystem->Snapshot(emitter.voice, voice)) {
                shift(voice.position);
                m_audioSystem->SetPosition(emitter.voice, voice.position);
            }
        }
        for (auto &entry : m_audioOneShots) {
            AudioVoiceSnapshot voice;
            if (m_audioSystem->Snapshot(entry.second, voice)) {
                shift(voice.position);
                m_audioSystem->SetPosition(entry.second, voice.position);
            }
        }
    }
    for (auto &b : m_staticBodies)
        shiftOwner(b.id,b.position);
    for (auto &r : m_staticRenderables)
        shiftOwner(r.id,r.position);
    for (auto &c : m_renderCameras) {
        shift(c.transform.position);
        if (c.hasClipPlane)
            shift(c.clipPoint);
    }
    if (m_audioListener) {
        shift(m_audioListener->transform.position);
        shift(m_lastListenerPosition);
    }
    if (view)
        shift(view->pose.position);
    if (m_players)
        for (auto &[_, player] : m_players->All())
            if (player.view)
                shift(player.view->position);
    for (auto &source : m_pointMassSources)
        shift(source.position);
    // Publish translated fields in exactly their previous precedence order.
    m_gravityMap = std::move(map);
    m_gravityFields = std::move(fields);
    m_gravityVolumes = std::move(volumes);
    m_gravityRegions = std::move(regions);
    if (m_sceneControl && m_assets)
        if (auto *stream = m_sceneControl->StreamingIfLoaded())
            stream->ShiftOrigin(delta);
    if (m_settings.diffuseProbe) {
        shift(m_settings.diffuseProbe->centre);
        if (!m_settings.diffuseProbe->Valid()) m_settings.diffuseProbe.reset();
        m_hierarchy.Settings().diffuseProbe = m_settings.diffuseProbe;
    }
    if (m_settings.rectAreaLight) {
        shift(m_settings.rectAreaLight->centre);
        m_hierarchy.Settings().rectAreaLight = m_settings.rectAreaLight;
    }
    m_settings.worldOrigin = target;
    m_hierarchy.Settings().worldOrigin = target;
    ++m_originRevision;
    m_originError.clear();
    if (m_scripts)
        m_scripts->ShiftOrigin(delta);
    return true;
}
