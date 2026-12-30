#if defined(JUDAS_EXPERIMENTAL_CHALLENGER)
#include "ChallengerImpact.h"
#include "ChallengerHullClock.h"
#include "Mk2PlasticContact.h"
#endif // JUDAS_EXPERIMENTAL_CHALLENGER
#include "WorldInternal.h"
#include "HingeStop.h"
#include "WorldMk2Policy.h"

#include <queue>
#include <tuple>
#include <map>
#include <cfenv>

using namespace JudasPhysicsDetail;

void PhysicsWorld::Impl::Mk2Continuous(float dt, const std::vector<char> *required,
                                       std::vector<unsigned> *arrivalCounts, unsigned *eventCount) {
    PhysicsWorkTimer continuousTimer(work.ccdTotal, work.active);
    stepDuration = dt;
    if (work.active)
        ++work.ccdPasses;
    double previousEventTime = -1;
    if (impactGeometryMemo.empty()) {
        impactGeometryMemo.resize(4096);
        ++cacheCounters.allocations;
        cacheCounters.allocatedBytes += impactGeometryMemo.capacity() * sizeof(ImpactGeometryMemo);
    }
    if (impactSearchMemo.empty()) {
        impactSearchMemo.resize(4096);
        ++cacheCounters.allocations;
        cacheCounters.allocatedBytes += impactSearchMemo.capacity() * sizeof(ImpactSearchMemo);
    }
    if (++impactGeometryEpoch == 0) {
        for (auto &memo : impactGeometryMemo)
            memo.epoch = 0;
        for (auto &memo : impactSearchMemo)
            memo.epoch = 0;
        ++impactGeometryEpoch;
    }
    impactGeometryMemoActive = true;
    struct MemoScope {
        bool &active;
        ~MemoScope() {
            active = false;
        }
    } memoScope{impactGeometryMemoActive};
    mk2ContinuousAwakened = false;
    impactQueryAnchorTime = 0;
    for (auto slot : aliveSlots) {
        InvalidateImpactPose(slot);
        if (slot < impactPoseSamples.size())
            impactPoseSamples[slot].tightValid = false;
    }
    std::vector<std::uint64_t> rowTrajectoryRevisions;
    rowTrajectoryRevisions.reserve(bodies.size());
    for (const auto &body : bodies)
        rowTrajectoryRevisions.push_back(body.impactTrajectoryRevision);
    const auto fastReach = [&](unsigned slot) {
        if (required && slot < required->size() && (*required)[slot])
            return true;
        const auto &body = bodies[slot];
        double feature = std::numeric_limits<double>::infinity(), reach = 0;
        for (int part = 0; part < PrimitiveCount(body.shape); ++part)
            feature = std::min(feature, PrimitiveFeature(slot, part));
        for (const auto &segment : body.motion.Segments())
            reach = std::max(reach, (double(glm::length(segment.linearVelocity)) +
                                     double(glm::length(segment.angularVelocity)) *
                                         double(body.boundingRadius)) *
                                        double(dt));
        return reach > kMk2FastFraction * feature;
    };
    const auto movable = [&](unsigned slot) {
        const auto &body = bodies[slot];
        return body.isDynamic && !body.isKinematic && !body.rigidBody.IsStatic() &&
               !body.simulationSuspended && !body.sensor && !body.queryOnly;
    };
    // Only dynamic endpoints propagate impulses. A shared fixed support must
    // never join otherwise independent mechanisms. Build in joint order.
    struct Endpoint {
        std::vector<JointState*> stops;
        glm::vec3 splitDelta{0};
        bool outgoing = false, visited = false;
    };
    std::vector<Endpoint> stopEndpoints;
    for (auto& joint : joints) {
        const auto& j = joint.state.settings;
        if (j.type != JointType::Hinge || !j.limits || !JointActive(joint))
            continue;
        // Do not retime a sensor or a suspended dynamic endpoint as if it
        // participated in the impact frontier.
        const auto supported = [&](BodyHandle handle) {
            if (!handle.IsValid()) return true;
            const auto slot = handle.id & kSlotMask;
            return movable(slot) || bodies[slot].isKinematic || bodies[slot].rigidBody.IsStatic();
        };
        if (!supported(j.bodyA) || !supported(j.bodyB)) continue;
        for (auto handle : {j.bodyA, j.bodyB}) {
            if (!handle.IsValid() || !movable(handle.id & kSlotMask))
                continue;
            if (stopEndpoints.empty()) stopEndpoints.resize(bodies.size());
            stopEndpoints[handle.id & kSlotMask].stops.push_back(&joint.state);
        }
    }
    const auto projectionAt = [&](unsigned slot, double at) {
        const auto& path = bodies[slot].motion.Segments();
        const auto leaf = std::upper_bound(path.begin(), path.end(), at,
            [](double t, const auto& segment) { return t < segment.begin; });
        return leaf == path.begin() ? glm::vec3(0) : (leaf - 1)->angularProjection;
    };
    const auto finishStops = [&](std::vector<unsigned>& changed, double at) {
        // The primary or recurrent contact solve owns the outgoing states.
        // An untouched neighbour still owns a trajectory, not a pose at hit.
        for (auto slot : changed)
            if (movable(slot)) stopEndpoints[slot].outgoing = true;
        const auto pose = [&](unsigned slot) {
            return stopEndpoints[slot].outgoing ? bodies[slot].rigidBody : PoseAt(slot, at);
        };
        const auto publish = [&](unsigned slot, const RigidBody& body, glm::vec3 spin,
                                 glm::vec3 splitDelta) {
            if (!movable(slot) || (spin == body.angularVelocity && splitDelta == glm::vec3(0)))
                return;
            auto& endpoint = stopEndpoints[slot];
            if (!endpoint.outgoing) {
                changed.push_back(slot);
                endpoint.outgoing = true;
            }
            if (bodies[slot].sleeping) {
                Wake(slot);
                mk2ContinuousAwakened = true;
            }
            bodies[slot].rigidBody = body;
            endpoint.splitDelta += splitDelta;
        };
        // Visit a redirected peer as well. Every changed trajectory goes back
        // through the normal retime, incident resweep and discovery below.
        for (std::size_t i = 0; i < changed.size(); ++i) {
            const unsigned slot = changed[i];
            auto& endpoint = stopEndpoints[slot];
            if (!endpoint.outgoing) continue;
            endpoint.visited = true;
            for (auto* state : endpoint.stops) {
                const auto& j = state->settings;
                const unsigned x = j.bodyA.id & kSlotMask, y = j.bodyB.id & kSlotMask;
                const bool haveB = j.bodyB.IsValid();
                if (haveB && stopEndpoints[slot == x ? y : x].visited) continue;
                auto a = pose(x), b = haveB ? pose(y) : worldAnchor;
                const auto spinA = a.angularVelocity, spinB = b.angularVelocity;
                const auto oldA = projectionAt(x, at) + stopEndpoints[x].splitDelta;
                const auto oldB = haveB ? projectionAt(y, at) + stopEndpoints[y].splitDelta : glm::vec3(0);
                auto pa = oldA, pb = oldB;
                if (!FinishHingeStop(*state, a, b, pa, pb, float(stepDuration - at))) continue;
                publish(x, a, spinA, pa - oldA);
                if (haveB) publish(y, b, spinB, pb - oldB);
            }
        }
    };
    // Continue (or hold) a body's ledger from `at` with its current velocity.
    const auto retime = [&](unsigned slot, double at, bool hold, bool resolved = true,
                            glm::vec3 safeSlide = glm::vec3(0)) {
        PhysicsWorkTimer retimeTimer(work.ccdRetime, work.active);
        auto &body = bodies[slot];
        if (work.active)
            ++work.ccdRetimings;
        if (!resolved && !body.motion.Segments().empty())
            body.rigidBody = body.motion.EvaluateAfterEvents(at);
        std::vector<RigidMotionSegment> kept;
        for (auto segment : body.motion.Segments()) {
            if (segment.begin >= at && !kept.empty())
                break;
            if (segment.end > at) {
                const auto pose = segment.EvaluateGeometry(at);
                segment.end = at;
                segment.endPosition = pose.position;
                segment.endOrientation = pose.orientation;
            }
            kept.push_back(segment);
        }
        if (kept.empty()) {
            // A sleeping participant had a stationary pre-impact history.
            // Its newly published impulse must not rewrite that history.
            RigidMotionSegment rest;
            rest.owner = MakeHandle(slot).id;
            rest.begin = 0;
            rest.end = at;
            rest.position = rest.endPosition = body.rigidBody.position;
            rest.orientation = rest.endOrientation = body.rigidBody.orientation;
            rest.planarInverseIz = body.rigidBody.planarInverseIz;
            rest.planeNormal = body.rigidBody.planeNormal;
            rest.inverseMass = body.rigidBody.inverseMass;
            rest.inverseInertiaLocal = body.rigidBody.inverseInertiaLocal;
            kept.push_back(rest);
        }
        const auto &oldPath = body.motion.Segments();
        auto oldLeaf =
            std::upper_bound(oldPath.begin(), oldPath.end(), at,
                             [](double time, const auto &leaf) { return time < leaf.begin; });
        const auto linearProjection =
            oldLeaf == oldPath.begin() ? glm::vec3(0) : (oldLeaf - 1)->linearProjection;
        auto angularProjection = oldLeaf == oldPath.begin() ? glm::vec3(0) : (oldLeaf - 1)->angularProjection;
        if (!stopEndpoints.empty()) {
            auto& endpoint = stopEndpoints[slot];
            angularProjection += endpoint.splitDelta;
            endpoint.splitDelta = glm::vec3(0);
            endpoint.visited = endpoint.outgoing = false;
        }
        RigidMotionSegment next = kept.back();
        next.begin = at;
        next.end = dt;
        next.position = next.endPosition;
        next.orientation = next.endOrientation;
        if (hold) {
            next.anchoredTranslation = false;
            next.linearProjection = next.angularProjection = glm::vec3(0);
            next.hasPhysicalLinearVelocity = true;
            next.physicalLinearVelocity = body.rigidBody.linearVelocity;
            next.angularVelocity = body.rigidBody.angularVelocity;
            next.linearVelocity = safeSlide;
            next.driftAngularVelocity = glm::vec3(0);
            next.endPosition = next.position + safeSlide * float(dt - at);
            next.endOrientation = next.orientation;
            kept.push_back(next);
            body.rigidBody.position = next.endPosition;
            body.rigidBody.orientation = next.orientation;
        } else {
            std::vector<RigidMotionSegment> tail;
            const auto physical = body.rigidBody;
            auto drift = physical;
            drift.linearVelocity += linearProjection;
            drift.angularVelocity += angularProjection;
            AppendDynamicRigidMotion(tail, next.owner, drift, at, dt);
            for (auto &leaf : tail) {
                leaf.linearProjection = linearProjection;
                leaf.angularProjection = angularProjection;
                leaf.hasPhysicalLinearVelocity = true;
                leaf.physicalLinearVelocity = physical.linearVelocity;
                leaf.angularVelocity = physical.IsPlanar()
                                           ? physical.angularVelocity
                                           : TransportAngularVelocity(
                                                 physical.inverseInertiaLocal, physical.orientation,
                                                 leaf.orientation, physical.angularVelocity);
            }
            const auto endpoint = tail.back().Evaluate(dt);
            kept.insert(kept.end(), tail.begin(), tail.end());
            body.rigidBody.position = endpoint.position;
            body.rigidBody.orientation = endpoint.orientation;
            body.rigidBody.angularVelocity = endpoint.angularVelocity;
        }
        body.motion.SetRecorded(std::move(kept));
        InvalidateImpactPose(slot);
        if (slot < impactPoseSamples.size())
            impactPoseSamples[slot].tightValid = false;
    };
#if defined(JUDAS_EXPERIMENTAL_CHALLENGER)
        auto* clock=ChallengerHullClock::active;
        const auto clockSlot=clock?clock->chassis.id&kSlotMask:std::numeric_limits<unsigned>::max();
        if (clock && !Get(clock->chassis)) clock=nullptr;
        double clockAt=0;
        const auto advanceClockEndpoint=[&](double at) {
            if (!clock || at<=clockAt || !movable(clockSlot)) return false;
            auto& body=bodies[clockSlot];
            if (!body.motion.Segments().empty()) body.rigidBody=PoseAt(clockSlot,at);
            const auto before=body.rigidBody;
            clock->advancing=true;
            struct FinishScope {
                bool& active;
                ~FinishScope(){active=false;}
            } advancing{clock->advancing};
            clock->advance(float(at-clockAt),dt);
            clock->seconds+=at-clockAt;
            ++clock->intervals;
            clockAt=at;
            if (body.rigidBody.linearVelocity==before.linearVelocity &&
                body.rigidBody.angularVelocity==before.angularVelocity) {
                if (at<dt && !body.motion.Segments().empty())
                    body.rigidBody=PoseAt(clockSlot,dt);
                return false;
            }
            if (at==dt) {
                if (!body.motion.Segments().empty()) body.motion.ChangeVelocity(body.rigidBody,at);
                InvalidateImpactPose(clockSlot);
                return true;
            }
            return true;
        };
#endif
    // Pair-owned chronological frontier. A pair owns its full remaining query
    // horizon until one of its own trajectories changes. Broad-phase padding and
    // unrelated arrivals cannot reset its contact-episode origin.
    {
        using Key = std::array<unsigned, 4>;
        struct PendingPair {
            Key key{};
            std::uint64_t revisionA = 0, revisionB = 0, version = 0;
            double from = 0, hit = 0, lastResolved = -1;
#if defined(JUDAS_EXPERIMENTAL_CHALLENGER)
            std::size_t geometryEstimate = 0;
#endif // JUDAS_EXPERIMENTAL_CHALLENGER
            bool evaluated = false, found = false, queued = false;
            std::size_t pendingSlot = 0;
            bool deferred = false, deferredTouching = false;
        };
        using Entry = std::tuple<double, Key, std::size_t, std::uint64_t>;
        using ArrivalQueue = std::priority_queue<Entry, std::vector<Entry>, std::greater<Entry>>;
        ArrivalQueue queue;
        std::vector<PendingPair> pairs;
        std::map<Key, std::size_t> lookup;
        std::vector<char> eligible(bodies.size(), 0);
        std::size_t eligibleCount = 0, queuePeak = 0;
        for (auto slot : aliveSlots) {
            const auto &body = bodies[slot];
            const bool prescribed = body.isKinematic && !body.simulationSuspended && !body.sensor &&
                                    !body.queryOnly && body.HasMotion();
            if ((movable(slot) || prescribed) && !body.sleeping && fastReach(slot)) {
                eligible[slot] = 1;
                ++eligibleCount;
            }
        }
#if defined(JUDAS_EXPERIMENTAL_CHALLENGER)
        // A parking approach can travel less than a quarter feature per
        // interval. Admit the one opted-in chassis when its swept bound
        // reaches the stop. The ordinary query still decides contact time.
        // Use the same schedule for the matched rigid and rollback controls.
        if (clock && clock->plastic.slowArrival && !eligible[clockSlot] &&
            aliveSlots.size()<=256 && movable(clockSlot) && !bodies[clockSlot].sleeping &&
            Get(clock->barrier) && RemainingImpactBound(clockSlot,0,dt).Overlaps(
                RemainingImpactBound(clock->barrier.id&kSlotMask,0,dt))) {
            eligible[clockSlot]=1;
            ++eligibleCount;
        }
#endif
        if (!eligibleCount) {
#if defined(JUDAS_EXPERIMENTAL_CHALLENGER)
            advanceClockEndpoint(dt);
#endif
            return;
        }
        std::vector<std::vector<std::size_t>> incident(bodies.size());
        std::vector<char> held(bodies.size(), 0);
        std::vector<unsigned> localArrivals(bodies.size(), 0);
        std::vector<double> lastArrival(bodies.size(), -1);
        const auto active = [&](const PendingPair &pair) {
            return (eligible[pair.key[0]] && !held[pair.key[0]]) ||
                   (eligible[pair.key[1]] && !held[pair.key[1]]);
        };
        DynamicAabbTree futureIndex;
        std::vector<int> futureProxies(bodies.size(), DynamicAabbTree::kNull);
        std::size_t futureProxyPeak = 0;
        const auto publishFuture = [&](unsigned slot, double at) {
            const auto &body = bodies[slot];
            if (!body.enabled || body.simulationSuspended || body.sensor || body.queryOnly ||
                (!body.isDynamic && !body.isKinematic))
                return;
            const auto bound = RemainingImpactBound(slot, at, dt);
            auto &proxy = futureProxies[slot];
            // Reuse the authoritative world proxy whenever it certifiably
            // encloses the actual remaining ledger. Only escaped futures
            // require a delta proxy; this is not a second copy of the world.
            if (body.proxy != DynamicAabbTree::kNull && tree.FatAabb(body.proxy).Contains(bound)) {
                if (proxy != DynamicAabbTree::kNull) {
                    futureIndex.DestroyProxy(proxy);
                    proxy = DynamicAabbTree::kNull;
                }
            } else if (proxy == DynamicAabbTree::kNull)
                proxy = futureIndex.CreateProxy(bound, slot);
            else
                futureIndex.MoveProxy(proxy, bound);
            futureProxyPeak = std::max(futureProxyPeak, std::size_t(futureIndex.ProxyCount()));
        };
        for (auto slot : aliveSlots)
            publishFuture(slot, 0);
        const auto certifySlide = [&](unsigned slot, double at) {
            auto &body = bodies[slot];

            // A centered sphere may keep tangential travel at a static plane
            // even when normal arrival work is exhausted. Certify that path
            // with the ordinary CCD query. Moving/concave candidates retain
            // the conservative full hold; this is not a replacement solver.
            double stop = dt;
            const auto bound = RemainingImpactBound(slot, at, dt);
            const auto found = ImpactCandidates(slot, bound);
            std::vector<unsigned> nearby(found.begin(), found.end());
            futureIndex.Query(bound,
                              [&](int proxy) { nearby.push_back(futureIndex.UserData(proxy)); });
            std::sort(nearby.begin(), nearby.end());
            nearby.erase(std::unique(nearby.begin(), nearby.end()), nearby.end());
            for (auto other : nearby) {
                if (other == slot || !CanRespond(slot, other) || bodies[other].sensor ||
                    bodies[other].queryOnly)
                    continue;
                if (bodies[other].HasMotion() || ConcaveShape(bodies[other])) {
                    stop = at;
                    break;
                }
                const auto a = std::min(slot, other), b = std::max(slot, other);
                for (int pa = 0; pa < PrimitiveCount(bodies[a].shape); ++pa)
                    for (int pb = 0; pb < PrimitiveCount(bodies[b].shape); ++pb)
                        stop = std::min(stop, ImpactTime(a, b, pa, pb, at, stop));
            }
            if (stop < dt) {
                auto path = body.motion.Segments();
                auto &slide = path.back();
                slide.end = stop;
                slide.endPosition = slide.EvaluateGeometry(stop).position;
                auto rest = slide;
                rest.begin = stop;
                rest.end = dt;
                rest.position = rest.endPosition = slide.endPosition;
                rest.linearVelocity = glm::vec3(0);
                path.push_back(rest);
                body.rigidBody.position = rest.endPosition;
                body.motion.SetRecorded(std::move(path));
                InvalidateImpactPose(slot);
                if (slot < impactPoseSamples.size())
                    impactPoseSamples[slot].tightValid = false;
            }
        };
        // Evaluate independent frozen geometry queries on bounded worker lanes;
        // publish their results in the original pair order.
        const char* laneSetting=std::getenv("JUDAS_MK2_QUERY_LANES");
        const unsigned requestedQueryLanes=laneSetting&&std::strcmp(laneSetting,"1")==0?1u:
            laneSetting&&std::strcmp(laneSetting,"2")==0?2u:4u;
#if defined(JUDAS_EXPERIMENTAL_CHALLENGER)
        const bool fineQueryBatch = std::getenv("JUDAS_CHALLENGER_FINE_CCD") != nullptr;
        const bool expensiveRootsFirst = std::getenv("JUDAS_CHALLENGER_PRIORITIZE_ROOTS") != nullptr;
#endif // JUDAS_EXPERIMENTAL_CHALLENGER
        unsigned usedQueryLanes=1;
        std::size_t helperQueryJobs=0,helperQueryRoots=0,ownerQueryRoots=0,frozenQueryRoots=0;
        std::uint64_t frozenQueryWallNanoseconds=0;
        struct RootObservation { bool ready=false,touching=false; double hit=0; };
        // Keep every observation on the instrumented and trial paths. A change
        // to collision geometry disables reuse for the rest of this pass.
#if defined(JUDAS_EXPERIMENTAL_CHALLENGER)
        const bool hasClock = clock != nullptr;
        const bool trialStart = hasClock || std::getenv("JUDAS_CHALLENGER_REUSE_START_TRUTH") != nullptr;
#else
        constexpr bool hasClock = false, trialStart = false;
#endif
        const bool reuseDeferred = !debugObserver && !searchObserver && !hullArrival && !hasClock;
        const bool reuseBatchStart = reuseDeferred || trialStart;
        const auto nativeSphere = [&](const Shape& shape) {
            return reuseDeferred && !shape.asset && shape.type == ShapeType::Sphere &&
                   std::isfinite(shape.radius) && shape.radius > 0 && shape.pivotOffset == glm::vec3(0);
        };
        const auto initialGeometryEpoch = impactGeometryEpoch;
        std::size_t lazyDeferredFutures=0,lazyImmediateFlushes=0,reusedStarts=0;
        double lazyDeferredFrom=0;
        std::vector<RootObservation> lazyCurrent;
        std::vector<std::size_t> lazyDeferred;
        std::size_t preparedStarts=0, largestBatch=0;
        const auto evaluate = [&](std::size_t index, double from,
                                   const RootObservation* observation=nullptr,
                                   const RootObservation* futureStart=nullptr) {
            auto &pair = pairs[index];
            const auto [a, b, partA, partB] = pair.key;
            if (pair.evaluated && pair.revisionA == bodies[a].impactTrajectoryRevision &&
                pair.revisionB == bodies[b].impactTrajectoryRevision)
                return;
            ++pair.version;
            pair.deferred = false;
            pair.evaluated = true;
            pair.found = false;
            pair.from = from;
            pair.revisionA = bodies[a].impactTrajectoryRevision;
            pair.revisionB = bodies[b].impactTrajectoryRevision;
            if (!active(pair) || !CanRespond(a, b))
                return;
            PhysicsWorkTimer sweepTimer(work.ccdSweep, work.active);
            if (work.active) {
                ++work.ccdSweeps;
                ++work.ccdPrimitivePairs;
                work.ccdActiveMover = MakeHandle(eligible[a] ? a : b).id;
                work.ccdInitialSweep = from == 0;
            }
            impactQueryAnchorTime = from;
            // A start observation saves only the initial contact test. A
            // completed worker observation also supplies the future hit time.
            const bool knownStart = reuseDeferred && futureStart;
            if (knownStart) ++preparedStarts;
            const bool touching = observation ? observation->touching : knownStart ? futureStart->touching
                : PairTouches(a, b, int(partA), int(partB), from);
            double hit = observation ? observation->hit : double(dt) + 1;
            if (!observation && !knownStart && touching) {
                const auto contact = PairAt(a, b, int(partA), int(partB), from, 0);
                const auto aa = PoseAt(a, from), bb = PoseAt(b, from);
                for (int k = 0; k < contact.count; ++k) {
                    const auto &c = contact.points[k];
                    const auto arm = [&](const RigidBody &body, bool first) {
                        if (!c.hasLocalAnchors)
                            return glm::dvec3(c.point) - glm::dvec3(body.position);
                        const auto local = first ? c.localAnchorA : c.localAnchorB;
                        return (first ? c.anchorAInWorldFrame : c.anchorBInWorldFrame)
                                   ? local
                                   : ContactRotation(body.orientation) * local;
                    };
                    const auto va = glm::dvec3(aa.linearVelocity) +
                                    glm::cross(glm::dvec3(aa.angularVelocity), arm(aa, true));
                    const auto vb = glm::dvec3(bb.linearVelocity) +
                                    glm::cross(glm::dvec3(bb.angularVelocity), arm(bb, false));
                    if (glm::dot(va - vb, glm::dvec3(c.normal)) < -kMk2ImpactApproach)
                        hit = from;
                }
            }
            if (!observation && hit != from) {
                hit = ImpactTime(a, b, int(partA), int(partB), from, dt, 0,
                                 knownStart ? std::optional<bool>(touching) : std::nullopt);
            }
            if (futureStart && hit<=from)
                throw std::logic_error("native future query contradicted its current-time predicate");
            if (!(hit < double(dt)))
                return;
            const auto row = std::lower_bound(mk2RowPairs.begin(), mk2RowPairs.end(), pair.key);
            const bool solved = row != mk2RowPairs.end() && *row == pair.key &&
                                rowTrajectoryRevisions[a] == pair.revisionA &&
                                rowTrajectoryRevisions[b] == pair.revisionB;
            if (!touching && solved) {
                const double depth = .25 * std::min(PrimitiveFeature(a, int(partA)),
                                                    PrimitiveFeature(b, int(partB)));
                bool passed = -mk2RowEndSeparation[std::size_t(row - mk2RowPairs.begin())] > depth;
                if (eligible[a])
                    passed = passed || Mk2Crossed(a, b, a, b, int(partA), int(partB), hit, dt);
                if (eligible[b])
                    passed = passed || Mk2Crossed(b, a, a, b, int(partA), int(partB), hit, dt);
                if (!passed) {
                    const auto end = PairAt(a, b, int(partA), int(partB), dt, 0);
                    passed = end.uncertain;
                    for (int k = 0; k < end.count; ++k) {
                        const auto &c = end.points[k];
                        passed = passed || -(c.hasLocalAnchors ? c.signedSeparation
                                                               : -double(c.penetration)) > depth;
                    }
                }
                passed = passed || ImpactTime(a, b, int(partA), int(partB), hit, dt) < dt;
                if (!passed)
                    return;
            }
            pair.hit = hit;
            pair.found = true;
            queue.emplace(hit, pair.key, index, pair.version);
            queuePeak = std::max(queuePeak, queue.size());
        };
        // Deferred entries occupy stable slots until the next dense flush.
        // A trajectory publication requests every incident pair. Clearing the
        // deferred flag queues its slot just once even if both ends changed.
        std::vector<std::size_t> pending, dirty;
        constexpr auto hole = std::size_t(-1);
        std::size_t retained = 0, holes = 0;
        const auto request = [&](std::size_t index) {
            auto &p = pairs[index];
            if (p.queued && p.deferred &&
                (p.revisionA != bodies[p.key[0]].impactTrajectoryRevision ||
                 p.revisionB != bodies[p.key[1]].impactTrajectoryRevision)) {
                dirty.push_back(p.pendingSlot);
                p.deferred = false;
            }
            if (p.queued ||
                (p.evaluated && p.revisionA == bodies[p.key[0]].impactTrajectoryRevision &&
                 p.revisionB == bodies[p.key[1]].impactTrajectoryRevision))
                return;
            p.queued = true;
            pending.push_back(index);
        };
        const auto frontPair = [&]() -> std::optional<std::size_t> {
            while (!queue.empty()) {
                const auto& entry=queue.top();
                const auto index=std::get<2>(entry);
                const auto& pair=pairs[index];
                if (std::get<3>(entry)==pair.version && pair.found && active(pair) &&
                    pair.revisionA==bodies[pair.key[0]].impactTrajectoryRevision &&
                    pair.revisionB==bodies[pair.key[1]].impactTrajectoryRevision)
                    return index;
                if(debugObserver)DebugPoint(PhysicsWorld::DebugPhase::PredictionDiscarded,pair.hit,pair.key[0],pair.key[1],pair.key[2],pair.key[3],0,0,false,false,queue.size());
                queue.pop();
            }
            return std::nullopt;
        };
        // Reuse bounded scratch across flushes. One frozen batch per flush
        // keeps the number of submitted jobs independent of the pair count.
        std::vector<std::size_t> queryPositions;
        std::vector<RootObservation> observations;
        std::vector<unsigned> endpoints;
        const auto flush = [&](double from) {
            auto pendingCount=pending.size();
            if (pendingCount) {
                impactQueryAnchorTime=from;

                auto first=frontPair();
                bool immediate=first && pairs[*first].hit==from;
                // A ready event holds the frontier at this exact instant. Only
                // incident revisions and appended pairs can change another
                // certified non-arrival. Keep all other futures in their slots.
                const bool sparse = immediate && reuseDeferred && from == lazyDeferredFrom &&
                    impactGeometryEpoch == initialGeometryEpoch && retained > holes + dirty.size() &&
                    holes < pairs.size();
                if (sparse) {
                    std::sort(dirty.begin(), dirty.end());
                    for (auto n = retained; n < pendingCount; ++n) dirty.push_back(n);
                } else if (holes) {
                    // Compact in pending order before any future search. Bound
                    // the extra storage by the number of distinct pairs.
                    pending.erase(std::remove(pending.begin(),pending.end(),hole),pending.end());
                    pendingCount=pending.size();
                    holes=0;
                }
                const auto visits = sparse ? dirty.size() : pendingCount;
                lazyCurrent.assign(visits,RootObservation{});
                const auto nativePart=[&](const Shape& shape,unsigned part) {
                    if (shape.asset) return false;
                    if (part == 0 && nativeSphere(shape)) return true;
                    // At zero margin PairTouches and PairAt both use AxialContacts.
                    // Resolve the current instant before deferring any future search.
                    if (part == 0 && shape.type == ShapeType::Capsule)
                        return reuseDeferred && initialGeometryEpoch == impactGeometryEpoch &&
                               shape.pivotOffset == glm::vec3(0) && std::isfinite(shape.radius) &&
                               shape.radius > 0 && std::isfinite(shape.halfHeight) && shape.halfHeight >= 0;
                    glm::vec3 half(0);
                    if (shape.type==ShapeType::Box && part==0) half=shape.halfExtents;
                    else if (shape.type==ShapeType::CompoundBoxes && part<shape.boxes.size()) {
                        const auto& child=shape.boxes[part];
                        if (child.type!=ShapeType::Box || child.asset ||
                            child.rotation!=glm::quat(1,0,0,0)) return false;
                        half=child.halfExtents;
                    } else return false;
                    return rigid_motion_bounds::Finite3(half) &&
                        glm::all(glm::greaterThan(half,glm::vec3(0)));
                };
                // Establish every eligible current-time event before choosing
                // one. A certain zero-margin native manifold has the same
                // contact truth as the predicate used by ImpactTime at start.
                for (std::size_t n=0;n<visits;++n) {
                    const auto& pair=pairs[pending[sparse ? dirty[n] : n]];
                    const auto [a,b,pa,pb]=pair.key;
                    if ((pair.evaluated && pair.revisionA==bodies[a].impactTrajectoryRevision &&
                         pair.revisionB==bodies[b].impactTrajectoryRevision) ||
                        !active(pair) || !CanRespond(a,b) ||
                        !nativePart(bodies[a].shape,pa) ||
                        !nativePart(bodies[b].shape,pb)) continue;
                    // Keep compound children on their existing part-specific path.
                    if ((bodies[a].shape.type == ShapeType::Capsule ||
                         bodies[b].shape.type == ShapeType::Capsule) &&
                        (bodies[a].shape.type == ShapeType::CompoundBoxes ||
                         bodies[b].shape.type == ShapeType::CompoundBoxes)) continue;
                    // An unrelated simultaneous response can leave this exact
                    // start predicate pending. Only reuse its non-arrival at
                    // this instant. The future search still runs at the barrier.
                    if (pair.deferred && pair.from == from && initialGeometryEpoch == impactGeometryEpoch &&
                        pair.revisionA == bodies[a].impactTrajectoryRevision &&
                        pair.revisionB == bodies[b].impactTrajectoryRevision) {
                        lazyCurrent[n] = {true, pair.deferredTouching, double(dt) + 1};
                        ++reusedStarts;
                        continue;
                    }
                    const auto manifold=PairAt(a,b,int(pa),int(pb),from,0);
                    if (manifold.uncertain) continue;
                    auto& current=lazyCurrent[n];
                    current.ready=true;current.touching=manifold.count>0;current.hit=double(dt)+1;
                    if (!current.touching) continue;
                    const auto aa=PoseAt(a,from),bb=PoseAt(b,from);
                    if (!FiniteVector(aa.linearVelocity) || !FiniteVector(bb.linearVelocity) ||
                        !FiniteVector(aa.angularVelocity) || !FiniteVector(bb.angularVelocity)) {
                        current.ready=false;
                        continue;
                    }
                    for (int k=0;k<manifold.count;++k) {
                        const auto& c=manifold.points[k];
                        const auto arm=[&](const RigidBody& body,bool first) {
                            if (!c.hasLocalAnchors) return glm::dvec3(c.point)-glm::dvec3(body.position);
                            const auto local=first?c.localAnchorA:c.localAnchorB;
                            return (first?c.anchorAInWorldFrame:c.anchorBInWorldFrame)
                                ? local : ContactRotation(body.orientation)*local;
                        };
                        const auto va=glm::dvec3(aa.linearVelocity)+
                            glm::cross(glm::dvec3(aa.angularVelocity),arm(aa,true));
                        const auto vb=glm::dvec3(bb.linearVelocity)+
                            glm::cross(glm::dvec3(bb.angularVelocity),arm(bb,false));
                        if (glm::dot(va-vb,glm::dvec3(c.normal)) < -kMk2ImpactApproach)
                            current.hit=from;
                    }
                    immediate=immediate || current.hit==from;
                }
                if (immediate) {
                    lazyDeferred.clear();
                    for (std::size_t n=0;n<visits;++n) {
                        const auto slot = sparse ? dirty[n] : n;
                        const auto index=pending[slot];
                        const auto& current=lazyCurrent[n];
                        if (current.ready && current.hit!=from) {
                            auto& pair=pairs[index];
                            // request() used to rely on eager evaluate() to
                            // invalidate an old heap observation. A retained
                            // dirty future must not leave that entry visible.
                            ++pair.version;pair.found=false;pair.evaluated=false;
                            // Unpublished pairs can borrow the evaluation key.
                            // Never carry this state across evaluate() or a pass.
                            if (reuseDeferred) {
                                pair.deferred = true;
                                pair.deferredTouching = current.touching;
                                pair.from = from;
                                pair.revisionA = bodies[pair.key[0]].impactTrajectoryRevision;
                                pair.revisionB = bodies[pair.key[1]].impactTrajectoryRevision;
                            }
                            pair.pendingSlot = sparse ? slot : lazyDeferred.size();
                            if (!sparse) lazyDeferred.push_back(index);
                        } else {
                            if (sparse) {
                                pending[slot] = hole;
                                ++holes;
                            }
                            pairs[index].queued=false;
                            evaluate(index,from,current.ready?&current:nullptr);
                        }
                    }
                    lazyDeferredFrom=from;
                    if (!sparse) pending.swap(lazyDeferred);
                    retained=pending.size();
                    lazyDeferredFutures+=retained-holes;
                    ++lazyImmediateFlushes;
                    dirty.clear();
                    return;
                }
            }
            retained=0;
            dirty.clear();
            // Snapshot geometry preparation only. The pending order, bodies,
            // trajectories, response state and heap stay frozen until all query
            // lanes have joined. Unsupported pairs retain the serial path.
            // Keep observer and specialised arrival schedules intact. Normal
            // batches share the initial contact budget. Excess stays serial.
            constexpr std::size_t diagnosticRoots=256;
            const auto maximumQueryRoots = reuseDeferred ? kMaxInitialContactPairs : diagnosticRoots;
            queryPositions.clear();
            const auto batchShape=[&](const Shape& shape){
                if(shape.asset)return false;
                if(shape.type==ShapeType::Box || nativeSphere(shape))return true;
                return shape.type==ShapeType::CompoundBoxes&&!shape.boxes.empty()&&
                    std::all_of(shape.boxes.begin(),shape.boxes.end(),[](const auto& child){
                        return child.type==ShapeType::Box&&!child.asset&&
                            child.rotation==glm::quat(1,0,0,0);
                    });
            };
            // Only immutable standalone hulls held by frozen bodies. Keep owner-only
            // observations, paged geometry and specialised arrival paths serial.
            const auto batchPair=[&](const Shape& a,const Shape& b, const RootObservation& start) {
                // Only native, certain standalone starts can reach this branch
                // ready. Immediate responses remain on the owner above.
                if (a.type == ShapeType::Capsule || b.type == ShapeType::Capsule)
                    return reuseDeferred && start.ready && start.hit != from;
                if (!a.asset && !b.asset) return batchShape(a) && batchShape(b);
                const auto supported=[](const Shape& s) {
                    if (!s.asset) return s.type == ShapeType::Box;
                    return s.type == ShapeType::ConvexHull && s.asset->convex &&
                           !s.asset->acquirePage && s.boxes.empty();
                };
                return reuseDeferred && supported(a) && supported(b);
            };
            const bool mayBatch=requestedQueryLanes>1&&contactJobs&&
                !contactJobs->IsShutDown()&&contactJobLanes>1&&!searchObserver&&
                std::fegetround()==FE_TONEAREST&&pendingCount>=8;
            unsigned lanes=1;
            std::vector<PhysicsWorld::CollisionSearchSample> debugSearches;
            if(mayBatch){
                queryPositions.reserve(std::min(maximumQueryRoots,pendingCount));
                for(std::size_t n=0;n<pendingCount&&queryPositions.size()<maximumQueryRoots;++n){
                    const auto& pair=pairs[pending[n]];
                    const auto a=pair.key[0],b=pair.key[1];
                    if(active(pair)&&CanRespond(a,b)&&batchPair(bodies[a].shape,bodies[b].shape,lazyCurrent[n])&&
                       !(pair.evaluated&&pair.revisionA==bodies[a].impactTrajectoryRevision&&
                         pair.revisionB==bodies[b].impactTrajectoryRevision))
                        queryPositions.push_back(n);
                }
                if(queryPositions.size()>=8)
                    lanes=std::min({requestedQueryLanes,contactJobLanes,
#if defined(JUDAS_EXPERIMENTAL_CHALLENGER)
                                    contactJobs->WorkerCount()+1,
                                    unsigned(queryPositions.size() / (fineQueryBatch ? 2 : 4))});
#else // JUDAS_EXPERIMENTAL_CHALLENGER
                                    contactJobs->WorkerCount()+1,unsigned(queryPositions.size()/4)});
#endif // JUDAS_EXPERIMENTAL_CHALLENGER
            }
            if(lanes>1){
                const auto frozenStart=work.active?Clock::now():Clock::time_point{};
                observations.assign(queryPositions.size(),RootObservation{});
                if(debugObserver)debugSearches.resize(queryPositions.size());
                if(ccdQueryStorage.size()<lanes)ccdQueryStorage.resize(lanes);
                endpoints.clear();
                endpoints.reserve(2 * queryPositions.size());
                for (const auto position : queryPositions) {
                    const auto& key=pairs[pending[position]].key;
                    endpoints.push_back(key[0]);
                    endpoints.push_back(key[1]);
                }
                for(unsigned lane=0;lane<lanes;++lane){
                    if(!ccdQueryStorage[lane])ccdQueryStorage[lane]=std::make_unique<CCDQueryStorage>();
                    ccdQueryStorage[lane]->ResetPairBatch(endpoints.data(),endpoints.size());
                    ccdQueryStorage[lane]->work.active=work.active;
                }
                std::array<InitialGeometryDiagnostics,4> laneDiagnostics{};
                std::array<std::size_t,4> laneRoots{};
                std::atomic<std::size_t> cursor{0};
#if defined(JUDAS_EXPERIMENTAL_CHALLENGER)
                std::vector<std::size_t> workOrder;
                if (expensiveRootsFirst) {
                    workOrder.resize(queryPositions.size());
                    for (std::size_t n = 0; n < queryPositions.size(); ++n) workOrder[n] = n;
                    const auto cost = [&](std::size_t n) {
                        return pairs[pending[queryPositions[n]]].geometryEstimate;
                    };
                    // Scheduling order only. Observations still belong to
                    // their original query position and publish in pair order.
                    std::sort(workOrder.begin(), workOrder.begin() + queryPositions.size(),
                        [&](std::size_t a, std::size_t b) {
                            const auto costA = cost(a), costB = cost(b);
                            return costA == costB ? a < b : costA > costB;
                        });
                }
#endif // JUDAS_EXPERIMENTAL_CHALLENGER
                const auto run=[&](unsigned lane){
                    // A pool created under a different rounding mode must not
                    // change geometry results. The owner can drain its work.
                    if(std::fegetround()!=FE_TONEAREST)return;
                    auto& scratch=*ccdQueryStorage[lane];
                    CCDQuery query(*this,scratch);
#if defined(JUDAS_EXPERIMENTAL_CHALLENGER)
                    // Both rigid and yielding runs borrow only enclosures
                    // published by the owner of this frozen batch.
                    query.borrowFrozenSweepBounds=clock!=nullptr;
#endif // JUDAS_EXPERIMENTAL_CHALLENGER
                    query.impactQueryAnchorTime=from;
                    const auto contactsBefore=GetContactGeometryDiagnostics();
                    const auto cookedBefore=GetCollisionGeometryStats();
                    const auto compute=[&](std::size_t n){
#if defined(JUDAS_EXPERIMENTAL_CHALLENGER)
                        auto& pair=pairs[pending[queryPositions[n]]];
                        const auto geometryBefore = scratch.stats.impactSearchIterations +
                            scratch.stats.impactSamplingTests;
#else // JUDAS_EXPERIMENTAL_CHALLENGER
                        const auto& pair=pairs[pending[queryPositions[n]]];
#endif // JUDAS_EXPERIMENTAL_CHALLENGER
                        const auto [a,b,pa,pb]=pair.key;
                        auto& result=observations[n];
                        const auto debugBegan=debugObserver?Clock::now():Clock::time_point{};
                        PhysicsWorld::StepStats debugBefore{};if(debugObserver)debugBefore=scratch.stats;
                        const auto& prepared = lazyCurrent[queryPositions[n]];
                        const bool knownStart = reuseBatchStart && prepared.ready;
                        result.touching = knownStart ? prepared.touching :
                            query.PairTouches(a,b,int(pa),int(pb),from);
                        result.hit=double(dt)+1;
                        if (knownStart && prepared.hit == from) result.hit = from;
                        if (!knownStart && result.touching) {
                            const auto manifold=query.PairAt(a,b,int(pa),int(pb),from,0);
                            const auto aa=PoseAt(a,from),bb=PoseAt(b,from);
                            for(int k=0;k<manifold.count;++k){
                                const auto& c=manifold.points[k];
                                const auto arm=[&](const RigidBody& body,bool first){
                                    if(!c.hasLocalAnchors)return glm::dvec3(c.point)-glm::dvec3(body.position);
                                    const auto local=first?c.localAnchorA:c.localAnchorB;
                                    return (first?c.anchorAInWorldFrame:c.anchorBInWorldFrame)
                                        ?local:ContactRotation(body.orientation)*local;
                                };
                                const auto va=glm::dvec3(aa.linearVelocity)+
                                    glm::cross(glm::dvec3(aa.angularVelocity),arm(aa,true));
                                const auto vb=glm::dvec3(bb.linearVelocity)+
                                    glm::cross(glm::dvec3(bb.angularVelocity),arm(bb,false));
                                if(glm::dot(va-vb,glm::dvec3(c.normal)) < -kMk2ImpactApproach)
                                    result.hit=from;
                            }
                        }
                        if (result.hit != from) {
                            result.hit = query.ImpactTime(a,b,int(pa),int(pb),from,dt,0,false,nullptr,
                                knownStart ? std::optional<bool>(prepared.touching) : std::nullopt);
                        }
                        if(debugObserver){auto& trace=debugSearches[n];trace.a=MakeHandle(a).id;trace.b=MakeHandle(b).id;trace.partA=pa;trace.partB=pb;trace.revisionA=bodies[a].impactTrajectoryRevision;trace.revisionB=bodies[b].impactTrajectoryRevision;trace.typeA=trace.typeB=ShapeType::Box;trace.compoundA=bodies[a].shape.type==ShapeType::CompoundBoxes;trace.compoundB=bodies[b].shape.type==ShapeType::CompoundBoxes;trace.start=from;trace.finish=dt;trace.hit=result.hit;trace.startContact=result.touching?1:0;trace.milliseconds=MillisecondsBetween(debugBegan,Clock::now());trace.queries=scratch.stats.impactQueries-debugBefore.impactQueries;trace.iterations=scratch.stats.impactSearchIterations-debugBefore.impactSearchIterations;trace.samplingTests=scratch.stats.impactSamplingTests-debugBefore.impactSamplingTests;trace.fallbacks=scratch.stats.impactSamplingFallbacks-debugBefore.impactSamplingFallbacks;}
#if defined(JUDAS_EXPERIMENTAL_CHALLENGER)
                        if (expensiveRootsFirst)
                            pair.geometryEstimate = scratch.stats.impactSearchIterations +
                                scratch.stats.impactSamplingTests - geometryBefore;
#endif // JUDAS_EXPERIMENTAL_CHALLENGER
                        result.ready=true;
                        ++laneRoots[lane];
                    };
                    try{
                        for(;;){
                            const auto n=cursor.fetch_add(1,std::memory_order_relaxed);
                            if(n>=queryPositions.size())break;
#if defined(JUDAS_EXPERIMENTAL_CHALLENGER)
                            compute(expensiveRootsFirst ? workOrder[n] : n);
#else // JUDAS_EXPERIMENTAL_CHALLENGER
                            compute(n);
#endif // JUDAS_EXPERIMENTAL_CHALLENGER
                        }
                    }catch(...){
                        AddContactDiagnostics(laneDiagnostics[lane].contacts,GetContactGeometryDiagnostics(),contactsBefore);
                        AddCookedDiagnostics(laneDiagnostics[lane].cooked,GetCollisionGeometryStats(),cookedBefore);
                        throw;
                    }
                    AddContactDiagnostics(laneDiagnostics[lane].contacts,GetContactGeometryDiagnostics(),contactsBefore);
                    AddCookedDiagnostics(laneDiagnostics[lane].cooked,GetCollisionGeometryStats(),cookedBefore);
                };
                std::array<JobHandle,3> handles{};
                unsigned handleCount=0;
                std::exception_ptr error;
                try{
                    for(unsigned lane=1;lane<lanes;++lane){
                        auto handle=contactJobs->Submit([&,lane](JobContext&){run(lane);},
                            JobPriority::High,"Physics frozen pair queries");
                        if(handle.IsValid())handles[handleCount++]=handle;
                    }
                }catch(...){error=std::current_exception();}
                try{run(0);}catch(...){if(!error)error=std::current_exception();}
                for(unsigned n=0;n<handleCount;++n)
                    if(contactJobs->StateOf(handles[n])==JobState::Queued)contactJobs->Cancel(handles[n]);
                std::string workerError;
                bool failed=false;
                for(unsigned n=0;n<handleCount;++n){
                    if(contactJobs->Wait(handles[n])==JobState::Failed){
                        failed=true;workerError=contactJobs->ErrorOf(handles[n]);
                    }
                    contactJobs->Forget(handles[n]);
                }
                // All captured outputs and scratch are now exclusively owned.
                if(error)std::rethrow_exception(error);
                if(failed)throw std::runtime_error(workerError.empty()?"frozen pair query failed":workerError);
                std::size_t helperRoots=0;
                for(unsigned lane=0;lane<lanes;++lane){
                    const auto& s=*ccdQueryStorage[lane];
                    impactPoseEvaluations+=s.impactPoseEvaluations;impactPoseReuses+=s.impactPoseReuses;
                    impactOrientationBuilds+=s.impactOrientationBuilds;impactTruthRequests+=s.impactTruthRequests;
                    impactTruthReuses+=s.impactTruthReuses;impactBoundsRejected+=s.impactBoundsRejected;
                    impactActualBoundsRejected+=s.impactActualBoundsRejected;
                    cacheCounters.orientationHits+=s.cacheCounters.orientationHits;
                    cacheCounters.orientationRebuilds+=s.cacheCounters.orientationRebuilds;
                    cacheCounters.boundHits+=s.cacheCounters.boundHits;cacheCounters.boundRebuilds+=s.cacheCounters.boundRebuilds;
                    cacheCounters.shapeRebuilds+=s.cacheCounters.shapeRebuilds;
                    cacheCounters.allocations+=s.cacheCounters.allocations;cacheCounters.allocatedBytes+=s.cacheCounters.allocatedBytes;
                    const auto mergeSample=[](auto& into,const auto& value){into.calls+=value.calls;into.nanoseconds+=value.nanoseconds;};
                    mergeSample(work.toi,s.work.toi);mergeSample(work.geometry,s.work.geometry);
                    mergeSample(work.advance,s.work.advance);mergeSample(work.sampling,s.work.sampling);mergeSample(work.preparation,s.work.preparation);
                    work.segmentVisits+=s.work.segmentVisits;work.segmentKnots+=s.work.segmentKnots;work.segmentAllocations+=s.work.segmentAllocations;
                    stats.impactQueries+=s.stats.impactQueries;stats.impactSearchIterations+=s.stats.impactSearchIterations;
                    stats.impactPeakIterations=std::max(stats.impactPeakIterations,s.stats.impactPeakIterations);
                    stats.impactSearchLimit+=s.stats.impactSearchLimit;stats.impactUncertifiedAdvances+=s.stats.impactUncertifiedAdvances;
                    stats.impactSearchStalls+=s.stats.impactSearchStalls;stats.impactSamplingFallbacks+=s.stats.impactSamplingFallbacks;
                    stats.impactSamplingTests+=s.stats.impactSamplingTests;stats.impactSamplingResolutionCaps+=s.stats.impactSamplingResolutionCaps;
                    stats.impactSamplingMaxInterval=std::max(stats.impactSamplingMaxInterval,s.stats.impactSamplingMaxInterval);
                    if(lane){
                        helperRoots+=laneRoots[lane];
                        AddContactDiagnostics(parallelContactDiagnostics,laneDiagnostics[lane].contacts);
                        AddCookedDiagnostics(parallelCookedDiagnostics,laneDiagnostics[lane].cooked);
                    }
                }
                usedQueryLanes=std::max(usedQueryLanes,lanes);
                helperQueryJobs+=handleCount;helperQueryRoots+=helperRoots;
                ownerQueryRoots+=laneRoots[0];frozenQueryRoots+=queryPositions.size();
                largestBatch = std::max(largestBatch,queryPositions.size());
                if(work.active)frozenQueryWallNanoseconds+=std::uint64_t(
                    std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now()-frozenStart).count());
            }
            // Preserve the original pending order, including unsupported pairs.
            // Publication/response never depend on worker completion order.
            std::size_t nextObservation=0;
            for(std::size_t n=0;n<pendingCount;++n){
                const auto index=pending[n];
                const RootObservation* observation=nullptr;
                if(lanes>1&&nextObservation<queryPositions.size()&&queryPositions[nextObservation]==n){
                    if(observations[nextObservation].ready){observation=&observations[nextObservation];if(debugObserver)DebugSearch(debugSearches[nextObservation]);}
                    ++nextObservation;
                }
                pairs[index].queued=false;
                const auto& start = lazyCurrent[n];
                evaluate(index,from,observation,start.ready && start.hit!=from ? &start : nullptr);
            }
            pending.clear();
        };
        const auto addBodyPair = [&](unsigned slot, unsigned other, double at) {
            if (slot == other || !CanRespond(slot, other) || bodies[slot].sensor ||
                bodies[other].sensor || bodies[slot].queryOnly || bodies[other].queryOnly ||
                (!movable(slot) && !movable(other)))
                return;
            const auto a = std::min(slot, other), b = std::max(slot, other);
            if ((!eligible[a] || held[a]) && (!eligible[b] || held[b]))
                return;
            if (!RemainingImpactBound(a, at, dt).Overlaps(RemainingImpactBound(b, at, dt)))
                return;
            if (work.active)
                ++work.ccdCandidatePairs;
            for (int pa = 0; pa < PrimitiveCount(bodies[a].shape); ++pa)
                for (int pb = 0; pb < PrimitiveCount(bodies[b].shape); ++pb) {
                    const Key key{a, b, unsigned(pa), unsigned(pb)};
                    auto found = lookup.find(key);
                    std::size_t index;
                    if (found == lookup.end()) {
                        index = pairs.size();
                        lookup.emplace(key, index);
                        PendingPair pair;
                        pair.key = key;
                        pairs.push_back(pair);
                        incident[a].push_back(index);
                        incident[b].push_back(index);
                    } else
                        index = found->second;
                    request(index);
                }
        };
        const auto discover = [&](unsigned slot, double at) {
            const auto bound = RemainingImpactBound(slot, at, dt);
            const auto &source = ImpactCandidates(slot, bound);
            std::vector<unsigned> nearby(source.begin(), source.end());
            // The world tree owns static geometry; this interval's motion index
            // owns redirected dynamic futures, updated before discovering pairs.
            futureIndex.Query(bound,
                              [&](int proxy) { nearby.push_back(futureIndex.UserData(proxy)); });
            std::sort(nearby.begin(), nearby.end());
            nearby.erase(std::unique(nearby.begin(), nearby.end()), nearby.end());
            for (auto other : nearby)
                addBodyPair(slot, other, at);
        };
        for (auto slot : aliveSlots)
            if (eligible[slot])
                discover(slot, 0);
        flush(0);
        const auto nextPair = [&]() -> std::optional<std::size_t> {
            auto first=frontPair();
            // A strictly-future dirty pair can wait only while an exact
            // current-time response is ready. Complete all retained roots
            // before the frontier may advance, preserving their original
            // episode start and the existing time/key ordering.
            if (!pending.empty() &&
                (!first || pairs[*first].hit!=lazyDeferredFrom)) {
                flush(lazyDeferredFrom);
                first=frontPair();
                if (!pending.empty() && (!first || pairs[*first].hit!=lazyDeferredFrom))
                    throw std::logic_error("deferred future query crossed its frontier barrier");
            }
            if (first) queue.pop();
            return first;
        };
#if defined(JUDAS_EXPERIMENTAL_CHALLENGER)
        #include "ChallengerArrival.inl"
#endif // JUDAS_EXPERIMENTAL_CHALLENGER
#if defined(JUDAS_EXPERIMENTAL_CHALLENGER)
        const auto advanceHullClock=[&](double at) {
            if (!advanceClockEndpoint(at) || at==dt) return false;
            ++clock->arrivalSplits;
            retime(clockSlot,at,false);
            publishFuture(clockSlot,at);
            for (auto pair:incident[clockSlot]) request(pair);
            discover(clockSlot,at);
            flush(at);
            return true;
        };
        #include "WorldMk2PlasticArrival.inl"
        const auto advanceToArrival=[&](std::size_t index) {
            const auto key=pairs[index].key;
            if (!clock || (key[0]!=clockSlot && key[1]!=clockSlot)) return false;
            return advanceHullClock(pairs[index].hit);
        };
#endif
        const auto resolve = [&](std::size_t index, bool terminal) {
            const auto key = pairs[index].key;
            const auto a = key[0], b = key[1];
            const auto at = pairs[index].hit;
#if defined(JUDAS_EXPERIMENTAL_CHALLENGER)

            const bool traceHullHard=clock && clock->trace && (a==clockSlot || b==clockSlot) &&
                MakeHandle(a==clockSlot?b:a).id==clock->barrier.id;
            const auto preHard=traceHullHard ? PoseAt(clockSlot,at) : RigidBody{};
#endif
            if(debugObserver){debugContacts.clear();debugPredictionVersion=pairs[index].version;}
            if(debugObserver)DebugPoint(PhysicsWorld::DebugPhase::ToiSelected,at,a,b,key[2],key[3],0,0,false,false,queue.size());
#if defined(JUDAS_EXPERIMENTAL_CHALLENGER)
            // A material response is one result of the chosen native arrival.
            // The fallback has no shape, support or impulse publication.
            if (auto material=solvePlasticArrival(index,at,terminal)) {
                publishPlasticArrival(std::move(*material));
                return;
            }
#endif
#if defined(JUDAS_EXPERIMENTAL_CHALLENGER)
            auto crush=tryChallengerArrival(key,at,terminal);
            if(crush)publishChallengerArrival(*crush,key);
#endif // JUDAS_EXPERIMENTAL_CHALLENGER
            pairs[index].found = false;
            ++stats.impactEvents;
            if (work.active) {
                ++work.ccdEvents;
                work.ccdRepeatedEventTimes += at == previousEventTime;
                work.ccdPeakMovers = std::max(work.ccdPeakMovers, eligibleCount);
            }
            previousEventTime = at;
            std::vector<unsigned> changed;
            // Preserve sequential elastic impulse propagation. A newly arriving
            // pair uses the existing binary impact law; only a pair that closes
            // again at this same instant requires a coupled contact closure.
#if defined(JUDAS_EXPERIMENTAL_CHALLENGER)
            bool resolved = crush.has_value();
            if (crush) changed={crush->slot,crush->wall};
#else
            bool resolved = false;
#endif
            if (changed.empty() && !terminal && hullArrival && hullArrival->owner == this && !hullArrival->attempted &&
                (a == hullArrival->slot || b == hullArrival->slot) &&
                !bodies[a == hullArrival->slot ? b : a].HasMotion()) {
                hullArrival->attempted = true;
                resolved = Mk2ResolveArrivalBatch(a, b, int(key[2]), int(key[3]), at, changed,
                    futureIndex,
#if defined(JUDAS_EXPERIMENTAL_CHALLENGER)
                    nullptr,
#endif
                    hullArrival);
            }
            if (changed.empty() && pairs[index].lastResolved == at)
                resolved = Mk2ResolveArrivalBatch(a, b, int(key[2]), int(key[3]), at, changed,
                                                  futureIndex);
            if (changed.empty()) {
                changed = {a, b};
                resolved = Mk2ResolveArrival(a, b, int(key[2]), int(key[3]), at);
            }
#if defined(JUDAS_EXPERIMENTAL_CHALLENGER)
            if (traceHullHard) {
                const auto& after=bodies[clockSlot].rigidBody;
                std::fprintf(stderr,"HULL-HARD at=%.9f part=%u vz=%.8f resolved=%d "
                    "pre_v=%.6f,%.6f,%.6f post_v=%.6f,%.6f,%.6f "
                    "pre_w=%.6f,%.6f,%.6f post_w=%.6f,%.6f,%.6f\n",at,
                    key[a==clockSlot?2:3],double(after.linearVelocity.z),int(resolved),
                    double(preHard.linearVelocity.x),double(preHard.linearVelocity.y),double(preHard.linearVelocity.z),
                    double(after.linearVelocity.x),double(after.linearVelocity.y),double(after.linearVelocity.z),
                    double(preHard.angularVelocity.x),double(preHard.angularVelocity.y),double(preHard.angularVelocity.z),
                    double(after.angularVelocity.x),double(after.angularVelocity.y),double(after.angularVelocity.z));
            }
#endif
            if (resolved && !terminal && !stopEndpoints.empty() && at < stepDuration)
                finishStops(changed, at);
            pairs[index].lastResolved = at;
            std::vector<unsigned> slideCandidates;
            for (auto slot : changed) {
                if (!movable(slot))
                    continue;
                if (bodies[slot].sleeping)
                    Wake(slot);
                if (!eligible[slot]) {
                    eligible[slot] = 1;
                    ++eligibleCount;
                }
                auto &arrivals = arrivalCounts ? (*arrivalCounts)[slot] : localArrivals[slot];
                const bool newInstant = lastArrival[slot] != at;
                const bool stop = held[slot] || terminal || !resolved;
                if (stop && !held[slot]) {
                    ++stats.impactSafetyFallback;
                    if (!resolved)
                        ++stats.impactResponseHolds;
                    else {
                        ++stats.impactEventCapFallback;
                        ++stats.impactStepCapHolds;
                    }
                } else if (!stop && newInstant) {
                    ++arrivals;
                }
                lastArrival[slot] = at;
                glm::vec3 safeSlide(0);
                const auto boundary = slot == a ? b : a;
                // An exhausted work guard still permits a separately certified
                // tangent path. Keep the normal hold and its telemetry; the
                // complete projected sweep below must prove clearance first.
                if (stop && resolved && (slot == a || slot == b) &&
                    bodies[slot].shape.type == ShapeType::Sphere &&
                    bodies[slot].shape.pivotOffset == glm::vec3(0) &&
                    !bodies[boundary].HasMotion() &&
                    bodies[boundary].shape.type == ShapeType::Box) {
                    const auto contact = PairAt(a, b, int(key[2]), int(key[3]), at, 1e-3f);
                    if (contact.count && !contact.uncertain) {
                        const auto n = glm::normalize(contact.points[0].normal);
                        bool planar = true;
                        for (int k = 1; k < contact.count; ++k)
                            planar = planar && glm::dot(n, contact.points[k].normal) > .99999f;
                        if (planar) {
                            const auto velocity = bodies[slot].rigidBody.linearVelocity;
                            safeSlide = velocity - n * glm::dot(n, velocity);
                        }
                    }
                }
#if defined(JUDAS_EXPERIMENTAL_CHALLENGER)
                const double motionTime=crush&&crush->slot==slot?crush->finish:at;
                retime(slot, motionTime, stop, resolved, safeSlide);
#else // JUDAS_EXPERIMENTAL_CHALLENGER
                retime(slot, at, stop, resolved, safeSlide);
#endif // JUDAS_EXPERIMENTAL_CHALLENGER
                held[slot] = stop;
                publishFuture(slot, at);
                if (stop && safeSlide != glm::vec3(0))
                    slideCandidates.push_back(slot);
            }
            // All participants now own their new ledgers and delta proxies.
            // A fallback slide must not certify itself against stale futures.
            for (auto slot : slideCandidates) {
                certifySlide(slot, at);
                publishFuture(slot, at);
            }
            if (!resolved || terminal)
                for (auto slot : {a, b})
                    if (bodies[slot].isKinematic)
                        held[slot] = 1;
            std::vector<std::size_t> affected;
            for (auto slot : changed)
                if (movable(slot))
                    affected.insert(affected.end(), incident[slot].begin(), incident[slot].end());
            std::sort(affected.begin(), affected.end());
            affected.erase(std::unique(affected.begin(), affected.end()), affected.end());
            if (work.active) {
                work.ccdResweepVisits += affected.size();
                work.ccdAffectedSweeps += affected.size();
            }
            for (auto pair : affected)
                request(pair);
            for (auto slot : changed)
                if (movable(slot))
                    discover(slot, at);
            if(debugObserver)DebugPoint(PhysicsWorld::DebugPhase::TrajectoriesPublished,at,a,b,key[2],key[3],0,changed.size(),false,resolved,queue.size());
            flush(at);
            // Retire stale heap observations without changing event order. Storage
            // stays proportional to the current pair set, not the event history.
            if (queue.size() > 4 * pairs.size() + 64) {
                ArrivalQueue fresh;
                for (std::size_t n = 0; n < pairs.size(); ++n) {
                    const auto &p = pairs[n];
                    if (p.found && active(p))
                        fresh.emplace(p.hit, p.key, n, p.version);
                }
                queue.swap(fresh);
            }
        };
        unsigned events = eventCount ? *eventCount : 0;
        while (events < kMk2ArrivalsPerStep) {
            const auto next = nextPair();
            if (!next)
                break;
            ++events;
            if (eventCount)
                ++*eventCount;
#if defined(JUDAS_EXPERIMENTAL_CHALLENGER)
            if (advanceToArrival(*next)) continue;
#endif
            resolve(*next, false);
        }
        for (std::size_t retired = 0; retired < aliveSlots.size(); ++retired) {
            const auto next = nextPair();
            if (!next)
                break;
#if defined(JUDAS_EXPERIMENTAL_CHALLENGER)
            if (advanceToArrival(*next)) continue;
#endif
            resolve(*next, true);
        }
#if defined(JUDAS_EXPERIMENTAL_CHALLENGER)
        advanceHullClock(dt);
#endif
        JUDAS_PROFILE_COUNTER("Physics CCD reused starts",double(reusedStarts),ProfileCounterMode::Sum);
        JUDAS_PROFILE_COUNTER("Physics CCD prepared search starts",double(preparedStarts),ProfileCounterMode::Sum);
        JUDAS_PROFILE_COUNTER("Physics CCD largest frozen batch",double(largestBatch),ProfileCounterMode::Maximum);
        JUDAS_PROFILE_COUNTER("Physics CCD lazy deferred futures",double(lazyDeferredFutures),
                              ProfileCounterMode::Sum);
        JUDAS_PROFILE_COUNTER("Physics CCD lazy immediate flushes",double(lazyImmediateFlushes),
                              ProfileCounterMode::Sum);
        if(requestedQueryLanes>1){
            // Publish once per pass, not per resweep: dense crashes must not
            // flood the profiler merely because helpers completed more work.
            JUDAS_PROFILE_COUNTER("Physics CCD query worker lanes",usedQueryLanes,ProfileCounterMode::Maximum);
            JUDAS_PROFILE_COUNTER("Physics CCD query helper jobs",double(helperQueryJobs),ProfileCounterMode::Sum);
            JUDAS_PROFILE_COUNTER("Physics CCD query helper roots",double(helperQueryRoots),ProfileCounterMode::Sum);
            JUDAS_PROFILE_COUNTER("Physics CCD query owner roots",double(ownerQueryRoots),ProfileCounterMode::Sum);
            JUDAS_PROFILE_COUNTER("Physics CCD query frozen roots",double(frozenQueryRoots),ProfileCounterMode::Sum);
            JUDAS_PROFILE_COUNTER("Physics CCD query frozen batch wall ms",double(frozenQueryWallNanoseconds)*1e-6,ProfileCounterMode::Sum);
            JUDAS_PROFILE_COUNTER("Physics CCD query scratch bytes",double(CCDQueryBytes()),ProfileCounterMode::Latest);
        }
        JUDAS_PROFILE_COUNTER("Physics CCD frontier outlier proxies", double(futureProxyPeak),
                              ProfileCounterMode::Maximum);
        JUDAS_PROFILE_COUNTER("Physics CCD frontier pair records", double(pairs.size()),
                              ProfileCounterMode::Maximum);
        JUDAS_PROFILE_COUNTER("Physics CCD frontier queue peak", double(queuePeak),
                              ProfileCounterMode::Maximum);
        JUDAS_PROFILE_COUNTER(
            "Physics CCD frontier record and queue payload bytes",
            double(pairs.capacity() * sizeof(PendingPair) + queuePeak * sizeof(Entry)),
            ProfileCounterMode::Maximum);
    }
}
