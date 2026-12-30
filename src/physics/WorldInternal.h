#pragma once
#include "WorldConstraintBatch.h"

// Private, single-owner implementation state. Never an engine or SDK API.
// See WorldModules.md for module responsibilities and publication order.
#include "PerformanceProfiler.h"
#include "JobSystem.h"
#include <exception>
#include "PhysicsWorld.h"
#include "CollisionAsset.h"
#include "PlanarGeometry.h"
#include "CollisionGeometry.h"
#include "SaveArchive.h"
#include "PhysicsCastGeometry.h"
#include "OriginLimits.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <sstream>
#include <iomanip>
#include <cstring>
#include <tuple>
#include <utility>
#include <unordered_set>
#include <vector>

#include "Broadphase.h"
#include "OverlapPairIndex.h"
#include "CollisionShapes.h"
#include "Contacts.h"
#include "Narrowphase.h"
#include "RadialTerrain.h"
#include "RigidBody.h"
#include "RigidMotion.h"
#include "RigidMotionBounds.h"
#include "JointSolver.h"
#include <atomic>

#include "WorldProfiling.h"

namespace JudasPhysicsDetail {

inline bool FiniteVector(glm::vec3 v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}
inline bool UsableVelocity(glm::vec3 v) {
    return FiniteVector(v) && std::isfinite(glm::length(v));
}
inline bool UsableKinematicPose(const BodyTransform &pose) {
    const double norm = glm::dot(glm::dquat(pose.rotation), glm::dquat(pose.rotation));
    return FiniteVector(pose.position) && std::isfinite(norm) && norm > 1e-12 && norm < 1e12;
}
inline bool KinematicShape(const Shape &shape) {
    if (AxialShape(shape.type) || shape.type == ShapeType::Box || shape.type == ShapeType::Sphere ||
        shape.type == ShapeType::ConvexHull || shape.type == ShapeType::Planar)
        return true;
    if (shape.type != ShapeType::CompoundBoxes || shape.boxes.empty())
        return false;
    return std::all_of(shape.boxes.begin(), shape.boxes.end(), [](const auto &c) {
        return c.type == ShapeType::Box || c.type == ShapeType::Sphere ||
               c.type == ShapeType::ConvexHull;
    });
}

// Reconstruct optional response from the authoritative shape and physical
// inertia. Saves already carry both; no solver cache is serialized as truth.
void RefreshPlanarMobility(RigidBody& body,const Shape& shape);

// Milestone 32: how far a proxy's fat bound extends past its tight bound.
// A body that moves less than this within its fat box costs the tree
// nothing; one that escapes is reinserted. Static bodies use the same
// margin (only kinematically-driven static bodies such as doors move).
constexpr float kBroadphaseMargin = 0.1f;
// Continuous-impact stall cutoff: this many consecutive conservative advances,
// each covering less than this fraction of the interval still to search. Chosen
// from a sweep of 2-12 advances and 0.5-5% (docs/evidence/ccd-mesh-contacts):
// fewer advances also cut off ordinary short stalls on flat meshes, slower there.
constexpr int kImpactStallAdvances = 8;
constexpr double kImpactStallFraction = .05;
// Tolerance added to the player sweep's query box.
constexpr float kSweepQueryEpsilon = 1.0e-3f;
// Warm starting: a new contact inherits last step's converged impulses from
// the same body pair/primitive pair when its anchor (in body A's frame) is
// within this distance of a cached one and the normals agree.
constexpr float kWarmStartAnchorDistance = 0.05f;
constexpr float kWarmStartNormalDot = 0.9f;

struct ContactKey {
    unsigned int slotA = 0, slotB = 0;
    unsigned int generationA = 0, generationB = 0;
    int partA = 0, partB = 0;
    bool operator<(const ContactKey &o) const {
        return std::tie(slotA, slotB, partA, partB) < std::tie(o.slotA, o.slotB, o.partA, o.partB);
    }
    bool SameBodies(const ContactKey &o) const {
        return slotA == o.slotA && slotB == o.slotB && partA == o.partA && partB == o.partB &&
               generationA == o.generationA && generationB == o.generationB;
    }
};
struct CachedContact {
    ContactKey key;
    glm::dvec3 localAnchorA{0.0};
    glm::vec3 normal{0.0f};
    float normalImpulse = 0.0f;
    glm::vec3 tangentImpulse{0.0f};
    float separation = 0;
    uint64_t observationRevisionA = 0, observationRevisionB = 0;
    // Derived warm-only support estimate for one enclosing contact macro.
    // This is never a completed physical observation or persistence input.
    float macroSteadyNormal = 0;
};

std::vector<BodyBox> BoxesAt(const Shape &shape, const glm::vec3 &position,
                             const glm::quat &orientation);

glm::mat3 CompoundInverseInertia(float mass, const std::vector<CompoundBox> &boxes);

} // namespace

using JudasPhysicsDetail::ContactKey;
using JudasPhysicsDetail::CachedContact;
using JudasPhysicsDetail::PhysicsWorkSample;
using JudasPhysicsDetail::PhysicsWorkTimer;

// Distance (and separating normal/owning body index) from the player's
// capsule, placed at a given segment, to the closest world body — used by
// SweepPlayerShape's substep march. `bodyIndex == -1` means no body was
// found closer than `distance`'s initial +infinity (never happens once any
// world geometry exists, but keeps the result total).
struct ClosestBodyResult {
    float distance = std::numeric_limits<float>::max();
    glm::vec3 normal{0.0f};
    int bodyIndex = -1;
    glm::vec3 point{0};
};

struct PhysicsWorld::Impl {
    const uint64_t worldToken = []() {
        static std::atomic<uint64_t> next{1};
        return next.fetch_add(1);
    }();
    struct PoseBound {
        glm::vec3 position{0};
        glm::quat orientation{1, 0, 0, 0};
        Aabb bound;
        bool valid = false;
    };
    struct Body {
        RigidBody rigidBody;
        // Previous fixed-step pose for player movement sweeps against
        // dynamic targets; initialized together with the current pose and
        // refreshed immediately before every physics integration.
        glm::vec3 previousPosition{0.0f};
        RigidMotion motion;
        glm::quat previousOrientation{1.0f, 0.0f, 0.0f, 0.0f};
        Shape shape;
        // AddBody replaces the entire cache on slot reuse. Explicit static
        // geometry replacement invalidates shape-derived bounds in place.
        float boundingRadius = 0;
        std::uint64_t impactTrajectoryRevision = 0;
        std::optional<ContactPreparedOrientation> orientationCache;
        std::optional<PreparedShapeBounds> boundPreparation;
        bool boundPreparationValid = false;
        PoseBound currentBound, previousBound;
        unsigned collisionLayer = 0;
        CategoryMask collisionMask = kAllCategories, tags = 0;
        std::string physicalMaterial;
        float friction = 0.5f;
        float restitution = 0.0f;
        bool sensor = false, enabled = true, queryOnly = false, queriesEnabled = true,
             simulationSuspended = false;
        bool isDynamic = false, isKinematic = false;
        KinematicMotionState kinematic;
        double kinematicActiveDuration = 0;
        bool HasMotion() const {
            return !simulationSuspended && (isDynamic || isKinematic);
        }
        bool sleeping = false, deferredAcceleration = false;
        float quietSeconds = 0;
        glm::vec3 lastAcceleration{0};
        // Velocity added by ApplyLinearAcceleration (or deferred gravity)
        // since the last Step. MK2 re-applies it per substep; MK1 ignores it.
        glm::vec3 stepVelocityDelta{0};
        // Transient integration data, never persisted between fixed steps.
        bool orbitalKick = false, anchoredFlight = false;
        glm::vec3 flightOrigin{0}, flightVelocity{0};
        bool alive = false;
        // Milestone 29: a slot is reused after DestroyBody; the generation
        // in the handle's upper bits makes a handle from a previous
        // occupant of the same slot invalid instead of aliasing the new one.
        unsigned int generation = 0;
        uint64_t contactObservationRevision =
            0; // invalidates only native observations, not solver warm starts
        // Milestone 32: this body's leaf in the broadphase tree.
        int proxy = DynamicAabbTree::kNull;
    };

#if defined(JUDAS_EXPERIMENTAL_CHALLENGER)
    struct HullBodyTrial {
        Impl* world;
        unsigned slot;
        Body body;
        // Support impulses update only velocity during a staged interval.
        std::optional<glm::mat3> preparedInverseInertia{};
    };
    inline static thread_local HullBodyTrial* hullBodyTrial=nullptr;
#endif

    static constexpr unsigned int kSlotBits = 20;
    static constexpr unsigned int kSlotMask = (1u << kSlotBits) - 1u;

    std::vector<Body> bodies;
    // Slots of destroyed bodies awaiting reuse, and the sorted slots of
    // every live body — the loops below iterate this so a world whose
    // entities were unloaded pays for the bodies that exist, not for the
    // slots they once occupied.
    std::vector<unsigned int> freeSlots;
    std::vector<unsigned int> aliveSlots;
    std::vector<PhysicsWorld::DebugContact> lastStepContacts;
    using TouchKey = std::pair<unsigned, unsigned>;
    std::map<TouchKey, PhysicsWorld::TouchEvent> previousTouches, stepTouches, preStepQueryTouches;
    // Accepted controller paths publish events only, never another pose owner.
    // One pending static-sensor crossing per generation-checked pair.
    std::map<TouchKey, PhysicsWorld::TouchEvent> querySensorCrossings;
    bool queryTouchesPending = false, collectingPreStepQueries = false, coupledStep = false,
         stepping = false;
    // A public Step owns four freshly prepared physical intervals. The
    // private kernel advances one interval; external StepCoupled retains its
    // requested number of complete Steps and its own publication boundary.
    static constexpr unsigned kPhysicalIntervals = 4;
    struct ContactPhaseContext {
        float macroDeltaTime = 0;
        unsigned index = 0, count = 0;
        // The first native row preparation decides which already-applied
        // public kicks belong to constrained, phase-distributed integration.
        std::vector<char> fullAccelerationKick, accelerationSplit;
        // Diagnostics aggregate across the macro. The bounded CCD event
        // guard belongs to each native physical interval, not this counter.
        std::vector<unsigned> macroArrivalTotals;
        unsigned macroEvents = 0;
    };
    ContactPhaseContext *contactPhaseContext = nullptr;
    std::vector<PhysicsWorld::TouchEvent> touchEvents;
    void Observe(unsigned a, unsigned b, const Contact &c, float impulse = 0, bool preStep = false);
    void FinishTouches();

    // Milestone 32: broadphase, the per-step candidate list, the solver
    // (reused so its storage is not reallocated every step) and statistics.
    DynamicAabbTree tree;
    JudasPhysicsDetail::OverlapPairIndex overlapPairs{32*1024*1024};
    std::vector<std::pair<unsigned int, unsigned int>> candidatePairs;
    std::vector<int> candidateProxies;
    DynamicAabbTree::PairQueryScratch candidateScratch;
    mutable std::vector<unsigned int> queryScratch;
    struct JointRecord {
        JointHandle handle;
        JointState state;
        std::array<float, 12> warm{};
        float previousCoordinate = 0, restoredContinuationDt = 0;
    };
    void InvalidateRestoredContinuation(unsigned slot);
    std::string ContinuationBodyContext(const Body &body, SaveArchive *comparison = nullptr) const;
    std::string ContinuationJointContext(const JointRecord &joint, SaveArchive *comparison = nullptr) const;
    std::vector<JointRecord> joints;
    std::set<std::pair<unsigned, unsigned>> suppressedPairs;
    JointSolver jointSolver, mk2JointProjection;
    RigidBody worldAnchor;
    bool JointActive(const JointRecord &joint) const;
    void ValidateCoupling(float,const PhysicsWorld::VelocityCoupling*) const;
    JudasPhysicsDetail::ConstraintPublication ProjectConstraintBatch(
        const PhysicsConstraintParticipant&, const PhysicsConstraintBatch::Context&,
        const std::vector<JudasPhysicsDetail::ConstraintBodyBinding>&,
        const std::vector<JudasPhysicsDetail::ConstraintContactBinding>&);

    std::vector<JointInput> JointInputs(const std::vector<unsigned char> *included = nullptr);
    bool sleepingEnabled = true;
    std::vector<PhysicsWorld::ConstraintSupport> constraintSupports;
    void Wake(unsigned slot);
    uint64_t sleepTraceStep = 0;
    static constexpr unsigned kNoSleepMember = std::numeric_limits<unsigned>::max();
    struct SleepIsland {
        unsigned first = kNoSleepMember, last = kNoSleepMember, count = 0;
        bool quiet = true, anchored = false;
        float seconds = 1000;
    };
    // Derived, step-local graph data. Capacities survive, but every logical
    // member/edge is rebuilt from current generation-validated physical state.
    std::vector<unsigned> sleepParents, sleepNext, sleepRoots;
    std::vector<SleepIsland> sleepIslands;
    std::size_t sleepGraphEdges = 0, sleepIslandCount = 0, sleepScratchBytes = 0;
    void Settle(float dt);
    // Judas Physics MK2 (docs/MK2_PHYSICS_ARCHITECTURE.md): the substepped
    // simultaneous solve every step runs.
    struct Mk2Point {
        unsigned a, b;
        Contact contact;
        float friction, restitution, warmNormal;
        glm::vec3 warmTangent;
        float warmSteadyNormal = 0;
    };
    // Substep length the joints' warm starts were last written in (MK2):
    // a coupled interval's substeps differ in length from an ordinary step's.
    float mk2JointWarmH = 0;
    // A step generates every feature within at least this distance as a
    // speculative row: two bodies resting together have no relative motion, so
    // a motion-only margin would cull just-separated corners by rounding and
    // keep a lopsided patch. Speculative rows are exact, so the floor is free.
    static constexpr float kMk2MinimumMargin = 0.002f;
    float ContactMargin(float motionMargin) const {
        return std::max(motionMargin, kMk2MinimumMargin);
    }
    std::vector<Mk2Point> mk2Points;
    std::vector<std::array<unsigned, 4>> mk2RowPairs; // sorted (slotA, slotB, partA, partB)
    std::vector<float> mk2RowEndSeparation;           // per row pair, deepest end-of-step
    void Mk2Solve(float dt, const PhysicsWorld::VelocityCoupling *coupling = nullptr);
    void Mk2Continuous(float dt, const std::vector<char>* required = nullptr,
        std::vector<unsigned>* arrivalCounts = nullptr, unsigned* eventCount = nullptr);
    // The proposal and its reporting are owned by this native world. A
    // proposal is attempted once; its collider and work become authoritative
    // only if the arrival batch closes and accepts.
    struct HullArrivalTrial {
        const Impl* owner;
        unsigned slot;
        Shape shape;
        double requestedWork;
        bool forceReject;
        bool attempted = false;
        bool discoveredLate = false;
        double plasticWork = 0;
        unsigned publications = 0;
        unsigned queries = 0, solves = 0;
        std::set<unsigned> admittedSlots;
        // Owning solvers stage exact-arrival work here. All callbacks operate
        // on local state. Commit is the sole publication callback and must
        // perform a nonthrowing move of prevalidated state.
        struct Support {
            BodyHandle body, partner;
            void* state=nullptr;
            bool (*begin)(void*,const RigidBody&,const RigidBody&,double)=nullptr;
            float (*sweep)(void*,RigidBody&,RigidBody&)=nullptr;
            double (*energy)(const void*)=nullptr;
            void (*commit)(void*) noexcept=nullptr;
        };
        std::vector<Support> supports;

        HullArrivalTrial(const Impl& world, unsigned body, Shape proposal, double work, bool reject)
            : owner(&world), slot(body), shape(std::move(proposal)), requestedWork(work),
              forceReject(reject) {}
    };
    inline static thread_local HullArrivalTrial* hullArrival = nullptr;
    bool Mk2ResolveArrivalBatch(unsigned fast,unsigned other,int partFast,int partOther,double hit,std::vector<unsigned>& changed,
                               const DynamicAabbTree& futureIndex,
#if defined(JUDAS_EXPERIMENTAL_CHALLENGER)
                               const ContactManifold* scratchPrimary = nullptr,
#endif
                               HullArrivalTrial* hullTrial = nullptr);
    bool Mk2ResolveArrival(unsigned fast, unsigned other, int partFast, int partOther, double hit);
    bool Mk2Crossed(unsigned fast, unsigned other, unsigned a, unsigned b, int pa, int pb, double hit,
                    float dt);
    double stepDuration = 0;

    // A derived CCD sample, never an integration anchor. Many incident pairs
    // ask for the same body's pose at the same event time. Keep its exact
    // represented pose/orientation preparation once until that trajectory
    // changes. Time and generation are part of the key; every step and every
    // Begin/ChangeVelocity invalidates samples explicitly.
    struct CCDQuery;
    struct CCDQueryStorage;
    std::vector<std::unique_ptr<CCDQueryStorage>> ccdQueryStorage;

    struct ImpactPoseSample {
        RigidBody pose;
        std::optional<ContactPreparedOrientation> orientation;
        double time = std::numeric_limits<double>::quiet_NaN();
        unsigned generation = 0;
        glm::vec3 tightPosition{0};
        glm::quat tightOrientation{1, 0, 0, 0};
        Aabb tightBound;
        bool tightValid = false;
        Aabb remainingBound;
        double boundStart = std::numeric_limits<double>::quiet_NaN(), boundFinish = 0;
        unsigned boundGeneration = 0;
    };
    // Bounded, derived observations valid only during one continuous pass.
    // Geometry is immutable there; exact represented poses and primitive IDs
    // key every observation. Neither event order nor a response is cached.
    struct ImpactGeometryMemo {
        std::array<unsigned,4> pair{};
        std::array<float,15> geometry{};
        std::uint64_t epoch=0, lastUse=0;
        bool hasManifold=false,hasTruth=false,truth=false;
        ContactManifold manifold;
    };
    struct ImpactSearchMemo {
        std::array<unsigned,4> pair{};
        std::array<std::uint64_t,2> trajectories{};
        std::array<double,3> interval{};
        std::uint64_t epoch=0, lastUse=0;
        double hit=0;
    };
    std::vector<ImpactSearchMemo> impactSearchMemo;
    std::vector<ImpactGeometryMemo> impactGeometryMemo;
    std::uint64_t impactGeometryEpoch=0, impactMemoClock=0;
    bool impactGeometryMemoActive=false;
    std::vector<ImpactPoseSample> impactPoseSamples, impactAnchorSamples;
    double impactQueryAnchorTime = 0;
    std::size_t impactPoseEvaluations = 0, impactPoseReuses = 0, impactOrientationBuilds = 0,
                impactTruthRequests = 0, impactTruthReuses = 0, impactBoundsRejected = 0;
    std::size_t impactActualBoundsRejected = 0;
    struct WorkDiagnostics {
        bool active = false;
        PhysicsWorkSample toi, geometry, impactSolve, jointPreparation, wake, advance, sampling, preparation, arrivalDiscovery, arrivalSolve, ccdTotal, ccdSweep, ccdRetime;
        std::size_t geometryMemoRequests=0,geometryMemoReuses=0,
                    searchMemoRequests=0,searchMemoReuses=0,
                    wakeScratchBytes=0,wakeGraphEdges=0,wakeGraphTraversals=0,wakeNoops=0,
                    geometryMemoEvictions=0,searchMemoEvictions=0,
                    segmentVisits=0,segmentKnots=0,segmentAllocations=0;
        unsigned searchDepth=0;
        PhysicsWorld::CollisionSearchSample* searchDetail=nullptr;
        std::size_t candidatePasses = 0, candidateQueries = 0, candidateLeaves = 0;
        std::size_t ccdPasses=0,ccdSweeps=0,ccdCandidatePairs=0,ccdPrimitivePairs=0,
                    ccdResweepVisits=0,ccdAffectedSweeps=0,ccdRetimings=0,
                    ccdEvents=0,ccdRepeatedEventTimes=0,ccdPeakMovers=0,
                    arrivalBatches=0,arrivalPatches=0,arrivalBodies=0,arrivalSweeps=0,arrivalRetries=0,arrivalResidualRows=0,arrivalTruthResidualRows=0,arrivalUnchanged=0;
        double arrivalResidualApproach=0,arrivalTruthResidualApproach=0;
        unsigned ccdActiveMover=0;
        bool ccdInitialSweep=false;
    } work;
    std::function<void(const PhysicsWorld::CollisionSearchSample&)> searchObserver;
    PhysicsWorld::DebugObserver debugObserver;
    bool debugNotifying=false;
    std::vector<PhysicsWorld::DebugContact> debugContacts;
    void DebugSearch(const PhysicsWorld::CollisionSearchSample&);
    std::uint64_t debugSequence=0,debugEvent=0,debugGroup=0,debugPredictionVersion=0,debugDiscarded=0;
    double debugLastTime=-1;
    void DebugPoint(PhysicsWorld::DebugPhase,double at=-1,unsigned a=~0u,unsigned b=~0u,
                    unsigned pa=0,unsigned pb=0,std::size_t contacts=0,std::size_t participants=0,
                    bool coupled=false,bool applied=false,std::size_t queued=0,const PhysicsWorld::CollisionSearchSample* search=nullptr);

    // Indexed output only: workers never mutate physics bodies, geometry
    // caches, solver rows, touches, warm starts or event scheduling.
    struct InitialContactGeometry {
        unsigned a = 0, b = 0;
        float margin = 0;
        const ContactPreparedOrientation *orientationA = nullptr;
        const ContactPreparedOrientation *orientationB = nullptr;
        ContactManifold manifold;
        bool touching = false, ready = false;
    };
    struct InitialGeometryDiagnostics {
        ContactGeometryDiagnostics contacts;
        CollisionGeometryStats cooked;
        std::size_t manifolds = 0;
    };
    // Optional borrowed process service; no physical state or worker ownership.
    JobSystem *contactJobs = nullptr;
    unsigned contactJobLanes = 4;
    static constexpr std::size_t kMaxInitialContactPairs = 16384;
    std::vector<InitialContactGeometry> initialContactGeometry;
    ContactGeometryDiagnostics parallelContactDiagnostics;
    CollisionGeometryStats parallelCookedDiagnostics;
    static void AddContactDiagnostics(ContactGeometryDiagnostics &into,
                                      const ContactGeometryDiagnostics &after,
                                      const ContactGeometryDiagnostics &before = {});
    static void AddCookedDiagnostics(CollisionGeometryStats &into,
                                     const CollisionGeometryStats &after,
                                     const CollisionGeometryStats &before = {});
    // Only for the initial, instantaneous contact query. On every unit SAT
    // axis, expanding one box by m along its three local axes adds at least
    // m to its support. On a world axis it adds at most sqrt(3)*m. Thus a
    // gap > 2m between enclosing AABBs excludes even speculative contacts.
    // Sphere pairs and sphere/box use Euclidean distance, so m suffices.
    // Compare in double, retaining ties and all stale/unsupported cases.
    static bool InitialPairSeparated(const Body &a, const Body &b, float margin) {
        const auto usable = [](const Body &body) {
            const auto &shape = body.shape;
            return !shape.asset && (shape.type == ShapeType::Box || shape.type == ShapeType::Sphere) &&
                   shape.pivotOffset == glm::vec3(0) &&
                   Matches(body.currentBound, body.rigidBody.position, body.rigidBody.orientation);
        };
        if (!usable(a) || !usable(b))
            return false;
        const auto &x = a.currentBound.bound, &y = b.currentBound.bound;
        for (int k = 0; k < 3; ++k)
            if (double(x.min[k]) - y.max[k] > 2.0 * margin ||
                double(y.min[k]) - x.max[k] > 2.0 * margin)
                return true;
        return false;
    }
    void PrepareInitialContactGeometry(float dt);
    void PrepareJoints(JointSolver &target, const std::vector<JointInput> &inputs, float dt,
                       bool warm = true, bool impact = false, bool append = false,
                       float positionalRate = 0.2f, bool warmEqualityOnly = false,
                       bool projection = false, float speculativeRate = -1);
    void InvalidateImpactPose(unsigned slot);

    RigidBody PoseAt(unsigned slot, double time) const;
    // This RigidBody-shaped adapter serves the existing geometric primitive
    // APIs only. It deliberately does not transport angular velocity; physical
    // event/solver publication must continue to use PoseAt above.
    RigidBody GeometryPoseAt(unsigned slot, double time) const;
    const ImpactPoseSample &ImpactPoseAt(unsigned slot, double time);
    const Aabb &RemainingImpactBound(unsigned slot, double start, double finish);
    const Aabb &ActualImpactBound(unsigned slot, const ImpactPoseSample &pose);
    bool SimpleImpactBoundsSeparated(unsigned a, unsigned b, const ImpactPoseSample &aa,
                                     const ImpactPoseSample &bb);
    ContactManifold PairAt(unsigned a, unsigned b, int pa, int pb, double time, float margin);
    // Deepest actual (zero-margin) penetration of the pair at `time`, metres.
    double PairPenetration(unsigned a, unsigned b, int pa, int pb, double time);
    bool PairPenetrationExceeds(unsigned a, unsigned b, int pa, int pb, double time, double target);
    bool PairTouches(unsigned a, unsigned b, int pa, int pb, double time);
    // CCD bounds use the geometric drift generator, not the transported
    // physical endpoint angular velocity of an anisotropic body.
    glm::vec3 DriftGenerator(unsigned slot, double time) const;
    // Lower bound on a fixed separating-plane gap along the anchored drift.
    // For q(t)=normalize(q0+t*Omega*q0/2), instantaneous angular speed is
    // |omega|/(1+(|omega|t/2)^2). Every rotated vertex has |r''|<=|omega|^2|r_perp|.
    // Evaluate ALL support vertices, including those not currently extremal.
    double PlaneDrift(unsigned a, unsigned b, int pa, int pb, double time, const glm::dvec3 &n);

    // Conservative advancement along a separating plane. Translation projected
    // onto that plane plus |omega|*radius bounds its possible closing speed.
    // Anchored quaternion interpolation turns no faster than |omega|.
    // Half the thinnest dimension of a primitive (sphere radius); infinite for
    // terrain and meshes, which use the other primitive's size.
    bool StaticMeshPolyPair(unsigned a, unsigned b, int pa, int pb) const;
    bool MeshDepthGrowthSafe(unsigned moving, unsigned mesh, int movingPart, int meshPart,
                             double start, double finish, const MeshFeatureBudget &budget);
    double PrimitiveFeature(unsigned slot, int part) const;
    // A touching pair is normally left to the contact solver (support pair).
    // That holds while rotation cannot carry other features of a non-round
    // primitive through the support within the interval; a light body spun up
    // by an off-centre impact can turn several radians in one step. When the
    // rotation can sweep a point further than half the thinnest primitive's
    // thickness, the pair stays under continuous search with a penetration
    // target instead. (A lower bound also catches ragdoll limbs knocked about
    // on the ground, and changes how they come to rest.)
    bool SpinsThroughSupport(const std::array<unsigned, 4> &key, double remaining, double time = 0,
                             bool changedVelocity = false);
    // Mesh/terrain contacts keep per-point normals (outside normal blocks).
    static bool ConcaveShape(const Body &body);
    // A quarter of the existing half-dimension feature (one eighth of the
    // full thickness for boxes), measured relative to the current overlap.
    double SpinPenetrationTarget(const std::array<unsigned, 4> &key) const;
    // target>0: find the first time the pair's deepest penetration exceeds
    // its depth at `start` by target (a pair already touching, e.g. pivoting
    // on one corner), rather than the first touch. Measuring from the start
    // depth lets the search continue after an event that ended at the target.
    double ImpactTime(unsigned a, unsigned b, int pa, int pb, double start, double finish,
                      double target = 0, std::optional<bool> touchingAtStart = std::nullopt);

    static void KinematicVelocity(const Body &body, float dt, glm::vec3 &linear, glm::vec3 &angular,
                                  double &duration);
    void PublishKinematics(float dt);

    // Milestone 32 warm-start state: last step's converged impulses, sorted
    // by key, and the keys/anchors of this step's constraints in solver order.
    std::vector<CachedContact> contactCache;
    float contactWarmDt=0;
    // Completed solver observations are not warm-start storage.
    // Island velocity changes may invalidate warm starts without erasing
    // untouched load-bearing contacts from the completed physical step.
    std::vector<CachedContact> completedContactObservations;
    std::vector<CachedContact> mk2ImpactObservations;
    bool mk2ContinuousAwakened = false; // step-local active-set publication, not persisted

    uint64_t completedObservationEpoch = 0;
    float completedObservationDt = 0, completedSolverDt = 0;
    bool completedObservationsReady = false, restoredCompletedObservations = false;

    std::vector<CachedContact> pendingCache;
    std::vector<char> cacheUsed;
    PhysicsWorld::StepStats stats;
    std::size_t reinsertionsSinceStep = 0;
    struct CacheCounters {
        std::size_t orientationHits = 0, orientationRebuilds = 0;
        std::size_t boundHits = 0, boundRebuilds = 0, shapeRebuilds = 0, allocations = 0,
                    allocatedBytes = 0;
    } cacheCounters;

    static bool SameFloat(float a, float b);
    static bool SamePosition(const glm::vec3 &a, const glm::vec3 &b);
    static bool SameRotation(const glm::quat &a, const glm::quat &b);
    static bool Matches(const PoseBound &bound, const glm::vec3 &p, const glm::quat &q);
    const ContactPreparedOrientation &Orientation(Body &body);
    const Aabb &CurrentBound(Body &body);
    const Aabb &PreviousBound(Body &body);
    std::size_t CacheBytes() const;
    std::size_t CCDQueryBytes() const;
    void EnsureImpactPoseStorage();

    // The tight broadphase bound a body must stay inside. For a dynamic
    // body it covers both the previous and the current fixed-step pose —
    // player sweeps interpolate between the two — and, if the body turned
    // during the step, the orientation-independent bounding sphere at both
    // positions (an interpolated orientation can poke outside both
    // endpoint boxes; it can never leave the swept sphere).
    Aabb TightBound(Body &body);

    // Milestone 32: how far this body's surface can move within the current
    // step at its post-force velocities — the most any of its contacts can
    // close before the next detection.
    float StepReach(const Body &body, float fixedDeltaTime) const;

    // Before candidate generation: a dynamic proxy's fat bound covers the
    // body grown by its reach, so every pair that can come into contact
    // within this step is a candidate (speculative contacts).
    void CoverStepReach(Body &body, float fixedDeltaTime);

    void RefreshProxy(Body &body);

    // Live slots whose fat bounds overlap `box`, ascending.
    const std::vector<unsigned int> &QuerySlots(const Aabb &box) const;

    // Candidate pairs (lo, hi) for every pair with at least one movable
    // body, in ascending lexicographic slot order — the same order the
    // pre-M32 all-pairs loop visited them in, restricted to candidates.
    bool CanCollide(unsigned a, unsigned b) const;
    bool CanRespond(unsigned a, unsigned b) const;
    bool OneWayAllows(unsigned a,unsigned b) const;
    bool MatchesQuery(unsigned slot, const PhysicsQueryFilter &filter) const;
    void GenerateCandidatePairs();
    const std::vector<unsigned>& ImpactCandidates(unsigned slot, const Aabb& query);

    BodyHandle MakeHandle(unsigned int slot) const;

    unsigned playerCollisionLayer = 0;
    CategoryMask playerCollisionMask = kAllCategories;
    bool hasPlayerShape = false;
    Shape playerShape;

    // A member of Impl (rather than a free function taking a body list)
    // specifically so it can name `Body` without exposing this private
    // nested type outside PhysicsWorld.cpp.
    // Milestone 32: evaluates only `candidates` (the broadphase's answer for
    // the whole sweep). Any body not among them has a positive distance, so
    // it could never be the reported closest body of a hit.
    ClosestBodyResult ClosestBodyToCapsule(const std::vector<unsigned int> &candidates,
                                           const glm::vec3 &segA, const glm::vec3 &segB,
                                           float capsuleRadius, float bodyMotionAlpha,
                                           bool interpolateDynamicBodyMotion) const;

    Body *Get(BodyHandle handle);
    const Body *Get(BodyHandle handle) const;

    BodyHandle AddBody(const Shape &shape, const glm::vec3 &position, const glm::quat &rotation,
                       bool isDynamic, float mass, float friction, float restitution);

    void Remove(BodyHandle handle);
};

#include "WorldHotAccessors.h"
#include "WorldCCDQuery.h"
#include "WorldImpactQueries.h"
