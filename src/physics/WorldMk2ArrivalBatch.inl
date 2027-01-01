// Connected contacts at a recurrent arrival share one compression solve.
// Included in the MK2 solver TU to reuse its authoritative row primitives.
bool PhysicsWorld::Impl::Mk2ResolveArrivalBatch(unsigned fast, unsigned other, int partFast,
                                                int partOther, double hit,
                                                std::vector<unsigned> &changed,
                                                const DynamicAabbTree &futureIndex,
#if defined(JUDAS_EXPERIMENTAL_CHALLENGER)
                                                const ContactManifold* scratchPrimary,
#endif
                                                HullArrivalTrial* hullTrial) {
    std::optional<PhysicsWorkTimer> discovery;
    discovery.emplace(work.arrivalDiscovery, work.active);
    struct Patch {
        unsigned a, b;
        int pa, pb;
        ContactManifold manifold;
    };
    std::vector<Patch> patches;
    std::vector<unsigned> slots;
    std::vector<char> member(bodies.size(), 0);
    std::set<std::array<unsigned, 4>> seen;
    const auto dynamic = [&](unsigned slot) {
        const auto &b = bodies[slot];
        return b.isDynamic && !b.rigidBody.IsStatic() && !b.isKinematic && !b.simulationSuspended;
    };
    const auto addSlot = [&](unsigned slot) {
        if (!member[slot]) {
            member[slot] = 1;
            slots.push_back(slot);
        }
    };
    bool incomplete = false;
    constexpr std::size_t hullBodyLimit=8, hullPatchLimit=12, hullScanLimit=128;
    constexpr unsigned hullQueryLimit=512;
    const auto validExtents=[](glm::vec3 half) {
        return rigid_motion_bounds::Finite3(half) && glm::all(glm::greaterThan(half,glm::vec3(0)));
    };
    const auto isNativeBox = [&](const Shape& shape) {
        if (shape.asset) return false;
        if (shape.type==ShapeType::Box) return validExtents(shape.halfExtents);
        return shape.type==ShapeType::CompoundBoxes && !shape.boxes.empty() && shape.boxes.size()<=64 &&
            std::all_of(shape.boxes.begin(),shape.boxes.end(),[&](const auto& child) {
                return child.type==ShapeType::Box && !child.asset && validExtents(child.halfExtents) &&
                    rigid_motion_bounds::Finite3(child.localCenter) && child.rotation==glm::quat(1,0,0,0);
            });
    };
    const auto trialShape = [&](unsigned slot,bool deformed) -> const Shape& {
        return deformed && hullTrial && slot==hullTrial->slot ? hullTrial->shape : bodies[slot].shape;
    };
    const auto scratchManifold = [&](unsigned a, unsigned b, int pa, int pb, bool deformed) {
        if (hullTrial->queries==hullQueryLimit) {
            incomplete=true;
            return ContactManifold{};
        }
        ++hullTrial->queries;
        const auto poseA=GeometryPoseAt(a,hit),poseB=GeometryPoseAt(b,hit);
        return ComputeContacts(PrimitiveAt(trialShape(a,deformed),poseA,pa),
                               PrimitiveAt(trialShape(b,deformed),poseB,pb),0,nullptr,nullptr,true);
    };
    const auto addPair = [&](unsigned a, unsigned b, int pa, int pb, bool primary) {
        if (a > b) {
            std::swap(a, b);
            std::swap(pa, pb);
        }
        if (!seen.insert({a, b, unsigned(pa), unsigned(pb)}).second)
            return;
        if (hullTrial) {
            if (patches.size() == hullPatchLimit || slots.size() > hullBodyLimit) {
                incomplete = true;
                return;
            }
            const auto m=scratchManifold(a,b,pa,pb,true);
            if (m.uncertain) { incomplete = true; return; }
            if (!m.count) {
                // If the shape edit removes an existing contact, retain the
                // rigid path until the material sweep can verify that release.
                const auto before=scratchManifold(a,b,pa,pb,false);
                incomplete |= before.uncertain || before.count!=0;
                return;
            }
            if (std::any_of(m.points,m.points+m.count,[](const auto& contact) {
                    return contact.signedSeparation < -kMk2Slop;
                })) { incomplete = true; return; }
            if (bodies[a].isKinematic || bodies[b].isKinematic) { incomplete = true; return; }
            patches.push_back({a,b,pa,pb,m});
            addSlot(a);
            addSlot(b);
            return;
        }
        if (!primary) {
            const auto boundA = ActualImpactBound(a, ImpactPoseAt(a, hit));
            const auto boundB = ActualImpactBound(b, ImpactPoseAt(b, hit));
            if (!boundA.Expanded(2 * float(kMk2Slop)).Overlaps(boundB))
                return;
        }
        // Detection and response must agree on the actual contact features.
        // A proximity manifold may select a different face even when the
        // zero-margin pair is already touching. Use margins only to recover a
        // just-before-touch root or a neighbouring contact within MK2's slop.
#if defined(JUDAS_EXPERIMENTAL_CHALLENGER)
        auto m = primary && scratchPrimary ? *scratchPrimary : PairAt(a, b, pa, pb, hit, 0);
#else // JUDAS_EXPERIMENTAL_CHALLENGER
        auto m = PairAt(a, b, pa, pb, hit, 0);
#endif // JUDAS_EXPERIMENTAL_CHALLENGER
        if (!m.count && !m.uncertain)
            m = PairAt(a, b, pa, pb, hit, primary ? 1e-3f : kMk2Slop);
        if (primary && !m.count && !m.uncertain)
            m = PairAt(a, b, pa, pb, hit, 5e-3f);
        if (primary && !m.count && !m.uncertain)
            m = PairAt(a, b, pa, pb, hit, float(kMk2Slop) * 20);
        if (!m.count || m.uncertain)
            return;
        patches.push_back({a, b, pa, pb, m});
        addSlot(a);
        addSlot(b);
    };
    if (hullTrial) {
        const auto& shape = bodies[hullTrial->slot].shape;
        if (aliveSlots.size() > hullScanLimit || !isNativeBox(hullTrial->shape) ||
            !isNativeBox(shape) || hullTrial->shape.type!=ShapeType::CompoundBoxes ||
            PrimitiveCount(shape)!=PrimitiveCount(hullTrial->shape) ||
            shape.pivotOffset!=hullTrial->shape.pivotOffset ||
            !dynamic(hullTrial->slot) || bodies[hullTrial->slot].rigidBody.IsPlanar() ||
            !scratchManifold(fast,other,partFast,partOther,false).count)
            return false;
    }
    addPair(fast, other, partFast, partOther, true);
    if (hullTrial) {
        if (hullTrial->supports.size()>4) return false;
        for (const auto& support:hullTrial->supports) {
            if (!Get(support.body) || !Get(support.partner) ||
                (support.body.id&kSlotMask)!=hullTrial->slot ||
                support.body.id==support.partner.id ||
                bodies[support.partner.id&kSlotMask].isKinematic ||
                !support.state || !support.begin || !support.sweep || !support.energy || !support.commit)
                return false;
            addSlot(support.partner.id&kSlotMask);
        }
    }

    if (patches.empty())
        return false;
    // A static floor is a boundary, never a bridge joining unrelated islands.
    for (std::size_t i = 0; i < slots.size(); ++i) {
        const auto a = slots[i];
        if (!dynamic(a))
            continue;
        if (hullTrial) {
            const auto envelope=[&](unsigned slot) {
                const auto pose=GeometryPoseAt(slot,hit);
                auto bound=ShapeAabb(bodies[slot].shape,pose.position,pose.orientation);
                if (slot==hullTrial->slot)
                    bound=bound.Union(ShapeAabb(hullTrial->shape,pose.position,pose.orientation));
                return bound;
            };
            const auto bound=envelope(a);
            for (auto b:aliveSlots) {
                if (a==b || !CanRespond(a,b) || bodies[b].sensor || bodies[b].queryOnly ||
                    !bound.Overlaps(envelope(b))) continue;
                if (!isNativeBox(bodies[a].shape) || !isNativeBox(bodies[b].shape))
                    return false;
                for (int pa=0;pa<PrimitiveCount(bodies[a].shape);++pa)
                    for (int pb=0;pb<PrimitiveCount(bodies[b].shape);++pb) {
                        addPair(a,b,pa,pb,false);
                        if (incomplete) return false;
                    }
            }
            continue;
        }
        const auto bound = RemainingImpactBound(a, hit, stepDuration);
        const auto found = ImpactCandidates(a, bound);
        std::vector<unsigned> nearby(found.begin(), found.end());
        futureIndex.Query(bound, [&](int proxy) { nearby.push_back(futureIndex.UserData(proxy)); });
        std::sort(nearby.begin(), nearby.end());
        nearby.erase(std::unique(nearby.begin(), nearby.end()), nearby.end());
        for (auto b : nearby) {
            if (a == b || !CanRespond(a, b) || bodies[b].sensor || bodies[b].queryOnly)
                continue;
            for (int pa = 0; pa < PrimitiveCount(bodies[a].shape); ++pa)
                for (int pb = 0; pb < PrimitiveCount(bodies[b].shape); ++pb)
                    addPair(a, b, pa, pb, false);
        }
    }
    if (hullTrial) {
        if (incomplete || slots.size()>hullBodyLimit ||
            joints.size()>hullScanLimit || constraintSupports.size()>hullScanLimit) return false;
        const auto participant = [&](BodyHandle handle) {
            return handle.IsValid() && std::any_of(slots.begin(),slots.end(),[&](unsigned slot) {
                const auto current=MakeHandle(slot);
                return current.id==handle.id && current.world==handle.world;
            });
        };
        // The scratch rows below own contact only. A wheel/suspension
        // reaction or joint is a real dependency and must fall back until
        // its rows can participate in the same transaction.
        if (std::any_of(joints.begin(),joints.end(),[&](const auto& joint) {
                return JointActive(joint) && (participant(joint.state.settings.bodyA) ||
                                              participant(joint.state.settings.bodyB));
            }) ||
            std::any_of(constraintSupports.begin(),constraintSupports.end(),[&](const auto& support) {
                const auto same=[](BodyHandle a,BodyHandle b){return a.id==b.id && a.world==b.world;};
                return (participant(support.body) || participant(support.support)) &&
                    std::none_of(hullTrial->supports.begin(),hullTrial->supports.end(),[&](const auto& trial) {
                        return same(support.body,trial.body) && same(support.support,trial.partner);
                    });
            }))
            return false;
        for (const auto& patch:patches) {
            if (patch.a!=hullTrial->slot && patch.b!=hullTrial->slot) continue;
            const auto partner=patch.a==hullTrial->slot?patch.b:patch.a;
            hullTrial->admittedSlots.insert(partner);
            const auto original=scratchManifold(patch.a,patch.b,patch.pa,patch.pb,false);
            if (incomplete || original.uncertain) return false;
            hullTrial->discoveredLate |= original.count==0;
        }
        if (!hullTrial->admittedSlots.count(fast==hullTrial->slot?other:fast))
            return false;
    }
    discovery.reset();
    PhysicsWorkTimer solving(work.arrivalSolve, work.active);
    if (work.active) {
        ++work.arrivalBatches;
        work.arrivalPatches += patches.size();
        work.arrivalBodies += slots.size();
    }
    std::sort(slots.begin(), slots.end());
    std::sort(patches.begin(), patches.end(), [](const auto &a, const auto &b) {
        return std::tie(a.a, a.b, a.pa, a.pb) < std::tie(b.a, b.b, b.pa, b.pb);
    });
    std::vector<unsigned> indices(bodies.size());
    std::vector<RigidBody> copies;
    copies.reserve(slots.size());
    for (auto slot : slots) {
        indices[slot] = unsigned(copies.size());
        copies.push_back(PoseAt(slot, hit));
    }
    double inertiaEnergyDelta=0;
    if (hullTrial) {
        auto& hull=copies[indices[hullTrial->slot]];
        const double mass=1.0/hull.inverseMass;
        if (!(std::isfinite(mass) && mass>0)) return false;
        const auto properties=ShapeMassProperties(hullTrial->shape);
        const glm::dvec3 offset=properties.center-glm::dvec3(hullTrial->shape.pivotOffset);
        const glm::dmat3 tensor=properties.inertia*(mass/properties.volume)+
            mass*(glm::dmat3(glm::dot(offset,offset))-glm::outerProduct(offset,offset));
        const auto orientation=ContactRotation(hull.orientation);
        const auto beforeInverse=glm::dmat3(hull.ResponseInertiaWorld());
        const auto angularMomentum=glm::inverse(beforeInverse)*glm::dvec3(hull.angularVelocity);
        const double angularBefore=.5*glm::dot(angularMomentum,glm::dvec3(hull.angularVelocity));
        if (!(glm::determinant(tensor)>0)) return false;
        hull.inverseInertiaLocal=glm::mat3(glm::inverse(tensor));
        const auto reprojected=orientation*glm::dmat3(hull.inverseInertiaLocal)*
            glm::transpose(orientation)*angularMomentum;
        hull.angularVelocity=glm::vec3(reprojected);
        inertiaEnergyDelta=.5*glm::dot(angularMomentum,glm::dvec3(hull.angularVelocity))-angularBefore;
        if (!rigid_motion_bounds::Finite3(hull.angularVelocity) || !std::isfinite(inertiaEnergyDelta))
            return false;
    }
    std::vector<SolverBody> participants(slots.size());
    for (std::size_t i = 0; i < slots.size(); ++i) {
        const auto slot = slots[i];
        auto &p = participants[i];
        p.rb = &copies[i];
        p.dynamic = dynamic(slot);
        if (!p.dynamic) {
            p.rb->inverseMass = 0;
            p.rb->inverseInertiaLocal = glm::mat3(0);
            if (!bodies[slot].isKinematic)
                p.rb->linearVelocity = p.rb->angularVelocity = glm::vec3(0);
        }
        p.invMass = p.rb->inverseMass;
        p.invI = p.rb->ResponseInertiaWorld();
    }
    std::vector<Row> rows;
    std::vector<Block> blocks;
    std::vector<float> bounce;
    for (const auto &patch : patches) {
        Block block;
        block.first = rows.size();
        float approach = 0;
        for (int k = 0; k < patch.manifold.count; ++k) {
            auto c = patch.manifold.points[k];
            Row row{};
            row.a = indices[patch.a];
            row.b = indices[patch.b];
            row.arriving = true;
            const auto arm = [&](const RigidBody &rb, bool first) {
                if (!c.hasLocalAnchors)
                    return glm::vec3(glm::dvec3(c.point) - glm::dvec3(rb.position));
                const auto local = first ? c.localAnchorA : c.localAnchorB;
                return glm::vec3((first ? c.anchorAInWorldFrame : c.anchorBInWorldFrame)
                                     ? local
                                     : ContactRotation(rb.orientation) * local);
            };
            row.rA = row.rA0 = arm(copies[row.a], true);
            row.rB = row.rB0 = arm(copies[row.b], false);
            row.n = c.normal;
            row.friction = std::sqrt(std::max(0.f, bodies[patch.a].friction) *
                                     std::max(0.f, bodies[patch.b].friction));
            row.restitution = std::max(bodies[patch.a].restitution, bodies[patch.b].restitution);
            ContactTangents(copies[row.a], copies[row.b], row);
            PrepareRow(participants[row.a], participants[row.b], row);
            approach = std::min(approach, RowNormalSpeed(participants, row));
            rows.push_back(row);
        }
        block.count = rows.size() - block.first;
        block.usable = block.count >= 2 && block.count <= 4;
        for (std::size_t k = 0; k < block.count; ++k)
            block.usable =
                block.usable && glm::dot(rows[block.first + k].n, rows[block.first].n) > .99999f;
        PrepareBlock(participants, rows, block);
        blocks.push_back(block);
        bounce.push_back(approach < -kMk2RestitutionThreshold ? rows[block.first].restitution : 0);
    }
    const auto initial = copies;
    const auto beginSupports=[&] {
        if (!hullTrial) return true;
        for (const auto& support:hullTrial->supports)
            if (!support.begin(support.state,copies[indices[support.body.id&kSlotMask]],
                               copies[indices[support.partner.id&kSlotMask]],hit)) return false;
        return true;
    };
    const auto sweepSupports=[&] {
        float change=0;
        if (hullTrial) for (const auto& support:hullTrial->supports) {
            const float update=support.sweep(support.state,copies[indices[support.body.id&kSlotMask]],
                                             copies[indices[support.partner.id&kSlotMask]]);
            change=std::isfinite(update) && update>=0 ? std::max(change,update)
                                                     : std::numeric_limits<float>::infinity();
        }
        return change;
    };
    if (!beginSupports()) return false;

    const auto energy = [&] {
        double value = 0;
        if (hullTrial)
            for (const auto& support:hullTrial->supports) value+=support.energy(support.state);
        for (const auto &p : participants)
            if (p.dynamic) {
                if (p.rb->IsPlanar()) {
                    value += p.rb->PlanarEnergy();
                    continue;
                }
                const glm::dvec3 v(p.rb->linearVelocity), w(p.rb->angularVelocity);
                value += .5 * glm::dot(v, v) / p.invMass +
                         .5 * glm::dot(w, glm::inverse(glm::dmat3(p.invI)) * w);
            }
        return value;
    };
    if(debugObserver&&!hullTrial){debugContacts.clear();for(const auto& patch:patches)for(int i=0;i<patch.manifold.count;++i){const auto& c=patch.manifold.points[i];debugContacts.push_back({c.point,c.normal,c.penetration});}DebugPoint(PhysicsWorld::DebugPhase::ResponsePrepared,hit,fast,other,unsigned(partFast),unsigned(partOther),rows.size(),slots.size(),true);}
    const double incoming = energy();
    // Row velocities are read-only here. One closing contact is enough
    // to require another sweep, and the first sweeps are mandatory.
    const auto hasClosingRow = [&] {
        return std::any_of(rows.begin(), rows.end(), [&](const Row &row) {
            return RowNormalSpeed(participants, row) < -kMk2ImpactApproach;
        });
    };
    // A compression pass fixes geometry, material and target velocities. A block
    // that left both bodies, every accumulated impulse and its preferred mask
    // bit-identical will do so again until another block writes either body.
    // Rows belong to exactly one block. Support callbacks can write outside
    // SolveBlock, so keep those trials and debugger inspection on full sweeps.
    struct Stamp { std::uint32_t a, b; };
    std::vector<Stamp> unchanged;
    std::vector<std::uint32_t> revision;
    // Save bookkeeping on short chains and bound scratch. At most two solves,
    // two passes each and max(64, 4*n) sweeps per pass fit below UINT32_MAX
    // even if every block writes a single shared endpoint on every sweep.
    if (!hullTrial && !debugObserver && blocks.size() >= 12 && blocks.size() <= 4096) {
        unchanged.resize(blocks.size());
        revision.resize(participants.size());
    }
    const auto sweepBlocks = [&](std::size_t iteration) {
        // Start each compression (also after rebound or retry) unconditionally.
        // Delay tracking through the first few usually active sweeps.
        if (unchanged.empty() || iteration < 3) {
            for (auto &block : blocks)
                SolveBlock(participants, rows, block, 1, false, true);
            return;
        }
        const auto velocity = [](const RigidBody &body) {
            const auto &v = body.linearVelocity, &w = body.angularVelocity;
            return std::array<float, 6>{v.x, v.y, v.z, w.x, w.y, w.z};
        };
        const auto impulses = [](const Row &row) {
            return std::array<float, 4>{row.normalImpulse, row.tangent1, row.tangent2,
                                        row.maxNormalImpulse};
        };
        const auto differs = [](const auto &before, const auto &after) {
            return std::memcmp(before.data(), after.data(), before.size() * sizeof(float)) != 0;
        };
        for (std::size_t i = 0; i < blocks.size(); ++i) {
            auto &block = blocks[i];
            const auto &first = rows[block.first];
            auto &va = revision[first.a], &vb = revision[first.b];
            auto &stamp = unchanged[i];
            if (iteration > 3 && stamp.a == va && stamp.b == vb)
                continue;

            const auto &a = *participants[first.a].rb, &b = *participants[first.b].rb;
            const auto a0 = velocity(a), b0 = velocity(b);
            const auto preferred = block.preferred;
            std::array<float, 4> old[4];
            for (std::size_t k = 0; k < block.count; ++k)
                old[k] = impulses(rows[block.first + k]);

            SolveBlock(participants, rows, block, 1, false, true);
            stamp = {va, vb};
            if (differs(a0, velocity(a))) ++va;
            if (differs(b0, velocity(b))) ++vb;
            if (stamp.a != va || stamp.b != vb)
                continue;
            bool changed = preferred != block.preferred;
            for (std::size_t k = 0; !changed && k < block.count; ++k)
                changed = differs(old[k], impulses(rows[block.first + k]));
            if (changed)
                stamp.a = std::numeric_limits<std::uint32_t>::max();
        }
    };
    const auto solve = [&](bool frictionless) {
        if (hullTrial) ++hullTrial->solves;
        std::copy(initial.begin(), initial.end(), copies.begin());
        if (!beginSupports()) return false;
        for (auto &r : rows) {
            r.normalImpulse = r.tangent1 = r.tangent2 = 0;
            if (frictionless)
                r.friction = 0;
        }
        // Compression is coupled across all touching patches, with impulses
        // retained between sweeps rather than replaying restitution per event.
        for (std::size_t iteration = 0; iteration < std::max<std::size_t>(64, blocks.size() * 4);
             ++iteration) {
            if (work.active)
                ++work.arrivalSweeps;
            sweepBlocks(iteration);
            const float supportChange = sweepSupports();
            if (iteration + 1 >= kMk2ImpactSweeps && supportChange <= kMk2ImpactApproach &&
                !hasClosingRow())
                break;
        }
        for (std::size_t k = 0; k < blocks.size(); ++k) {
            const auto &b = blocks[k];
            for (std::size_t n = 0; n < b.count; ++n) {
                auto &r = rows[b.first + n];
                const float extra = bounce[k] * r.normalImpulse;
                ApplyAxis(participants[r.a], participants[r.b], r.n, r.wnA, r.wnB, extra);
                r.normalImpulse += extra;
            }
        }
        // Expansion at one patch can close a neighbouring patch. Resolve that
        // secondary compression in the same frozen contact set, without
        // applying restitution a second time or returning to the CCD frontier.
        const bool secondary = (hullTrial && !hullTrial->supports.empty()) || hasClosingRow();
        float finalSupportChange=0;
        if (secondary) {
            std::vector<glm::vec3> delivered;
            delivered.reserve(rows.size());
            for (auto &r : rows) {
                delivered.emplace_back(r.normalImpulse, r.tangent1, r.tangent2);
                r.normalImpulse = r.tangent1 = r.tangent2 = 0;
            }
            for (std::size_t iteration = 0;
                 iteration < std::max<std::size_t>(64, blocks.size() * 4); ++iteration) {
                if (work.active)
                    ++work.arrivalSweeps;
                sweepBlocks(iteration);
                finalSupportChange=sweepSupports();
                if (iteration + 1 >= kMk2ImpactSweeps && finalSupportChange <= kMk2ImpactApproach &&
                    !hasClosingRow())
                    break;
            }
            for (std::size_t n = 0; n < rows.size(); ++n) {
                auto &r = rows[n];
                r.normalImpulse += delivered[n].x;
                r.tangent1 += delivered[n].y;
                r.tangent2 += delivered[n].z;
            }
        }
        double boundaryWork = 0;
        for (const auto &r : rows) {
            const auto impulse = r.n * r.normalImpulse + r.t1 * r.tangent1 + r.t2 * r.tangent2;
            if (!participants[r.a].dynamic)
                boundaryWork -=
                    glm::dot(impulse, copies[r.a].linearVelocity +
                                          glm::cross(copies[r.a].angularVelocity, r.rA));
            if (!participants[r.b].dynamic)
                boundaryWork +=
                    glm::dot(impulse, copies[r.b].linearVelocity +
                                          glm::cross(copies[r.b].angularVelocity, r.rB));
        }
        return finalSupportChange<=kMk2ImpactApproach &&
            energy() <= incoming + boundaryWork +
                               64 * std::numeric_limits<float>::epsilon() *
                                   std::max({1., incoming, std::abs(boundaryWork)});
    };
    double materialWork=0;
    if (hullTrial) {
        if (!(std::isfinite(hullTrial->requestedWork) && hullTrial->requestedWork>0) ||
            !solve(false)) return false;
        const double reboundEnergy=energy();
        const auto primary=std::find_if(patches.begin(),patches.end(),[&](const auto& patch) {
            return fast<other ? patch.a==fast && patch.b==other && patch.pa==partFast && patch.pb==partOther
                              : patch.a==other && patch.b==fast && patch.pa==partOther && patch.pb==partFast;
        });
        if (primary==patches.end()) return false;
        const auto index=std::size_t(primary-patches.begin());
        const float originalBounce=bounce[index];
        bounce[index]=0;
        if (!solve(false)) return false;
        const double recoverable=reboundEnergy-energy();
        if (!(std::isfinite(recoverable) && recoverable>=hullTrial->requestedWork))
            return false;
        bounce[index]=originalBounce*float(std::sqrt(1-hullTrial->requestedWork/recoverable));
        if (!solve(false) || hasClosingRow())
            return false;
        // The native compression runs from the same incoming state in
        // both scratch solves. Lost restitution is dissipated once; no
        // second impulse is applied to the live response.
        materialWork=reboundEnergy-energy();
        const double budget=64*std::numeric_limits<float>::epsilon()*std::max(1.,incoming);
        if (!(std::isfinite(materialWork) && materialWork>0) ||
            std::abs(materialWork-hullTrial->requestedWork)>budget ||
            energy()+materialWork+inertiaEnergyDelta>incoming+budget || hullTrial->forceReject)
            return false;
    } else if (!solve(false)) {
        if (work.active)
            ++work.arrivalRetries;
        if (!solve(true))
            return false;
    }
    if(debugObserver&&!hullTrial)DebugPoint(PhysicsWorld::DebugPhase::BeforeImpact,hit,fast,other,unsigned(partFast),unsigned(partOther),rows.size(),slots.size(),true);
    std::vector<unsigned char> loaded(slots.size(), 0);
    if (hullTrial) {
        auto& body=bodies[hullTrial->slot];
        Shape shape=hullTrial->shape;
        const float radius=ShapeBoundingRadius(shape);
        changed.reserve(slots.size());
        mk2ImpactObservations.reserve(mk2ImpactObservations.size()+rows.size());
        body.shape=std::move(shape);
        body.boundingRadius=radius;
        body.currentBound.valid=body.previousBound.valid=false;
        body.boundPreparationValid=false;
        ++body.contactObservationRevision;
        // The ordinary frontier retimes the changed body and invalidates its
        // trajectory after this accepted publication.
        if (++impactGeometryEpoch==0) {
            for (auto& memo:impactGeometryMemo) memo.epoch=0;
            for (auto& memo:impactSearchMemo) memo.epoch=0;
            ++impactGeometryEpoch;
        }
        const auto stale=[&](const auto& contact) {
            return contact.key.slotA==hullTrial->slot || contact.key.slotB==hullTrial->slot;
        };
        contactCache.erase(std::remove_if(contactCache.begin(),contactCache.end(),stale),contactCache.end());
        hullTrial->plasticWork=materialWork;
        ++hullTrial->publications;
    }
    for (const auto &row : rows)
        if (row.normalImpulse != 0 || row.tangent1 != 0 || row.tangent2 != 0)
            loaded[row.a] = loaded[row.b] = 1;
    for (std::size_t i = 0; i < slots.size(); ++i)
        if (participants[i].dynamic &&
            (slots[i] == fast || slots[i] == other || (loaded[i] && bodies[slots[i]].sleeping) ||
             copies[i].linearVelocity != initial[i].linearVelocity ||
             copies[i].angularVelocity != initial[i].angularVelocity)) {
            const auto slot = slots[i];
            if (bodies[slot].sleeping) {
                Wake(slot);
                mk2ContinuousAwakened = true;
            }
            bodies[slot].rigidBody = copies[i];
            changed.push_back(slot);
        }
    if (hullTrial)
        for (const auto& support:hullTrial->supports) support.commit(support.state);
    if (work.active && std::getenv("JUDAS_MK2_ARRIVAL_TRUTH_PROFILE")) {
        bool unchanged = true;
        for (std::size_t n = 0; n < copies.size(); ++n)
            unchanged = unchanged && copies[n].linearVelocity == initial[n].linearVelocity &&
                        copies[n].angularVelocity == initial[n].angularVelocity;
        work.arrivalUnchanged += unchanged;
        for (const auto &patch : patches) {
            const auto manifold = PairAt(patch.a, patch.b, patch.pa, patch.pb, hit, 0);
            const auto &aa = copies[indices[patch.a]];
            const auto &bb = copies[indices[patch.b]];
            for (int k = 0; k < manifold.count; ++k) {
                const auto &c = manifold.points[k];
                const auto arm = [&](const RigidBody &b, bool first) {
                    if (!c.hasLocalAnchors)
                        return glm::dvec3(c.point) - glm::dvec3(b.position);
                    const auto local = first ? c.localAnchorA : c.localAnchorB;
                    return (first ? c.anchorAInWorldFrame : c.anchorBInWorldFrame)
                               ? local
                               : ContactRotation(b.orientation) * local;
                };
                const auto va = glm::dvec3(aa.linearVelocity) +
                                glm::cross(glm::dvec3(aa.angularVelocity), arm(aa, true));
                const auto vb = glm::dvec3(bb.linearVelocity) +
                                glm::cross(glm::dvec3(bb.angularVelocity), arm(bb, false));
                const auto approach = std::max(0., -glm::dot(va - vb, glm::dvec3(c.normal)));
                work.arrivalTruthResidualRows += approach > kMk2ImpactApproach;
                work.arrivalTruthResidualApproach =
                    std::max(work.arrivalTruthResidualApproach, approach);
            }
        }
    }
    if (work.active)
        for (const auto &r : rows) {
            const auto approach = std::max(0.f, -RowNormalSpeed(participants, r));
            work.arrivalResidualRows += approach > kMk2ImpactApproach;
            work.arrivalResidualApproach = std::max(work.arrivalResidualApproach, double(approach));
        }
    ++stats.impactResponseAttempts;
    ++stats.impactResponsesApplied;
    for (std::size_t k = 0; k < patches.size(); ++k) {
        const auto &p = patches[k];
        const auto &block = blocks[k];
        for (std::size_t n = 0; n < block.count; ++n) {
            const auto &r = rows[block.first + n];
            auto c = p.manifold.points[n];
            Observe(p.a, p.b, c, r.normalImpulse);
            const auto handleA = MakeHandle(p.a).id, handleB = MakeHandle(p.b).id;
            const auto handles = std::minmax(handleA, handleB);
            stepTouches[handles].impulseAvailable = true;
            CachedContact observation;
            observation.key = {p.a,  p.b, bodies[p.a].generation, bodies[p.b].generation,
                               p.pa, p.pb};
            observation.localAnchorA =
                glm::transpose(ContactRotation(copies[r.a].orientation)) * glm::dvec3(r.rA);
            observation.normal = r.n;
            observation.normalImpulse = r.normalImpulse;
            observation.tangentImpulse = r.t1 * r.tangent1 + r.t2 * r.tangent2;
            observation.observationRevisionA = bodies[p.a].contactObservationRevision;
            observation.observationRevisionB = bodies[p.b].contactObservationRevision;
            mk2ImpactObservations.push_back(observation);
        }
    }
    return true;
}
