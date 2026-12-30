# Distinguish a crushed deck from a loose cover

Open `Parcel_Tug.judasproj` in the editor. Dispatch the tug once. Follow the distance between deck sections and then look at the yellow cover. A failed cover mount and a permanently shortened connected structure are different outcomes.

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
