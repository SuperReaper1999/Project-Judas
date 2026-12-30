# Replay a workshop drop

Keep the input asset, authoring output and measurements separate. Inspect the first contact and the observed motion before comparing aggregate results.

This is an offline authoring recipe and a native player regression for a packing
bench. Gravity drops three 0.8 × 0.8 × 0.6 m boxes 0.32 m. The bench top is y=0.
From left to right the lanes contain

1. A single stock dynamic box, 19.2 kg.
2. A standard two-section connected box, density 50 kg/m³, 19.2 kg.
3. The same physical cook with a continuous mesh sleeve and a separate 44.8 g
   packing slip. Only the top row of that sheet is clipped to part-1.

The monitor observes fixed updates and bench contacts. It never sets poses,
velocities, damage or attachment state. K saves and L loads. The second project
omits just the 3 N clip limit (zero means unlimited). This isolates the release
policy under the same drop. The middle box is a physics control. Its stock cell
faces do not serve as evidence of a continuous detailed skin.

## Reproduce

Use the normal native Linux build dependencies, Vulkan SDK development packages,
Node with the repository parser, Python 3.11+ and Pillow. Start in the repository
root on a working GL/Vulkan display. Use fresh output paths without spaces.
The harness requests fixed simulation time and renders on capture frames.

```sh
set -eu
b=/absolute/path/to/build
out=$(mktemp -d)
t=tools/validation/workshop_drop
guard() { python3 tools/workspace_storage.py run -- "$@"; }
npm ci --ignore-scripts --prefix tools/verification
guard cmake -S . -B "$b" -G Ninja -DJUDAS_VULKAN=ON
guard cmake --build "$b" -j4 --target judas_export judas_drop_skin
python3 "$t/author.py" "$b/judas_drop_skin" "$out/drop"
python3 "$t/author.py" "$b/judas_drop_skin" "$out/held" --unlimited
for v in drop held; do
    guard "$b/judas_export" --native "$out/$v/drop.judasproj" "$out/$v-player"
done
for api in opengl vulkan; do
    for h in 720 1080; do
        guard python3 "$t/qualify.py" "$out/drop-player/judas" "$out/held-player/judas" \
            "$b/judas_drop_skin" "$out/drop/Assets" "$out/$api-$h" --api "$api" --height "$h"
    done
done
```

On a headless Mesa host use an Xvfb screen larger than 1920 × 1080, set
`LIBGL_ALWAYS_SOFTWARE=1` and point `VK_ICD_FILENAMES` at the lavapipe manifest.
No external models or pre-existing game assets are needed.

## What the observations mean

- The normal joint constitutive model (`src/JointSolver.cpp`) limits cumulative
  plastic travel. Stops apply unilateral reactions. These are discrete finite
  constraints, so a plastic limit is not a bound on every instantaneous pose.
  The test checks 45 mm and 0.15 rad plastic limits separately from centre
  spacing, support height and positive retained work. Protected sections keep
  their keys, revision and component throughout.
- `src/ResourceManager.cpp` verifies the OBJ fingerprint and binds its mesh to
  section frames. The checker independently decodes the same cook, reconstructs
  section nodes from recorded player poses and calls StructuralSkin::Map and
  Palette. The sleeve must have oppositely paired edges, 12 distinct rest
  vertices, 20 intact triangles, matching duplicated corners within 1 µm and
  CPU/palette agreement within 10 µm. Edge lengths stay within 20% of rest and
  projected triangle area exceeds 65% at observations and interpolated midpoints.
  These are fixture tolerances. This does not sample the shader output or prove
  arbitrary meshes free of self-intersection.
- `src/deformables/MaterialIntegration.cpp` accumulates substep reaction demand
  and commits clip failure at a fixed boundary. Lost targets and explicit
  release are other engine policies. Here only a single force event is valid.
  While attached, the slip excludes its own connected carrier through
  WorldPanelBindings. After release it has normal sampled surface contacts.
  A contact count alone cannot identify the collider.
- A second exported process loads the on-disk slot after impact. The script tick
  identifies matching observations, including bench contact history. Tests
  compare keyed plastic state, section poses and velocities, rigid position and
  slip bounds. The per-step contact counter may be zero on publication. The
  next 26 solved observations must match exactly. At startup, tick 1 can show
  the logical section keys before poses publish. Only this observation may
  lack poses. No interpolated sample crosses the load boundary.
  They reject replayed release events. This does not establish arbitrary
  checkpoint determinism, continuous collision detection, performance or
  hardware support. The recipe makes no engine changes.
