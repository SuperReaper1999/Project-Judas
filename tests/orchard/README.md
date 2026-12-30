# Observe a coordinated orchard task

Use a fresh generated project. Watch the participants and inspect the state transition after completion. Separate the authored task logic from navigation and movement.

A single game script coordinates 32 pickers on separate, unobstructed lanes.
F closes or reopens new orders. The pickers finish current trips, return to
the orchard and wait for orders. K saves and L loads. The project generator
uses the stock AI Workshop villager, sprite and HUD templates. It creates
its own scene, input map, save identity and gameplay script in a fresh path.

From a configured Linux checkout with the player built, run

```sh
python3 -B tests/orchard/prepare.py build/my-orchard
build/judas build/my-orchard/Orchard.judasproj
python3 tools/workspace_storage.py run -- python3 -B tests/orchard/verify.py build build/orchard-run
```

Use a fresh output path each time. The verifier requires a display, OpenGL
and Vulkan. For a single OpenGL 720p check append `--quick`. A headless host
can put `xvfb-run -a -s '-screen 0 2048x1200x24'` before the verifier's Python
command. Run with assertions enabled. Use `--full` on the project generator
for an interactive full-detail control.

## What is bounded

- Each creation opts into the 32-agent slot limit. The session limit stays
  4,096. The ordinary call still checks 16. There is no global scheduler
  change. These limits protect instance counts, not CPU time.
- Every fixed step moves all 32 kinematic bodies. One crew of eight, in
  stable index order, samples its bins, scores three candidates per worker
  and snapshots each updated brain. A clock can lag at most three steps.
  The next tick passes the accumulated fixed time. The full control evaluates
  and snapshots all 32 every step, including idle workers. Both games use the
  same order acceptance times. The 24-step legs line up with crew deadlines.
- The shared zero-interval sensor retains one candidate and one result per
  call and casts no rays. This scene contains one small static bin per query
  and checks the actual query count. Native AABB queries can materialize
  larger result vectors before filtering in other scenes.
- Only the game state and native snapshots persist. The project recreates
  handles and the sensor on load. There is no cached observation to replay.
  The existing 64 KiB, 4,096-node and depth limits still apply.

## Reading the results

The harness presents both workloads with the same F-key inputs. Every 12
steps it compares the market, deliveries, action, cargo, lane progress and
physical x position for every worker. It also checks movement after reopening
and removes one bin body in a separate run to require exactly one idle picker.
A separate audit run emits complete state including all native snapshots.
A new process loads an in-flight save and compares subsequent checkpoints to
the uninterrupted audit. Native clocks differ between scheduling policies
by design. Only the same policy is compared for exact continuation.

`results.json` records peak and cumulative calls, state size, input identities,
peak RSS samples and presented intervals in milliseconds. Startup covers
frames 1–23 and steady frames 24–143. Frame zero has no previous swap.
Full-state logging, screenshots and save/load are outside timing runs.
This is a short synthetic-input check of a fixed layout. It does not qualify
arbitrary movement, changing obstacles, variable timesteps or a hardware
frame budget.
