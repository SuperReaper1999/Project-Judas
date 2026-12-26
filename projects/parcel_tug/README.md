# Parcel Tug Bay

Open `Parcel_Tug.judasproj` and press Play. Space dispatches the red cargo buffer once into the parked tug. The readout shows the foredeck's permanent translation and the retained hull seams and cover mounts. Press P to lift the yellow service cover once its two mounts have physically released. I toggles a close view of the nose and logs the detailed inspection. K/L save and load the bay, including the buffer and the independently moving cover. R starts another run.

## What moves

The foredeck, battery bay, rear deck and cab form four MK2 section bodies. The three interfaces between them can retain a permanent offset and rotation after an impact. The front and rear wheels use their respective physical section keys. The blue body draws the cooked section geometry. The logical owner adds no intact chassis collider. This is a connected section model with a separate sheet panel. It does not simulate continuous crushing of one collider.

The yellow service cover is a separate 5 × 4 panel fitted to an original creased mesh. Its two edge groups mount to the foredeck through normal finite-force attachments. The game applies a single impulse to the cargo buffer. The hull and panel then respond through normal game contacts, joints and material. P applies an inspection impulse only to an already-released cover. Neither key cuts a connection. The tyre mesh is reused from the public Vehicles V2 Workshop.

## Change and bake

The editable partition is `Authoring/tug.source`. Each material line follows its bond. The fitted panel uses `Assets/Models/service-cover.obj`, in the same local coordinates as the hull. The scene specifies the section-local mount offset, panel material and strength of each mount. Bake to fresh paths and review before replacing the shipped assets.

```sh
bake=/absolute/path/to/build/judas_deformable_bake
out=$(mktemp -d)
"$bake" partition "$out/partition.judasdeform" Authoring/tug.source
"$bake" connected-hull "$out/frame.judasdeform" "$out/partition.judasdeform" nose-web rear-web cab-sill
"$bake" panel "$out/cover.judasdeform" Assets/Models/service-cover.obj 5 4 1 d98a53f4dafa5b279aeb077c90187a7c
```

## Reproduce the bounded collision

Build the Linux player and baker. Run the checks from the repository root with a working display.

```sh
python3 tools/validation/parcel_tug.py /absolute/path/to/build/judas /tmp/tug-qual \
  --project projects/parcel_tug/Parcel_Tug.judasproj --controls
```

Use a fresh output directory. The verifier records the buffer's physical contact with the foredeck, actual section centres, permanent interface state, mount failure causes and the loose cover's bounds. It saves after yield and mount release, exits the game, loads into a second player and applies the same subsequent inputs. The three isolated source controls move the buffer off-lane, strengthen only the panel mounts, or raise only the nose joint's yield thresholds. Both shipped material assets are recooked and compared byte for byte.

For an exported game, run `judas_export --native Parcel_Tug.judasproj <fresh-directory>` from the project and pass the relocated executable to the verifier without `--project` or `--controls`. The optional `--api` and `--height` select OpenGL or Vulkan and 720p or 1080p. The fixture qualifies one authored game collision. The parcel tug has passive wheels and the player controls the buffer dispatch.
