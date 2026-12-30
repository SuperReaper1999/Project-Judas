# Follow a compiled delivery controller

Open `Delivery.judasproj` in the editor. Run the startup scene. Watch the parcel steer towards the centreline, pass the orange checkpoint and brake at the green dock. Inspect `steering.js` to see how two scripts reuse one function. The validation commands below need the source checkout.

The scene has seven slots and ten registered scripts. Delivery steers
the parcel. Guide steers a blue beacon toward the checkpoint at x = −2.5,
z = −21. Both import the same function from `steering.js`, with Guide
using a local alias. Guide searches the read-only stops and profiles
in `route.js` with `find` and `findIndex` for its target and steering gains. The guide imports vector
construction, addition, scaling and length from `vectors.js` to compute
its next velocity and checkpoint distance each tick. None of the classes
needs a compiler marker.

## Reproduce

Prepare a [compiled Linux build](../../docs/judasjs/compiled-projects.md)
and choose a fresh directory for the package and evidence. Run the game
with the launcher in its package. Use a writable copy of the project in the
editor. To repeat the automated Delivery chain, point `launcher` at a script
that starts `./Impact/judas` on Vulkan from its own directory.

```sh
python3 tools/workspace_storage.py run -- "$b/judas_export" projects/native_delivery/Delivery.judasproj "$destination/Impact"
python3 tools/workspace_storage.py run -- python3 -Bu projects/native_delivery/Tests/parity_report.py \
  "$b" "$launcher" "$scratch" "$evidence" --cases chain
```

To check the unchanged game from a fresh save, copy `$launcher` beside
an `Impact` export, then pass it to the proof. Use the evidence directory
printed on the first line as `$run` for the second command.

```sh
tests=projects/native_delivery/Tests
python3 tools/workspace_storage.py run -- python3 -Bu "$tests/prove.py" "$destination/PlayVulkan.sh" "$scratch"
python3 tools/workspace_storage.py run -- python3 -Bu "$tests/compare_source.py" "$b" "$run" "$launcher" "$scratch"
```

The comparison exercises the fixed export and source player, both compiled.
