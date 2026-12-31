#pragma once
#include "JointTypes.h"
#include "RigidBody.h"
#include <array>
#include <cstddef>
#include <vector>
struct JointInput {RigidBody* a;RigidBody* b;JointState* state;std::array<float,12>* warm;glm::vec3 pivotOffsetA{0},pivotOffsetB{0};bool impulsesApplied=false;};
// Rows use the same sequential accumulated-impulse method as contacts. No pose
// teleportation: velocity bias stabilizes drift; soft rows are implicit springs.
class JointSolver {
public:
 // Appending adds only newly awakened joint participants at the same physical
 // boundary. Existing rows, accumulated impulses and observations are retained.
 // positionalRate: fraction of a rigid row's position error corrected per dt.
 // warmEqualityOnly: warm only rigid two-sided (equality) rows; limits,
 // drives, springs and materials start cold.
 // projection: only the rigid rows (equality and limits), cold, with no
 // observation or cache writes, for a pseudo-velocity position solve.
 // speculativeRate: rate of an approaching (not yet violated) limit's
 // allowance; negative uses positionalRate.
 void Prepare(const std::vector<JointInput>& inputs,float dt,bool warm=true,bool impact=false,bool append=false,float positionalRate=.2f,bool warmEqualityOnly=false,bool projection=false,float speculativeRate=-1);
 // useBias=false (substep relax) drops only the rigid rows' positional
 // correction; springs, resistance and motors keep their targets.
 void SolveIteration(std::size_t first=0,bool useBias=true);
 // Engine-internal prepared-row inspection/publication for a coupled batch.
 // Publication records impulses already included in physical velocities.
 struct VelocityRow {
  RigidBody* a;RigidBody* b;
  glm::vec3 linearA,linearB,angularA,angularB;
  float bias,gamma,low,high;
  const JointState* owner;
 };
 std::vector<VelocityRow> ReadVelocityRows() const;
 void RecordProjectedImpulses(const std::vector<float>&);
 void ResetImpulses();
 const std::vector<RigidBody*>& Bodies()const{return m_bodies;}
 bool Empty()const{return m_rows.empty();}
 std::size_t RowCount()const{return m_rows.size();}
private:
 // Membership only: this table is never traversed to build or solve rows.
 // Retained flat storage avoids both quadratic pointer scans and a separate
 // allocation for every participant at every preparation boundary.
 class PointerMembership {
 public:
  void Clear();
  bool Insert(const void* pointer);
 private:
  void Grow();
  static std::size_t Hash(const void* pointer);
  std::vector<const void*> slots;
  std::size_t used=0;
 };
 // Both angular Jacobians and inverse inertias are frozen at preparation.
 // Keep their products for Apply; the original Jacobians still measure velocity and reaction.
 struct Row {RigidBody* a;RigidBody* b;glm::vec3 linearA,linearB,angularA,angularB,responseA,responseB;
  float mass,bias,gamma,low,high,impulse;float* cache=nullptr;float* motor=nullptr;JointState* observation=nullptr;bool positional=false;};
 void Apply(Row& r,float impulse);
 std::vector<Row> m_rows;std::vector<RigidBody*> m_bodies;
 PointerMembership m_bodyMembership,m_preparedMembership;
};
