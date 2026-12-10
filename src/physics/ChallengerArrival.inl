// Included by the chronological MK2 frontier for the two authored Challenger front sections.
// Each section retains its mass, joints and native owner. Trial impulse and geometry live on copies.
struct ChallengerArrival {
    unsigned slot, wall;
    Shape shape;
    RigidBody stop;
    std::vector<RigidMotionSegment> prefix;
    std::vector<CachedContact> contacts;
    std::vector<glm::vec3> contactPoints;
    unsigned section;
    double finish;
};
const auto tryChallengerArrival=[&](const Key& key,double hit,bool terminal)->std::optional<ChallengerArrival> {
    auto* lab=ChallengerImpact::active;
    if(!lab||!lab->material||!lab->Pair(MakeHandle(key[0]),MakeHandle(key[1])))return {};
    const bool first=!ChallengerImpact::Same(MakeHandle(key[0]),lab->wall);
    const unsigned slot=key[first?0:1],wall=key[first?1:0];
    const unsigned section=unsigned(lab->Index(MakeHandle(slot)));
    // Front pair of this authored sectioned vehicle. No wheel pivots belong
    // to either collider. The cage, joints and wheel owners stay native.
    if(section>1||lab->history->crushed[section])return {};
    const auto& car=bodies[slot];
    const auto& barrier=bodies[wall];
    const auto before=PoseAt(slot,hit);
    if(hit<=0||terminal||key[2]||key[3]||!movable(slot)||car.sleeping||before.IsPlanar()||barrier.HasMotion()||
       car.shape.type!=ShapeType::CompoundBoxes||car.shape.boxes.size()!=1||
       car.shape.pivotOffset!=glm::vec3(0)||barrier.shape.type!=ShapeType::Box||
       barrier.rigidBody.orientation!=glm::quat(1,0,0,0)||
       car.shape.boxes[0].rotation!=glm::quat(1,0,0,0))
        return {};
    const double speed=-before.linearVelocity.z;
    if(speed<12)return {};
    if(std::abs(double(car.shape.boxes[0].halfExtents.z)-.29375)>1e-5)return {};
    if(speed>28||glm::length(glm::vec2(before.linearVelocity))>speed*.14054+.25||
       glm::length(before.angularVelocity)>4.5)
        return {}; // off-axis-or-spinning
    constexpr double maximumStroke=.024, yieldLoad=450000, hardening=1800000;
    const auto axis=before.orientation*glm::vec3(0,0,1);
    if(axis.z<.990268f)return {}; // face-angle
    const double mass=1./before.inverseMass;
    const double incident=.5*mass*speed*speed;
    const auto work=[](double travel){return (yieldLoad+.5*hardening*travel)*travel;};
    // The stock solver still gets the end of this native interval. For a
    // late arrival accept only the stroke that genuinely fits before that
    // boundary, with the same force law. No future phase owns uncharged work.
    constexpr double nativeReserve=.0001;
    const double minimumAverage=.5*(speed+std::sqrt(2*std::max(0.,incident-work(maximumStroke))/mass));
    const double stroke=std::min(maximumStroke, std::max(0.,double(dt)-hit-nativeReserve)*minimumAverage/1.03);
    if(stroke<.001)return {}; // insufficient-material-travel
    const double targetWork=work(stroke);
    const double remainingEnergy=incident-targetWork;
    if(remainingEnergy<=0)return {}; // insufficient-force-envelope
    const double afterSpeed=std::sqrt(2*remainingEnergy/mass);
    const double plasticImpulse=mass*(speed-afterSpeed);

    auto shape=car.shape;
    auto& box=shape.boxes[0];
    box.localCenter.z+=float(.5*stroke);
    box.halfExtents.z-=float(.5*stroke);
    const float wallFront=barrier.rigidBody.position.z+barrier.shape.halfExtents.z;
    const auto bounds=[&](const Shape& s,const auto& p) {
        return ShapeAabb(s,p.position,p.orientation);
    };
    const double entryGap=bounds(car.shape,before).min.z-wallFront;
    if(std::abs(entryGap)>1e-4)return {}; // entry-gap
    std::vector<RigidMotionSegment> motion;
    for(auto leaf:car.motion.Segments()) {
        if(leaf.begin>=hit)break;
        if(leaf.end>hit) {
            const auto p=leaf.EvaluateGeometry(hit);
            leaf.end=hit;leaf.endPosition=p.position;leaf.endOrientation=p.orientation;
        }
        motion.push_back(leaf);
    }
    if(motion.empty()||motion.back().end!=hit)return {}; // prefix
    auto drift=before;
    drift.linearVelocity.z=float(-.5*(speed+afterSpeed));
    // Root the end of the crush against the actual rotating front, rather
    // than assuming a level box advances exactly the local strip stroke.
    const auto endPose=[&](double time) {
        std::vector<RigidMotionSegment> path;
        AppendDynamicRigidMotion(path,MakeHandle(slot).id,drift,hit,time);
        return path.back().Evaluate(time);
    };
    double lo=hit,hi=dt-1e-6;
    if(hi<=lo || bounds(shape,endPose(hi)).min.z-wallFront>entryGap)
        return {}; // insufficient-native-interval-us
    for(int i=0;i<24;++i) {
        const double mid=(lo+hi)*.5;
        if(bounds(shape,endPose(mid)).min.z-wallFront>entryGap)lo=mid;
        else hi=mid;
    }
    const double end=hi,duration=end-hit;
    AppendDynamicRigidMotion(motion,MakeHandle(slot).id,drift,hit,end);
    for(int i=1;i<16;++i) {
        const double f=double(i)/16;
        auto intermediate=car.shape;
        intermediate.boxes[0].localCenter.z+=float(.5*stroke*f);
        intermediate.boxes[0].halfExtents.z-=float(.5*stroke*f);
        const auto pose=endPose(hit+duration*f);
        const double test=bounds(intermediate,pose).min.z-wallFront;
        if(std::abs(test)>1e-4) return {}; // compression-envelope
    }
    auto compressed=motion.back().Evaluate(end);
    compressed.linearVelocity.z=float(-afterSpeed);
    const double endGap=bounds(shape,compressed).min.z-wallFront;
    if(std::abs(endGap-entryGap)>5e-5 || std::abs(endGap)>1e-4)
        return {}; // crush-path-geometry


    // No wheel support may be owned by the local strip. Adjacent structural
    // sections advance on their existing ledgers and retain their joints.
    // Reject intersecting responding body sweeps in this short contact phase.
    Aabb protectedBounds=bounds(car.shape,before);
    auto outer=bounds(shape,compressed);
    auto projected=compressed;
    projected.position+=compressed.linearVelocity*float(dt-end);
    outer=outer.Union(bounds(shape,projected));
    protectedBounds=protectedBounds.Union(outer).Expanded(.005f);
    for(unsigned other:aliveSlots) {
        if(other==wall||other==slot||!CanRespond(slot,other))continue;
        const auto& object=bodies[other];
        if(object.sensor||object.queryOnly)continue;
        auto otherBounds=bounds(object.shape,GeometryPoseAt(other,hit));
        otherBounds=otherBounds.Union(bounds(object.shape,GeometryPoseAt(other,dt)));
        if(protectedBounds.Overlaps(otherBounds))
            return {}; // competing-contact
    }
    for(const auto& support:constraintSupports)
        if(ChallengerImpact::Same(support.body,MakeHandle(slot)))
            return {}; // wheel-on-crush-section
    auto trial=std::make_unique<Impl>();
    const auto add=[&](const Body& owner,const Shape& s,const RigidBody& r) {
        auto h=trial->AddBody(s,r.position,r.orientation,&owner==&car,
                             &owner==&car?float(mass):0.f,owner.friction,owner.restitution);
        trial->Get(h)->rigidBody=r;
        return h.id&kSlotMask;
    };
    const auto sa=first?add(car,shape,compressed):add(barrier,barrier.shape,barrier.rigidBody);
    const auto sb=first?add(barrier,barrier.shape,barrier.rigidBody):add(car,shape,compressed);
    trial->stepDuration=dt;
    bool accepted=false;
    {
        struct Restore {ChallengerImpact::Session* capture;~Restore(){ChallengerImpact::active=capture;}} restore{lab};
        ChallengerImpact::active=nullptr;
        accepted=trial->Mk2ResolveArrival(sa,sb,0,0,0);
    }
    if(!accepted||trial->stats.impactResponsesApplied!=1||
       trial->mk2ImpactObservations.empty()||trial->mk2ImpactObservations.size()>4)
        return {}; // hard-stop-response
    const unsigned scratchCar=first?sa:sb, scratchWall=first?sb:sa;
    auto stop=trial->bodies[scratchCar].rigidBody;
    const auto firstStop=stop;
    const std::size_t firstRows=trial->mk2ImpactObservations.size();

    // Mirror retime's free-motion path, including the transported physical
    // angular velocity. Only this wall and previously solved static wheel
    // supports are admitted in the remainder of this native interval.
    const auto freeTail=[&](const RigidBody& body,double from) {
        std::vector<RigidMotionSegment> path;
        AppendDynamicRigidMotion(path,MakeHandle(slot).id,body,from,dt);
        for(auto& leaf:path) {
            leaf.hasPhysicalLinearVelocity=true;
            leaf.physicalLinearVelocity=body.linearVelocity;
            leaf.angularVelocity=TransportAngularVelocity(body.inverseInertiaLocal,
                body.orientation,leaf.orientation,body.angularVelocity);
        }
        return path;
    };
    const auto pose=[&](const std::vector<RigidMotionSegment>& path,double time) {
        const auto leaf=std::lower_bound(path.begin(),path.end(),time,
            [](const auto& segment,double t){ return segment.end<t; });
        const auto& segment=leaf==path.end()?path.back():*leaf;
        return segment.Evaluate(std::min(time,segment.end));
    };
    constexpr int tailSamples=32;
    auto finish=end;
    auto tail=freeTail(stop,end);
    const glm::dvec3 wallCenter(barrier.rigidBody.position);
    const glm::dvec3 wallHalf(barrier.shape.halfExtents);
    const auto point=[](const RigidBody& body,glm::dvec3 local){
        return glm::dvec3(body.position)+ContactRotation(body.orientation)*local;
    };
    const auto signedSpeed=[](const RigidBody& body,glm::dvec3 local){
        return (glm::dvec3(body.linearVelocity)+glm::cross(glm::dvec3(body.angularVelocity),
            ContactRotation(body.orientation)*local)).z;
    };
    std::array<glm::dvec3,4> vertices;
    unsigned n=0;
    for(int x:{-1,1})for(int y:{-1,1})
        vertices[n++]=glm::dvec3(box.localCenter)+glm::dvec3(box.halfExtents)*glm::dvec3(x,y,-1);
    // The lab front fits inside the barrier's side edges. Clip its four
    // edges to the barrier's vertical span, admitting both in-face
    // vertices and edge intersections. Each witness retains its geometry
    // and is tested using the velocity of the material at that point.
    constexpr std::array<std::array<unsigned,2>,4> edges{{{0,1},{1,3},{3,2},{2,0}}};
    constexpr unsigned featureCount=12;
    const auto witnessAt=[&](const RigidBody& body,unsigned id)->std::optional<glm::dvec3> {
        const double low=wallCenter.y-wallHalf.y, high=wallCenter.y+wallHalf.y;
        if(id<vertices.size()){
            const auto p=point(body,vertices[id]);
            if(p.y>=low && p.y<=high)return vertices[id];
            return {};
        }
        const auto edge=edges[(id-vertices.size())/2];
        const auto a=vertices[edge[0]], b=vertices[edge[1]];
        const double ay=point(body,a).y, by=point(body,b).y;
        const double clip=(id-vertices.size())%2==0?low:high;
        if(ay==by)return {};
        const double t=(clip-ay)/(by-ay);
        if(t>0 && t<1)return a+t*(b-a);
        return {};
    };
    const auto frontFits=[&](const RigidBody& body) {
        return std::all_of(vertices.begin(),vertices.end(),[&](glm::dvec3 local){
            return std::abs(point(body,local).x-wallCenter.x)<wallHalf.x-.001;
        });
    };
    const auto gap=[&](const RigidBody& body){
        double minimum=std::numeric_limits<double>::infinity();
        for(unsigned id=0;id<featureCount;++id)
            if(const auto local=witnessAt(body,id))
                minimum=std::min(minimum,point(body,*local).z-wallFront);
        return minimum;
    };
    const auto approaching=[&](const RigidBody& body,unsigned id){
        const auto local=witnessAt(body,id);
        return local && point(body,*local).z<=wallFront && signedSpeed(body,*local)<-JudasPhysicsDetail::kMk2ImpactApproach;
    };
    std::vector<std::pair<RigidBody,RigidBody>> phases;
    std::vector<RigidBody> anchorPoses(firstRows,first?compressed:barrier.rigidBody);
    auto supportPose=stop;
    const auto certifyTail=[&](const RigidBody& start,double at,const std::vector<RigidMotionSegment>& path) {
        // For the full-face Challenger wall, bound each vertex's normal
        // acceleration by the free rigid rotation envelope. Per-vertex
        // velocities avoid counting purely tangential or cancelling motion
        // as approach at a resting corner.
        const double h=dt-at;
        const double radius=ShapeBoundingRadius(shape);
        const double spin=glm::length(start.angularVelocity);
        const glm::dmat3 inverse(start.inverseInertiaLocal);
        const auto I=glm::inverse(inverse);
        const auto frobenius=[](const glm::dmat3& m) {
            return std::sqrt(glm::dot(m[0],m[0])+glm::dot(m[1],m[1])+glm::dot(m[2],m[2]));
        };
        const double inverseCondition=frobenius(inverse)*frobenius(I);
        const double growth=1-inverseCondition*spin*h;
        if(growth<=.5)return false;
        const double maximumSpin=spin/growth;
        for(auto vertex:vertices) {
            const auto worldPoint=point(start,vertex);
            const double swept=(glm::length(start.linearVelocity)+radius*maximumSpin)*h;
            if(std::abs(worldPoint.y-wallCenter.y)+swept>=wallHalf.y ||
               std::abs(worldPoint.x-wallCenter.x)+swept>=wallHalf.x)return false;
        }
        const double curvature=radius*maximumSpin*maximumSpin*(1+inverseCondition);
        const double spacing=h/tailSamples;
        // 2 um covers the represented float translation/rotation samples.
        const double guard=curvature*spacing*spacing/8+2e-6;
        double minimum=gap(start);
        for(int i=1;i<=tailSamples;++i) {
            const auto sample=pose(path,i==tailSamples?double(dt):at+h*i/tailSamples);
            minimum=std::min(minimum,gap(sample));
        }
        return minimum-guard>=-1e-4;
    };
    constexpr unsigned closureLimit=6;
    for(unsigned pass=0;pass<=closureLimit;++pass) {
        if(certifyTail(stop,finish,tail))break;
        double earliest=dt;
        // Every feature was formerly rescanning these same time samples.
        // At the first sample with approach, refine each candidate in that
        // bracket and retain the same chronological minimum.
        double lo=finish;
        for(int i=0;i<=tailSamples;++i) {
            const double time=i==tailSamples?double(dt):finish+(dt-finish)*i/tailSamples;
            const auto candidate=pose(tail,time);
            if(!frontFits(candidate))return {}; // wall-side-outside-envelope
            for(unsigned id=0;id<featureCount;++id) {
                if(!approaching(candidate,id))continue;
                double low=lo,high=time;
                for(int refine=0;refine<24;++refine) {
                    const double t=.5*(low+high);
                    if(approaching(pose(tail,t),id))high=t;
                    else low=t;
                }
                earliest=std::min(earliest,high);
            }
            if(earliest<dt)break;
            lo=time;
        }
        if(earliest>=dt)break;
        if(pass==closureLimit) {
            return {}; // remaining-wall-closure-cap
        }
        finish=earliest;
        supportPose=pose(tail,finish);
        const auto rowsBefore=trial->mk2ImpactObservations.size();
        ContactManifold closing;
        for(unsigned id=0;id<featureCount;++id) {
            const auto local=witnessAt(supportPose,id);
            if(!local)continue;
            const auto witness=point(supportPose,*local);
            const double separation=witness.z-wallFront;
            if(separation>2e-6)continue;
            if(separation<-.0001)
                return {}; // front-contact-arrived-penetrating
            if(closing.count==4)return {}; // front-contact-cap
            const glm::dvec3 wallWitness(witness.x,witness.y,wallFront);
            const glm::dvec3 anchor=(witness+wallWitness)*.5;
            const auto carLocal=[&](glm::dvec3 p){
                return glm::transpose(ContactRotation(supportPose.orientation))*
                    (p-glm::dvec3(supportPose.position));
            };
            Contact c{};
            c.hit=c.hasLocalAnchors=true;
            c.point=glm::vec3(anchor);
            c.normal={0,0,first?1.f:-1.f};
            c.preciseNormal=glm::dvec3(c.normal);
            c.signedSeparation=separation;
            c.penetration=float(-separation);
            c.separationState=separation<0?SeparationState::Penetrating:SeparationState::Touching;
            c.localAnchorA=first?carLocal(anchor):anchor-wallCenter;
            c.localAnchorB=first?anchor-wallCenter:carLocal(anchor);
            c.localWitnessA=first?*local:wallWitness-wallCenter;
            c.localWitnessB=first?wallWitness-wallCenter:*local;
            closing.Add(c);
        }
        if(!closing.count)return {}; // front-contact-revalidation
        for(auto leaf:tail) {
            if(leaf.begin>=finish)break;
            if(leaf.end>finish) {
                leaf.end=finish;leaf.endPosition=supportPose.position;
                leaf.endOrientation=supportPose.orientation;
            }
            motion.push_back(leaf);
        }
        trial->bodies[scratchCar].rigidBody=supportPose;
        trial->bodies[scratchCar].restitution=trial->bodies[scratchWall].restitution=0;
        trial->InvalidateImpactPose(scratchCar);
        std::vector<unsigned> changed;
        DynamicAabbTree emptyFuture;
        bool closed=false;
        {
            struct Restore {ChallengerImpact::Session* capture;~Restore(){ChallengerImpact::active=capture;}} restore{lab};
            ChallengerImpact::active=nullptr;
            closed=trial->Mk2ResolveArrivalBatch(sa,sb,0,0,0,changed,emptyFuture,&closing);
        }
        if(!closed || changed.size()!=1 || changed[0]!=scratchCar ||
           trial->mk2ImpactObservations.size()<=rowsBefore ||
           trial->mk2ImpactObservations.size()>rowsBefore+4)
            return {}; // remaining-wall-closure
        stop=trial->bodies[scratchCar].rigidBody;
        for(std::size_t j=rowsBefore;j<trial->mk2ImpactObservations.size();++j)
            anchorPoses.push_back(first?supportPose:barrier.rigidBody);
        phases.emplace_back(supportPose,stop);
        tail=freeTail(stop,finish);
    }

    const auto kinetic=[&](const RigidBody& rb) {
        const auto q=glm::mat3_cast(glm::normalize(glm::dquat(rb.orientation)));
        const auto w=glm::transpose(q)*glm::dvec3(rb.angularVelocity);
        return .5*(mass*glm::dot(glm::dvec3(rb.linearVelocity),glm::dvec3(rb.linearVelocity))+
              glm::dot(w,glm::inverse(glm::dmat3(rb.inverseInertiaLocal))*w));
    };
    const double compressionDrop=kinetic(before)-kinetic(compressed);
    const double firstStopLoss=kinetic(compressed)-kinetic(firstStop);
    double supportLoss=0,driftWork=0;
    auto past=firstStop;
    for(const auto& phase:phases) {
        driftWork+=kinetic(past)-kinetic(phase.first);
        supportLoss+=kinetic(phase.first)-kinetic(phase.second);
        past=phase.second;
    }
    glm::dvec3 impulse(0,0,plasticImpulse), torque(0);
    const glm::dvec3 origin(before.position);
    // Applied along the section centre throughout the strip interval.
    // The impulse work is represented by the midpoint drift.
    torque=glm::cross(.5*(glm::dvec3(compressed.position)-origin),impulse);
    std::vector<glm::vec3> contactPoints;
    contactPoints.reserve(trial->mk2ImpactObservations.size()+1);
    contactPoints.emplace_back(compressed.position.x,compressed.position.y,wallFront);
    for(std::size_t i=0;i<trial->mk2ImpactObservations.size();++i) {
        const auto& c=trial->mk2ImpactObservations[i];
        const auto& anchor=anchorPoses[i];
        const glm::dvec3 point=glm::dvec3(anchor.position)+ContactRotation(anchor.orientation)*c.localAnchorA;
        const glm::dvec3 j=(first?1.:-1.)*(glm::dvec3(c.normal)*double(c.normalImpulse)+glm::dvec3(c.tangentImpulse));
        contactPoints.emplace_back(point);
        impulse+=j;
        torque+=glm::cross(point-origin,j);
    }
    const auto angularMomentum=[&](const RigidBody& rb) {
        const auto q=ContactRotation(rb.orientation);
        const auto spin=q*glm::inverse(glm::dmat3(rb.inverseInertiaLocal))*glm::transpose(q)*
            glm::dvec3(rb.angularVelocity);
        return spin+glm::cross(glm::dvec3(rb.position)-origin,mass*glm::dvec3(rb.linearVelocity));
    };
    const double angular=glm::length(angularMomentum(stop)-angularMomentum(before)-torque);
    const double momentum=glm::length(mass*(glm::dvec3(stop.linearVelocity)-glm::dvec3(before.linearVelocity))-impulse);
    const double energyAllowance=.005*.5*mass*speed*speed;
    if(std::abs(compressionDrop-targetWork)>energyAllowance||std::abs(driftWork)>energyAllowance||
       firstStopLoss<-energyAllowance||supportLoss<-energyAllowance||
       momentum>.002*glm::length(impulse)||angular>.1)
        return {}; // work-or-momentum

    const double frontRadius=ShapeBoundingRadius(shape);
    // Bound projected z-motion using all front vertices, including those
    // just outside the face, since a clipped witness is their interpolation.
    const double speedBound=std::abs(stop.linearVelocity.z)+glm::length(stop.angularVelocity)*frontRadius;
    const double sampleGuard=speedBound*(dt-finish)/(2*tailSamples);
    double minGap=gap(stop);
    for(int i=1;i<=tailSamples;++i) {
        const auto sample=pose(tail,i==tailSamples?double(dt):finish+(dt-finish)*i/tailSamples);
        if(!frontFits(sample))return {}; // wall-side-outside-envelope
        minGap=std::min(minGap,gap(sample));
    }
    if(minGap-sampleGuard < -1e-4 && !certifyTail(stop,finish,tail))
        return {}; // closed-tail-geometry

    if(lab->forceReject)return {}; // forced-before-publication
    CachedContact plastic{};
    const auto& anchor=first?compressed:barrier.rigidBody;
    plastic.localAnchorA=glm::transpose(ContactRotation(anchor.orientation))*
        (glm::dvec3(contactPoints.front())-glm::dvec3(anchor.position));
    plastic.normal={0,0,first?1.f:-1.f};
    plastic.normalImpulse=float(plasticImpulse);
    trial->mk2ImpactObservations.insert(trial->mk2ImpactObservations.begin(),plastic);
    return ChallengerArrival{slot,wall,std::move(shape),stop,std::move(motion),
        std::move(trial->mk2ImpactObservations),std::move(contactPoints),section,finish};
};

const auto publishChallengerArrival=[&](ChallengerArrival& trial,const Key& key) {
    auto* lab=ChallengerImpact::active;
    auto& body=bodies[trial.slot];
    mk2ImpactObservations.reserve(mk2ImpactObservations.size()+trial.contacts.size());
    body.rigidBody=trial.stop;
    body.motion.SetRecorded(std::move(trial.prefix));
    body.shape=std::move(trial.shape);
    body.boundingRadius=ShapeBoundingRadius(body.shape);
    body.currentBound.valid=body.previousBound.valid=false;
    body.boundPreparationValid=false;
    InvalidateImpactPose(trial.slot);
    if(++impactGeometryEpoch==0) {
        for(auto& memo:impactGeometryMemo)memo.epoch=0;
        for(auto& memo:impactSearchMemo)memo.epoch=0;
        ++impactGeometryEpoch;
    }
    const unsigned a=key[0],b=key[1];
    const auto ha=MakeHandle(a),hb=MakeHandle(b);
    for(std::size_t i=0;i<trial.contacts.size();++i) {
        auto& c=trial.contacts[i];
        c.key={a,b,bodies[a].generation,bodies[b].generation,0,0};
        c.observationRevisionA=bodies[a].contactObservationRevision;
        c.observationRevisionB=bodies[b].contactObservationRevision;
        Contact patch{};
        patch.normal=c.normal;
        patch.point=trial.contactPoints[i];
        Observe(a,b,patch,c.normalImpulse);
        mk2ImpactObservations.push_back(c);
    }
    stepTouches[std::minmax(ha.id,hb.id)].impulseAvailable=true;
    ++stats.impactResponseAttempts;
    ++stats.impactResponsesApplied;
    lab->history->crushed[trial.section]=true;
};
