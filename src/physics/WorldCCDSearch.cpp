#include "WorldInternal.h"
#if defined(JUDAS_EXPERIMENTAL_CHALLENGER)
#include <cstdlib>
#endif // JUDAS_EXPERIMENTAL_CHALLENGER

using namespace JudasPhysicsDetail;

namespace {
ShapeType CCDPrimitiveType(const Shape& shape,const RigidBody& pose,int part) {
    if(shape.type!=ShapeType::CompoundBoxes)return shape.type;
    const auto type=shape.boxes[std::size_t(part)].type;
    // Reading a primitive descriptor needs neither a world pose nor an
    // owning Shape. Keep cooked/unusual children on the existing resolver.
    if(type==ShapeType::Box || type==ShapeType::Sphere)return type;
    return PrimitiveAt(shape,pose,part).shape.type;
}
}


auto PhysicsWorld::Impl::CCDQuery::RemainingImpactBound(unsigned slot, double start, double finish)
    -> const Aabb & {
#if defined(JUDAS_EXPERIMENTAL_CHALLENGER)
    const auto &body = bodies[slot];
    // Frozen box lanes can borrow the owner's already-published enclosure.
    // No trajectory publication occurs until the last lane joins. The owner
    // invalidates boundStart on every retime and shape change. A larger
    // interval remains a safe rejection bound for every covered suffix.
    static const bool borrowBounds = std::getenv("JUDAS_CHALLENGER_BORROW_BOUNDS") != nullptr;
    if ((borrowFrozenSweepBounds || borrowBounds) && !serialWorld && world.impactGeometryMemoActive &&
        slot < world.impactPoseSamples.size()) {
        const auto& owner = world.impactPoseSamples[slot];
        if (owner.boundGeneration == body.generation &&
            owner.boundStart <= start && owner.boundFinish >= finish &&
            rigid_motion_bounds::FiniteBound(owner.remainingBound))
            return owner.remainingBound;
    }
#endif // JUDAS_EXPERIMENTAL_CHALLENGER
    EnsureImpactPoseStorage();
    auto &sample = impactPoseSamples[slot];
#if defined(JUDAS_EXPERIMENTAL_CHALLENGER)
#else // JUDAS_EXPERIMENTAL_CHALLENGER
    const auto &body = bodies[slot];
#endif // JUDAS_EXPERIMENTAL_CHALLENGER
    // An unchanged anchored trajectory's earlier enclosure also contains
    // every later subinterval. Velocity changes invalidate this cache.
    // Reusing the superset is conservative; it never supplies contact truth.
    if (sample.boundStart <= start && sample.boundFinish >= finish &&
        sample.boundGeneration == body.generation)
        return sample.remainingBound;
    if (!body.HasMotion())
        sample.remainingBound = CurrentBound(bodies[slot]);
    else {
        // The remaining motion is one anchored segment. Each represented
        // center component stays between its sampled endpoints. An outward
        // enclosing sphere at both endpoints therefore bounds every shape
        // orientation, including a full turn with equal endpoint rotations.
        // Only centers are needed: do not evict the prepared start pose or
        // prepare an unused endpoint orientation for this sphere enclosure.
        const auto fromPose = GeometryPoseAt(slot, start), toPose = GeometryPoseAt(slot, finish);
        const auto from = fromPose.position, to = toPose.position;
        const auto sphere = Shape::Sphere(body.boundingRadius);
        const glm::quat identity(1, 0, 0, 0);
        sample.remainingBound =
            ShapeAabb(sphere, from, identity).Union(ShapeAabb(sphere, to, identity));
        const auto &segments = body.motion.Segments();
        auto segment =
            std::upper_bound(segments.begin(), segments.end(), start,
                             [](double time, const auto &value) { return time < value.begin; });
        std::optional<Aabb> temporalBound;
        {
            bool complete = true;
            unsigned leaves = 0;
            double covered = start;
            for (const auto &leaf : segments) {
                if (leaf.end <= start || leaf.begin >= finish)
                    continue;
                if (++leaves > 64) {
                    complete = false;
                    break;
                } // preparation budget; full CCD remains the fallback
                const double lo = std::max(start, leaf.begin), hi = std::min(finish, leaf.end);
                if (lo > covered) {
                    complete = false;
                    break;
                }
                auto first = body.rigidBody, last = body.rigidBody;
                const auto x = leaf.EvaluateGeometry(lo), y = leaf.EvaluateGeometry(hi);
                first.position = x.position;
                first.orientation = x.orientation;
                last.position = y.position;
                last.orientation = y.orientation;
                auto bound = rigid_motion_bounds::TryTranslationSweepBound(body.shape, leaf, first,
                                                                           last, lo, hi);
                if (!bound)
                    bound = rigid_motion_bounds::TryDynamicBoxSweepBound(body.shape, leaf, first,
                                                                         last, lo, hi);
                if (!bound) {
                    complete = false;
                    break;
                }
                temporalBound = temporalBound ? temporalBound->Union(*bound) : *bound;
                covered = hi;
            }
            if (!complete || covered < finish)
                temporalBound.reset();
        }
        if (temporalBound)
            sample.remainingBound = rigid_motion_bounds::IntersectConservativeBounds(
                sample.remainingBound, *temporalBound);
        else if (segment != segments.begin()) {
            --segment;
            auto tighter = rigid_motion_bounds::TryTranslationSweepBound(
                body.shape, *segment, fromPose, toPose, start, finish);
            if (!tighter)
                tighter = rigid_motion_bounds::TryDynamicBoxSweepBound(
                    body.shape, *segment, fromPose, toPose, start, finish);
            if (tighter)
                sample.remainingBound = rigid_motion_bounds::IntersectConservativeBounds(
                    sample.remainingBound, *tighter);
        }
    }
    sample.boundStart = start;
    sample.boundFinish = finish;
    sample.boundGeneration = body.generation;
    return sample.remainingBound;
}

auto PhysicsWorld::Impl::DriftGenerator(unsigned slot, double time) const -> glm::vec3 {
    const auto &body = bodies[slot];
    if (!body.HasMotion())
        return glm::vec3(0);
    const auto &segments = body.motion.Segments();
    auto it = std::upper_bound(segments.begin(), segments.end(), time,
                               [](double t, const auto &segment) { return t < segment.begin; });
    return it == segments.begin() ? body.rigidBody.angularVelocity : (--it)->driftAngularVelocity;
}

auto PhysicsWorld::Impl::CCDQuery::PlaneDrift(unsigned a, unsigned b, int pa, int pb, double time,
                                    const glm::dvec3 &n) -> double {
    struct Vertex {
        glm::dvec3 r, velocity;
        double curvature;
    };
    struct Support {
        std::array<Vertex, 128> vertices;
        int count = 0;
        double radius = 0;
    };
    auto support = [&](unsigned slot, int part) {
        Support result;
        const auto &body = bodies[slot];
        const auto &sample = ImpactPoseAt(slot, time);
        const auto &pose = sample.pose;
        const auto child = PrimitiveAt(body.shape, pose, part, &*sample.orientation);
        if (child.shape.type != ShapeType::Box && child.shape.type != ShapeType::Sphere &&
            child.shape.type != ShapeType::ConvexHull &&
            child.shape.type != ShapeType::TriangleMesh && child.shape.type != ShapeType::Planar)
            return result;
        const auto &rotation = sample.orientation->rotation;
        const glm::dvec3 omega(DriftGenerator(slot, time));
        const double w2 = glm::dot(omega, omega);
        const auto &segments = body.motion.Segments();
        auto segment = std::upper_bound(segments.begin(), segments.end(), time,
                                        [](double t, const auto &s) { return t < s.begin; });
        const RigidMotionSegment* leaf = segment == segments.begin() ? nullptr : &*--segment;
        const double elapsed = leaf ? time - leaf->begin : 0;
        const glm::dvec3 instantaneous = !leaf || leaf->prescribed || leaf->exactRotation
            ? omega : omega / (1 + .25 * w2 * elapsed * elapsed);
        auto vertex = [&](glm::dvec3 local) {
            const glm::dvec3 r = rotation * local;
            const glm::dvec3 perpendicular =
                w2 > 0 ? r - omega * (glm::dot(omega, r) / w2) : glm::dvec3(0);
            result.vertices[result.count++] = {
                r,
                glm::dvec3(body.HasMotion() ? pose.linearVelocity : glm::vec3(0)) +
                    glm::cross(instantaneous, r),
                w2 * glm::length(perpendicular)};
        };
        if(child.shape.type==ShapeType::Planar){
            const auto r=ContactRotation(child.childRotation);
            for(auto p:PlanarCore(child.shape))vertex(glm::dvec3(child.parentLocalCenter)+r*glm::dvec3(p,0));
            result.radius=child.shape.planar->radius;
        }else if (child.shape.type == ShapeType::Sphere) {
            vertex(glm::dvec3(child.parentLocalCenter));
            result.radius = child.shape.radius;
        } else if (child.shape.type == ShapeType::ConvexHull) {
            const auto r = ContactRotation(child.childRotation);
            for (auto p : child.shape.asset->vertices)
                vertex(glm::dvec3(child.parentLocalCenter) + r * p);
        } else if (child.shape.type == ShapeType::TriangleMesh) {
            // The asset-space AABB encloses every mesh vertex. Its eight
            // transformed corners therefore certify a separating plane for
            // the entire mesh, including faces outside the current query.
            // This is only an advancement bound, never contact geometry.
            // If this larger enclosure crosses the plane we return zero
            // below and retain the original conservative/sampling search.
            const auto r = ContactRotation(child.childRotation);
            const auto lo = child.shape.asset->minimum, hi = child.shape.asset->maximum;
            for (int k = 0; k < 8; ++k)
                vertex(glm::dvec3(child.parentLocalCenter) + r * glm::dvec3(k & 1 ? hi.x : lo.x,
                                                                            k & 2 ? hi.y : lo.y,
                                                                            k & 4 ? hi.z : lo.z));
        } else {
            const auto childRotation = ContactRotation(child.childRotation);
            for (int k = 0; k < 8; ++k)
                vertex(glm::dvec3(child.parentLocalCenter) +
                       childRotation * glm::dvec3(child.shape.halfExtents) *
                           glm::dvec3(k & 1 ? 1 : -1, k & 2 ? 1 : -1, k & 4 ? 1 : -1));
        }
        return result;
    };
    const auto sa = support(a, pa), sb = support(b, pb);
    if (!sa.count || !sb.count)
        return 0;
    const glm::dvec3 delta = glm::dvec3(ImpactPoseAt(a, time).pose.position) -
                             glm::dvec3(ImpactPoseAt(b, time).pose.position);
    double advance = std::numeric_limits<double>::infinity();
    for (int i = 0; i < sa.count; ++i)
        for (int j = 0; j < sb.count; ++j) {
            const auto &va = sa.vertices[i];
            const auto &vb = sb.vertices[j];
            const double gap = glm::dot(n, delta + va.r - vb.r) - sa.radius - sb.radius;
            if (!(gap > 0))
                return 0; // This sampled normal cannot certify a separating plane.
            const double rate = glm::dot(n, va.velocity - vb.velocity),
                         curvature = va.curvature + vb.curvature;
            double root = std::numeric_limits<double>::infinity();
            if (curvature > 0) {
                const double discriminant = std::sqrt(rate * rate + 2 * curvature * gap);
                root =
                    rate < 0 ? 2 * gap / (discriminant - rate) : (rate + discriminant) / curvature;
            } else if (rate < 0)
                root = -gap / rate;
            advance = std::min(advance, root);
        }
    return advance;
}

auto PhysicsWorld::Impl::StaticMeshPolyPair(unsigned a, unsigned b, int pa, int pb) const -> bool {
    const auto type = [](const Shape& shape, int part) {
        return shape.type == ShapeType::CompoundBoxes ? shape.boxes[std::size_t(part)].type
                                                     : shape.type;
    };
    const auto poly = [](ShapeType value) {
        return value == ShapeType::Box || value == ShapeType::ConvexHull;
    };
    const auto first = type(bodies[a].shape, pa), second = type(bodies[b].shape, pb);
    return (first == ShapeType::TriangleMesh && !bodies[a].HasMotion() && poly(second)) ||
           (second == ShapeType::TriangleMesh && !bodies[b].HasMotion() && poly(first));
}

auto PhysicsWorld::Impl::CCDQuery::MeshDepthGrowthSafe(unsigned moving, unsigned meshSlot, int movingPart,
                                             int meshPart, double start, double finish,
                                             const MeshFeatureBudget &budget) -> bool {
    // This is only a sufficient depth-growth rejection. It does not replace
    // contact geometry, create contacts, change limits or sample the interval.
    // Unsupported shapes and uncertain arithmetic retain the original search.
    const auto &body = bodies[moving];
    if (body.shape.type != ShapeType::Box || movingPart != 0 ||
        body.shape.pivotOffset != glm::vec3(0) ||
        !rigid_motion_bounds::Finite3(body.shape.halfExtents) ||
        glm::any(glm::lessThanEqual(body.shape.halfExtents, glm::vec3(0))))
        return false;
    const auto first = ImpactPoseAt(moving, start);
    const auto last = ImpactPoseAt(moving, finish);
    const auto mesh = PrimitiveAt(bodies[meshSlot].shape, ImpactPoseAt(meshSlot, start).pose,
                                  meshPart);
    if (mesh.shape.type != ShapeType::TriangleMesh || !mesh.shape.asset ||
        bodies[meshSlot].HasMotion())
        return false;
    const RigidMotionSegment *segment = nullptr;
    if (body.HasMotion()) {
        const auto &segments = body.motion.Segments();
        auto found = std::upper_bound(segments.begin(), segments.end(), start,
                                      [](double time, const auto &value) {
                                          return time < value.begin;
                                      });
        if (found == segments.begin())
            return false;
        segment = &*--found;
        if (finish > segment->end)
            return false;
    }
    using contact_geometry::Iv;
    try {
        auto rotation = first.orientation->normalizedInterval;
        if (segment) {
            if (segment->prescribed) {
                if (segment->driftAngularVelocity != glm::vec3(0) ||
                    !rigid_motion_bounds::SameQuat(first.pose.orientation, last.pose.orientation))
                    return false;
            } else {
                const auto swept = rigid_motion_bounds::TryDynamicRotationInterval(*segment,
                                                                                   start, finish);
                if (!swept)
                    return false;
                rotation = *swept;
            }
        }
        const auto meshCenter = PrimitiveCenter(mesh);
        const auto meshRotation = PrimitiveRotation(mesh);
        const auto inverse = glm::transpose(meshRotation);
        const auto &sweep = RemainingImpactBound(moving, start, finish);
        if (!rigid_motion_bounds::FiniteBound(sweep))
            return false;
        std::array<Iv, 3> center;
        double queryMagnitude = 1;
        for (unsigned k = 0; k < 3; ++k) {
            center[k] = Iv(double(std::min(first.pose.position[k], last.pose.position[k])),
                           double(std::max(first.pose.position[k], last.pose.position[k]))) -
                        Iv(meshCenter[k]);
            queryMagnitude = std::max({queryMagnitude,
                                       std::abs(double(sweep.min[k]) - meshCenter[k]),
                                       std::abs(double(sweep.max[k]) - meshCenter[k])});
        }
        // The existing outward body enclosure bounds every represented point.
        // Transform its corners outward into the same asset-local query frame
        // used by the native BVH. One extra float ULP also encloses the native
        // visitor's subtract-origin/add-origin round trip at a bound face.
        glm::dvec3 localMin(INFINITY), localMax(-INFINITY);
        for (unsigned corner = 0; corner < 8; ++corner) {
            std::array<Iv, 3> world;
            for (unsigned k = 0; k < 3; ++k) {
                const double value = corner & (1u << k) ? sweep.max[k] : sweep.min[k];
                const double padding = rigid_motion_bounds::FloatRoundingBound(std::abs(value));
                if (!std::isfinite(padding))
                    return false;
                world[k] = Iv(value) + Iv(-padding, padding) - Iv(meshCenter[k]);
            }
            for (unsigned j = 0; j < 3; ++j) {
                Iv projected(0);
                for (unsigned k = 0; k < 3; ++k)
                    projected = projected + Iv(inverse[k][j]) * world[k];
                localMin[j] = std::min(localMin[j], projected.lo);
                localMax[j] = std::max(localMax[j], projected.hi);
            }
        }
        const auto &asset = *mesh.shape.asset;
        std::vector<uint32_t> candidates;
        uint64_t nodes = 0;
        asset.Candidates(localMin, localMax, candidates, &nodes);
        CountCollisionQuery(nodes, candidates.size());
        for (const auto feature : candidates) {
            const auto &face = asset.faces[feature];
            const auto normal = meshRotation * face.normal;
            Iv norm2(0), projectedCenter(0), extent(0);
            for (unsigned k = 0; k < 3; ++k) {
                norm2 = norm2 + Iv(normal[k]) * Iv(normal[k]);
                projectedCenter = projectedCenter + center[k] * Iv(normal[k]);
            }
            const auto norm = contact_geometry::Sqrt(norm2);
            if (!(norm.lo >= .5) || !(norm.hi <= 2))
                return false;
            for (unsigned j = 0; j < 3; ++j) {
                Iv projection(0);
                for (unsigned k = 0; k < 3; ++k)
                    projection = projection + rotation[j][k] * Iv(normal[k]);
                extent = extent + contact_geometry::Abs(projection) *
                                      Iv(double(body.shape.halfExtents[j]));
            }
            // Bound ALL represented triangle planes. Native SAT takes the
            // furthest support point; clipped witnesses use a winding-selected
            // vertex. Taking their hull also avoids assuming exact coplanarity
            // after a represented rotation or for externally supplied assets.
            Iv plane(INFINITY, -INFINITY);
            double magnitude = queryMagnitude;
            for (const auto vertex : face.vertices) {
                const auto point = meshRotation * asset.vertices[vertex];
                Iv projection(0);
                for (unsigned k = 0; k < 3; ++k) {
                    projection = projection + Iv(normal[k]) * Iv(point[k]);
                    magnitude = std::max(magnitude, std::abs(point[k]));
                }
                plane.lo = std::min(plane.lo, projection.lo);
                plane.hi = std::max(plane.hi, projection.hi);
            }
            const auto relative = projectedCenter - plane;
            const auto minimum = relative - extent, maximum = relative + extent;
            const auto found = std::lower_bound(budget.limits.begin(), budget.limits.end(), feature,
                                                [](const auto &entry, uint32_t id) {
                                                    return entry.first < id;
                                                });
            const double limit = found != budget.limits.end() && found->first == feature
                                     ? found->second
                                     : budget.newFeatureLimit;
            if (!std::isfinite(limit) || !(limit >= 0))
                return false;
            // SAT includes the normalized triangle plane. Clipped witnesses
            // multiply the unnormalized plane distance by dot(response,n).
            // Enclose both normal-length factors rather than assuming exact
            // unit normals. The epsilon factor covers axis normalization.
            constexpr double e = std::numeric_limits<double>::epsilon();
            const auto factor = Iv(std::max(contact_geometry::Up(1 / norm.lo), norm.hi)) *
                                Iv(1 + 32 * e);
            // At most three triangle clipping stages, each consisting of
            // bounded convex interpolation, precede two dot products and
            // projection/subtraction. 8*gamma(128)*M overbounds their accumulated
            // binary64 error for normal lengths in [1/2,2]. This padding tightens
            // a rejection only; it is never a contact tolerance or depth repair.
            constexpr double gamma128 = 128 * e / (1 - 128 * e);
            const auto padding = Iv(8 * gamma128) * Iv(magnitude);
            auto fits = [&](double rawDepth) {
                const auto worst = Iv(std::max(0., rawDepth)) * factor + padding;
                return std::isfinite(worst.hi) && worst.hi < limit;
            };
            if (!fits(-minimum.lo))
                return false;
            // Native two-sided selection (and its tiny one-sided eps strip)
            // can reverse the front. Prove BOTH actual orientations whenever
            // the interval cannot establish a strictly front-side mean.
            if ((asset.twoSided || relative.lo <= padding.hi) && !fits(maximum.hi))
                return false;
        }
        return true;
    } catch (const contact_geometry::ArithmeticFailure &) {
        return false;
    }
}

auto PhysicsWorld::Impl::PrimitiveFeature(unsigned slot, int part) const -> double {
    const Shape &shape = bodies[slot].shape;
    // Primitive metadata has no dependency on a body pose. Borrow the
    // simple shape rather than constructing an owning posed primitive.
    if(shape.type==ShapeType::Planar){
        if(shape.planar->radius>0)return shape.planar->radius;
        auto primitive=shape;primitive.planarSegment=part;const auto points=PlanarCore(primitive);
        if(points.size()==2)return glm::length(points[1]-points[0])*.5;
        double width=INFINITY;
        for(size_t i=0;i<points.size();++i){auto edge=points[(i+1)%points.size()]-points[i];auto axis=glm::normalize(glm::dvec2(-edge.y,edge.x));double low=INFINITY,high=-INFINITY;
            for(auto p:points){const double d=glm::dot(p,axis);low=std::min(low,d);high=std::max(high,d);}width=std::min(width,(high-low)*.5);}
        return width;
    }
    if (shape.type == ShapeType::Sphere) return double(shape.radius);
    if (shape.type == ShapeType::ConvexHull) {
        const auto extent = shape.asset->maximum - shape.asset->minimum;
        return std::min({extent.x, extent.y, extent.z}) * .5;
    }
    if (shape.type == ShapeType::Box)
        return double(std::min({shape.halfExtents.x, shape.halfExtents.y, shape.halfExtents.z}));
    if(shape.type==ShapeType::CompoundBoxes) {
        const auto& child=shape.boxes[std::size_t(part)];
        if(child.type==ShapeType::Sphere)return double(child.radius);
        if(child.type==ShapeType::Box)
            return double(std::min({child.halfExtents.x,child.halfExtents.y,child.halfExtents.z}));
    }
    auto primitive = PrimitiveAt(shape, bodies[slot].rigidBody, part);
    if (primitive.shape.type == ShapeType::Sphere)
        return double(primitive.shape.radius);
    if (primitive.shape.type == ShapeType::ConvexHull) {
        auto extent = primitive.shape.asset->maximum - primitive.shape.asset->minimum;
        return std::min({extent.x, extent.y, extent.z}) * .5;
    }
    const glm::vec3 half = shape.type == ShapeType::CompoundBoxes
                               ? shape.boxes[std::size_t(part)].halfExtents
                               : shape.halfExtents;
    if (shape.type == ShapeType::Box || shape.type == ShapeType::CompoundBoxes)
        return double(std::min({half.x, half.y, half.z}));
    // Terrain uses the other, finite rigid primitive's feature size.
    return std::numeric_limits<double>::infinity();
}

auto PhysicsWorld::Impl::CCDQuery::SpinsThroughSupport(const std::array<unsigned, 4> &key, double remaining,
                                             double time, bool changedVelocity) -> bool {
    const auto convex = [](ShapeType type) {
        return type == ShapeType::Box || type == ShapeType::Sphere || type == ShapeType::ConvexHull;
    };
    const auto type = [&](unsigned slot, unsigned part) {
        const auto& body = bodies[slot];
        return CCDPrimitiveType(body.shape,body.rigidBody,int(part));
    };
    const auto typeA = type(key[0], key[2]);
    const auto typeB = type(key[1], key[3]);
    // A mesh/terrain contact normal is only a LOCAL triangle plane, not a
    // separating plane for the whole concave primitive. Keep its old rule.
    if (!convex(typeA) || !convex(typeB)) {
        double oldSweep = 0;
        for (int side = 0; side < 2; ++side) {
            const auto &body = bodies[key[side]];
            if (body.HasMotion() && (side ? typeB : typeA) != ShapeType::Sphere)
                oldSweep += double(glm::length(body.rigidBody.angularVelocity)) *
                            body.boundingRadius * remaining;
        }
        const double feature =
            std::min(PrimitiveFeature(key[0], int(key[2])), PrimitiveFeature(key[1], int(key[3])));
        return std::isfinite(feature) && oldSweep > feature;
    }
    double sweep = 0;
    for (int side = 0; side < 2; ++side) {
        const unsigned slot = key[std::size_t(side)];
        const auto &body = bodies[slot];
        if (!body.HasMotion() ||
            (side ? typeB : typeA) == ShapeType::Sphere)
            continue;
        sweep +=
            double(glm::length(body.rigidBody.angularVelocity)) * body.boundingRadius * remaining;
    }
    const double feature =
        std::min(PrimitiveFeature(key[0], int(key[2])), PrimitiveFeature(key[1], int(key[3])));
    if (!std::isfinite(feature) || sweep <= feature)
        return false;
    // The same sweep gate already rejects this case independently of the
    // angular predictor. Only calculate that predictor when it will be read.
    std::array<glm::dvec3, 2> omega{};
    for (int side = 0; side < 2; ++side) {
        const unsigned slot = key[std::size_t(side)];
        const auto& body = bodies[slot];
        if (!body.HasMotion() || (side ? typeB : typeA) == ShapeType::Sphere)
            continue;
        // Use the same anchored geometric generator as the trajectory.
        // Immediately after an impulse the replacement segment has not
        // been published yet; predict exactly what Append will retain.
        omega[side] = glm::dvec3(
            changedVelocity
                ? body.isKinematic
                      ? body.rigidBody.angularVelocity
                      : AngularDriftGenerator(body.rigidBody.inverseInertiaLocal,
                                              body.rigidBody.orientation,
                                              body.rigidBody.angularVelocity, float(remaining))
                : DriftGenerator(slot, time));
    }
    // A fixed support plane also bounds penetration after rotation. For
    // anchored drift about omega, projected vertex speed is bounded by
    // |n x omega|*R. In particular, rotation ABOUT n cannot penetrate that
    // plane. The old all-direction bound sent flat yaw-spinning bodies
    // through thousands of samples despite invariant support geometry.
    // Proximity supplies a separating plane only; no impulse is introduced.
    const auto manifold = PairAt(key[0], key[1], int(key[2]), int(key[3]), time, float(feature));
    if (!manifold.count)
        return true; // retain the conservative old decision
    const auto &contact = manifold.points[0];
    auto normal = contact.hasLocalAnchors ? contact.preciseNormal : glm::dvec3(contact.normal);
    const double magnitude = glm::length(normal);
    if (!(magnitude > 0) || !std::isfinite(magnitude))
        return true;
    normal /= magnitude;
    double projected = 0;
    for (int side = 0; side < 2; ++side)
        projected += glm::length(glm::cross(normal, omega[side])) *
                     bodies[key[side]].boundingRadius * remaining;
    return projected > feature;
}

auto PhysicsWorld::Impl::SpinPenetrationTarget(const std::array<unsigned, 4> &key) const -> double {
    return .25 *
           std::min(PrimitiveFeature(key[0], int(key[2])), PrimitiveFeature(key[1], int(key[3])));
}

auto PhysicsWorld::Impl::CCDQuery::ImpactTime(unsigned a, unsigned b, int pa, int pb, double start,
                                    double finish, double target, bool absoluteTarget, const MeshFeatureBudget* episode) -> double {
#if defined(JUDAS_EXPERIMENTAL_CHALLENGER)
    return ImpactTimeWithStartTruth(a, b, pa, pb, start, finish, target, absoluteTarget,
                                    episode, std::nullopt);
}

auto PhysicsWorld::Impl::CCDQuery::ImpactTimeWithStartTruth(
    unsigned a, unsigned b, int pa, int pb, double start, double finish,
    double target, bool absoluteTarget, const MeshFeatureBudget* episode,
    std::optional<bool> touchingAtStart) -> double {
#endif // JUDAS_EXPERIMENTAL_CHALLENGER
    PhysicsWorkTimer timer(work.toi, work.active);
    ++stats.impactQueries;
    struct SearchDepth { unsigned& depth; bool active; SearchDepth(unsigned& d,bool enabled):depth(d),active(enabled){if(active)++depth;} ~SearchDepth(){if(active)--depth;} } depth(work.searchDepth,work.searchDetail!=nullptr);
    const auto &ba = bodies[a];
    const auto &bb = bodies[b];
    const auto simpleRadius = [](const Body &body) {
        if (!(std::isfinite(body.boundingRadius) && body.boundingRadius > 0))
            return false;
        if (body.shape.type == ShapeType::CompoundBoxes)
            return std::all_of(body.shape.boxes.begin(), body.shape.boxes.end(),
                [](const CompoundBox& child) {
                    return child.rotation == glm::quat(1, 0, 0, 0) &&
                        (child.type == ShapeType::Box || child.type == ShapeType::Sphere);
                });
        return (body.shape.type == ShapeType::Box || body.shape.type == ShapeType::Sphere) &&
               body.shape.pivotOffset == glm::vec3(0);
    };
    // Identity-child primitive compounds use the same outward radius proof:
    // each represented local offset plus the child's enclosing radius is
    // bounded by ShapeBoundingRadius. No child rotation or cooked geometry
    // is admitted by this fast rejection. It only skips disjoint enclosures;
    // intersecting bounds retain the complete chronological contact search.
    if (simpleRadius(ba) && simpleRadius(bb)) {
        const auto &boundA = RemainingImpactBound(a, start, finish);
        const auto &boundB = RemainingImpactBound(b, start, finish);
        const auto finite = [](const Aabb &bound) {
            for (int k = 0; k < 3; ++k)
                if (!std::isfinite(bound.min[k]) || !std::isfinite(bound.max[k]))
                    return false;
            return true;
        };
        // An arithmetic-range failure is not a geometric rejection. Keep
        // the established query path whenever the enclosure is uncertain.
        if (finite(boundA) && finite(boundB) && !boundA.Overlaps(boundB)) {
            ++impactBoundsRejected;
            return finish + 1;
        }
    }
    const auto posa = ImpactPoseAt(a, start).pose, posb = ImpactPoseAt(b, start).pose;
    const auto type = [](const Body& body, const RigidBody& pose, int part) {
        return CCDPrimitiveType(body.shape,pose,part);
    };
    const auto firstType = type(ba, posa, pa), secondType = type(bb, posb, pb);
    const bool firstMesh = firstType == ShapeType::TriangleMesh && !ba.HasMotion();
    const bool secondMesh = secondType == ShapeType::TriangleMesh && !bb.HasMotion();
    const auto convexPoly = [](ShapeType type) {
        return type == ShapeType::Box || type == ShapeType::ConvexHull;
    };
    const bool meshAdvance = (firstMesh && convexPoly(secondType)) ||
                             (secondMesh && convexPoly(firstType));
    const glm::dvec3 relative = glm::dvec3(ba.HasMotion() ? posa.linearVelocity : glm::vec3(0)) -
                                glm::dvec3(bb.HasMotion() ? posb.linearVelocity : glm::vec3(0));
    const double angular =
        (ba.HasMotion() ? glm::length(glm::dvec3(DriftGenerator(a, start))) * ba.boundingRadius
                        : 0) +
        (bb.HasMotion() ? glm::length(glm::dvec3(DriftGenerator(b, start))) * bb.boundingRadius
                        : 0);
    const double speed = glm::length(relative) + angular;
    if (!(speed > 0))
        return finish + 1;
    MeshFeatureBudget meshBudget;
    if (episode) meshBudget = *episode;
    else if (meshAdvance) {
        const auto firstPrimitive = PrimitiveAt(ba.shape, posa, pa),
                   secondPrimitive = PrimitiveAt(bb.shape, posb, pb);
        meshBudget = BuildMeshFeatureBudget(firstMesh ? secondPrimitive : firstPrimitive,
                                           firstMesh ? firstPrimitive : secondPrimitive,
                                           SpinPenetrationTarget({a, b, unsigned(pa), unsigned(pb)}));
    }
    const bool meshContinuation = meshAdvance && meshBudget.HasContacts();
    if (meshContinuation &&
        MeshDepthGrowthSafe(firstMesh ? b : a, firstMesh ? a : b, firstMesh ? pb : pa,
                            firstMesh ? pa : pb, start, finish, meshBudget))
        return finish + 1;
    // Native mesh start depths were already collected in the one traversal
    // above. With no accepted start contact their global penetration is zero.
    if (target > 0 && !meshAdvance && !absoluteTarget)
        target += PairPenetration(a, b, pa, pb, start);
#if defined(JUDAS_EXPERIMENTAL_CHALLENGER)
    const bool startTouches=target==0 && !meshContinuation &&
        (touchingAtStart ? *touchingAtStart : PairTouches(a,b,pa,pb,start));
#else // JUDAS_EXPERIMENTAL_CHALLENGER
    const bool startTouches=target==0 && !meshContinuation && PairTouches(a,b,pa,pb,start);
#endif // JUDAS_EXPERIMENTAL_CHALLENGER
    if(work.searchDepth==1 && work.searchDetail && target==0 && !meshContinuation)
        work.searchDetail->startContact=startTouches?1:0;
    if (startTouches &&
        SpinsThroughSupport({a,b,unsigned(pa),unsigned(pb)},finish-start,start))
        return ImpactTime(a,b,pa,pb,start,finish,SpinPenetrationTarget({a,b,unsigned(pa),unsigned(pb)}));
    // Integrator knots are NOT new contact episodes. Carry the original
    // absolute penetration target and native mesh-face budget across them.
    // Walk the union of both trajectories' knots in chronological order.
    // Recursing on the entire remaining suffix kept one full CCD stack frame
    // per leaf alive (hundreds for fast asymmetric rotation), overflowing the
    // normal Windows stack. Each child below contains no interior knot, so
    // stack depth no longer grows with trajectory resolution. Contact episodes,
    // absolute targets, search arithmetic and earliest-hit ordering are retained.
    std::vector<double> knots;
    {
    PhysicsWorkTimer preparation(work.preparation,work.active);
    for (auto slot : {a,b})
        if (bodies[slot].isKinematic || bodies[slot].isDynamic)
            for (const auto& segment : bodies[slot].motion.Segments())
                { ++work.segmentVisits;
                  if (segment.end > start && segment.end < finish) {
                      if(knots.size()==knots.capacity())++work.segmentAllocations;
                      knots.push_back(segment.end);++work.segmentKnots;
                  }
                }
    if (!knots.empty()) {
        if(knots.size()==knots.capacity())++work.segmentAllocations;
        knots.push_back(finish);
        std::sort(knots.begin(), knots.end());
        knots.erase(std::unique(knots.begin(), knots.end()), knots.end());
    }
    }
    if (!knots.empty()) {
        const auto* anchor = meshAdvance ? &meshBudget : nullptr;
        double begin = start;
        for (double end : knots) {
            const double hit = ImpactTime(a,b,pa,pb,begin,end,target,true,anchor);
            if (hit <= end) return hit;
            begin = end;
        }
        return finish + 1;
    }
    // Bisection still performs all 32 represented-time bracket updates.
    // Binary32 pose integration can map several of those times to exactly
    // the same pair of poses. Contact truth for that identical geometry is
    // reusable; no margin contact, tolerance or earlier stopping is used.
    struct ActualTruth {
        std::array<float, 14> pose{};
        bool valid = false, touching = false;
    };
    std::array<ActualTruth, 3> actualTruth{};
    std::size_t nextTruth = 0;
    auto touchingAt = [&](double at) {
        ++impactTruthRequests;
        const auto &aa = ImpactPoseAt(a, at).pose;
        const auto &bb = ImpactPoseAt(b, at).pose;
        const std::array<float, 14> represented = {
            aa.position.x,    aa.position.y,    aa.position.z,    aa.orientation.w,
            aa.orientation.x, aa.orientation.y, aa.orientation.z, bb.position.x,
            bb.position.y,    bb.position.z,    bb.orientation.w, bb.orientation.x,
            bb.orientation.y, bb.orientation.z};
        for (const auto &old : actualTruth)
            if (old.valid &&
                std::memcmp(old.pose.data(), represented.data(), sizeof(represented)) == 0) {
                ++impactTruthReuses;
                return old.touching;
            }
        bool touching;
        if (meshAdvance && at == start && !episode) {
            // A budget cannot be exceeded at its own actual-depth anchor;
            // absent native start contacts also give a proven false query.
            touching = false;
        } else if (meshContinuation) {
            const auto first = PrimitiveAt(bodies[a].shape, aa, pa),
                       second = PrimitiveAt(bodies[b].shape, bb, pb);
            touching = MeshFeatureBudgetExceeded(firstMesh ? second : first,
                                                 firstMesh ? first : second, meshBudget);
        } else {
#if defined(JUDAS_EXPERIMENTAL_CHALLENGER)
            // The zero-target anchor used this exact contact predicate above.
            // Keep the same time and the same truth-cache publication.
#endif // JUDAS_EXPERIMENTAL_CHALLENGER
            touching = target > 0 ? PairPenetrationExceeds(a, b, pa, pb, at, target)
#if defined(JUDAS_EXPERIMENTAL_CHALLENGER)
                                 : at == start ? startTouches : PairTouches(a, b, pa, pb, at);
#else // JUDAS_EXPERIMENTAL_CHALLENGER
                                 : PairTouches(a, b, pa, pb, at);
#endif // JUDAS_EXPERIMENTAL_CHALLENGER
        }
        actualTruth[nextTruth] = {represented, true, touching};
        nextTruth = (nextTruth + 1) % actualTruth.size();
        return touching;
    };
    double time = start, previous = start;
    bool uncertifiedAdvance = false, stalled = false;
    // A grazing feature on a concave surface (a limb sliding in a curved
    // mesh ramp) keeps the gap tiny while the surface keeps closing ahead,
    // so each advance covers a sliver of the interval. After several such
    // consecutive advances, stop paying full proximity queries and finish
    // with the bounded sampling below, as the 64-iteration limit already does.
    int stalledAdvances = 0;
    // Conservative advancement needs a separating plane. A pair searched
    // to a penetration target is already in contact, where no single
    // contact normal bounds the approach of every feature; go straight to
    // the bounded sampling below.
    const int advanceIterations = target > 0 || meshContinuation ? 0 : 64;
    {
    PhysicsWorkTimer advancement(work.advance,work.active);
    for (int iteration = 0; iteration < advanceIterations; ++iteration) {
        ++stats.impactSearchIterations;
        stats.impactPeakIterations =
            std::max(stats.impactPeakIterations, std::size_t(iteration + 1));
        const float reach = std::nextafter(static_cast<float>(speed * (finish - time)),
                                           std::numeric_limits<float>::infinity());
#if defined(JUDAS_EXPERIMENTAL_CHALLENGER)
        PrimitiveSeparation plane;
        if (!meshAdvance && time != finish && (time != start || !startTouches) &&
            firstType == ShapeType::Box && secondType == ShapeType::Box) {
            PhysicsWorkTimer geometryTimer(work.geometry, work.active);
            const auto& aa = ImpactPoseAt(a, time);
            const auto& bb = ImpactPoseAt(b, time);
            CCDNativeBox boxA, boxB;
            if (CCDBoxView(ba.shape, pa, boxA) && CCDBoxView(bodies[b].shape, pb, boxB)) {
                plane = PrimitiveBoxSeparation(
                    Shape::Box(boxA.half), {aa.pose.position, aa.pose.orientation, boxA.offset},
                    Shape::Box(boxB.half), {bb.pose.position, bb.pose.orientation, boxB.offset},
                    reach, &*aa.orientation, &*bb.orientation, true);
                // A certain separating axis also proves the pair cannot
                // overlap at zero margin. No witness or feature tie is used
                // to infer contact from a non-positive gap.
                if (plane.supported && !plane.uncertain && !plane.withinMargin)
                    return finish + 1;
            }
        }
        const bool provenSeparated = plane.supported && !plane.uncertain && plane.gap > 0;
        if (!provenSeparated && touchingAt(time)) {
#else // JUDAS_EXPERIMENTAL_CHALLENGER
        // Margin manifolds contain proximity features, not necessarily the
        // zero-margin contact set. Contact truth must use the latter.
        if (touchingAt(time)) {
#endif // JUDAS_EXPERIMENTAL_CHALLENGER
            // A pair touching at the start is left to the contact solver,
            // unless its spin can turn another feature through the support
            // before the interval ends: then search to a penetration target.
            if (time == start)
                return target == 0 &&
                               (meshAdvance || SpinsThroughSupport({a, b, unsigned(pa), unsigned(pb)},
                                                                  finish - start, start))
                           ? ImpactTime(a, b, pa, pb, start, finish,
                                        SpinPenetrationTarget({a, b, unsigned(pa), unsigned(pb)}))
                           : finish + 1;
            double lo = previous, hi = time;
            for (int k = 0; k < 32; ++k) {
                const double mid = (lo + hi) * .5;
                if (touchingAt(mid))
                    hi = mid;
                else
                    lo = mid;
            }
            return hi;
        }
        // The exact endpoint has already been checked. There is no future
        // interval left from which a proximity reach could reveal a hit.
        if (time == finish)
            return finish + 1;
        double increment;
        if (meshAdvance) {
            PhysicsWorkTimer geometryTimer(work.geometry, work.active);
            const auto &aa = ImpactPoseAt(a, time);
            const auto &bb = ImpactPoseAt(b, time);
            const auto query = firstMesh
                                   ? PrimitiveAt(bodies[b].shape, bb.pose, pb, &*bb.orientation)
                                   : PrimitiveAt(bodies[a].shape, aa.pose, pa, &*aa.orientation);
            const auto mesh = firstMesh
                                  ? PrimitiveAt(bodies[a].shape, aa.pose, pa, &*aa.orientation)
                                  : PrimitiveAt(bodies[b].shape, bb.pose, pb, &*bb.orientation);
            const unsigned moving = firstMesh ? b : a;
            increment = MeshSeparationAdvance(
                query, mesh,
                glm::dvec3(firstMesh ? bb.pose.linearVelocity : aa.pose.linearVelocity),
                glm::dvec3(DriftGenerator(moving, time)), bodies[moving].boundingRadius,
                finish - time);
            if (!std::isfinite(increment))
                return finish + 1;
            if (!(increment > 0)) {
                ++stats.impactUncertifiedAdvances;
                uncertifiedAdvance = true;
                break;
            }
        } else {
            double gap = 0;
            glm::dvec3 normal(0);
            bool separated = false;
#if defined(JUDAS_EXPERIMENTAL_CHALLENGER)
            if (provenSeparated) {
                gap = plane.gap;
                normal = plane.normal;
                separated = true;
#else // JUDAS_EXPERIMENTAL_CHALLENGER
            if (firstType == ShapeType::Box && secondType == ShapeType::Box) {
                PhysicsWorkTimer geometryTimer(work.geometry, work.active);
                const auto &aa = ImpactPoseAt(a, time), &bb = ImpactPoseAt(b, time);
                const auto first = PrimitiveAt(ba.shape, aa.pose, pa, &*aa.orientation);
                const auto second = PrimitiveAt(bodies[b].shape, bb.pose, pb, &*bb.orientation);
                if (first.childRotation == glm::quat(1,0,0,0) &&
                    second.childRotation == glm::quat(1,0,0,0)) {
                    const auto plane = PrimitiveBoxSeparation(
                        first.shape, {first.parentPosition, first.parentOrientation, first.parentLocalCenter},
                        second.shape, {second.parentPosition, second.parentOrientation, second.parentLocalCenter},
                        reach, &*aa.orientation, &*bb.orientation, true);
                    if (plane.supported && !plane.uncertain) {
                        if (!plane.withinMargin) return finish + 1;
                        if (plane.gap > 0) {
                            gap = plane.gap;
                            normal = plane.normal;
                            separated = true;
                        }
                    }
                }
#endif // JUDAS_EXPERIMENTAL_CHALLENGER
            }
            if (!separated) {
                const auto manifold = PairAt(a, b, pa, pb, time, reach);
                if (!manifold.count)
                    return finish + 1;
                const Contact *nearest = &manifold.points[0];
                for (int k = 1; k < manifold.count; ++k)
                    if (manifold.points[k].signedSeparation < nearest->signedSeparation)
                        nearest = &manifold.points[k];
                gap = nearest->hasLocalAnchors ? nearest->signedSeparation : -double(nearest->penetration);
                normal = nearest->hasLocalAnchors ? nearest->preciseNormal : glm::dvec3(nearest->normal);
            }
            if (gap <= 0) {
                ++stats.impactUncertifiedAdvances;
                uncertifiedAdvance = true;
                break;
            }
            const double closing = -glm::dot(relative, normal) + angular;
            if (!(closing > 0))
                return finish + 1;
            increment = gap / closing;
            if (angular > 0)
                increment = std::max(increment, PlaneDrift(a, b, pa, pb, time, normal));
        }
        // Progress in represented time only. A large coordinate orthogonal
        // to motion must not enlarge the step and skip a thin obstacle.
        increment = std::max(increment, std::nextafter(time, finish) - time);
        previous = time;
        time = std::min(finish, time + increment);
        if (time <= previous)
            return finish + 1;
        stalledAdvances =
            time - previous < kImpactStallFraction * (finish - previous) ? stalledAdvances + 1 : 0;
        if (stalledAdvances >= kImpactStallAdvances) {
            stalled = true;
            break;
        }
    }
    }
    if (stalled)
        ++stats.impactSearchStalls;
    else if (!uncertifiedAdvance && target == 0 && !meshContinuation)
        ++stats.impactSearchLimit;
    ++stats.impactSamplingFallbacks;
    // Rotating grazing features can keep a fixed separating-plane bound
    // arbitrarily short. Finish this PAIR query with a bounded temporal
    // sampling approximation, never by applying an impulse across a gap.
    // Intersections shorter than the reported sampling interval can be
    // missed; this is deliberately not a complete continuous-CCD proof.
    PhysicsWorkTimer sampling(work.sampling,work.active);
    auto firstContact = [&](double lo, double hi) {
        for (int k = 0; k < 32; ++k) {
            const double mid = (lo + hi) * .5;
            if (touchingAt(mid))
                hi = mid;
            else
                lo = mid;
        }
        return hi;
    };
    ++stats.impactSamplingTests;
    if (touchingAt(time))
        return firstContact(previous, time);
    const double remaining = finish - time;
    if (!(remaining > 0))
        return finish + 1;
    const double feature = std::min(PrimitiveFeature(a, pa), PrimitiveFeature(b, pb));
    if (!(feature > 0))
        throw std::runtime_error("invalid primitive feature in impact sampling");
    const double angularSpeed =
        (ba.HasMotion() ? glm::length(glm::dvec3(DriftGenerator(a, start))) : 0) +
        (bb.HasMotion() ? glm::length(glm::dvec3(DriftGenerator(b, start))) : 0);
    const double requested = std::max({16.0, std::ceil(16.0 * speed * remaining / feature),
                                       std::ceil(256.0 * angularSpeed * remaining)});
    constexpr unsigned kMaxSamples = 65536;
    if (requested > double(kMaxSamples))
        ++stats.impactSamplingResolutionCaps;
    const unsigned samples = static_cast<unsigned>(std::min(double(kMaxSamples), requested));
    const double interval = remaining / double(samples);
    stats.impactSamplingMaxInterval = std::max(stats.impactSamplingMaxInterval, interval);
    double lo = time;
    for (unsigned sample = 1; sample <= samples; ++sample) {
        const double hi =
            sample == samples ? finish : time + remaining * (double(sample) / double(samples));
        ++stats.impactSamplingTests;
        if (touchingAt(hi))
            return firstContact(lo, hi);
        lo = hi;
    }
    return finish + 1;
}

auto PhysicsWorld::Impl::RemainingImpactBound(unsigned slot, double start, double finish) -> const Aabb & {
    CCDQuery query(*this);
    return query.RemainingImpactBound(slot, start, finish);
}


auto PhysicsWorld::Impl::PlaneDrift(unsigned a, unsigned b, int pa, int pb, double time, const glm::dvec3 &n) -> double {
    CCDQuery query(*this);
    return query.PlaneDrift(a, b, pa, pb, time, n);
}


auto PhysicsWorld::Impl::MeshDepthGrowthSafe(unsigned moving, unsigned meshSlot, int movingPart, int meshPart, double start, double finish, const MeshFeatureBudget &budget) -> bool {
    CCDQuery query(*this);
    return query.MeshDepthGrowthSafe(moving, meshSlot, movingPart, meshPart, start, finish, budget);
}


auto PhysicsWorld::Impl::SpinsThroughSupport(const std::array<unsigned, 4> &key, double remaining, double time, bool changedVelocity) -> bool {
    CCDQuery query(*this);
    return query.SpinsThroughSupport(key, remaining, time, changedVelocity);
}

auto PhysicsWorld::Impl::ImpactTime(unsigned a, unsigned b, int pa, int pb, double start, double finish, double target) -> double {
    const auto evaluate=[&]() -> double {
    CCDQuery query(*this);
    if(!impactGeometryMemoActive)return query.ImpactTime(a,b,pa,pb,start,finish,target);
    ++work.searchMemoRequests;
    const std::array<unsigned,4> pair{a,b,unsigned(pa),unsigned(pb)};
    const std::array<std::uint64_t,2> trajectories{
        bodies[a].impactTrajectoryRevision,bodies[b].impactTrajectoryRevision};
    const std::array<double,3> interval{start,finish,target};
    std::uint64_t hash=14695981039346656037ull;
    const auto add=[&](std::uint64_t word){hash=(hash^word)*1099511628211ull;};
    for(auto word:pair)add(word);
    for(auto word:trajectories)add(word);
    for(double value:interval){std::uint64_t word;std::memcpy(&word,&value,8);add(word);}
    // Fold high floating-point bits before indexing the power-of-two table.
    hash^=hash>>33;hash*=0xff51afd7ed558ccdull;
    hash^=hash>>33;hash*=0xc4ceb9fe1a85ec53ull;hash^=hash>>33;
    auto& memo=SelectImpactMemo(impactSearchMemo,hash,impactGeometryEpoch,impactMemoClock,[&](const auto& entry){
        return entry.pair==pair && entry.trajectories==trajectories &&
            std::memcmp(entry.interval.data(),interval.data(),sizeof(interval))==0;
    });
    if(memo.epoch==impactGeometryEpoch && memo.pair==pair && memo.trajectories==trajectories &&
       std::memcmp(memo.interval.data(),interval.data(),sizeof(interval))==0) {
        ++work.searchMemoReuses;
        return memo.hit;
    }
    const double hit=query.ImpactTime(a,b,pa,pb,start,finish,target);
    if(memo.epoch==impactGeometryEpoch)++work.searchMemoEvictions;
    memo={pair,trajectories,interval,impactGeometryEpoch,memo.lastUse,hit};
    return hit;
    };
    if(!searchObserver&&!debugObserver)return evaluate();
    const auto before=stats;const auto workBefore=work;
    const auto workBeforePose=impactPoseEvaluations,workBeforeOrientation=impactOrientationBuilds;
    CollisionSearchSample detail;
    detail.pass=work.ccdPasses;detail.sweep=work.ccdSweeps;detail.event=work.ccdEvents;
    detail.mover=work.ccdActiveMover;detail.initialSweep=work.ccdInitialSweep;
    detail.a=MakeHandle(a).id;detail.b=MakeHandle(b).id;detail.partA=unsigned(pa);detail.partB=unsigned(pb);
    detail.compoundA=bodies[a].shape.type==ShapeType::CompoundBoxes;
    detail.compoundB=bodies[b].shape.type==ShapeType::CompoundBoxes;
    detail.typeA=CCDPrimitiveType(bodies[a].shape,bodies[a].rigidBody,pa);
    detail.typeB=CCDPrimitiveType(bodies[b].shape,bodies[b].rigidBody,pb);
    detail.start=start;detail.finish=finish;detail.target=target;
    detail.revisionA=bodies[a].impactTrajectoryRevision;detail.revisionB=bodies[b].impactTrajectoryRevision;
    struct DetailScope {
        WorkDiagnostics& work;CollisionSearchSample* previous;
        ~DetailScope(){work.searchDetail=previous;}
    } detailScope{work,work.searchDetail};
    work.searchDetail=&detail;
    const auto began=Clock::now();
    const double result=evaluate();
    detail.milliseconds=MillisecondsBetween(began,Clock::now());
    work.searchDetail=workBefore.searchDetail;
    detail.hit=result;detail.cacheHit=work.searchMemoReuses!=workBefore.searchMemoReuses;
    detail.queries=stats.impactQueries-before.impactQueries;
    detail.iterations=stats.impactSearchIterations-before.impactSearchIterations;
    detail.samplingTests=stats.impactSamplingTests-before.impactSamplingTests;
    detail.fallbacks=stats.impactSamplingFallbacks-before.impactSamplingFallbacks;
    detail.geometryCalls=work.geometry.calls-workBefore.geometry.calls;
    detail.advanceMs=double(work.advance.nanoseconds-workBefore.advance.nanoseconds)*1e-6;
    detail.samplingMs=double(work.sampling.nanoseconds-workBefore.sampling.nanoseconds)*1e-6;
    detail.preparationMs=double(work.preparation.nanoseconds-workBefore.preparation.nanoseconds)*1e-6;
    detail.poseEvaluations=impactPoseEvaluations-workBeforePose;
    detail.orientationPreparations=impactOrientationBuilds-workBeforeOrientation;
    detail.segmentVisits=work.segmentVisits-workBefore.segmentVisits;
    detail.segmentKnots=work.segmentKnots-workBefore.segmentKnots;
    detail.segmentAllocations=work.segmentAllocations-workBefore.segmentAllocations;
    detail.geometryHits=work.geometryMemoReuses-workBefore.geometryMemoReuses;
    detail.geometryRequests=work.geometryMemoRequests-workBefore.geometryMemoRequests;
    detail.geometryEvictions=work.geometryMemoEvictions-workBefore.geometryMemoEvictions;
    detail.searchEvictions=work.searchMemoEvictions-workBefore.searchMemoEvictions;
    if(searchObserver)searchObserver(detail);
    if(debugObserver)DebugSearch(detail);
    return result;
}
