# Advanced Fluids V2 — current architecture

The original Water V2 Workshop passed operator gameplay and visual review.
The newer Water Review scenes have separate automated checks and need their
own human review. **Advanced Fluids V2 is available by project opt-in in every V2 build channel.**
The obsolete Alpha-channel restriction is removed; no release or main promotion is implied. Basic Water and swimming
remain available independently, with no advanced solver allocation by default.

## Authoritative implementation

`src/fluid/GameWater*` owns physical grid state, geometry preparation, transport,
pressure, air reservoirs and MK2 coupling. RuntimeWorld owns each authored water
region through GameWaterRuntime. `WorldWater.cpp` supplies shared current water
queries/swimming. Renderer V2 and the water shaders own presentation; visual
particles are not authoritative physical water.

The physical model deliberately uses game-scale approximation:

- Fixed regular 3D cells own water quantity in binary64; bounded paired transfers
  respect inventory and available capacity. Velocities are binary32 with a bounded
  binary64 pressure projection. No multiprecision runtime is required.
- Sampled solid occupancy and face apertures supply consistent coarse capacity and
  connectivity. Below-resolution disconnected free spaces can seal conservatively;
  microscopic geometric fidelity is not claimed.
- Moving supported rigid shapes change capacity. Unplaceable displaced water stays
  in explicit measured storage and returns when capacity becomes available; it is
  not silently deleted.
- Resolved trapped-air reservoirs retain mass and finite compressible storage.
  Open boundaries use atmospheric pressure; openings have finite venting. Unresolved
  bubbles/foam use the documented coarse free-surface approximation and air ledger.
- MK2 bodies receive hydrostatic buoyancy and implicit drag, with reaction applied
  to nearby water. This is not a monolithic added-mass solve or exact global energy/
  angular-momentum conservation. Numerical transport diffusion is declared.
- Physical quantity and presentation resolution are separate. The fine surface,
  waves, refraction and underwater attenuation follow the physical levels without
  adding physical water or forcing simulation at visual resolution.

## Lifecycle and authoring

Add a Fluid Volume to a stationary owner, configure grid size/fill/density and opt
in through Project Settings on an eligible build. There is no backend selector,
PBF emitter, reservoir/container component or liquid-bake dependency.
[JudasJS water reference](judasjs/water.md) gives exact keys and controls.

Current saves use the existing modern archive/service architecture. Existing region
and origin admission rules still reject unsupported combinations explicitly.
A physics region cannot be evicted merely because the camera looks away; current
simulation ownership and support determine residency.

## Wind from weather (Experimental)

On an Advanced body in Water Brush, tick **Wind from weather**. In
**More water settings**, lower **Wind response** for a less exposed site.
Apply and save. For a standalone **Fluid volume**, set **Wind response**
directly. Zero is off, one is full. The setting survives a temporary
switch to Basic, where it has no effect. Add a [Weather](WEATHER.md)
field that actually reaches the pool. Use its existing wind in m/s,
gusts and timed transitions. Calm weather allows motion to settle.

Each active opted-in domain samples up to 4 × 4 patches of its upper
surface per fixed step. The wet column nearest each patch centre supplies
the local weather, surface drift and a 12 m upwind collision ray 35 cm
above the interface. A solid hit shelters that patch. This models broad
windbreaks. A thin post can affect a whole patch, and a short wall or
an opening can be missed. Sealed gas, submerged layers and dry columns
receive no direct stress. Explicit suspension still freezes an empty,
eligible domain. No sampling depends on a rendered camera.

Tangential drag uses the existing weather force with an effective game
coefficient of 0.08, capped at 200 Pa and 2 m/s² per update of surface
velocity. A minimum quarter-cell inertia bounds thin films. Pressure,
liquid transport and existing buoyancy move the water and bodies. Neither
wind nor rain adds water. This does not model a storm surge, wind moving
through an entire valley or offshore wave spectra. Existing weather time,
transition state and grid velocities carry through a save. No second
weather clock or hidden wave generator is used.

The [Water Review](../tests/water_review/README.md) windbreaks show the
difference on two equal pools. Run the native `water-review-wind` gate
and the four-tile editor route `tests/desktop_terrain_block.py BUILD_DIR
NEW_OUTPUT --wind` under the workspace guard.

## Wave run-up on a beach (Experimental)

In Water Brush choose **Advanced** on a planar Coast, then enable
**Allow wave run-up**. The default reserves two dry cells landward.
Adjust **Run-up room (m)** in **More water settings**. The grid grows
landward to whole cells and gains two more air layers. Initial fill still
stops at the shoreline. Leave dry ground beyond it and check the cell
budget before Apply. Unchecked and older coasts keep their old bounds.

The [Surf tank](../tests/water_review/README.md#surf) uses a paddle to
send a wave up a generated incline. In the single-pulse comparison, a
crest above 2.5 cm reached the shelf station after 72 ticks versus 64
over a flat bed, rising about 26 cm versus 19 cm. The wet front advanced
about a metre past the still line and partially receded (at least 25 mm
equivalent water depth per sampled column). Buoyancy, wetting and the
steepening front come from the solver. White water is a rendering cue.
This does not establish a plunging breaker, spray or air entrainment.

A moving front can isolate traces of gas. Below the pressure model's
100 Pa absolute floor, a pocket retains its mass and is treated as
unresolved with free-surface traction. Compression or reconnection can
return it to the resolved range. This model cannot predict vacuum dynamics.

## Bounded planetary lakes and rivers

[Draw water on a planet](PLANETARY_TERRAIN.md#advanced-planetary-water)
uses the ordinary grid, projected terrain solids and the game's gravity
fields. A closed basin with radial gravity can sit off-centre. A vertical
chart reference sets the orientation for initialization. The solver uses
the actual gravity at cell centres and reconstructs the field before
publishing restored state. It rejects upside-down fields and lateral
acceleration greater than half the downward component (about 26.6°).
Uniform gravity, external sea edges and connected tanks retain their
existing alignment rules. Use a single consistent field over the site.
A small field wholly inside a region can escape the corner-based change
detector.

## Demonstration and qualification

Open [Water V2 Workshop](../projects/water_v2_workshop/README.md). It demonstrates
filled pools, flow, moving props, floating/sinking, finite air behaviour, original
basin geometry, rotated/radial cases, swimming and cold saves. See
[physical model and measured limits](GAME_WATER_PREVIEW.md),
[presentation](WATER_V2_PRESENTATION.md), and the
[purge qualification](V2_BREAKING_CHANGES.md) for checkpoint-specific results.

The old PBF and microscopic conservative-pressure prototypes are retired from the
current engine. Their unsuccessful experiments and reference results remain in
Git history; they are not production backends or pending implementation stages.

## Boundaries

This is finite-resolution game water, not scientific two-phase flow, arbitrary
planet-wide oceans or full atmospheric simulation. Domain movement, changing
resolution and universal streaming/replication are not implied. Sub-resolution
channels, bubbles and solid details are approximate. Use the explicit stored-volume,
air-ledger, preparation-time and error diagnostics when setting content budgets.
