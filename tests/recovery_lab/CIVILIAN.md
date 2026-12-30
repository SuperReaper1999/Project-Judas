# Compare recovery on another rig

Keep the rig mapping and the support surface fixed while changing the initial pose. Confirm which body touches first and whether the character can actually walk after handover.

This optional Recovery Lab project exercises one settled backward fall. Run from
the repository root with NumPy, the native player, model importer and a fresh
output path. The harness needs a desktop display or Xvfb.

```sh
SDL_VIDEODRIVER=x11 python3 tools/workspace_storage.py run -- python3 -Bu tests/recovery_lab/civilian.py build .cache/civilian --graphics opengl --size 1280x720
```

Use `--graphics vulkan` with a Vulkan-enabled build and `--size 1920x1080` for
the larger viewport. The output includes results.json, per-case logs, routes
and rendered frames. Open lab/lab.judasproj in Play to repeat the first case.
The scene automatically starts a passive fall after 20 fixed ticks.

## What changes

The CC0 Animation Studio humanoid supplies the source mesh and clips. The
generated variant has a 34 kg trunk instead of 32 kg, a 68 cm shoulder span
instead of 62 cm, and UpperArm, Forearm and Hand mappings on A and B. Moving
each arm chain also moves weighted bind vertices and updates inverse binds in
both skin palettes. The pelvis, feet and motor retain the original dimensions.

The chosen shoulder and elbow use 55% effort. The engine scales stiffness,
damping and torque limits together. ReachA and ReachB advance the end of
the reduced arm's initial hold from tick 30 to 15, allowing 40 ticks instead
of 25 to approach the same tick-55 key. The hand follows that chain. All
other keys retain their timing. This changes drive targets only. There is
one passive perturbation, no recovery impulse, pinned hand or root placement
during the rise.

## Admission and return

* Require 18 settled samples on the floor, a face-up landing, one arm at
  55% or above but below full effort, a full opposite arm, four consecutive
  opposite-hand loads above 0.02 N s, a static floor and clear space.
* Use the engine's prospective capsule and support query, plus a 0.18 m
  radius sweep 0.42 m upward from the brace hand, ignoring the actor and
  the designated flat floor. Repeat at rise ticks 75 and 105 and when
  accepting four consecutive opposite-hand loads above 0.1 N s during
  ticks 60–104. Abort on missing support or loss of the two-palm press.
* Retain the lab's foot feedback and 24 stable upright samples with both
  feet loaded. Recheck the final motor placement and queue the usual
  distance-limited handover. Check root continuity, the Walk clip, grounded
  motor travel above 0.9 m and solved arm torques. Refusals require passive
  mode with zero drive torque and no motor return.

The two controls keep exactly the same strength and passive fall with
BackRise timing. The harness compares pre-reach positions within 10 µm
and checks physical brace-hand divergence before tick 121. The strength
cases cover two reduced arms and a single arm below threshold. A bench
leg moves into the hand clearance envelope in a separate case. Another
case starts the floor moving after brace admission. All scenery motion
uses ordinary kinematic commands.

Fresh saves capture a partially filled contact counter on either side
and a committed rise before floor motion. Separate processes reload the
slots. The first callback after restore lacks transient drive observations.
The harness checks the gap, then compares all remaining solved rise samples,
overlapping pivot positions and the walk or refusal against the fresh run.

## Scope

This is a script fixture for a derived rig, a known flat floor and one clip
family. It does not change engine defaults, plan a whole-body collision-free
route or establish a general effort threshold. The sweep is a local
clearance margin sampled at specific phases. Success at 55% on these two
sides says nothing about intermediate settings or other landings. Fixed
routes render capture frames only. They establish functional behaviour,
without hardware performance or human animation acceptance.

## Raised landing and lower walkway

Run the same rig on two adjoining 4 m square slabs with a shared edge at
z = −0.5 m. The performer starts on the 1 m landing. The walkway top is
0.92 m above the world origin. Both surfaces are horizontal.

```sh
SDL_VIDEODRIVER=x11 python3 tools/workspace_storage.py run -- python3 -Bu tests/recovery_lab/landing.py build .cache/landing --graphics opengl --size 1280x720
```

Use a fresh output directory for each graphics and size combination.
The original script projected the candidate motor placement to world
height zero. On this landing that capsule intersects the slab. The script
now casts 1.2 m down from the pivot, ignoring the actor and its bodies,
and requires the hit to match the floor supplying the contact impulses.
The hit supplies the prospective height. The final handover still uses
the actual risen pivot, backed by the engine's capsule and support checks.

The clear route requires the existing two-hand press, sustained foot
loading and guarded motor return. The first motor callback straddles the
authority change. From the next callback the motor must remain supported,
switch from landing to walkway exactly once during Walk, descend 8 cm
and continue more than 20 cm on the walkway. This is a motor step after
physical recovery. It does not establish articulated stair descent.

The unsafe route must match the fall and first 109 rise samples. Then
the landing moves sideways. The controller must release on the next
sample and stay passive with zero drive torque and no motor return.
Both cases save after admission and reload in separate player processes.
The verifier checks the saved brace phase, solved samples after the first
restored callback, pivot continuity and motor or refusal history.

This checks a specific landing and stance. At other heights the same
controller can time out or exceed the 6 cm pivot continuity limit.
