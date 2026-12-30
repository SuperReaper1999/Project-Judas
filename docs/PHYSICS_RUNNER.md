# Run a seeded one-axis experiment
<!-- judas-feature: 2.5.0-alpha.1 | Opt-in | Run bounded seeded physics experiments -->

From the Linux SDK launch `./judas_physics_runner --axis-v1`. Read the greeting before sending the example commands below. The runner owns a fresh world and cannot manipulate an open editor scene.

The Linux SDK tool `judas_physics_runner --axis-v1` exposes a synchronous local
stdin/stdout contract. No renderer, project code, trainer or network service
is started. It creates a fresh MK2 PhysicsWorld per reset. One 1 kg sphere
of radius 0.25 m moves on the X axis in empty space without gravity. This
first contract supports acceleration control and a position setpoint only.

Use one ASCII line per request, at most 256 bytes before newline. Read the
greeting `axis-v1 120`, then await one response before each new command.
Numbers are space-separated decimal values with finite float inputs.

```text
reset 42 2 0.5 3 4 0.1 0.1 6 600 60
step 0 0.25
step 6 -0.5
close
```

Reset arguments in order:

- Seed (uint32). The first two mt19937 draws use the high 24 bits to sample
  positions uniformly in [-range, range - separation). Sort and add separation
  to the higher one. The third draw's low bit swaps start and goal when set.
- Half-range (0,100] m, minimum separation [0,2 × range) m, absolute exit
  boundary [range,1000] m, acceleration limit (0,100] m/s².
- Position tolerance [0,boundary] m and speed tolerance [0,100] m/s.
- Integer repeat [1,120] ticks, episode limit [1,36000] ticks and contiguous
  tolerance hold [1,limit] ticks. Each tick is 1/120 second.

Step arguments are the expected integer tick and normalized acceleration.
Clamp to [-1,1] before multiplication. Observe after the repeat or first
terminal tick. Reset and step return
`state tick x velocity goal applied_normalized consecutive_ticks reason`.
Reason is running, boundary, settled or timeout, in that priority among
terminal reasons. Boundary uses strict greater-than. Both tolerances are
inclusive. A failed numeric simulation returns `error invalid-state` and
retires the episode. Bad requests return `error CODE` without advancing.
An oversized line exits with code 2. Close returns `closed` and exits.
EOF releases all state. No cross-build bitwise guarantee. Bound client
wall time independently. Run `python3 -B tests/physics_runner.py SDK_DIRECTORY`
through the workspace guard to check fresh/reset traces and invalid input.
