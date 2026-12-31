# Find the serial part of a physics workload

Run [the same stress scene](../tools/benchmarks/stress/README.md) at equal fixed ticks and again for a common wall interval. Record active bodies, candidates, contacts, arrival batches, safety holds and discarded time. Compare separated and connected groups at the same body count. Count only the ticks covered by each counter.

## Initial contact jobs

With a live pool and multiple lanes, the owner admits complete groups in this order, up to 16,384 output slots per native interval.

1. At least 256 simple box or sphere pairs.
2. At least 32 resident triangle mesh and simple box pairs. A page acquisition callback excludes the mesh.
3. At least 256 native capsule pairs with a simple box, sphere or capsule. Compound children and cooked hulls stay on the owner.

A group that exceeds the remaining capacity stays serial. It cannot displace an earlier group. Sensors, query observers and pairs with both endpoints asleep or static are excluded. The owner can claim work while helpers are busy. Check [worker counters](PROFILER.md) to distinguish admission from actual helper execution.

## Chronological collision

Frozen future searches have separate eligibility. Read-only geometry can run concurrently while the owner publishes results in order. A response can invalidate future work on either body. A single connected pile can therefore cost far more than several groups of the same total size. Check wall time through the join and subsequent response, including serial fallback.

### Sleep islands

Every fixed step rebuilds logical membership from current, generation-validated
contacts, touches and active joints. Retained arrays contain derived scratch, not
another source of body authority or serialized continuation. Destroyed or reused
slots cannot retain an old island's logical membership.

Static support anchors islands without joining unrelated assemblies through a
shared floor. Existing support, angular/linear motion, joint errors, motor state,
limits and quiet-time requirements still determine sleep. Deep contact proximity
retains its existing geometric test. Inactive objects retain collision/query
geometry, contact/lifecycle state and explicit-force/impact wake behavior.

### Joint membership

The pointer tables answer only “already prepared?” and “already encountered?”.
`Prepare(..., append=false)` clears their logical contents; storage capacity is
retained. Appending preserves previously prepared rows, impulses and observations,
and skips a joint already prepared at that boundary, including a failed material
joint which contributed no rows. Repeated ordinary, non-append duplicate inputs
retain their prior duplicate-row behavior. Keys are non-owning and never persisted.

Hash collisions or different allocation addresses cannot reorder body traversal or
floating-point row arithmetic. Retaining the tables trades some bounded-by-peak
workload memory for avoiding repeated linear scans and per-member allocation.
