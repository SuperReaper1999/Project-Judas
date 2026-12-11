// Native contact selects the loaded face and the same chronological
// frontier owns trial and publication. The authored material supplies its
// load curve, not a replacement collision schedule.
struct PlasticArrival {
    Shape shape;
    RigidBody body;
    std::vector<RigidMotionSegment> motion;
    std::function<void()> supports;
    ContactManifold primary;
    unsigned boundary;
    double at,finish,second,stroke,work,pathWork,preSpeed,normalImpulse;
};
const auto solvePlasticArrival=[&](std::size_t index,double at,bool terminal)
    -> std::optional<PlasticArrival> {
    if (!clock || !clock->material || !clock->plastic.Valid() || clock->proposalStarted || terminal ||
        at!=clockAt || at>=dt || !clock->stage) return {};
    const auto key=pairs[index].key;
    const bool first=key[0]==clockSlot;
    if (!first && key[1]!=clockSlot) return {};
    const auto wall=key[first?1:0];
    if (MakeHandle(wall).id!=clock->barrier.id || MakeHandle(wall).world!=clock->barrier.world)
        return {};
    const auto child=key[first?2:3];
    if (child>1 || aliveSlots.size()>256 || pairs.size()>4096) return {};
    const auto decline=[&](const char* reason)->std::optional<PlasticArrival> {
        if (clock->trace)
            std::fprintf(stderr,"HULL-TRIAL fallback=%s at=%.9f horizon=%.9f part=%u\n",
                reason,at,double(dt),child);
        return {};
    };
    const auto& barrier=bodies[wall];
    auto& original=bodies[clockSlot];
    if (barrier.HasMotion() || barrier.shape.type!=ShapeType::Box ||
        original.shape.type!=ShapeType::CompoundBoxes || original.shape.boxes.size()<3 ||
        original.sleeping || !movable(clockSlot)) return decline("shape-or-owner");
    const auto hullHandle=MakeHandle(clockSlot);
    const auto incoming=PoseAt(clockSlot,at);
    const auto rotation=ContactRotation(incoming.orientation);
    const auto primary=PairAt(clockSlot,wall,int(child),0,at,0);
    const auto surface=Mk2PlasticFace::FromContact(primary,barrier.shape,barrier.rigidBody);
    if (!surface) return decline("unsupported-native-face");
    const auto normal=surface->normal;
    const double incomingNormalSpeed=glm::dot(glm::dvec3(incoming.linearVelocity),normal);
    const auto& zone=original.shape.boxes[child];
    const double minimumApproach=clock->plastic.HasCrushed(child,zone.halfExtents.z)
        ? clock->plastic.minimumApproach : clock->plastic.initialApproach;
    if (incoming.IsPlanar() || glm::dot(rotation[2],normal)<.995 ||
        glm::length(incoming.angularVelocity)>3.f ||
        -incomingNormalSpeed<minimumApproach || -incomingNormalSpeed>clock->plastic.maximumApproach)
        return decline("velocity-envelope");
    if (zone.type!=ShapeType::Box || zone.rotation!=glm::quat(1,0,0,0))
        return decline("zone-representation");

    const double face=surface->offset;
    constexpr double clearance=Mk2PlasticMaterial::clearance;
    const auto boundsOf=[&](const Shape& shape,const RigidBody& pose) {
        return ShapeAabb(shape,pose.position,pose.orientation);
    };
    const auto frontAtBasis=[&](const CompoundBox& box,const RigidBody& pose,const glm::dmat3& basis) {
        return surface->Front(box,original.shape,pose,basis);
    };
    const auto front=[&](const CompoundBox& box,const RigidBody& pose) {
        return frontAtBasis(box,pose,ContactRotation(pose.orientation));
    };
    if (!surface->ContainsFootprint(boundsOf(original.shape,incoming)))
        return decline("finite-face");
    if (std::abs(front(zone,incoming)-face)>clearance) return decline("contact-depth");

    // Respect all independently queued arrivals. The two front zones are
    // coupled below, including a later crossing found against the revised
    // path. Unrelated arrivals retain their exact chronological ordering.
    if (!pending.empty()) flush(at);
    const double maximumApproach=-incomingNormalSpeed+
        original.boundingRadius*glm::length(incoming.angularVelocity);
    const double remainingStroke=std::min(
        clock->plastic.RemainingStroke(0,original.shape.boxes[0].halfExtents.z),
        clock->plastic.RemainingStroke(1,original.shape.boxes[1].halfExtents.z));
    if (remainingStroke<.001) return decline("end-of-crush-stroke");
    const double normalDeceleration=incoming.inverseMass*
        (clock->plastic.CrushLoad(0,original.shape.boxes[0].halfExtents.z)+
         clock->plastic.CrushLoad(1,original.shape.boxes[1].halfExtents.z));
    const double approach=-incomingNormalSpeed;
    double finish=std::min({double(dt),at+.98*remainingStroke/maximumApproach,
                            at+.8*approach/normalDeceleration});
    for (const auto& candidate:pairs) {
        if (!candidate.found || candidate.hit<at || candidate.hit>finish) continue;
        const auto& pair=candidate.key;
        const bool first=pair[0]==clockSlot && pair[1]==wall && pair[2]<2;
        const bool second=pair[1]==clockSlot && pair[0]==wall && pair[3]<2;
        if (first || second) continue;
        if (candidate.hit==at) return decline("same-time-external-contact");
        finish=std::min(finish,candidate.hit);
    }
    const double duration=finish-at;
    if (duration<.000015) return decline("interval-too-short");

    std::array<bool,2> loaded{};
    loaded[child]=true;
    for (unsigned i=0;i<loaded.size();++i)
        if (front(original.shape.boxes[i],incoming)<=face) loaded[i]=true;
    const auto kinetic=[](const RigidBody& pose,const glm::dmat3& inertia) {
        const glm::dvec3 v(pose.linearVelocity),w(pose.angularVelocity);
        return .5*glm::dot(v,v)/pose.inverseMass+
            .5*glm::dot(w,inertia*w);
    };
    // At most one allocation and owner solve per fixed tick, including a
    // late rejection. The cheap admission guards do not consume that trial.
    clock->proposalStarted=true;
    HullBodyTrial scratch{this,clockSlot,original};
    scratch.body.rigidBody=incoming;
    std::vector<RigidMotionSegment> compression;
    std::array<double,2> strokes{};
    double work=0, strokeWork=0, secondArrival=-1, normalImpulse=0;
    const char* failure="unavailable-participant";
    std::function<void()> publishSupports;
    try {
        struct TrialScope {
            ChallengerHullClock& clock;
            ~TrialScope(){clock.advancing=false;hullBodyTrial=nullptr;}
        } guard{*clock};
        hullBodyTrial=&scratch;
        clock->advancing=true;
        publishSupports=clock->stage([&] {
            double time=at;
            for (unsigned piece=0;piece<3 && time<finish;++piece) {
                const auto before=scratch.body.rigidBody;
                const auto beforeShape=scratch.body.shape;
                const auto supportArm=[&](const glm::dmat3& orientation,const CompoundBox& box) {
                    auto local=glm::dvec3(box.localCenter-beforeShape.pivotOffset);
                    for (unsigned axis=0;axis<3;++axis)
                        local[axis]-=std::copysign(double(box.halfExtents[axis]),glm::dot(orientation[axis],normal));
                    return orientation*local;
                };
                for (unsigned i=0;i<loaded.size();++i) if (loaded[i]) {
                    const auto arm=supportArm(ContactRotation(before.orientation),beforeShape.boxes[i]);
                    const auto speed=glm::dvec3(before.linearVelocity)+
                        glm::cross(glm::dvec3(before.angularVelocity),arm);
                    if (glm::dot(speed,normal)>=-kMk2ImpactApproach) {
                        failure="separating-zone"; return false;
                    }
                }
                struct ForceFrame {
                    glm::dmat3 basis;
                    glm::mat3 inverseInertia;
                    glm::dmat3 inertia{};
                    std::array<double,2> nose{};
                    std::array<glm::dvec3,2> supportArms{};
                };
                const auto forceFrame=[&](const RigidBody& pose,bool recordWork=true) {
                    ForceFrame frame;
                    frame.basis=ContactRotation(pose.orientation);
                    frame.inverseInertia=pose.ResponseInertiaWorld();
                    if (recordWork)
                        frame.inertia=glm::inverse(glm::dmat3(frame.inverseInertia));
                    for (unsigned i=0;i<loaded.size();++i) if (loaded[i]) {
                        frame.nose[i]=frontAtBasis(beforeShape.boxes[i],pose,frame.basis);
                        frame.supportArms[i]=supportArm(frame.basis,beforeShape.boxes[i]);
                    }
                    return frame;
                };
                const auto halfKick=[&](RigidBody pose,const ForceFrame& frame,double span,
                                        const std::array<double,2>& loads,double weight=1.) {
                    glm::dvec3 impulse(0),torque(0);
                    for (unsigned i=0;i<loaded.size();++i) if (loaded[i]) {
                        const glm::dvec3 forceHalf=.5*span*loads[i]*weight*normal;
                        impulse+=forceHalf;
                        torque+=glm::cross(frame.supportArms[i],forceHalf);
                    }
                    pose.ApplyLinearImpulse(glm::vec3(impulse));
                    pose.angularVelocity+=frame.inverseInertia*glm::vec3(torque);
                    return pose;
                };
                RigidBody materialEndpoint;
                ForceFrame endpointFrame;
                const auto initialFrame=forceFrame(before);
                double intervalWork=0, lastSpan=0, pathWork=0, intervalImpulse=0;
                std::array<double,2> lastLoads{};
                // Root probes only consume represented endpoint geometry. The
                // winning interval is integrated once with the full work ledger.
                const auto integrate=[&](double to,std::vector<RigidMotionSegment>& motion,
                                         bool recordWork=true) {
                    motion.clear();
                    intervalWork=pathWork=intervalImpulse=0;
                    const auto count=std::max(1u,unsigned(std::ceil((to-time)/(to-time>.001 ? .00010 : .00018))));
                    auto pose=before;
                    auto drift=before;
                    auto frame=initialFrame;
                    double begin=time;
                    for (unsigned step=0;step<count;++step) {
                        const double end=step+1==count ? to : time+(to-time)*(step+1)/count;
                        for (unsigned i=0;i<loaded.size();++i) if (loaded[i]) {
                            const auto& box=beforeShape.boxes[i];
                            const double additional=initialFrame.nose[i]-frame.nose[i];
                            lastLoads[i]=clock->plastic.CrushLoad(i,box.halfExtents.z,additional);
                        }
                        if (recordWork)
                            for (unsigned i=0;i<loaded.size();++i) if (loaded[i])
                                intervalImpulse+=(end-begin)*lastLoads[i];
                        const auto kicked=halfKick(pose,frame,end-begin,lastLoads);
                        AppendDynamicRigidMotion(motion,hullHandle.id,kicked,begin,end);
                        drift=motion.back().Evaluate(end);
                        if (!recordWork && step+1==count)
                            return drift;
                        lastSpan=end-begin;
                        const auto driftFrame=forceFrame(drift,recordWork);
                        const auto stopped=halfKick(drift,driftFrame,lastSpan,lastLoads);
                        if (recordWork) {
                            for (unsigned i=0;i<loaded.size();++i) if (loaded[i])
                                pathWork+=lastLoads[i]*(frame.nose[i]-driftFrame.nose[i]);
                            intervalWork+=kinetic(pose,frame.inertia)-kinetic(kicked,frame.inertia)+
                                          kinetic(drift,driftFrame.inertia)-kinetic(stopped,driftFrame.inertia);
                        }
                        pose=stopped;
                        frame=driftFrame;
                        begin=end;
                    }
                    materialEndpoint=pose;
                    endpointFrame=frame;
                    return drift;
                };
                double end=finish;
                std::vector<RigidMotionSegment> motion;
                auto endpoint=integrate(end,motion);
                const unsigned unloaded=loaded[0]?1:0;
                const auto gap=[&](const RigidBody& pose) {
                    return front(beforeShape.boxes[unloaded],pose)-face;
                };
                bool arrived=false;
                if (!loaded[unloaded] && gap(endpoint)<=0) {
                    if (!(gap(before)>0)) {failure="unclosed-initial-contact";return false;}
                    double low=time, high=end;
                    // Establish the first candidate bracket from the
                    // represented motion. Revalidate the root after solving
                    // the shorter force interval.
                    for (const auto& segment:motion) {
                        if (gap(segment.Evaluate(segment.end))<=0) {
                            high=segment.end;
                            break;
                        }
                    }
                    if (high!=end && gap(integrate(high,motion,false))>0) high=end;
                    for (unsigned iteration=0;iteration<28;++iteration) {
                        const double middle=.5*(low+high);
                        if (middle==low || middle==high) break;
                        if (gap(integrate(middle,motion,false))>0) low=middle;
                        else high=middle;
                    }
                    end=high;
                    endpoint=integrate(end,motion);
                    arrived=true;
                    if (!(end>time && gap(endpoint)<=0 && gap(endpoint)>=-clearance)) {
                        failure="future-zone-root"; return false;
                    }
                }
                const double span=end-time;
                const auto enclosure=boundsOf(beforeShape,before).Union(boundsOf(beforeShape,endpoint))
                    .Expanded(float(.5*span*original.boundingRadius*glm::length(before.angularVelocity)));
                for (auto other:aliveSlots) {
                    if (other==clockSlot || other==wall || !CanRespond(clockSlot,other) ||
                        bodies[other].sensor || bodies[other].queryOnly) continue;
                    if (RemainingImpactBound(other,time,end).Overlaps(enclosure)) {
                        failure="competing-rigid-sweep"; return false;
                    }
                }
                const double angle=span*glm::length(before.angularVelocity);
                if (original.boundingRadius*angle*angle*.5>clearance) {
                    failure="sweep-clearance"; return false;
                }
                for (unsigned i=0;i<loaded.size();++i) if (loaded[i]) {
                    const auto& box=beforeShape.boxes[i];
                    const double stroke=(face-front(box,endpoint))/
                        glm::dot(ContactRotation(endpoint.orientation)[2],normal);
                    if (!(stroke>0 && stroke<=clock->plastic.RemainingStroke(i,box.halfExtents.z))) {
                        failure="stroke-envelope"; return false;
                    }
                    auto& next=scratch.body.shape.boxes[i];
                    next.localCenter.z+=float(.5*stroke);
                    next.halfExtents.z-=float(.5*stroke);
                    if (end==dt) {
                        // An already loaded zone finishes on the wall by
                        // construction. If binary32 storage rounded its
                        // front inward, round back towards contact before
                        // the next native interval. This applies only to a
                        // zone whose load was integrated through this span.
                        // A genuinely open zone keeps its chronological root.
                        for (unsigned round=0;round<8 && front(next,endpoint)>face;++round)
                            next.localCenter.z=std::nextafter(next.localCenter.z,
                                -std::numeric_limits<float>::infinity());
                        if (front(next,endpoint)>face) {
                            failure="boundary-contact-representation"; return false;
                        }
                    }
                    strokes[i]+=stroke;
                    if (std::abs(front(next,endpoint)-face)>clearance) {
                        failure="end-clearance"; return false;
                    }
                }
                compression.insert(compression.end(),motion.begin(),motion.end());
                // The final quadrature weight is solved against the
                // represented displacement and the same material traction.
                // This replaces the final half-kick; it never adds a second
                // response or publishes an unconstrained energy correction.
                // Keep the pressure correction smaller than 2% of that kick
                // and require the actual, rounded physical work to close.
                // Sub-microsecond roots can move less than one
                // representable chassis coordinate. Preserve their work
                // receipt in the unchanged aggregate acceptance gate.
                const double workEpsilon=lastSpan<.000001 ? .5 : .075;
                if (std::abs(intervalWork-pathWork)>workEpsilon) {
                    const double endpointEnergy=kinetic(endpoint,endpointFrame.inertia);
                    const double priorWork=intervalWork-endpointEnergy+
                        kinetic(materialEndpoint,endpointFrame.inertia);
                    const auto totalWork=[&](const RigidBody& candidate) {
                        return priorWork+endpointEnergy-kinetic(candidate,endpointFrame.inertia);
                    };
                    double low=.98, high=1.02;
                    if (totalWork(halfKick(endpoint,endpointFrame,lastSpan,lastLoads,low))>pathWork ||
                        totalWork(halfKick(endpoint,endpointFrame,lastSpan,lastLoads,high))<pathWork) {
                        if (clock->trace)
                            std::fprintf(stderr,"HULL-QUADRATURE residual_J=%.6f span=%.9f\n",
                                         intervalWork-pathWork, lastSpan);
                        failure="work-quadrature-bound"; return false;
                    }
                    double weight=1.;
                    for (unsigned pass=0;pass<16;++pass) {
                        weight=.5*(low+high);
                        materialEndpoint=halfKick(endpoint,endpointFrame,lastSpan,lastLoads,weight);
                        intervalWork=totalWork(materialEndpoint);
                        if (std::abs(intervalWork-pathWork)<=workEpsilon) break;
                        if (intervalWork<pathWork) low=weight;
                        else high=weight;
                    }
                    if (std::abs(intervalWork-pathWork)>workEpsilon) {
                        failure="work-quadrature-convergence"; return false;
                    }
                    for (unsigned i=0;i<loaded.size();++i) if (loaded[i])
                        intervalImpulse+=.5*(weight-1)*lastSpan*lastLoads[i];
                    if (clock->trace)
                        std::fprintf(stderr,"HULL-QUADRATURE weight=%.7f residual_J=%.6f\n",
                                     weight,intervalWork-pathWork);
                }
                scratch.body.rigidBody=materialEndpoint;
                work+=intervalWork;
                strokeWork+=pathWork;
                normalImpulse+=intervalImpulse;
                const auto beforeSupport=scratch.body.rigidBody;
                scratch.preparedInverseInertia=beforeSupport.InverseInertiaWorld();
                clock->advance(float(span),dt);
                scratch.preparedInverseInertia.reset();
                if (clock->trace)
                    std::fprintf(stderr,"HULL-PIECE dt=%.9f vz0=%.8f vzMaterial=%.8f vzSupport=%.8f invMass=%.9f\n",
                        span,double(before.linearVelocity.z),double(beforeSupport.linearVelocity.z),
                        double(scratch.body.rigidBody.linearVelocity.z),double(scratch.body.rigidBody.inverseMass));
                if (std::abs(glm::dot(glm::dvec3(scratch.body.rigidBody.linearVelocity-beforeSupport.linearVelocity),normal))>5.) {
                    failure="support-impulse-envelope";return false;
                }
                time=end;
                if (arrived) {
                    loaded[unloaded]=true;
                    secondArrival=end;
                }
            }
            if (time!=finish) {failure="material-subinterval-budget";return false;}
            return true;
        });
    } catch (const ChallengerHullClock::RejectedMaterial& issue) {
        return decline(issue.what());
    } catch (const ChallengerHullClock::UnsupportedReaction&) {
        return decline("unowned-dynamic-reaction");
    }
    if (!publishSupports) return decline(failure);

    const double allowance=.005*.5/incoming.inverseMass*incomingNormalSpeed*incomingNormalSpeed;
    if (!(work>0) || std::abs(work-strokeWork)>std::min(allowance,.5)) {
        if (clock->trace)
            std::fprintf(stderr,"HULL-WORK scratch_J=%g path_J=%g before_vz=%g after_vz=%g\n",
                work,strokeWork,double(incoming.linearVelocity.z),double(scratch.body.rigidBody.linearVelocity.z));
        return decline("work-ledger");
    }
    if (clock->forceReject) return decline("forced-after-supports");
    const auto largestStroke=std::max(strokes[0],strokes[1]);

    std::vector<RigidMotionSegment> path;
    for (auto leaf:original.motion.Segments()) {
        if (leaf.begin>=at) break;
        if (leaf.end>at) {
            const auto pose=leaf.EvaluateGeometry(at);
            leaf.end=at;
            leaf.endPosition=pose.position;
            leaf.endOrientation=pose.orientation;
        }
        path.push_back(leaf);
    }
    path.insert(path.end(),compression.begin(),compression.end());
    return PlasticArrival{std::move(scratch.body.shape),scratch.body.rigidBody,
                          std::move(path),std::move(publishSupports),primary,wall,
                          at,finish,secondArrival,largestStroke,work,strokeWork,incomingNormalSpeed,normalImpulse};
};

const auto publishPlasticArrival=[&](PlasticArrival&& result) {
    auto& original=bodies[clockSlot];
    const auto finish=result.finish;
    const auto hullId=MakeHandle(clockSlot).id;
    const auto boundaryId=MakeHandle(result.boundary).id;
    const auto pair=std::minmax(hullId,boundaryId);
    stepTouches.try_emplace(std::make_pair(pair.first,pair.second));
    original.motion.SetRecorded(std::move(result.motion));
    original.shape=std::move(result.shape);
    original.boundingRadius=ShapeBoundingRadius(original.shape);
    original.rigidBody=result.body;
    original.currentBound.valid=original.previousBound.valid=false;
    original.boundPreparationValid=false;
    ++original.contactObservationRevision;
    if (++impactGeometryEpoch==0) {
        for (auto& memo:impactGeometryMemo) memo.epoch=0;
        for (auto& memo:impactSearchMemo) memo.epoch=0;
        ++impactGeometryEpoch;
    }
    const auto stale=[&](const auto& cached) {
        return cached.key.slotA==clockSlot || cached.key.slotB==clockSlot;
    };
    contactCache.erase(std::remove_if(contactCache.begin(),contactCache.end(),stale),contactCache.end());
    result.supports();
    for (int i=0;i<result.primary.count;++i)
        Observe(clockSlot,result.boundary,result.primary.points[i],
                i==0 ? float(result.normalImpulse) : 0.f);
    clock->seconds+=finish-result.at;
    ++clock->intervals;
    clockAt=finish;
    clock->materialPublished=true;
    if (clock->trace)
        std::fprintf(stderr,"HULL-TRIAL accepted at=%.9f finish=%.9f second=%.9f stroke_m=%.7f work_J=%.6f path_work_J=%.6f pre_vz=%.7f post_vz=%.7f wheel_contacts=%u load_N=%.5f mounts=%u mount_N=%.5f\n",
            result.at,finish,result.second,result.stroke,result.work,result.pathWork,result.preSpeed,
            double(original.rigidBody.linearVelocity.z),clock->wheelsSupported,
            clock->normalLoad,clock->mountsActive,clock->mountForce);
    retime(clockSlot,finish,false);
    // A represented contact root at the terminal boundary belongs to
    // the next native interval. The remapped trajectory revision already
    // retires the old heap entries. Preserve outstanding searches when
    // the frontier had deferred roots owned by other bodies.
    if (finish==dt && pending.empty()) return;
    publishFuture(clockSlot,finish);
    for (auto pair:incident[clockSlot]) request(pair);
    discover(clockSlot,finish);
    flush(finish);
};
