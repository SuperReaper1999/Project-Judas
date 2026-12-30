# Investigate a fast contact

Reproduce from the same saved state with a fixed tick. Record first contact, subsequent motion and any safety hold. A changed trajectory can invalidate predicted future hits. Check the event order as well as the final pose.

## When a support can continue

MK2 searches for first contact in time order. It can keep an established support after an impact if a conservative bound covers the rest of the interval. Continuation permits bounded overlap within the position solver’s 5 mm allowance. It cannot establish a new contact.

### Eligibility and compatibility

Continuation is restricted to free, inelastic native primitive events. Use ordinary CCD for hard-jointed islands, external coupling, elastic flight and cooked, compound or displaced geometry. A separating bound cannot establish the reaction history of a mechanism.

### Contact identity is distinct from an impulse guess

An impact invalidates a velocity-changing island's old warm-start impulses. It
need not erase the identity of its established geometric features. For eligible events the cache now
retains zero-load identities and records inelastic TOI features with **zero** warm
impulse. Elastic departures remain new flights, so a short airborne return still
receives its own restitution. A physical impact impulse is never replayed as
next-frame support load.

Next step still performs fresh ordinary narrowphase and the existing generation,
primitive, normal, proximity and one-to-one local-anchor checks. Unmatched awake
features disappear. Destruction, filtering/material changes and slot generations
retain their existing lifetime rules. Completed load/contact observations remain
separate and continue to contain actual solved rows, not certificates.

A support certificate is temporary. For a pile, compare the first resumed contacts and impulses against a control. A saved pose alone does not guarantee a bit-identical continuation.

### A support survives a changed trajectory only with a proof

After a velocity change, re-evaluate incident supports against the changed motion. A support can continue only when its geometric bound holds throughout the remaining interval.

For centred native boxes and spheres, choose a current geometric normal `n` and
outward interval bounds over the actual anchored trajectories. Certify

```text
lower(n · (centreA(t) - centreB(t))) - extentA(n) - extentB(n)
    + allowance * |n| > 0                 for EVERY remaining t

allowance = min(existing 0.005 m position slop, 0.25 * smallest half-feature)
```

This proves bounded overlap along a fixed plane, **not zero overlap**. Other
ordinary contact residuals can exceed 5 mm; this is not a global penetration cap. It cannot
introduce a contact, publish an impact, apply an impulse or exempt an unrelated
new pair. Existing penetration beyond the allowance immediately falls back.
Unsupported compound/cooked/terrain shapes, displaced primitives, prescribed
rotation/discontinuities, uncertain arithmetic and unsuccessful proofs retain the
original CCD invalidation/search path. Other objects and newly encountered pairs
always retain ordinary CCD.

The rotation enclosure uses the solver’s represented quaternion arithmetic, factored
into a shared helper. If an interval is too wide, at most three subdivisions
(eight terminal intervals) tighten it. Each accepted interval encloses **all**
represented times; this is not collision sampling. Exhaustion means ordinary CCD,
not permission to skip a collision.

### Keep common translation correlated

Two independent position ranges lose shared motion. Instead, for segment anchors
`pA,pB`, velocities `vA,vB`, begins `aA,aB` and query start `s`:

```text
relative(t) = [pA + vA*(s-aA) - pB - vB*(s-aB)]
              + (vA-vB)*(t-s) + [-roundingError, roundingError]
```

The error enclosure covers the double time subtraction, conversion to float,
float multiplication and float addition separately. Full outward ULP bounds cover
binade boundaries and subnormals. Static centres are exact represented inputs.
This accounts for staggered segment anchors and float quantization; assuming an
exact-real affine path alone is demonstrably insufficient. At coordinates too
coarse for the proof, it fails closed. No world-up direction is used.

### Invalidation

A conservative bound for an unchanged trajectory also covers its remaining subinterval. Invalidate it when velocity or trajectory generation changes. Preserve the encounter order of coupled joints. Publish solved contacts separately from temporary certificates.

## Profiling

profiler exposes continuation attempts/acceptances, partition count, over-budget
fallback count, coupled/elastic/geometry fallback events, peak impact-island
bodies/contact rows, and inclusive proof/cache times. CCD geometry/search, island discovery,
impact response and observation-publication categories remain available.
These are overlapping inclusive categories; **do not sum them as disjoint cost**.
There is no per-contact profiler-event flood. Inspect dropped/truncated records.

`tests/PhysicsStressLiveBenchmark.cpp` optionally writes actual endpoint primitive
penetrations for the lab's authored `loose_piece` population. This observation is
outside fixed-step timing. It is not a general collision certificate for arbitrary
projects, and finite fields alone are not physical acceptance.
