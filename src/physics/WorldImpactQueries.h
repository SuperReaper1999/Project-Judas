#pragma once
#if defined(JUDAS_EXPERIMENTAL_CHALLENGER)
#include <cstdlib>

static bool SkipFrozenBoxBounds() {
    static const bool enabled = std::getenv("JUDAS_CHALLENGER_SKIP_WORKER_BOUNDS") != nullptr;
    return enabled;
}

namespace JudasPhysicsDetail {
struct CCDNativeBox {
    glm::vec3 offset;
    glm::vec3 half;
};
inline bool CCDBoxView(const Shape& shape, int part, CCDNativeBox& view) {
    if (shape.asset) return false;
    if (shape.type == ShapeType::Box && part == 0) {
        view = {-shape.pivotOffset, shape.halfExtents};
        return true;
    }
    if (shape.type != ShapeType::CompoundBoxes || part < 0 ||
        std::size_t(part) >= shape.boxes.size()) return false;
    const auto& child = shape.boxes[std::size_t(part)];
    if (child.type != ShapeType::Box || child.asset || child.rotation != glm::quat(1,0,0,0))
        return false;
    view = {child.localCenter-shape.pivotOffset, child.halfExtents};
    return true;
}
}
#endif // JUDAS_EXPERIMENTAL_CHALLENGER

inline auto PhysicsWorld::Impl::PoseAt(unsigned slot, double time) const -> RigidBody {
    const Body &b = bodies[slot];
    RigidBody pose = b.rigidBody;
    if (b.HasMotion() && !b.motion.Segments().empty()) {
        const auto sampled = b.motion.EvaluateAfterEvents(time);
        pose.position = sampled.position;
        pose.orientation = sampled.orientation;
        pose.linearVelocity = sampled.linearVelocity;
        pose.angularVelocity = sampled.angularVelocity;
    }
    return pose;
}

inline auto PhysicsWorld::Impl::GeometryPoseAt(unsigned slot, double time) const -> RigidBody {
    const auto &body = bodies[slot];
    RigidBody pose = body.rigidBody;
    if (body.HasMotion() && !body.motion.Segments().empty()) {
        const auto geometry = body.motion.EvaluateGeometryAfterEvents(time);
        pose.position = geometry.position;
        pose.orientation = geometry.orientation;
        pose.linearVelocity = geometry.linearVelocity;
    }
    return pose;
}

inline auto PhysicsWorld::Impl::CCDQuery::ImpactPoseAt(unsigned slot, double time)
    -> const ImpactPoseSample & {
    // A parallel batch borrows a frozen world until every query lane joins.
    // Reuse an owner-prepared anchor by const reference; trial/bisection poses
    // and all tight-bound/contact observations remain private to this lane.
    if (!serialWorld && time == impactQueryAnchorTime && slot < world.impactAnchorSamples.size()) {
        const auto& anchor = world.impactAnchorSamples[slot];
        if (anchor.time == time && anchor.generation == bodies[slot].generation &&
            anchor.orientation && anchor.orientation->Matches(anchor.pose.orientation)) {
            ++impactPoseReuses;
            ++ownerAnchorBorrows;
            return anchor;
        }
    }
    EnsureImpactPoseStorage();
    // Independent pair queries share the current event's start pose.
    // Bisection samples must not evict that immutable geometric sample.
    auto &sample =
        time == impactQueryAnchorTime ? impactAnchorSamples[slot] : impactPoseSamples[slot];
    if (sample.time == time && sample.generation == bodies[slot].generation) {
        ++impactPoseReuses;
        return sample;
    }
    sample.pose = GeometryPoseAt(slot, time);
    sample.time = time;
    sample.generation = bodies[slot].generation;
    ++impactPoseEvaluations;
#if defined(JUDAS_EXPERIMENTAL_CHALLENGER)
    const bool prepareBounds = serialWorld || !world.impactGeometryMemoActive || !SkipFrozenBoxBounds();
    if (!sample.orientation || !sample.orientation->Matches(sample.pose.orientation) ||
        (prepareBounds && std::isnan(sample.orientation->normalizedInterval[0][0].lo))) {
        sample.orientation.emplace(sample.pose.orientation, prepareBounds);
#else // JUDAS_EXPERIMENTAL_CHALLENGER
    if (!sample.orientation || !sample.orientation->Matches(sample.pose.orientation)) {
        sample.orientation.emplace(sample.pose.orientation);
#endif // JUDAS_EXPERIMENTAL_CHALLENGER
        ++impactOrientationBuilds;
    }
    return sample;
}

inline auto PhysicsWorld::Impl::CCDQuery::ActualImpactBound(unsigned slot, const ImpactPoseSample &pose)
    -> const Aabb & {
    // A frozen query may borrow both owner anchors without preparing any
    // lane-local pose. Tight bounds still belong to this lane's storage.
    EnsureImpactPoseStorage();
    auto &sample = impactPoseSamples[slot];
    if (!sample.tightValid || !SamePosition(sample.tightPosition, pose.pose.position) ||
        !SameRotation(sample.tightOrientation, pose.pose.orientation)) {
        const auto &shape = bodies[slot].shape;
        if (shape.type == ShapeType::Box || shape.type == ShapeType::Sphere) {
            PreparedShapeBounds prepared;
            PrepareShapeBounds(shape, *pose.orientation, prepared);
            sample.tightBound = ShapeAabb(prepared, pose.pose.position);
        } else if (shape.type == ShapeType::CompoundBoxes && shape.boxes.size() == 1 &&
                   shape.boxes[0].type == ShapeType::Box &&
                   shape.boxes[0].rotation == glm::quat(1, 0, 0, 0)) {
            const auto& child = shape.boxes[0];
            PreparedShapeBounds prepared;
            prepared.type = ShapeType::Box;
            prepared.box = PrepareOffsetBoxBounds(child.localCenter-shape.pivotOffset,
                                                 child.halfExtents,*pose.orientation);
            sample.tightBound = ShapeAabb(prepared, pose.pose.position);
        } else
            sample.tightBound = ShapeAabb(shape, pose.pose.position, pose.pose.orientation);
        sample.tightPosition = pose.pose.position;
        sample.tightOrientation = pose.pose.orientation;
        sample.tightValid = true;
    }
    return sample.tightBound;
}

inline auto PhysicsWorld::Impl::CCDQuery::SimpleImpactBoundsSeparated(unsigned a, unsigned b,
                                                            const ImpactPoseSample &aa,
                                                            const ImpactPoseSample &bb) -> bool {
#if defined(JUDAS_EXPERIMENTAL_CHALLENGER)
    // These native box lanes use the exact primitive narrowphase for all
    // poses. This optional experiment skips the tight AABB pre-test only.
    if (!serialWorld && world.impactGeometryMemoActive && SkipFrozenBoxBounds())
        return false;
#endif // JUDAS_EXPERIMENTAL_CHALLENGER
    const auto simple = [](const Shape &shape) {
        return ((shape.type == ShapeType::Box || shape.type == ShapeType::Sphere) &&
                shape.pivotOffset == glm::vec3(0)) ||
               (shape.type == ShapeType::CompoundBoxes && shape.boxes.size() == 1 &&
                shape.boxes[0].type == ShapeType::Box &&
                shape.boxes[0].rotation == glm::quat(1, 0, 0, 0));
    };
    if (!simple(bodies[a].shape) || !simple(bodies[b].shape))
        return false;
    const auto &first = ActualImpactBound(a, aa);
    const auto &second = ActualImpactBound(b, bb);
    if (!rigid_motion_bounds::FiniteBound(first) || !rigid_motion_bounds::FiniteBound(second) ||
        first.Overlaps(second))
        return false;
    ++impactActualBoundsRejected;
    return true;
}

inline auto PhysicsWorld::Impl::CCDQuery::PairAt(unsigned a, unsigned b, int pa, int pb, double time,
                                       float margin) -> ContactManifold {
    PhysicsWorkTimer timer(work.geometry, work.active);
    const auto &aa = ImpactPoseAt(a, time);
    const auto &bb = ImpactPoseAt(b, time);
    auto* memo=GeometryMemo(a,b,pa,pb,aa,bb,margin);
    if(memo && memo->hasManifold){++work.geometryMemoReuses;return memo->manifold;}
    const auto calculate=[&]() -> ContactManifold {
    if (margin == 0 && SimpleImpactBoundsSeparated(a, b, aa, bb))
        return {};
#if defined(JUDAS_EXPERIMENTAL_CHALLENGER)
    // Identity boxes use the original precise parent-relative geometry;
    // there is no consumer of PrimitiveAt's owning shape and world pose.
    JudasPhysicsDetail::CCDNativeBox boxA, boxB;
    if (JudasPhysicsDetail::CCDBoxView(bodies[a].shape, pa, boxA) &&
        JudasPhysicsDetail::CCDBoxView(bodies[b].shape, pb, boxB))
        return PrimitiveContacts(
            Shape::Box(boxA.half), {aa.pose.position, aa.pose.orientation, boxA.offset},
            Shape::Box(boxB.half), {bb.pose.position, bb.pose.orientation, boxB.offset},
            margin, &*aa.orientation, &*bb.orientation, true);
#endif // JUDAS_EXPERIMENTAL_CHALLENGER
    // Single boxes/spheres already use identity-child primitive arithmetic.
    // Borrow their immutable shapes instead of constructing two owning Shape
    // and RigidBody copies for every trial time in a continuous query.
    const auto simple = [](const Shape& shape) {
        return !shape.asset && (shape.type == ShapeType::Box || shape.type == ShapeType::Sphere);
    };
    if (simple(bodies[a].shape) && simple(bodies[b].shape))
        return PrimitiveContacts(
            bodies[a].shape, {aa.pose.position, aa.pose.orientation, -bodies[a].shape.pivotOffset},
            bodies[b].shape, {bb.pose.position, bb.pose.orientation, -bodies[b].shape.pivotOffset},
            margin, &*aa.orientation, &*bb.orientation, true);
    // An MK2 step's continuous pass judges the same manifolds as its rows.
    return ComputeContacts(PrimitiveAt(bodies[a].shape, aa.pose, pa, &*aa.orientation),
                           PrimitiveAt(bodies[b].shape, bb.pose, pb, &*bb.orientation), margin,
                           &*aa.orientation, &*bb.orientation, true);
    };
    const auto result=calculate();
    if(memo){memo->hasManifold=true;memo->manifold=result;}
    return result;
}

inline auto PhysicsWorld::Impl::CCDQuery::PairPenetration(unsigned a, unsigned b, int pa, int pb, double time)
    -> double {
    const auto manifold = PairAt(a, b, pa, pb, time, 0);
    double deepest = 0;
    for (int k = 0; k < manifold.count; ++k) {
        const auto &c = manifold.points[k];
        deepest =
            std::max(deepest, c.hasLocalAnchors ? -c.signedSeparation : double(c.penetration));
    }
    return deepest;
}

inline auto PhysicsWorld::Impl::CCDQuery::PairPenetrationExceeds(unsigned a, unsigned b, int pa, int pb,
                                                       double time, double target) -> bool {
    PhysicsWorkTimer timer(work.geometry, work.active);
#if defined(JUDAS_EXPERIMENTAL_CHALLENGER)
    const auto nativePrimitive = [](const Shape& shape, int part) {
        if (shape.type == ShapeType::CompoundBoxes) {
            const auto& child = shape.boxes[std::size_t(part)];
            return child.type == ShapeType::Box || child.type == ShapeType::Sphere;
        }
        return !shape.asset && (shape.type == ShapeType::Box || shape.type == ShapeType::Sphere);
    };
    // PrimitiveAt cannot return cooked geometry for a native box or sphere
    // child. Let PairPenetration resolve the existing manifold once.
    if (nativePrimitive(bodies[a].shape, pa) && nativePrimitive(bodies[b].shape, pb))
        return PairPenetration(a, b, pa, pb, time) > target;
#endif // JUDAS_EXPERIMENTAL_CHALLENGER
    const auto &aa = ImpactPoseAt(a, time);
    const auto &bb = ImpactPoseAt(b, time);
#if defined(JUDAS_EXPERIMENTAL_CHALLENGER)
#else // JUDAS_EXPERIMENTAL_CHALLENGER
    if (!bodies[a].shape.asset && !bodies[b].shape.asset &&
        (bodies[a].shape.type == ShapeType::Box || bodies[a].shape.type == ShapeType::Sphere) &&
        (bodies[b].shape.type == ShapeType::Box || bodies[b].shape.type == ShapeType::Sphere))
        return PairPenetration(a, b, pa, pb, time) > target;
#endif // JUDAS_EXPERIMENTAL_CHALLENGER
    const auto posa = PrimitiveAt(bodies[a].shape, aa.pose, pa, &*aa.orientation);
    const auto posb = PrimitiveAt(bodies[b].shape, bb.pose, pb, &*bb.orientation);
    if (AxialShape(posa.shape.type) || AxialShape(posb.shape.type))
        return PairPenetration(a, b, pa, pb, time) > target;
    if (posa.shape.asset || posb.shape.asset)
        return CookedHasPenetrationBeyond(posa, posb, target);
    return PairPenetration(a, b, pa, pb, time) > target;
}

inline auto PhysicsWorld::Impl::CCDQuery::PairTouches(unsigned a, unsigned b, int pa, int pb, double time)
    -> bool {
    PhysicsWorkTimer timer(work.geometry, work.active);
    const auto &aa = ImpactPoseAt(a, time);
    const auto &bb = ImpactPoseAt(b, time);
    auto* memo=GeometryMemo(a,b,pa,pb,aa,bb,0);
    if(memo && memo->hasTruth){++work.geometryMemoReuses;return memo->truth;}
    const auto calculate=[&]() -> bool {
    if (SimpleImpactBoundsSeparated(a, b, aa, bb))
        return false;
#if defined(JUDAS_EXPERIMENTAL_CHALLENGER)
    // Identity boxes use the original precise parent-relative geometry;
    // there is no consumer of PrimitiveAt's owning shape and world pose.
    JudasPhysicsDetail::CCDNativeBox boxA, boxB;
    if (JudasPhysicsDetail::CCDBoxView(bodies[a].shape, pa, boxA) &&
        JudasPhysicsDetail::CCDBoxView(bodies[b].shape, pb, boxB))
        return PrimitiveHasContacts(
            Shape::Box(boxA.half), {aa.pose.position, aa.pose.orientation, boxA.offset},
            Shape::Box(boxB.half), {bb.pose.position, bb.pose.orientation, boxB.offset},
            0, &*aa.orientation, &*bb.orientation);
#endif // JUDAS_EXPERIMENTAL_CHALLENGER
    if (!bodies[a].shape.asset && !bodies[b].shape.asset &&
        (bodies[a].shape.type == ShapeType::Box || bodies[a].shape.type == ShapeType::Sphere) &&
        (bodies[b].shape.type == ShapeType::Box || bodies[b].shape.type == ShapeType::Sphere))
        return PrimitiveHasContacts(
            bodies[a].shape, {aa.pose.position, aa.pose.orientation, -bodies[a].shape.pivotOffset},
            bodies[b].shape, {bb.pose.position, bb.pose.orientation, -bodies[b].shape.pivotOffset}, 0,
            &*aa.orientation, &*bb.orientation);
    const auto posa = PrimitiveAt(bodies[a].shape, aa.pose, pa, &*aa.orientation);
    const auto posb = PrimitiveAt(bodies[b].shape, bb.pose, pb, &*bb.orientation);
    if (AxialShape(posa.shape.type) || AxialShape(posb.shape.type))
        return AxialContacts(posa,posb,0).count > 0;
    if (posa.shape.asset || posb.shape.asset)
        return CookedHasContacts(posa, posb, 0);
    if (posa.childRotation == glm::quat(1, 0, 0, 0) && posb.childRotation == glm::quat(1, 0, 0, 0))
        return PrimitiveHasContacts(
            posa.shape, {posa.parentPosition, posa.parentOrientation, posa.parentLocalCenter},
            posb.shape, {posb.parentPosition, posb.parentOrientation, posb.parentLocalCenter}, 0,
            &*aa.orientation, &*bb.orientation);
    return ComputeContacts(posa, posb, 0, &*aa.orientation, &*bb.orientation).count > 0;
    };
    const auto result=calculate();
    if(memo){memo->hasTruth=true;memo->truth=result;}
    return result;
}

inline auto PhysicsWorld::Impl::CCDQuery::EnsureImpactPoseStorage() -> void {
    if (impactPoseSamples.size() >= bodies.size())
        return;
    const auto capacity = impactPoseSamples.capacity();
    impactPoseSamples.resize(bodies.size());
    const auto anchorCapacity = impactAnchorSamples.capacity();
    impactAnchorSamples.resize(bodies.size());
    if (impactAnchorSamples.capacity() != anchorCapacity) {
        ++cacheCounters.allocations;
        cacheCounters.allocatedBytes += impactAnchorSamples.capacity() * sizeof(ImpactPoseSample);
    }
    if (impactPoseSamples.capacity() != capacity) {
        ++cacheCounters.allocations;
        cacheCounters.allocatedBytes += impactPoseSamples.capacity() * sizeof(ImpactPoseSample);
    }
}

inline auto PhysicsWorld::Impl::ImpactPoseAt(unsigned slot, double time) -> const PhysicsWorld::Impl::ImpactPoseSample & {
    CCDQuery query(*this);
    return query.ImpactPoseAt(slot, time);
}

inline auto PhysicsWorld::Impl::ActualImpactBound(unsigned slot, const ImpactPoseSample &pose) -> const Aabb & {
    CCDQuery query(*this);
    return query.ActualImpactBound(slot, pose);
}

inline auto PhysicsWorld::Impl::SimpleImpactBoundsSeparated(unsigned a, unsigned b, const ImpactPoseSample &aa, const ImpactPoseSample &bb) -> bool {
    CCDQuery query(*this);
    return query.SimpleImpactBoundsSeparated(a, b, aa, bb);
}

inline auto PhysicsWorld::Impl::PairAt(unsigned a, unsigned b, int pa, int pb, double time, float margin) -> ContactManifold {
    CCDQuery query(*this);
    return query.PairAt(a, b, pa, pb, time, margin);
}

inline auto PhysicsWorld::Impl::PairPenetration(unsigned a, unsigned b, int pa, int pb, double time) -> double {
    CCDQuery query(*this);
    return query.PairPenetration(a, b, pa, pb, time);
}

inline auto PhysicsWorld::Impl::PairPenetrationExceeds(unsigned a, unsigned b, int pa, int pb, double time, double target) -> bool {
    CCDQuery query(*this);
    return query.PairPenetrationExceeds(a, b, pa, pb, time, target);
}

inline auto PhysicsWorld::Impl::PairTouches(unsigned a, unsigned b, int pa, int pb, double time) -> bool {
    CCDQuery query(*this);
    return query.PairTouches(a, b, pa, pb, time);
}

inline auto PhysicsWorld::Impl::EnsureImpactPoseStorage() -> void {
    CCDQuery query(*this);
    query.EnsureImpactPoseStorage();
}
