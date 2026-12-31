#include "JointSolver.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <stdexcept>
std::size_t JointSolver::PointerMembership::Hash(const void* pointer){
 // Allocation alignment leaves low address bits empty; mix all pointer bits
 // before selecting a power-of-two bucket. Hash order has no physical meaning.
 auto key=std::uint64_t(reinterpret_cast<std::uintptr_t>(pointer));
 key^=key>>33;key*=UINT64_C(0xff51afd7ed558ccd);key^=key>>33;
 key*=UINT64_C(0xc4ceb9fe1a85ec53);key^=key>>33;
 return std::size_t(key);
}
void JointSolver::PointerMembership::Clear(){if(used){std::fill(slots.begin(),slots.end(),nullptr);used=0;}}
void JointSolver::PointerMembership::Grow(){
 std::vector<const void*> next(slots.empty()?16:slots.size()*2,nullptr);
 for(auto pointer:slots)if(pointer){auto bucket=Hash(pointer)&(next.size()-1);while(next[bucket])bucket=(bucket+1)&(next.size()-1);next[bucket]=pointer;}
 slots.swap(next);
}
bool JointSolver::PointerMembership::Insert(const void* pointer){
 if(slots.empty())Grow();
 auto bucket=Hash(pointer)&(slots.size()-1);
 while(slots[bucket]){if(slots[bucket]==pointer)return false;bucket=(bucket+1)&(slots.size()-1);}
 if((used+1)*2>slots.size()){
  Grow();bucket=Hash(pointer)&(slots.size()-1);
  while(slots[bucket])bucket=(bucket+1)&(slots.size()-1);
 }
 slots[bucket]=pointer;++used;return true;
}
void JointSolver::Apply(Row& r,float p){r.a->linearVelocity+=(r.a->IsPlanar()?r.a->LinearResponse(r.linearA*p):r.linearA*(p*r.a->inverseMass));r.b->linearVelocity+=(r.b->IsPlanar()?r.b->LinearResponse(r.linearB*p):r.linearB*(p*r.b->inverseMass));
 r.a->angularVelocity+=r.responseA*p;r.b->angularVelocity+=r.responseB*p;}
void JointSolver::Prepare(const std::vector<JointInput>& inputs,float dt,bool warm,bool impact,bool append,float positionalRate,bool warmEqualityOnly,bool projection,float speculativeRate){
 if(projection)warm=false;
 if(!append){m_rows.clear();m_bodies.clear();m_bodyMembership.Clear();m_preparedMembership.Clear();}const float inf=std::numeric_limits<float>::infinity();
 for(auto& input:inputs){
  // A material contact may awaken a formerly sleeping articulation midway
  // through the velocity rounds. Its joints must join this boundary without
  // applying old warm starts twice or erasing already solved reactions.
  const bool newlyPrepared=m_preparedMembership.Insert(input.state);
  if(append&&!newlyPrepared)continue;
  auto& s=input.state->settings;auto& a=*input.a;auto& b=*input.b;if(!impact&&!projection){input.state->motorImpulse=0;input.state->reactionImpulse={0,0,0};input.state->reactionAngularImpulse={0,0,0};}
  for(auto* body:{&a,&b})if(m_bodyMembership.Insert(body))m_bodies.push_back(body);
  glm::quat qa=glm::normalize(a.orientation),qb=glm::normalize(b.orientation),fa=qa*glm::normalize(s.frameA),fb=qb*glm::normalize(s.frameB);
  auto basis=glm::mat3_cast(fa);auto ra=qa*(s.anchorA-input.pivotOffsetA),rb=qb*(s.anchorB-input.pivotOffsetB),delta=(b.position-a.position)+rb-ra;
  auto ia=a.ResponseInertiaWorld(),ib=b.ResponseInertiaWorld();int index=0;float rowRate=positionalRate;
  auto row=[&](glm::vec3 la,glm::vec3 lb,glm::vec3 aa,glm::vec3 ab,float error,float low=-std::numeric_limits<float>::infinity(),float high=std::numeric_limits<float>::infinity(),bool soft=false,bool motor=false,bool resistance=false){
   if(projection&&(soft||motor||resistance))return;
   float gamma=0,bias=impact?0:rowRate*error/dt;
   if(soft){float denominator=dt*(s.damping+dt*s.stiffness);if(denominator<=0)return;gamma=1/denominator;bias=error*dt*s.stiffness*gamma;}
   if(resistance){gamma=1/(dt*s.rotationalResistance);bias=0;}
   if(motor)bias=-s.speed;
   const auto responseA=ia*aa,responseB=ib*ab;
   float k=(a.IsPlanar()||b.IsPlanar()?glm::dot(la,a.LinearResponse(la))+glm::dot(lb,b.LinearResponse(lb)):a.inverseMass*glm::dot(la,la)+b.inverseMass*glm::dot(lb,lb))+glm::dot(aa,responseA)+glm::dot(ab,responseB);
   if(k+gamma<=0)return;
   const bool equality=!soft&&!motor&&!resistance&&std::isinf(low)&&std::isinf(high);
   float* cache=impact||projection?nullptr:&(*input.warm)[index];float lambda=warm&&(!warmEqualityOnly||equality)&&cache?std::clamp(*cache,low,high):0;
   m_rows.push_back({&a,&b,la,lb,aa,ab,responseA,responseB,1/(k+gamma),bias,gamma,low,high,lambda,cache,motor&&!projection?&input.state->motorImpulse:nullptr,projection?nullptr:input.state,!soft&&!motor&&!resistance});++index;
   if(lambda!=0){if(!input.impulsesApplied)Apply(m_rows.back(),lambda);input.state->reactionImpulse+=la*lambda;input.state->reactionAngularImpulse+=aa*lambda;}
  };
  auto linear=[&](glm::vec3 n,float error,float low=-std::numeric_limits<float>::infinity(),float high=std::numeric_limits<float>::infinity(),bool soft=false,bool motor=false){row(-n,n,-glm::cross(ra,n)+glm::cross(n,delta),glm::cross(rb,n),error,low,high,soft,motor);};
  auto angular=[&](glm::vec3 n,float error,float low=-std::numeric_limits<float>::infinity(),float high=std::numeric_limits<float>::infinity(),bool soft=false,bool motor=false){row({0,0,0},{0,0,0},-n,n,error,low,high,soft,motor);};
  auto& constitutive=input.state->constitutive;
  if(constitutive.material.enabled){
   auto& m=constitutive.material;
   // A finite spring/damper cannot supply an instantaneous rigid weld impulse.
   // Impact is resolved by the ordinary collider CCD path; material efforts are
   // integrated over the normal physical interval, with no impact position bias.
   if(constitutive.failed)continue;
   auto q=glm::normalize(glm::inverse(fa)*fb);if(q.w<0)q=-q;
   glm::vec3 v(q.x,q.y,q.z);float l=glm::length(v);
   auto angle=l>1e-7f?v*(2*std::atan2(l,q.w)/l):2.f*v;
   auto local=glm::transpose(basis)*delta;
   auto stops=[&]{
    if(!m.connected)return;
    // Convex admissible translation/rotation envelopes about the authored
    // joint frame. Unilateral impulses resist motion; no body is teleported
    // and no momentum is removed by a transform or velocity clamp.
    float distance=glm::length(local),rotation=glm::length(angle);
    index=6;
    if(distance>=m.maximumTranslation)linear(basis*(local/distance),distance-m.maximumTranslation,-inf,0);
    index=7;
    if(rotation>=m.maximumAngle)angular(basis*(angle/rotation),rotation-m.maximumAngle,-inf,0);
   };
   if(impact||projection){stops();continue;}
   auto materialReturn=[&](glm::vec3 value,glm::vec3& rest,glm::vec3& travel,float k,float yield,float hardening,float capacity){
    for(int axis=0;axis<3;++axis){float e=value[axis]-rest[axis],excess=k*std::abs(e)-yield-hardening*travel[axis];
     if(excess>0){float increment=excess/(k+hardening);
      if(m.connected){float other=0;for(int j=0;j<3;++j)if(j!=axis)other+=travel[j]*travel[j];increment=std::min(increment,std::max(0.f,std::sqrt(std::max(0.f,capacity*capacity-other))-travel[axis]));}
      rest[axis]+=std::copysign(increment,e);constitutive.plasticWork+=double(yield+hardening*(travel[axis]+.5f*increment))*increment;travel[axis]+=increment;}}
   };
   materialReturn(local,constitutive.translation,constitutive.translationTravel,m.stiffness,m.yieldForce,m.hardeningForce,m.maximumTranslation);
   materialReturn(angle,constitutive.rotation,constitutive.rotationTravel,m.angularStiffness,m.yieldTorque,m.hardeningTorque,m.maximumAngle);
   if(!m.connected&&(glm::length(constitutive.translationTravel)>=m.maximumTranslation||glm::length(constitutive.rotationTravel)>=m.maximumAngle)){constitutive.failed=true;input.warm->fill(0);continue;}
   // Six implicit Kelvin-Voigt rows. The return map owns only rest strain;
   // Jacobians apply equal/opposite impulses at the actual attachment frames.
   auto materialRow=[&](glm::vec3 n,float error,float k,float damping,bool angularAxis){
    auto la=angularAxis?glm::vec3(0):-n,lb=angularAxis?glm::vec3(0):n;
    auto aa=angularAxis?-n:-glm::cross(ra,n)+glm::cross(n,delta),ab=angularAxis?n:glm::cross(rb,n);
    float gamma=1/(dt*(damping+dt*k)),bias=error*dt*k*gamma;
    const auto responseA=ia*aa,responseB=ib*ab;
    float effective=(a.IsPlanar()||b.IsPlanar()?glm::dot(la,a.LinearResponse(la))+glm::dot(lb,b.LinearResponse(lb)):a.inverseMass*glm::dot(la,la)+b.inverseMass*glm::dot(lb,lb))+glm::dot(aa,responseA)+glm::dot(ab,responseB);
    auto* cache=&(*input.warm)[index++];float lambda=warm&&!warmEqualityOnly?*cache:0;
    m_rows.push_back({&a,&b,la,lb,aa,ab,responseA,responseB,1/(effective+gamma),bias,gamma,-inf,inf,lambda,cache,nullptr,input.state});
    if(lambda!=0){if(!input.impulsesApplied)Apply(m_rows.back(),lambda);input.state->reactionImpulse+=la*lambda;input.state->reactionAngularImpulse+=aa*lambda;}
   };
   for(int k=0;k<3;++k)materialRow(basis[k],local[k]-constitutive.translation[k],m.stiffness,m.damping,false);
   for(int k=0;k<3;++k)materialRow(basis[k],angle[k]-constitutive.rotation[k],m.angularStiffness,m.angularDamping,true);
   stops();
   continue;
  }
  if(s.type==JointType::PlanarPin||s.type==JointType::PlanarWeld){
   for(int k=0;k<2;++k)linear(basis[k],glm::dot(delta,basis[k]));
   const auto axis=a.planeNormal;
   const auto x=fa*glm::vec3(1,0,0),y=fb*glm::vec3(1,0,0);
   const float angle=std::atan2(glm::dot(axis,glm::cross(x,y)),glm::dot(x,y));
   input.state->coordinate=angle;
   if(s.type==JointType::PlanarWeld)angular(axis,angle);
   else {
    index=6;
    if(s.limits){if(angle<s.lower)angular(axis,angle-s.lower,0,inf);else if(angle>s.upper)angular(axis,angle-s.upper,-inf,0);}
    index=7;if(!impact&&s.spring)angular(axis,angle-s.rest,-inf,inf,true);
    index=8;if(!impact&&s.motor)angular(axis,0,-s.maxForce*dt,s.maxForce*dt,false,true);
    index=9;if(!impact&&s.rotationalResistance>0)row({0,0,0},{0,0,0},-axis,axis,0,-inf,inf,false,false,true);
   }
   continue;
  }
  if(s.type==JointType::Slider){
   // Perpendicular rows measured at B's anchor give body A a lever arm |delta| that
   // grows with travel; Gauss-Seidel against the orientation rows then converges too
   // slowly and long-travel sliders diverged. Adding the (bilateral) orientation rows,
   // weighted by c = n x delta, is an equivalent constraint set that moves that lever
   // arm onto the body that resists rotation most (all of it onto a static/world anchor).
   auto fq=glm::normalize(fb*glm::inverse(fa));if(fq.w<0)fq=-fq;glm::vec3 fv(fq.x,fq.y,fq.z);float fl=glm::length(fv);
   auto orientationError=fl>1e-7f?fv*(2*std::atan2(fl,fq.w)/fl):2.f*fv;
   float ta=ia[0][0]+ia[1][1]+ia[2][2],tb=ib[0][0]+ib[1][1]+ib[2][2],share=ta+tb>0?ta/(ta+tb):.5f;
   for(int k=1;k<3;++k){auto n=basis[k];auto c=glm::cross(n,delta);
    row(-n,n,-glm::cross(ra,n)+(1-share)*c,glm::cross(rb,n)+share*c,glm::dot(delta,n)+share*glm::dot(c,orientationError));}}
  else for(int k=0;k<3;++k)linear(basis[k],glm::dot(delta,basis[k]));
  if(s.type==JointType::Fixed||s.type==JointType::Slider){auto q=glm::normalize(fb*glm::inverse(fa));if(q.w<0)q=-q;glm::vec3 v(q.x,q.y,q.z);float length=glm::length(v);auto error=length>1e-7f?v*(2*std::atan2(length,q.w)/length):2.f*v;
   for(int k=0;k<3;++k)angular(basis[k],glm::dot(error,basis[k]));}
  if(s.type==JointType::Hinge){auto axisB=fb*glm::vec3(1,0,0);auto error=glm::cross(basis[0],axisB);
   for(int k=1;k<3;++k)angular(basis[k],glm::dot(error,basis[k]));}
  if(s.type==JointType::Hinge||s.type==JointType::Slider){
   float coordinate=s.type==JointType::Slider?glm::dot(delta,basis[0]):std::atan2(glm::dot(basis[0],glm::cross(basis[1],fb*glm::vec3(0,1,0))),glm::dot(basis[1],fb*glm::vec3(0,1,0)));
   input.state->coordinate=coordinate;
   auto axisRow=[&](float error,float low,float high,bool soft=false,bool motor=false){if(s.type==JointType::Slider)linear(basis[0],error,low,high,soft,motor);else angular(basis[0],error,low,high,soft,motor);};
   // Predict limit crossing from current velocity, so limits act before overshoot.
   float velocity=s.type==JointType::Slider?glm::dot(b.linearVelocity+glm::cross(b.angularVelocity,rb)-a.linearVelocity-glm::cross(a.angularVelocity,ra),basis[0]):glm::dot(b.angularVelocity-a.angularVelocity,basis[0]);
   index=7;if(!impact&&s.spring)axisRow(coordinate-s.rest,-inf,inf,true);
   index=8;if(!impact&&s.motor)axisRow(0,-s.maxForce*dt,s.maxForce*dt,false,true);
   index=6;
   // A violated limit is corrected through the 0.2/dt velocity bias; uncapped, that bias
   // becomes rebound velocity proportional to the violation (e.g. a limit enabled past its
   // range). Cap the correction speed (m/s for sliders, rad/s for hinges).
   const float maxCorrection=.5f*dt/.2f;
   const float approachRate=speculativeRate<0?positionalRate:speculativeRate;
   if(s.limits){if(coordinate<=s.lower||(!impact&&coordinate+velocity*dt<s.lower)){if(coordinate>=s.lower)rowRate=approachRate;axisRow(coordinate<s.lower?std::max(coordinate-s.lower,-maxCorrection):5*(coordinate-s.lower),0,inf);}
    else if(coordinate>=s.upper||(!impact&&coordinate+velocity*dt>s.upper)){if(coordinate<=s.upper)rowRate=approachRate;axisRow(coordinate>s.upper?std::min(coordinate-s.upper,maxCorrection):5*(coordinate-s.upper),-inf,0);}
    rowRate=positionalRate;}

  }
  const auto& drive=input.state->angularDrive;
  if(!impact&&!projection&&drive.enabled&&drive.maxTorque>0&&(drive.stiffness>0||drive.damping>0)){
   // Relative quaternion logarithm. Equal/opposite angular rows are internal
   // effort; neither COM nor an owner transform receives an external servo.
   auto error=glm::normalize((qb*glm::inverse(qa*drive.target)));
   if(error.w<0)error=-error;
   glm::vec3 vector(error.x,error.y,error.z);float length=glm::length(vector);
   auto rotationError=length>1e-7f?vector*(2*std::atan2(length,error.w)/length):2.f*vector;
   const float denominator=dt*(drive.damping+dt*drive.stiffness);
   const float gamma=1/denominator;
   const int axes=s.type==JointType::Hinge?1:3;
   const float cap=drive.maxTorque*dt/std::sqrt(float(axes));
   for(int k=0;k<axes;++k){auto n=basis[k];float stiffnessBias=(glm::dot(rotationError,n)*dt*drive.stiffness-glm::dot(drive.relativeAngularVelocity,n)*dt*drive.damping)*gamma;
    float effective=glm::dot(n,(ia+ib)*n);if(effective+gamma<=0)continue;
    auto* cache=&input.state->angularDrive.impulses[k];float lambda=warm&&!warmEqualityOnly?std::clamp(*cache,-cap,cap):0;
    m_rows.push_back({&a,&b,{0,0,0},{0,0,0},-n,n,ia*(-n),ib*n,1/(effective+gamma),stiffnessBias,gamma,-cap,cap,lambda,cache,nullptr,input.state});
    if(lambda!=0){if(!input.impulsesApplied)Apply(m_rows.back(),lambda);input.state->reactionAngularImpulse-=n*lambda;}
   }
  }
  // Passive viscous joint resistance is solved implicitly with contacts and
  // anchors. It opposes relative angular motion, never drives a rest pose.
  if(!impact&&!projection&&s.rotationalResistance>0&&(s.type==JointType::Ball||s.type==JointType::Hinge)){
   index=9;const int axes=s.type==JointType::Ball?3:1;
   for(int k=0;k<axes;++k)row({0,0,0},{0,0,0},-basis[k],basis[k],0,-inf,inf,false,false,true);
  }
 }
}
void JointSolver::SolveIteration(std::size_t first,bool useBias){for(std::size_t i=first;i<m_rows.size();++i){auto& r=m_rows[i];const float bias=useBias||!r.positional?r.bias:0;float velocity=glm::dot(r.linearA,r.a->linearVelocity)+glm::dot(r.linearB,r.b->linearVelocity)+glm::dot(r.angularA,r.a->angularVelocity)+glm::dot(r.angularB,r.b->angularVelocity);
 float total=std::clamp(r.impulse-(velocity+bias+r.gamma*r.impulse)*r.mass,r.low,r.high),change=total-r.impulse;r.impulse=total;Apply(r,change);if(r.observation){r.observation->reactionImpulse+=r.linearA*change;r.observation->reactionAngularImpulse+=r.angularA*change;}if(r.cache)*r.cache=total;if(r.motor)*r.motor=total;}}
void JointSolver::ResetImpulses(){for(auto& r:m_rows)r.impulse=0;}

std::vector<JointSolver::VelocityRow> JointSolver::ReadVelocityRows() const {
 std::vector<VelocityRow> result;result.reserve(m_rows.size());
 for(const auto& r:m_rows)result.push_back({r.a,r.b,r.linearA,r.linearB,r.angularA,r.angularB,r.bias,r.gamma,r.low,r.high,r.observation});
 return result;
}
void JointSolver::RecordProjectedImpulses(const std::vector<float>& values) {
 if(values.size()!=m_rows.size())throw std::invalid_argument("joint batch impulse count mismatch");
 for(std::size_t i=0;i<values.size();++i)
  if(!std::isfinite(values[i])||values[i]<m_rows[i].low||values[i]>m_rows[i].high)
   throw std::invalid_argument("invalid joint batch impulse");
 for(std::size_t i=0;i<values.size();++i){
  auto& r=m_rows[i];const float change=values[i]-r.impulse;r.impulse=values[i];
  if(r.cache)*r.cache=r.impulse;
  if(r.motor)*r.motor=r.impulse;
  if(r.observation){r.observation->reactionImpulse+=r.linearA*change;r.observation->reactionAngularImpulse+=r.angularA*change;}
 }
}
