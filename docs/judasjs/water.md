# Choose a water query or a physical change

Use Basic water for an authored volume and current. For a grid, sample a wet and a dry position, request a change and account for the accepted quantity. Requested volume alone cannot prove transfer.

[API index](../JUDASJS.md) · [Types](../judas.d.ts) · [Water status](../GAME_WATER_PREVIEW.md)

Basic Water is inexpensive prescribed water, enabled by default. It renders and
supports swimming without a fluid solver. `entity.basicWater` and
`entity.setBasicWater(patch)` configure that existing system. See
[creating and removing a finite lake](effects-camera.md#creating-a-finite-lake-at-runtime)
for gameplay ownership and full-world saves.

Grid Water V2's [continuous presentation](../WATER_V2_PRESENTATION.md) follows
its physical levels at a finer render resolution. It includes depth/refraction
and above/below-water presentation. Its visual waves and optical continuation
are not used by `fluidSample`, buoyancy or quantity accounting. Author colour and
opacity on the Fluid Volume; opacity controls absorption/tint, while interface
reflections remain visible even in clear water.

Grid Water V2 is optional physical water in every V2 build channel. A project must explicitly
enable **Project Settings → Experimental → Advanced Fluid Dynamics** before Play
or export. Authoring a component does not bypass that policy.

## Authoring a region

Add **Fluid volume** to a stationary object. Grid Water V2 is the sole advanced backend. The owner is the
domain's bottom centre, with local +Y pointing away from gravity. Positive
uniform scale is supported. Set cell size, domain cell counts, initial fill
height, density, colour and opacity. Use colliders for walls and other solids.

The exact scene keys, inside an ordinary object block, are:

```text
fluid-volume
fluid-volume.spacing 0.4
fluid-volume.count 30 12 20
fluid-volume.fill-height 2
fluid-volume.density 1000
fluid-volume.color 0.035 0.3 0.38
fluid-volume.opacity 0.82
```

This is a 12×4.8×8 m domain, initially filled to 2 m. Increasing cell count costs
simulation time and memory; this is not a free ocean system. Preserve real
features at your chosen resolution. Below-resolution geometry and bubbles are
approximate. The water domain itself is stationary; objects can move through it.

## Queries and sources

`world.gridWaterRegions` returns current water-owner entities.
`entity.gridWater` is a `GridWater` handle or null. Its copied `state` includes
quantity, explicit displaced storage, source/drain receipts, accounted air mass,
cell dimensions and last-step diagnostics. `airMass` includes the signed exterior
reservoir receipt; it is a conservation ledger, not the mass of sealed air alone.
`simulationMs` includes staging, gravity/geometry preparation, the solver and body
loads. `solverMs`, `preparationMs`, `couplingMs` and `pressureMs` separate the costs;
`geometryBakes` counts actual static rebakes. `bytes` includes both retained grid
buffers (not every temporary or renderer allocation). Timings refer to the last
completed step. Neither querying nor rendering advances the simulation. A paused
region's `error` is its own failure diagnostic; normal game pause is separate.

`setSimulationSuspended(true)` requests idle suspension from authoritative
`fixedUpdate`. The grid and surface remain available for queries and rendering.
Overlapping moving bodies and explicit water mutations still run the solver.
Clear the request when the region becomes relevant. `state.simulationSuspended`
reports the last solver boundary, with zero step timings while suspended.
Reapply activity policy after loading. Saves retain the fluid state.

```js
import { world } from 'judas';

export default class {
    constructor() { this.state = { supplied: 0 }; }
    fixedUpdate(dt) {
        const owner = world.gridWaterRegions[0];
        if (!owner?.gridWater) return;
        // External pump: account only for the volume the pool can receive.
        const accepted = owner.gridWater.changeVolume(
            { x: 0, y: 2.5, z: 0 }, 0.02 * dt, 0.8);
        this.state.supplied += accepted;
    }
}
```

`changeVolume` uses signed cubic metres and returns the accepted signed amount.
Positive sources require capacity connected to atmospheric air; sealed/full
receivers apply backpressure. Negative amounts remove available water. A source
does not silently discard the unaccepted part or remove hidden displacement
storage. Put that receipt into project-owned inventory/resource rules.

`impulse(point, momentum, radius = 0)` transfers an external momentum impulse to
nearby water. Both mutations run in `fixedUpdate` in an authoritative world.
Invalid/nonfinite inputs throw; this API does not hide an excessive request behind
an arbitrary speed clamp. A pressure/CFL failure is reported explicitly.

A brush coastline with a sea edge can opt in to a game-controlled reservoir
level with `setSeaLevel(level)` from authoritative `fixedUpdate`. The level is
in the water owner's local metres above the grid bottom, from zero through
`state.seaLevelMaximum` inclusive. It is scaled with the water owner in the same
way as the authored fill height. `state.seaLevel` is the current target and
`state.seaLevelControlled` reports an override. Inland grids report null for
both level and maximum; the setter returns false for them. Pass null to restore
the authored fixed target. Invalid, nonfinite or out-of-domain values throw.

The existing boundary exchanges actual water with the grid at its finite
relaxation rate. Its accepted inflow and outflow are recorded separately in
`addedQuantity` and `removedQuantity`; their difference is the signed net
receipt. Intake requires atmospheric capacity. The target is not an instantaneous
surface height, a portable inventory, or a finite external ocean stock. Games
that require inventory rules must account for those receipts themselves.
A controlled coast continues stepping while an idle-suspension request is set;
clearing the override restores ordinary suspension behavior. A save retains an
active target; older grid-water saves and uncontrolled coasts use their authored
fixed level. This is a prescribed boundary level, not automatic tides or weather.

## A physical wave-maker

`driveWave(point, peakForce, period, phase, dt, radius = 0)` is an opt-in
fixed-step wave-maker built on the same physical momentum input as `impulse`.
The vector must contain finite numeric components and is peak force in newtons; the
period is seconds, and phase is cycles
at the **start** of the step. It integrates the sinusoidal force over `dt`;
`0 < dt <= period/2` is required. The point, direction and radius are in
local-world coordinates. Place the point in wet water near an unobstructed end
of the domain and tune force to the water mass. A dry point transfers no
momentum. Radius zero uses the impulse default.

```js
import { world } from 'judas';
export default class {
    constructor() { this.state = { phase: 0, waves: true }; }
    fixedUpdate(dt) {
        const water = world.gridWaterRegions[0]?.gridWater;
        if (!water || !this.state.waves) return;
        const period = 1;
        water.driveWave({x:-3.25,y:1,z:0}, {x:15000,y:0,z:0},
                        period, this.state.phase, dt, 0.8);
        this.state.phase = (this.state.phase + dt / period) % 1;
    }
}
```

This example is a starting point for an 8 m long, 1.5 m deep region, not a
universal force setting. Save the phase in script state as above so a normal
save/restore resumes the drive. Disabling it stops new forcing; existing motion
continues. The solver redistributes its existing water and its height and
velocity feed the existing swimming and buoyancy paths. It is low-resolution and
numerically dissipative, reflects at boundaries, and may fail explicitly under
excessive forcing. It is not a spectral ocean, breaking surf, tides, or an
automatic weather coupling. Existing wind and the finite sea reservoir remain
independent; the latter accounts its own admitted and removed water.

The existing `world.fluidSample(point, up, halfHeight, radius, tangent)` queries
actual occupancy for swimming, including Grid Water. Existing Basic Water
swimming code can keep that query. Water quantity comes from the grid, not the
visible mesh or cosmetic particles.

Save slots include a versioned grid-water participant. Retired pose-only world-state deltas are not supported; use modern slot/save APIs. Missing
grid state must reject loading rather than reseeding the initial fill.
