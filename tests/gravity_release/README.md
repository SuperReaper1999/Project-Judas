# Finite downhill release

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
cold-versus-uninterrupted differences. A strict trajectory comparison failed.
The ledger and downstream arrival checks still apply. The later marker path
has a separate coarse bound and is **not exact rigid-body replay**.

### Why the marker can drift

On the measured slope the first compared sample differed by 0.022 mm and
the largest sampled difference reached 10.43 cm. Separate control runs
matched the saved body and grid at the checkpoint. A dry generated slope
reproduced the initial difference. Wet and dry ordinary box floors matched
through 500 continuation steps. This points to generated terrain contacts.
[WorldPersistence](../../src/WorldPersistence.cpp) excludes generated
terrain bodies when saving touches and warm contact history. The controls
did not isolate the contribution of each.

Restoring these contacts safely would require a versioned save record,
durable landscape owner and chunk identities, and a match against the
rebuilt geometry before applying cached contact data. Runtime body handles
and container indices cannot identify that geometry across loads. This
test leaves the persistence format and solver unchanged.

The copied Water Brush recipe describes the original flat river bed.
Reapplying **Edit selected** can replace the derived slope. This is a
transient release in a test project. It adds no sloped brush authoring,
steady river model or performance qualification.
