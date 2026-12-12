#pragma once
#include "WorldInternal.h"

// Bounded exact observations: associativity changes retention, never keys or
// contact/search semantics. Tiny diagnostic tables remain valid too.
namespace JudasPhysicsDetail {
template<class Entry, class Match>
Entry& SelectImpactMemo(std::vector<Entry>& entries, std::uint64_t hash,
                        std::uint64_t epoch, std::uint64_t& clock, Match match) {
    constexpr std::size_t ways=2;
    const auto width=std::min(ways,entries.size());
    const auto buckets=entries.size()/width;
    const auto begin=(hash%buckets)*width;
    auto* victim=&entries[begin];
    for(std::size_t i=0;i<width;++i) {
        auto& candidate=entries[begin+i];
        if(candidate.epoch==epoch && match(candidate)) {
            candidate.lastUse=++clock;return candidate;
        }
        if(candidate.epoch!=epoch ||
           (victim->epoch==epoch && candidate.lastUse<victim->lastUse))victim=&candidate;
    }
    victim->lastUse=++clock;return *victim;
}
}

// Private CCD observations. No body, motion ledger, contact history, event
// frontier or solver state is owned or published by a query. A lane borrows a
// frozen world and owns its derived samples and diagnostics until joined.
struct PhysicsWorld::Impl::CCDQueryStorage {
    std::vector<ImpactPoseSample> impactPoseSamples{};
    std::vector<ImpactPoseSample> impactAnchorSamples{};
    std::size_t impactPoseEvaluations{};
    std::size_t impactPoseReuses{};
    std::size_t impactOrientationBuilds{};
    std::size_t impactTruthRequests{};
    std::size_t impactTruthReuses{};
    std::size_t impactBoundsRejected{};
    std::size_t impactActualBoundsRejected{};
    PhysicsWorld::StepStats stats{};
    WorkDiagnostics work{};
    CacheCounters cacheCounters{};
    void ResetCounters() {
        stats = {};
        work = {};
        cacheCounters = {};
        impactPoseEvaluations = impactPoseReuses = impactOrientationBuilds = 0;
        impactTruthRequests = impactTruthReuses = impactBoundsRejected = impactActualBoundsRejected = 0;
    }
    static void Invalidate(ImpactPoseSample& sample) {
        sample.time = sample.boundStart = std::numeric_limits<double>::quiet_NaN();
        sample.tightValid = false;
    }
    void Reset() {
        ResetCounters();
        for (auto* samples : {&impactPoseSamples, &impactAnchorSamples})
            for (auto& sample : *samples) Invalidate(sample);
    }
    void ResetPairBatch(const unsigned* slots, std::size_t count) {
        // Every lane can claim any root, but a root only samples its two
        // endpoints. Newly grown samples are invalid by construction.
        if (count >= impactPoseSamples.size()) return Reset();
        ResetCounters();
        for (auto* samples : {&impactPoseSamples, &impactAnchorSamples})
            for (std::size_t i=0; i<count; ++i)
                if (slots[i] < samples->size()) Invalidate((*samples)[slots[i]]);
    }
};

struct PhysicsWorld::Impl::CCDQuery {
    const Impl& world;
    Impl* serialWorld;
    const std::vector<Body>& bodies;
    double impactQueryAnchorTime;
#if defined(JUDAS_EXPERIMENTAL_CHALLENGER)
    bool borrowFrozenSweepBounds = false;
#endif // JUDAS_EXPERIMENTAL_CHALLENGER
    std::vector<ImpactPoseSample>& impactPoseSamples;
    std::vector<ImpactPoseSample>& impactAnchorSamples;
    std::size_t& impactPoseEvaluations;
    std::size_t& impactPoseReuses;
    std::size_t& impactOrientationBuilds;
    std::size_t& impactTruthRequests;
    std::size_t& impactTruthReuses;
    std::size_t& impactBoundsRejected;
    std::size_t& impactActualBoundsRejected;
    std::size_t ownerAnchorBorrows = 0;
    PhysicsWorld::StepStats& stats;
    WorkDiagnostics& work;
    CacheCounters& cacheCounters;
    explicit CCDQuery(Impl& owner)
        : world(owner), serialWorld(&owner), bodies(owner.bodies),
          impactQueryAnchorTime(owner.impactQueryAnchorTime),
          impactPoseSamples(owner.impactPoseSamples),
          impactAnchorSamples(owner.impactAnchorSamples),
          impactPoseEvaluations(owner.impactPoseEvaluations),
          impactPoseReuses(owner.impactPoseReuses),
          impactOrientationBuilds(owner.impactOrientationBuilds),
          impactTruthRequests(owner.impactTruthRequests),
          impactTruthReuses(owner.impactTruthReuses),
          impactBoundsRejected(owner.impactBoundsRejected),
          impactActualBoundsRejected(owner.impactActualBoundsRejected),
          stats(owner.stats),
          work(owner.work),
          cacheCounters(owner.cacheCounters) {}
    CCDQuery(const Impl& owner, CCDQueryStorage& scratch)
        : world(owner), serialWorld(nullptr), bodies(owner.bodies),
          impactQueryAnchorTime(owner.impactQueryAnchorTime),
          impactPoseSamples(scratch.impactPoseSamples),
          impactAnchorSamples(scratch.impactAnchorSamples),
          impactPoseEvaluations(scratch.impactPoseEvaluations),
          impactPoseReuses(scratch.impactPoseReuses),
          impactOrientationBuilds(scratch.impactOrientationBuilds),
          impactTruthRequests(scratch.impactTruthRequests),
          impactTruthReuses(scratch.impactTruthReuses),
          impactBoundsRejected(scratch.impactBoundsRejected),
          impactActualBoundsRejected(scratch.impactActualBoundsRejected),
          stats(scratch.stats),
          work(scratch.work),
          cacheCounters(scratch.cacheCounters) {}
    Impl::ImpactGeometryMemo* GeometryMemo(unsigned a,unsigned b,int pa,int pb,
        const ImpactPoseSample& aa,const ImpactPoseSample& bb,float margin) {
        if(!serialWorld || !serialWorld->impactGeometryMemoActive)return nullptr;
        ++work.geometryMemoRequests;
        const std::array<unsigned,4> pair{a,b,unsigned(pa),unsigned(pb)};
        const auto& x=aa.pose;const auto& y=bb.pose;
        const std::array<float,15> geometry{x.position.x,x.position.y,x.position.z,
            x.orientation.w,x.orientation.x,x.orientation.y,x.orientation.z,
            y.position.x,y.position.y,y.position.z,y.orientation.w,y.orientation.x,
            y.orientation.y,y.orientation.z,margin};
        std::uint64_t hash=14695981039346656037ull;
        const auto add=[&](std::uint32_t word){hash=(hash^word)*1099511628211ull;};
        for(auto word:pair)add(word);
        for(float value:geometry){std::uint32_t word;std::memcpy(&word,&value,4);add(word);}
        // Fold high floating-point bits before indexing the power-of-two table.
        hash^=hash>>33;hash*=0xff51afd7ed558ccdull;
        hash^=hash>>33;hash*=0xc4ceb9fe1a85ec53ull;hash^=hash>>33;
        auto& memo=JudasPhysicsDetail::SelectImpactMemo(serialWorld->impactGeometryMemo,hash,
            serialWorld->impactGeometryEpoch,serialWorld->impactMemoClock,[&](const auto& entry){
                return entry.pair==pair && std::memcmp(entry.geometry.data(),geometry.data(),sizeof(geometry))==0;
            });
        if(memo.epoch!=serialWorld->impactGeometryEpoch || memo.pair!=pair ||
           std::memcmp(memo.geometry.data(),geometry.data(),sizeof(geometry))!=0) {
            if(memo.epoch==serialWorld->impactGeometryEpoch)++work.geometryMemoEvictions;
            memo.epoch=serialWorld->impactGeometryEpoch;memo.pair=pair;memo.geometry=geometry;
            memo.hasManifold=memo.hasTruth=false;
        }
        return &memo;
    }
    RigidBody GeometryPoseAt(unsigned slot, double time) const {
        return world.GeometryPoseAt(slot, time);
    }
    Aabb CurrentBound(const Body& body) {
        if (serialWorld)
            return serialWorld->CurrentBound(serialWorld->bodies[&body - bodies.data()]);
        // A query may reuse already-published derived bounds, but never writes
        // the body's shared cache. The fallback uses the identical geometry.
        if (Impl::Matches(body.currentBound, body.rigidBody.position, body.rigidBody.orientation)) {
            ++cacheCounters.boundHits;
            return body.currentBound.bound;
        }
        ++cacheCounters.boundRebuilds;
        return ShapeAabb(body.shape, body.rigidBody.position, body.rigidBody.orientation);
    }
    const ImpactPoseSample& ImpactPoseAt(unsigned slot, double time);
    const Aabb& RemainingImpactBound(unsigned slot, double start, double finish);
    const Aabb& ActualImpactBound(unsigned slot, const ImpactPoseSample &pose);
    bool SimpleImpactBoundsSeparated(unsigned a, unsigned b, const ImpactPoseSample& aa,
                                     const ImpactPoseSample& bb);
    ContactManifold PairAt(unsigned a, unsigned b, int pa, int pb, double time, float margin);
    double PairPenetration(unsigned a, unsigned b, int pa, int pb, double time);
    bool PairPenetrationExceeds(unsigned a, unsigned b, int pa, int pb, double time, double target);
    bool PairTouches(unsigned a, unsigned b, int pa, int pb, double time);
    glm::vec3 DriftGenerator(unsigned slot, double time) const {
        return world.DriftGenerator(slot, time);
    }
    double PlaneDrift(unsigned a, unsigned b, int pa, int pb, double time, const glm::dvec3 &n);
    bool StaticMeshPolyPair(unsigned a, unsigned b, int pa, int pb) const {
        return world.StaticMeshPolyPair(a, b, pa, pb);
    }
    bool MeshDepthGrowthSafe(unsigned moving, unsigned meshSlot, int movingPart, int meshPart,
                             double start, double finish, const MeshFeatureBudget& budget);
    double PrimitiveFeature(unsigned slot, int part) const {
        return world.PrimitiveFeature(slot, part);
    }
    bool SpinsThroughSupport(const std::array<unsigned, 4>& key, double remaining,
                             double time = 0, bool changedVelocity = false);
    double SpinPenetrationTarget(const std::array<unsigned, 4>& key) const {
        return world.SpinPenetrationTarget(key);
    }
    double ImpactTime(unsigned a, unsigned b, int pa, int pb, double start, double finish, double target = 0, bool absoluteTarget = false,
                      const MeshFeatureBudget* episode = nullptr);
#if defined(JUDAS_EXPERIMENTAL_CHALLENGER)
    double ImpactTimeWithStartTruth(unsigned a, unsigned b, int pa, int pb, double start,
        double finish, double target, bool absoluteTarget, const MeshFeatureBudget* episode,
        std::optional<bool> touchingAtStart);

#endif // JUDAS_EXPERIMENTAL_CHALLENGER
    void EnsureImpactPoseStorage();
};
