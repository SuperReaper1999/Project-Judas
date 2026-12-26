#pragma once
namespace ScriptBindings::LibraryParts {
inline constexpr char Water[]=R"JS(
export class GridWater {
    constructor(id) { this.id = String(id); }
    get valid() { return call("gridWaterExists", this.id); }
    get state() { return call("gridWaterState", this.id); }
    setSimulationSuspended(suspended) {
        return call("gridWaterSetSimulationSuspended", this.id, suspended);
    }
    setSeaLevel(level) { return call("gridWaterSetSeaLevel", this.id, level); }
    impulse(point, momentum, radius = 0) {
        return call("gridWaterImpulse", this.id, point, momentum, radius);
    }
    // Phase is in cycles at the beginning of this fixed step. Integrate the
    // sinusoidal force over the step rather than treating force as momentum.
    driveWave(point, peakForce, period, phase, dt, radius = 0) {
        if (!Number.isFinite(period) || period <= 0 || !Number.isFinite(phase) ||
            !Number.isFinite(dt) || dt <= 0 || dt > period / 2)
            throw new TypeError("wave drive requires finite phase, positive period and 0 < dt <= period/2");
        if (!peakForce) throw new TypeError("wave drive requires a finite peak force vector");
        const x = peakForce.x, y = peakForce.y, z = peakForce.z;
        if (!Number.isFinite(x) || !Number.isFinite(y) || !Number.isFinite(z))
            throw new TypeError("wave drive requires a finite peak force vector");
        const half = Math.PI * (dt / period);
        const scale = dt * Math.sin(2 * Math.PI * (phase % 1) + half) *
                      (half === 0 ? 1 : Math.sin(half) / half);
        return this.impulse(point, {x: x * scale, y: y * scale, z: z * scale}, radius);
    }
    changeVolume(point, cubicMetres, radius = 0.8) {
        return call("gridWaterChange", this.id, point, cubicMetres, radius);
    }
}
extendEntity({
    get gridWater() {
        return call("gridWaterExists", this.id) ? new GridWater(this.id) : null;
    }
});
extendWorld({
    get gridWaterRegions() { return call("gridWaterOwners").map(entity); }
});
)JS";
}
