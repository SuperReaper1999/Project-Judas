#include "WheelContact.h"
#include "PerformanceProfiler.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace JudasVehicles {
namespace {
// Equal-height witnesses on the same ground body form one resultant. Keep
// distinct contact stations separate so a rim/pad tie favours the roller.
struct SupportPatch {
    PhysicsCastHit best;
    glm::dvec3 points{0}, normals{0};
    unsigned count = 0;

    void Add(const PhysicsCastHit& hit) {
        if (!hit.hit) return;
        const bool tied = std::abs(hit.distance - best.distance) <= 1e-5f;
        if (!best.hit || hit.distance < best.distance - 1e-5f || (tied && hit.body.id < best.body.id)) {
            best = hit;
            points = glm::dvec3(hit.point);
            normals = glm::dvec3(hit.normal);
            count = 1;
        } else if (tied && hit.body.id == best.body.id) {
            points += glm::dvec3(hit.point);
            normals += glm::dvec3(hit.normal);
            ++count;
        }
    }

    PhysicsCastHit Result() const {
        auto result = best;
        if (count) {
            result.point = glm::vec3(points / double(count));
            result.normal = glm::vec3(glm::normalize(normals));
        }
        return result;
    }
};
}
PhysicsCastHit FindSupport(PhysicsWorld& world, BodyHandle chassis, const WheelSettings& settings,
                          glm::vec3 anchor, glm::vec3 down, glm::vec3 axle,
                          std::vector<BodyHandle>& candidates,WheelContactCache* cache,bool sleeping, bool* beltContact) {
    if (beltContact) *beltContact = false;
    PhysicsQueryFilter filter;
    filter.includeLayers = settings.collisionMask;
    filter.requiredTags = settings.requiredTags;
    filter.excludedTags = settings.excludedTags;
    filter.ignoredBodies.push_back(chassis);
    filter.normalAxis = -down;
    filter.minimumNormalDot = 1e-4f;

    const auto endpoint = anchor + down * settings.maxLength;
    const glm::vec3 extent(settings.radius + settings.width * .5f);
    const auto forward = glm::normalize(glm::cross(axle, -down));
    const auto span = forward * settings.beltSampleOffset;
    world.QueryBodiesInAabbInto(glm::min(anchor, endpoint) - extent + glm::min(span, glm::vec3(0)),
                               glm::max(anchor, endpoint) + extent + glm::max(span, glm::vec3(0)), candidates, filter);
    for (const auto body : candidates) {
        unsigned layer = 0;
        CategoryMask mask = 0;
        if (world.GetCollisionFilter(body, layer, mask) &&
            !(mask & (CategoryMask(1) << settings.collisionLayer)))
            filter.ignoredBodies.push_back(body);
    }

    bool cacheable=cache&&sleeping&&settings.beltSampleOffset==0;
    if(cacheable) {
        cache->scratch.clear();
        for(const auto body:candidates) {
            if(std::any_of(filter.ignoredBodies.begin(),filter.ignoredBodies.end(),
                           [&](auto ignored){return ignored.id==body.id;}))continue;
            // A moving or potentially moving candidate invalidates reuse.
            // A broadphase membership check detects new nearby obstructions;
            // identity/pose/immutable geometry detect edits without a timer.
            if(world.IsDynamicBody(body)||world.IsKinematicBody(body)){cacheable=false;break;}
            Shape shape;BodyTransform pose;
            if(!world.GetBodyShape(body,shape,pose,false)||shape.type==ShapeType::CompoundBoxes){cacheable=false;break;}
            cache->scratch.push_back({body,pose,shape.type,shape.halfExtents,shape.radius,
                                      shape.halfHeight,shape.asset,shape.terrain});
        }
        std::sort(cache->scratch.begin(),cache->scratch.end(),[](const auto& a,const auto& b){return a.body.id<b.body.id;});
        bool same=cacheable&&cache->valid&&cache->chassis.id==chassis.id&&cache->chassis.world==chassis.world&&
            cache->anchor==anchor&&cache->down==down&&cache->axle==axle&&cache->radius==settings.radius&&
            cache->width==settings.width&&cache->travel==settings.maxLength&&cache->colliders.size()==cache->scratch.size();
        for(size_t i=0;same&&i<cache->scratch.size();++i) {
            const auto& a=cache->colliders[i];const auto& b=cache->scratch[i];
            same=a.body.id==b.body.id&&a.body.world==b.body.world&&a.pose.position==b.pose.position&&
                a.pose.rotation==b.pose.rotation&&a.type==b.type&&a.half==b.half&&a.radius==b.radius&&
                a.halfHeight==b.halfHeight&&a.asset==b.asset&&a.terrain==b.terrain;
        }
        if(same){JUDAS_PROFILE_COUNTER("Vehicle cached support",1,ProfileCounterMode::Sum);return cache->hit;}
    }
    if(cache) {
        cache->valid=false;
        if(!cacheable){cache->colliders.clear();cache->scratch.clear();}
    }

    // Three tracks across the width, each with five rounded tread samples.
    // Their union is deliberately an approximation, not claimed cylinder CCD.
    // Rounded probes avoid the zero-width rays that miss small raised edges.
    const float probeRadius = std::min(settings.radius * .2f, settings.width * .5f);
    const float track = settings.width * .5f - probeRadius;
    constexpr std::array<float, 5> angles{{-1.047197551f, -.523598776f, 0,
                                          .523598776f, 1.047197551f}};
    SupportPatch rim;
    std::array<glm::vec3, 15> origins;
    std::array<PhysicsCastHit, 15> hits;
    std::size_t ordinal = 0;
    for (const float lateral : {-track, 0.f, track}) {
        for (const float angle : angles) {
            const auto offset = axle * lateral + (settings.radius - probeRadius) *
                (down * std::cos(angle) + forward * std::sin(angle));
            origins[ordinal++] = anchor + offset;
        }
    }
    world.SphereCastBatch(origins.data(), origins.size(), probeRadius, down, settings.maxLength,
                          filter, hits.data());
    for (auto hit : hits) {
        if(hit.hit) {
            // Probes discover finite surface patches; the circular tread's
            // contact with each patch plane is analytic. Leaving the probe
            // witness on a sampled rim lobe produces a false axle torque
            // even on a flat road when the chassis pitches slightly.
            const auto radial=hit.normal-axle*glm::dot(hit.normal,axle);
            const float radialLength=glm::length(radial);
            if(radialLength<1e-5f)continue;
            const float lateralPoint=std::clamp(glm::dot(hit.point-(anchor+down*hit.distance),axle),
                                                 -settings.width*.5f,settings.width*.5f);
            const auto contactOffset=axle*lateralPoint-settings.radius*radial/radialLength;
            const float travel=glm::dot(hit.normal,hit.point-anchor-contactOffset)/glm::dot(hit.normal,down);
            if(travel>settings.maxLength || std::abs(travel-hit.distance)>probeRadius)continue;
            // The tangent plane ends at a finite box edge. If its analytic
            // contact lies outside, solve the circular tread against the
            // closest edge. A probe lobe by itself would add false axle torque.
            const auto point = anchor + down * std::max(0.f, travel) + contactOffset;
            if (hit.shape == ShapeType::Box && !world.IsDynamicBody(hit.body)) {
                Shape shape;
                BodyTransform pose;
                if (world.GetBodyShape(hit.body, shape, pose, false) && shape.type == ShapeType::Box) {
                    const auto local = glm::conjugate(pose.rotation) * (point - pose.position);
                    if (glm::any(glm::greaterThan(glm::abs(local), shape.halfExtents + glm::vec3(1e-4f)))) {
                        const auto edge = pose.position + pose.rotation *
                            glm::clamp(local, -shape.halfExtents, shape.halfExtents);
                        const float x = glm::dot(edge - anchor, forward);
                        const float height2 = settings.radius * settings.radius - x * x;
                        if (height2 <= 0) continue;
                        const float height = std::sqrt(height2);
                        const float edgeTravel = glm::dot(edge - anchor, down) - height;
                        if (edgeTravel > settings.maxLength) continue;
                        hit.point = edge;
                        hit.normal = -(forward * x + down * height) / settings.radius;
                        hit.initialOverlap = edgeTravel < 0;
                        hit.distance = std::max(0.f, edgeTravel);
                        rim.Add(hit);
                        continue;
                    }
                }
            }
            hit.initialOverlap=travel<0;
            hit.distance=std::max(0.f,travel);
            hit.point=point;
        }
        rim.Add(hit);
    }
    JUDAS_PROFILE_COUNTER("Vehicle tread probes",15,ProfileCounterMode::Sum);
    auto best = rim.Result();
    if (settings.beltSampleOffset != 0) {
        // A transverse row of rounded witnesses underneath the belt span. Keep its actual
        // ground point; projecting it back onto the roller would invent a support lever.
        std::array<glm::vec3, 3> padOrigins;
        std::array<PhysicsCastHit, 3> padHits;
        const auto pad = anchor + span + down * (settings.radius - probeRadius);
        for (size_t i = 0; i < padOrigins.size(); ++i)
            padOrigins[i] = pad + axle * ((float(i) - 1) * track);
        world.SphereCastBatch(padOrigins.data(), padOrigins.size(), probeRadius, down,
                              settings.maxLength, filter, padHits.data());
        SupportPatch sampled;
        for (const auto& hit : padHits) sampled.Add(hit);
        const auto padBest = sampled.Result();
        // Give the roller priority on the same physical face. Tiny chassis pitches
        // on a flat deck should not shuttle the force arm between the two stations.
        const bool samePlane = best.hit && padBest.hit && best.body.id == padBest.body.id &&
            glm::dot(best.normal, padBest.normal) > .9999f &&
            std::abs(glm::dot(best.normal, padBest.point - best.point)) < 1e-4f;
        if (padBest.hit && !samePlane && (!best.hit || padBest.distance < best.distance - 1e-5f)) {
            best = padBest;
            if (beltContact) *beltContact = true;
        }
        JUDAS_PROFILE_COUNTER("Vehicle belt probes",3,ProfileCounterMode::Sum);
    }
    if(cacheable) {
        cache->valid=true;cache->chassis=chassis;cache->anchor=anchor;cache->down=down;cache->axle=axle;
        cache->radius=settings.radius;cache->width=settings.width;cache->travel=settings.maxLength;cache->hit=best;
        cache->colliders.swap(cache->scratch);
    }
    return best;
}
}
