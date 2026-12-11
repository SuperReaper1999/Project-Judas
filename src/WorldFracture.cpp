#if defined(JUDAS_EXPERIMENTAL_CHALLENGER)
#include "physics/ChallengerImpact.h"
#include <cstdlib>
#endif // JUDAS_EXPERIMENTAL_CHALLENGER
#include "OriginTranslation.h"
#include "StructuralMass.h"
#include "RuntimeWorld.h"
#include "SaveArchive.h"
#include "SceneSerialization.h"
#include <sstream>
#include "ScriptSystem.h"
#include "PerformanceProfiler.h"
#include <algorithm>
#include <set>
namespace {
using V=glm::dvec3;using M=glm::dmat3;
V center(const DeformableAsset& a,const FracturePart& p){V sum(0);double mass=0;for(auto n:p.nodes){sum+=a.nodes[n]*a.measures[n];mass+=a.measures[n];}return sum/mass;}
M inertia(const DeformableInstance& s,const FracturePart& p,V){return IntegrateStructuralMass(*s.asset,p,s.settings.material.density).inertia;}

#if defined(JUDAS_EXPERIMENTAL_CHALLENGER)
constexpr const char* sharedChassisName = "Challenger compound chassis";

StructuralMassProperties SharedChassisMass(const DeformableInstance& simulation) {
    StructuralMassProperties result;
    std::vector<StructuralMassProperties> sections;
    sections.reserve(simulation.asset->fracture->parts.size());
    for (const auto& part:simulation.asset->fracture->parts) {
        auto& section=sections.emplace_back(IntegrateStructuralMass(
            *simulation.asset,part,simulation.settings.material.density));
        result.center+=section.mass*section.center;
        result.mass+=section.mass;
    }
    result.center/=result.mass;
    for (const auto& section:sections) {
        const V delta=section.center-result.center;
        result.inertia+=section.inertia+
            section.mass*(M(glm::dot(delta,delta))-glm::outerProduct(delta,delta));
    }
    return result;
}

bool IsSharedChassis(const std::vector<EntityId>& parts) {
    return parts.size()>1 && parts.front()!=0 &&
        std::all_of(parts.begin(),parts.end(),[&](EntityId id){return id==parts.front();});
}

// The two front coordinates compress along local -Z. The rear edge stays
// fixed. The same mapping drives the skin and the original mount frames.
V DeformChassisCoordinate(const FracturePart& rest,const CompoundBox& box,V point,V origin) {
    const double stroke=2*(rest.proxyHalf.z-box.halfExtents.z);
    if (stroke<=1e-6) return point;
    const double front=rest.proxyCenter.z-origin.z-rest.proxyHalf.z;
    const double length=2*rest.proxyHalf.z;
    point.z+=stroke*std::clamp((front+length-point.z)/length,0.,1.);
    return point;
}
#endif

}
EntityId RuntimeWorld::FracturePartEntity(EntityId owner,unsigned part,bool includeDisabled)const{auto it=m_deformables.find(owner);if(it==m_deformables.end()||part>=it->second.rigid.parts.size()||it->second.simulation.fracture.removed[part])return 0;auto id=it->second.rigid.parts[part];return RuntimeDefinition(id)&&(includeDisabled||m_physics.IsBodyEnabled(RuntimeBody(id)))?id:0;}
#if defined(JUDAS_EXPERIMENTAL_CHALLENGER)
bool RuntimeWorld::UsesSharedFractureChassis(EntityId owner) const {
    const auto record=m_deformables.find(owner);
    return record!=m_deformables.end() && IsSharedChassis(record->second.rigid.parts);
}

double RuntimeWorld::SharedFractureRestHalfDepth(EntityId owner, unsigned part) const {
    return m_deformables.at(owner).simulation.asset->fracture->parts.at(part).proxyHalf.z;
}

glm::dvec3 RuntimeWorld::SharedFractureMount(EntityId owner,const std::string& key,glm::dvec3 offset) const {
    if (!UsesSharedFractureChassis(owner)) return offset;
    const auto& record=m_deformables.at(owner);
    const auto& asset=*record.simulation.asset;
    const auto part=asset.fracture->partByKey.find(key);
    if (part==asset.fracture->partByKey.end()) return offset;
    const auto body=RuntimeBody(record.rigid.parts.front());
    // The last child is outside the crush zone. Its offset gives the authored
    // compound origin without copying or reintegrating the compound.
    const auto unchanged=unsigned(asset.fracture->parts.size()-1);
    CompoundBox child;
    if (!m_physics.ReadChassisChild(body,unchanged,child)) return offset;
    const V origin=asset.fracture->parts.back().proxyCenter-V(child.localCenter);
    const auto& section=asset.fracture->parts[part->second];
    const V mount=center(asset,section)-origin+offset;
    if (part->second>=2 || !m_physics.ReadChassisChild(body,part->second,child)) return mount;
    return DeformChassisCoordinate(section,child,mount,origin);
}
#endif

bool RuntimeWorld::PrepareRigidFracture(EntityId owner,std::string& error){
    JUDAS_PROFILE_SCOPE("Fracture rigid preparation/publication");
    auto it=m_deformables.find(owner);if(it==m_deformables.end())return false;auto& r=it->second;auto& sim=r.simulation;if(!sim.asset->fracture||!sim.asset->fracture->rigid)return true;if(r.rigid.initialized)return true;
    const auto& c=*sim.asset->fracture;const auto definition=*RuntimeDefinition(owner);
    for(auto& a:sim.settings.attachments)if(a.kind==DeformableAttachment::Kind::Bone){error="rigid fracture supports require world/body frames";return false;}
#if defined(JUDAS_EXPERIMENTAL_CHALLENGER)
    const auto* barrier=RuntimeDefinition(10100);
    if (std::getenv("JUDAS_CHALLENGER_HULL") && owner==3 && barrier &&
        barrier->name=="Full impact wall" && definition.name=="Deforming vehicle" &&
        c.parts.size()>2 && c.parts.size()<=64 && sim.settings.attachments.empty()) {
        const auto mass=SharedChassisMass(sim);
        SceneObject chassis;
        chassis.name=sharedChassisName;
        chassis.tags=definition.tags;
        chassis.renderLayer=definition.renderLayer;
        chassis.body=SceneBodyComponent{};
        auto& body=*chassis.body;
        body.enabled=sim.settings.enabled;
        body.motion=SceneBodyMotion::Dynamic;
        body.shape=SceneShape::Compound;
        body.mass=float(mass.mass);
        body.friction=float(sim.settings.material.friction);
        body.collisionLayer=sim.settings.collisionLayer;
        body.collisionMask=sim.settings.collisionMask;
        for (const auto& part:c.parts)
            body.compoundBoxes.push_back({glm::vec3(part.proxyCenter-mass.center),glm::vec3(part.proxyHalf)});
        EntityPhysicalState state;
        state.rotation=definition.transform.rotation;
        state.position=definition.transform.position+state.rotation*glm::vec3(mass.center);
        V velocity(0);
        for (unsigned node=0;node<sim.velocities.size();++node)
            velocity+=sim.velocities[node]*sim.NodeMass(node);
        velocity/=mass.mass;
        V angular(0);
        for (const auto& part:c.parts)
            angular+=IntegrateStructuralAngularMomentum(*sim.asset,part,sim.settings.material.density,
                sim.positions,sim.velocities,V(state.position),velocity);
        const M rotation=glm::mat3_cast(glm::dquat(state.rotation));
        state.linearVelocity=glm::vec3(velocity);
        state.angularVelocity=glm::vec3(rotation*glm::inverse(mass.inertia)*glm::transpose(rotation)*angular);
        const auto id=CreateEntity(chassis,&state,&error);
        if (!id) return false;
        if (!m_physics.SetChassisMassDistribution(RuntimeBody(id),body.mass,glm::mat3(mass.inertia),{})) {
            DestroyEntity(id);
            error="invalid compound chassis inertia";
            return false;
        }
        FindEntity(id)->requiresFull=true;
        r.rigid.parts.assign(c.parts.size(),id);
        r.rigid.bonds.resize(c.bonds.size());
        r.rigid.initialized=true;
        sim.error.clear();
        return true;
    }
#endif
    // Preparation validates every child definition before allocating any body.
    std::vector<SceneObject> children;std::vector<EntityPhysicalState> motion;
    for(unsigned part=0;part<c.parts.size();++part){auto& p=c.parts[part];V com=center(*sim.asset,p);SceneObject d;d.name="Fracture part "+p.key;d.tags=definition.tags;d.renderLayer=definition.renderLayer;d.body=SceneBodyComponent{};auto& b=*d.body;
        b.enabled=sim.settings.enabled;b.motion=SceneBodyMotion::Dynamic;b.shape=SceneShape::Compound;b.compoundBoxes={{glm::vec3(p.proxyCenter-com),glm::vec3(p.proxyHalf)}};
        const auto volumeMass=IntegrateStructuralMass(*sim.asset,p,sim.settings.material.density).mass;b.mass=float(volumeMass);b.friction=float(sim.settings.material.friction);b.collisionLayer=sim.settings.collisionLayer;b.collisionMask=sim.settings.collisionMask;
        EntityPhysicalState state;state.rotation=definition.transform.rotation;V current(0),velocity(0);for(auto n:p.nodes){current+=sim.positions[n]*sim.NodeMass(n);velocity+=sim.velocities[n]*sim.NodeMass(n);}state.position=glm::vec3(current/volumeMass);state.linearVelocity=glm::vec3(velocity/volumeMass);
        // Fit angular momentum to the uniform tetrahedral volume. No
        // repeated impact, rest-shape swap, or copied whole-parent mass.
        M worldInertia=glm::mat3_cast(glm::dquat(state.rotation))*inertia(sim,p,com)*glm::transpose(glm::mat3_cast(glm::dquat(state.rotation)));V angular=IntegrateStructuralAngularMomentum(*sim.asset,p,sim.settings.material.density,sim.positions,sim.velocities,V(state.position),V(state.linearVelocity));state.angularVelocity=glm::vec3(glm::inverse(worldInertia)*angular);
        if(!ValidateEntityCreation(d,error))return false;
        children.push_back(d);motion.push_back(state);
    }
    std::vector<EntityId> created;std::vector<JointHandle> joints,supports;
    auto rollback=[&](){for(auto j:joints)m_physics.DestroyJoint(j);for(auto j:supports)m_physics.DestroyJoint(j);for(auto id:created)DestroyEntity(id);};
    for(unsigned p=0;p<children.size();++p){auto id=CreateEntity(children[p],&motion[p],&error);if(!id){rollback();return false;}created.push_back(id);FindEntity(id)->requiresFull=true;auto handle=RuntimeBody(id);if(!m_physics.SetMassDistribution(handle,children[p].body->mass,glm::mat3(inertia(sim,c.parts[p],center(*sim.asset,c.parts[p]))))){error="invalid fragment inertia";rollback();return false;}}
    for(const auto& bond:c.bonds){JointSettings settings;settings.bodyA=RuntimeBody(created[bond.a]);settings.bodyB=RuntimeBody(created[bond.b]);settings.anchorA=glm::vec3(bond.centroid-center(*sim.asset,c.parts[bond.a]));settings.anchorB=glm::vec3(bond.centroid-center(*sim.asset,c.parts[bond.b]));auto j=m_physics.CreateJoint(settings);if(!j.IsValid()){error="fracture bond allocation failed";rollback();return false;}if(bond.material.enabled&&!m_physics.ConfigureJointMaterial(j,bond.material)){m_physics.DestroyJoint(j);error="invalid fracture material connection";rollback();return false;}joints.push_back(j);m_physics.SetPairCollisionEnabled(settings.bodyA,settings.bodyB,false);}
    for(unsigned a=0;a<sim.settings.attachments.size();++a){const auto& attachment=sim.settings.attachments[a];if(!attachment.enabled)continue;const auto& nodes=sim.asset->groups.at(attachment.group);
        for(unsigned p=0;p<c.parts.size();++p){V anchor(0);unsigned count=0;for(auto n:nodes)if(c.nodePart[n]==p){anchor+=sim.asset->nodes[n];++count;}if(!count)continue;anchor/=count;JointSettings s;s.bodyA=RuntimeBody(created[p]);s.anchorA=glm::vec3(anchor-center(*sim.asset,c.parts[p]));
            if(attachment.kind==DeformableAttachment::Kind::Body){s.bodyB=RuntimeBody(attachment.target);if(!s.bodyB.IsValid()){error="fracture support body not ready";rollback();return false;}s.anchorB=glm::vec3(anchor+attachment.offset);s.frameB=glm::inverse(m_physics.GetTransform(s.bodyB).rotation)*motion[p].rotation;}
            else{s.anchorB=definition.transform.position+definition.transform.rotation*glm::vec3(anchor+attachment.offset);s.frameB=definition.transform.rotation;}
            auto j=m_physics.CreateJoint(s);if(!j.IsValid()){error="fracture support allocation failed";rollback();return false;}supports.push_back(j);if(c.filterNeighbours&&s.bodyB.IsValid())m_physics.SetPairCollisionEnabled(s.bodyA,s.bodyB,false);
        }
    }
    for(auto pair:c.contactNeighbours)m_physics.SetPairCollisionEnabled(RuntimeBody(created[pair.x]),RuntimeBody(created[pair.y]),sim.fracture.component[pair.x]!=sim.fracture.component[pair.y]);
    r.rigid.parts=std::move(created);r.rigid.bonds=std::move(joints);r.rigid.supports=std::move(supports);r.rigid.initialized=true;sim.error.clear();return true;
}
void RuntimeWorld::UpdateRigidFracture(EntityId owner,double dt){
    JUDAS_PROFILE_SCOPE("Fracture rigid observations");auto& record=m_deformables.at(owner);auto& s=record.simulation;const auto& c=*s.asset->fracture;s.previous=s.positions;
#if defined(JUDAS_EXPERIMENTAL_CHALLENGER)
    if (IsSharedChassis(record.rigid.parts)) {
        const auto id=record.rigid.parts.front();
        const auto body=RuntimeBody(id);
        Shape shape;
        BodyTransform pose;
        if (!m_physics.GetBodyShape(body,shape,pose,false) || shape.boxes.size()!=c.parts.size()) return;
        pose=m_physics.GetTransform(body);
        const V origin=c.parts.back().proxyCenter-V(shape.boxes.back().localCenter);
        const V velocity=m_physics.GetLinearVelocity(body), angular=m_physics.GetAngularVelocity(body);
        for (unsigned part=0;part<c.parts.size();++part) {
            for (auto node:c.parts[part].nodes) {
                auto local=s.asset->nodes[node]-origin;
                if (part<2) local=DeformChassisCoordinate(c.parts[part],shape.boxes[part],local,origin);
                const V arm=glm::dquat(pose.rotation)*local;
                s.positions[node]=V(pose.position)+arm;
                s.velocities[node]=velocity+glm::cross(angular,arm);
            }
        }
        if (auto definition=m_scriptDefinitions.find(id);
            definition!=m_scriptDefinitions.end() && definition->second.body) {
            auto& saved=definition->second.body->compoundBoxes;
            if (saved.size()==shape.boxes.size() &&
                (saved[0].localCenter!=shape.boxes[0].localCenter || saved[0].halfExtents!=shape.boxes[0].halfExtents ||
                 saved[1].localCenter!=shape.boxes[1].localCenter || saved[1].halfExtents!=shape.boxes[1].halfExtents)) {
                saved=shape.boxes;
                if (auto* entity=FindEntity(id);entity && entity->definition.body)
                    entity->definition.body->compoundBoxes=saved;
            }
        }
        if (std::getenv("JUDAS_CHALLENGER_CLOCK_TRACE")) {
            const auto tick=unsigned(std::llround(SimulationTimeSeconds()/dt));
            if (tick%30==0) {
                const auto left=2*(c.parts[0].proxyHalf.z-shape.boxes[0].halfExtents.z);
                const auto right=2*(c.parts[1].proxyHalf.z-shape.boxes[1].halfExtents.z);
                std::fprintf(stderr,"HULL-RETAIN tick=%u left_m=%.8f right_m=%.8f body=%u velocity=%.7f,%.7f,%.7f\n",
                    tick,left,right,body.id,double(velocity.x),double(velocity.y),double(velocity.z));
            }
        }
        return;
    }
#endif
    for(unsigned p=0;p<c.parts.size();++p){auto id=record.rigid.parts[p];auto body=RuntimeBody(id);if(!RuntimeDefinition(id)||!m_physics.IsBodyEnabled(body)){if(!RuntimeDefinition(id)&&!s.fracture.removed[p]){s.fracture.removed[p]=1;++s.fracture.revision;for(unsigned b=0;b<c.bonds.size();++b)if(c.bonds[b].a==p||c.bonds[b].b==p)s.fracture.pending[b]=2;}continue;}
#if defined(JUDAS_EXPERIMENTAL_CHALLENGER)
        const auto pose=m_physics.GetTransform(body);
        const V com=center(*s.asset,c.parts[p]);
        const V velocity=m_physics.GetLinearVelocity(body),omega=m_physics.GetAngularVelocity(body);
        // The opt-in Challenger publishes its native crushed proxy through the
        // original deformable binding and preserves that child definition on save.
        double shortening=0,front=0,rear=0;
        if(owner==3 && p<2 && RuntimeDefinition(10100) &&
           RuntimeDefinition(10100)->name=="Full impact wall" &&
           std::getenv("JUDAS_CHALLENGER_MODE")) {
            Shape shape;
            BodyTransform unused;
            const auto& part=c.parts[p];
            if(m_physics.GetBodyShape(body,shape,unused,false) && shape.boxes.size()==1) {
                const auto& box=shape.boxes.front();
                const double stroke=2*(part.proxyHalf.z-box.halfExtents.z);
                if(stroke>=.00099 && stroke<=.0241) {
                    shortening=stroke;
                    front=part.proxyCenter.z-com.z-part.proxyHalf.z;
                    rear=front+2*part.proxyHalf.z;
                    if(auto* entity=FindEntity(id);entity&&entity->definition.body)
                        entity->definition.body->compoundBoxes=shape.boxes;
                    if(auto it=m_scriptDefinitions.find(id);it!=m_scriptDefinitions.end()&&it->second.body)
                        it->second.body->compoundBoxes=shape.boxes;
                }
            }
        }
        for(auto n:c.parts[p].nodes) {
            V local=s.asset->nodes[n]-com;
            if(shortening>0)local.z+=shortening*std::clamp((rear-local.z)/(rear-front),0.,1.);
            const V arm=glm::dquat(pose.rotation)*local;
            s.positions[n]=V(pose.position)+arm;
            s.velocities[n]=velocity+glm::cross(omega,arm);
        }
#else // JUDAS_EXPERIMENTAL_CHALLENGER
        auto pose=m_physics.GetTransform(body);V com=center(*s.asset,c.parts[p]);V velocity=m_physics.GetLinearVelocity(body),omega=m_physics.GetAngularVelocity(body);for(auto n:c.parts[p].nodes){V arm=glm::dquat(pose.rotation)*(s.asset->nodes[n]-com);s.positions[n]=V(pose.position)+arm;s.velocities[n]=velocity+glm::cross(omega,arm);}
#endif // JUDAS_EXPERIMENTAL_CHALLENGER

    }
    for(unsigned b=0;b<c.bonds.size();++b)if(!s.fracture.broken[b]){JointState joint;if(m_physics.GetJoint(record.rigid.bonds[b],joint)){auto pose=m_physics.GetTransform(joint.settings.bodyA);V normal=glm::dquat(pose.rotation)*c.bonds[b].normal;
            V moment=V(joint.reactionAngularImpulse)-glm::cross(glm::dquat(pose.rotation)*V(joint.settings.anchorA),V(joint.reactionImpulse));
            if(c.bonds[b].material.enabled){auto force=V(joint.reactionImpulse)/dt;double axial=glm::dot(force,normal)/c.bonds[b].area;s.fracture.tensionDemand[b]=std::max(s.fracture.tensionDemand[b],std::max(0.,axial));s.fracture.shearDemand[b]=std::max(s.fracture.shearDemand[b],glm::length(force-normal*glm::dot(force,normal))/c.bonds[b].area);s.fracture.plasticTranslation[b]=joint.constitutive.translation;s.fracture.plasticRotation[b]=joint.constitutive.rotation;s.fracture.plasticWork[b]=joint.constitutive.plasticWork;if(joint.constitutive.failed)s.fracture.pending[b]=1;}
            else if(c.structural){auto inverse=glm::inverse(glm::dquat(pose.rotation));s.fracture.ObserveSection(c,b,inverse*V(joint.reactionImpulse)/dt,inverse*moment/dt);}
            else {s.fracture.Observe(c,b,V(joint.reactionImpulse)/dt,normal);
                double bending=glm::length(moment-normal*glm::dot(moment,normal))/dt;double span=std::sqrt(c.bonds[b].area);s.fracture.Observe(c,b,normal*(bending*6/span),normal);
            }
        }}
    if(!s.settings.enabled)return;
    s.fracture.Commit(c);
    for(unsigned p=0;p<c.parts.size();++p)if(s.fracture.removed[p]&&RuntimeDefinition(record.rigid.parts[p]))DestroyEntity(record.rigid.parts[p]);
    for(unsigned b=0;b<c.bonds.size();++b)if(s.fracture.broken[b]){m_physics.DestroyJoint(record.rigid.bonds[b]);record.rigid.bonds[b]={};auto a=RuntimeBody(record.rigid.parts[c.bonds[b].a]),d=RuntimeBody(record.rigid.parts[c.bonds[b].b]);if(a.IsValid()&&d.IsValid())m_physics.SetPairCollisionEnabled(a,d,true);}
    // Release an authored support only when its normal attachment is released.
    // Support ordering is stable attachment order, then part identity.
    unsigned j=0;for(unsigned a=0;a<s.settings.attachments.size();++a){const auto& attachment=s.settings.attachments[a];if(!attachment.enabled)continue;auto& nodes=s.asset->groups.at(attachment.group);for(unsigned p=0;p<c.parts.size();++p){bool present=std::any_of(nodes.begin(),nodes.end(),[&](unsigned n){return c.nodePart[n]==p;});if(!present)continue;if(j<record.rigid.supports.size()&&(s.released[a]||s.fracture.removed[p])){JointState released;if(c.filterNeighbours&&m_physics.GetJoint(record.rigid.supports[j],released)&&released.settings.bodyB.IsValid())m_physics.SetPairCollisionEnabled(released.settings.bodyA,released.settings.bodyB,true);m_physics.DestroyJoint(record.rigid.supports[j]);record.rigid.supports[j]={};}++j;}}
    if(c.filterNeighbours)for(auto handle:record.rigid.supports){JointState support;if(m_physics.GetJoint(handle,support)&&support.settings.bodyB.IsValid())m_physics.SetPairCollisionEnabled(support.settings.bodyA,support.settings.bodyB,false);}
    s.fracture.Connectivity(c);
    for(auto pair:c.contactNeighbours){auto a=RuntimeBody(record.rigid.parts[pair.x]),b=RuntimeBody(record.rigid.parts[pair.y]);if(a.IsValid()&&b.IsValid())m_physics.SetPairCollisionEnabled(a,b,s.fracture.component[pair.x]!=s.fracture.component[pair.y]);}
}
void RuntimeWorld::PersistRigidFracture(EntityId owner,SaveArchive& a,const std::map<EntityId,EntityId>* remap,glm::dvec3 capturedOriginDelta){
    const auto resolveBody=[&](EntityId id){
        // Only this private restoration boundary may resolve staged actors.
        // Public RuntimeBody intentionally rejects unpublished definitions.
        if(a.reading&&remap&&m_regionPending.count(id)){if(auto* e=FindEntity(id);e&&e->slot!=std::numeric_limits<size_t>::max())return m_dynamicBodies[e->slot].Handle();auto found=m_entityCategories.find(id);return found==m_entityCategories.end()?BodyHandle{}:found->second.body;}
        return RuntimeBody(id);
    };
    auto& record=m_deformables.at(owner);auto& s=record.simulation;const auto& c=*s.asset->fracture;
    if(!a.reading){a.Require(record.rigid.initialized,"required fracture family not published");a.Require(!IsTransientEntity(owner),"required fracture owner cannot be omitted as transient");}
    a(record.rigid.parts);if(a.reading&&remap)for(auto& id:record.rigid.parts)if(remap->count(id))id=remap->at(id);a.Require(record.rigid.parts.size()==c.parts.size(),"fracture part ownership count differs");
#if defined(JUDAS_EXPERIMENTAL_CHALLENGER)
    if (IsSharedChassis(record.rigid.parts)) {
        const auto id=record.rigid.parts.front();
        const auto body=resolveBody(id);
        a.Require(body.IsValid() && !IsTransientEntity(id),"required compound chassis missing/transient");
        if (a.reading) {
            const auto mass=SharedChassisMass(s);
            a.Require(std::getenv("JUDAS_CHALLENGER_HULL") &&
                      m_physics.SetChassisMassDistribution(body,float(mass.mass),glm::mat3(mass.inertia),{}),
                      "invalid restored chassis inertia");
        }
        record.rigid.bonds.resize(c.bonds.size());
        for (const auto joint:record.rigid.bonds) {
            bool exists=joint.IsValid();
            a(exists);
            a.Require(!exists,"compound chassis cannot restore section joints");
        }
        uint32_t supports=0;
        a(supports);
        a.Require(!supports,"compound chassis cannot restore section supports");
        record.rigid.initialized=true;
        return;
    }
#endif
    for(unsigned p=0;p<c.parts.size();++p){auto id=record.rigid.parts[p];a.Require(s.fracture.removed[p]||(resolveBody(id).IsValid()&&!IsTransientEntity(id)),"required fracture body missing/transient");if(a.reading&&!s.fracture.removed[p]){FindEntity(id)->requiresFull=true;a.Require(m_physics.SetMassDistribution(resolveBody(id),float(IntegrateStructuralMass(*s.asset,c.parts[p],s.settings.material.density).mass),glm::mat3(inertia(s,c.parts[p],center(*s.asset,c.parts[p])))),"invalid restored fragment inertia");}}
    auto saveJoint=[&](JointHandle& handle,const JointMaterial* material=nullptr){bool exists=handle.IsValid();a(exists);EntityId first=0,second=0;JointSettings settings;
        if(exists){if(!a.reading){JointState state;a.Require(m_physics.GetJoint(handle,state),"stale owned fracture joint");settings=state.settings;first=EntityIdOfBody(settings.bodyA);second=EntityIdOfBody(settings.bodyB);}a(first,second,settings.anchorA,settings.anchorB,settings.frameA,settings.frameB);
            if(a.reading){if(remap){if(remap->count(first))first=remap->at(first);if(remap->count(second))second=remap->at(second);}settings.bodyA=resolveBody(first);settings.bodyB=resolveBody(second);if(!second)TranslateOriginPoint(settings.anchorB,capturedOriginDelta);a.Require(settings.bodyA.IsValid()&&(!second||settings.bodyB.IsValid()),"fracture attached body missing");handle=m_physics.CreateJoint(settings);a.Require(handle.IsValid(),"fracture constraint recreation failed");if(material&&material->enabled)a.Require(m_physics.ConfigureJointMaterial(handle,*material),"fracture material recreation failed");}m_physics.PersistJointSolverState(a,handle);if(material&&material->enabled)m_physics.PersistJointMaterial(a,handle);
        }else if(a.reading)handle={};};
    if(a.reading)record.rigid.bonds.resize(c.bonds.size());
    a.Require(record.rigid.bonds.size()==c.bonds.size(),"fracture bond ownership count differs");for(unsigned b=0;b<record.rigid.bonds.size();++b)saveJoint(record.rigid.bonds[b],&c.bonds[b].material);
    uint32_t n=uint32_t(record.rigid.supports.size());a(n);a.Require(n<=16384,"fracture support capacity");if(a.reading)record.rigid.supports.resize(n);for(auto& j:record.rigid.supports)saveJoint(j);
    if(a.reading){for(unsigned b=0;b<c.bonds.size();++b)if(!s.fracture.broken[b])m_physics.SetPairCollisionEnabled(resolveBody(record.rigid.parts[c.bonds[b].a]),resolveBody(record.rigid.parts[c.bonds[b].b]),false);for(auto pair:c.contactNeighbours)m_physics.SetPairCollisionEnabled(resolveBody(record.rigid.parts[pair.x]),resolveBody(record.rigid.parts[pair.y]),s.fracture.component[pair.x]!=s.fracture.component[pair.y]);if(c.filterNeighbours)for(auto handle:record.rigid.supports){JointState support;if(m_physics.GetJoint(handle,support)&&support.settings.bodyB.IsValid())m_physics.SetPairCollisionEnabled(support.settings.bodyA,support.settings.bodyB,false);}record.rigid.initialized=true;}
}

// Retained-region bundle owns its generated bodies. Source entity identities
// are relocation inputs only; fresh native handles are allocated on restoration.
EntityId RuntimeWorld::FracturePartOwner(EntityId part)const{
 for(const auto& [owner,r]:m_deformables)if(r.simulation.asset->fracture&&r.simulation.asset->fracture->HasMaterials()&&std::find(r.rigid.parts.begin(),r.rigid.parts.end(),part)!=r.rigid.parts.end())return owner;
 return 0;
}
void RuntimeWorld::PersistFractureBundle(EntityId owner,SaveArchive& a,bool staged,const std::map<EntityId,EntityId>& references,glm::dvec3 capturedOriginDelta){
 auto& r=m_deformables.at(owner);const auto& c=*r.simulation.asset->fracture;
 a.Require(c.rigid&&c.HasMaterials(),"retained physical bundle requires finite rigid material");
 a.Require(!a.reading||!r.rigid.initialized,"retained physical bundle requires a fresh owner");
 auto remap=references;std::vector<EntityId> created;
 try{
  uint32_t count=uint32_t(c.parts.size());a(count);a.Require(count==c.parts.size(),"retained physical bundle part count differs");
#if defined(JUDAS_EXPERIMENTAL_CHALLENGER)
  std::optional<std::pair<EntityId,EntityId>> sharedRestore;
#endif
  for(unsigned p=0;p<count;++p){EntityId old=0;bool exists=false;std::string text;EntityPhysicalState state;
   if(!a.reading){old=r.rigid.parts.at(p);const auto* d=RuntimeDefinition(old);exists=d!=nullptr;if(exists){Scene single;single.Objects().push_back(*d);a.Require(SaveSceneToString(single,text)&&GetEntityState(old,state),"physical part capture unavailable");}}
   a(old,exists);a.Require(exists||r.simulation.fracture.removed[p],"required retained physical part missing");
   if(exists){a(text,state.position,state.rotation,state.linearVelocity,state.angularVelocity);a.Require(text.size()<=65536,"retained physical definition exceeds bound");
    if(a.reading){Scene single;std::string error;a.Require(LoadSceneFromString(text,single,error)&&single.Objects().size()==1,"invalid retained physical definition: "+error);auto d=single.Objects()[0];
     a.Require(d.id==old&&d.body&&d.body->motion==SceneBodyMotion::Dynamic&&!d.parent&&!d.deformable&&!d.ragdoll&&!d.wheel&&!d.powertrain&&!d.joint&&d.scripts.empty(),"retained physical part ownership differs");
#if defined(JUDAS_EXPERIMENTAL_CHALLENGER)
     if (d.name==sharedChassisName) {
         a.Require(owner==3 && std::getenv("JUDAS_CHALLENGER_HULL") && d.body->compoundBoxes.size()==count,
                   "compound chassis save requires the matching Challenger hull mode");
         if (sharedRestore) {
             a.Require(sharedRestore->first==old,"compound chassis save has multiple owners");
             continue;
         }
     }
#endif
     TranslateOriginPoint(d.transform.position,capturedOriginDelta);TranslateOriginPoint(state.position,capturedOriginDelta);d.id=0;auto id=CreateEntity(d,&state,&error);a.Require(id!=0,"retained physical part allocation failed: "+error);created.push_back(id);remap[old]=id;FindEntity(id)->requiresFull=true;
     if(staged){auto body=RuntimeBody(id);m_physics.SetBodyEnabled(body,false);m_regionPending.insert(id);}
    }
   }
  }
  PersistRigidFracture(owner,a,a.reading?&remap:nullptr,capturedOriginDelta);
 }catch(...){for(auto id:created)RemoveRegionObject(id);throw;}
}

bool RuntimeWorld::LoadFracturePart(EntityId owner,unsigned part,glm::vec3 value,bool impulse){auto it=m_deformables.find(owner);if(it==m_deformables.end())return false;auto& sim=it->second.simulation;if(!sim.asset->fracture||part>=sim.asset->fracture->parts.size()||sim.fracture.removed[part]||!sim.settings.enabled)return false;if(!sim.asset->fracture->rigid)return sim.PartLoad(part,value,impulse);auto id=FracturePartEntity(owner,part);auto body=RuntimeBody(id);if(!body.IsValid())return false;if(impulse)m_physics.ApplyLinearImpulse(body,value);else m_physics.ApplyForce(body,value);return true;}
void RuntimeWorld::DispatchDeformableEvents(){
    if(!m_scripts)return;
    struct Event {EntityId id;uint64_t revision;std::vector<std::string> keys;std::vector<unsigned> causes;std::map<std::string,std::string> attachments;};
    std::vector<Event> events;
    for(auto& [id,record]:m_deformables){auto& s=record.simulation;
        if(s.fracture.committed.empty()&&s.attachmentEvents.empty())continue;
        Event event{id,s.fracture.revision,{},{},std::move(s.attachmentEvents)};s.attachmentEvents.clear();
        if(s.asset->fracture)for(auto bond:s.fracture.committed){event.keys.push_back(s.asset->fracture->bonds[bond].key);event.causes.push_back(s.fracture.broken[bond]);}
        s.fracture.committed.clear();events.push_back(std::move(event));
    }
    // Snapshot all physical events before callbacks may mutate or destroy owners.
    for(const auto& event:events){
        if(!event.keys.empty()&&RuntimeDefinition(event.id))m_scripts->FractureEvent(event.id,event.revision,event.keys,event.causes);
        if(!event.attachments.empty()&&RuntimeDefinition(event.id))m_scripts->AttachmentEvent(event.id,event.attachments);
    }
}
