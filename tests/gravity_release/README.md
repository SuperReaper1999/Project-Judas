# Watch a finite downhill release

Compare the normal run with zero gravity and check inlet and outlet receipts. A dry marker control separates contact drift from fluid quantity after load.

This watch-only test derives a 1:10 slope from the native Terrain V2 source
in the [river workshop](../../projects/terrain_river_demo/README.md).
The Advanced grid stays upright. The upstream end starts with a finite volume
of water and the downstream reach starts dry. Gravity drives the release.
There is no pump, impulse, wave or prescribed current.

With `judas` and `judas_terrain_author` built, use a fresh output directory.

```sh
python3 tools/workspace_storage.py run -- python3 -B tests/gravity_release/qualify.py build/native .cache/downhill-release --size 1280x720 --graphics opengl
```

Open `release/project/terrain_river_demo.judasproj` under that directory.
Watch the red marker as the water arrives. **F6** saves and **F7** loads.
The `zero` control has the same initial water with gravity off. The `dry`
control keeps gravity and removes the water. Each has its own project name
and save namespace. Use a new output directory for `--graphics vulkan` or
`--size 1920x1080`.

The script checks volume, signed exterior-air accounting and zero source
and drain receipts every fixed step. The test samples five downstream
stations every ten ticks and compares the marker with the dry control.
It restarts the player from disk before the two furthest stations get wet.
See `results.json` for the first sampled arrival ticks and the maximum
cold-versus-uninterrupted differences. Around the checkpoint, the script
records every tick. It checks the first completed step and subsequent samples
against the uninterrupted run, with a 1e-6 bound for position, velocity,
spin and immersion.

### Reproduce the contact control

Run `build/native/judas_terrain_contact_continuation_tests` with the generated
`release/project/terrain_river_demo.judasproj` path for the slope or without
arguments for the original level bed. It compares the next 500 steps with
the current save record, a legacy record omitting terrain and a restore
retaining warm contacts while clearing touch events. It also checks ordinary
wet and dry floors, a contact-free interval, and rejects changed, missing,
duplicate and truncated terrain identities.

In the original release the first sampled marker error was 0.022 mm and
grew to 10.43 cm. A newly loaded sleeping marker had lost its four support
rows. Keeping the warm rows alone restored the measured trajectory. Touch
history separately preserves Stay events. See the [contact participant](../../docs/PERSISTENCE.md).
A save written before that history was recorded still loads with cold contacts.

The copied Water Brush recipe describes the original flat river bed.
Reapplying **Edit selected** can replace the derived slope. This is a
transient release in a test project. It adds no sloped brush authoring,
steady river model or performance qualification.
