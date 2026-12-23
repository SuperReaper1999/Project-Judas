# Judas Engine Alpha v2.5.0

<!-- judas-update-summary:start -->
Judas 2.5 adds trusted Linux editor plugins, a physics runner, direct Inspector editing and landscape-aware road placement. Back up projects and saves before updating.
<!-- judas-update-summary:end -->

`2.5.0-alpha.1` follows [Alpha v2.4.0](ALPHA_V2_4_0_NOTES.md).

## Edit a scene

Right-drag to orbit a selection in the 3D Scene view. Hold Shift for free look.

Click a Position, Rotation or Scale value to place the caret. Double-click
to replace the whole number or drag to adjust it. Enter confirms typed
changes. Use Undo to restore the previous value.

Select a landscape and choose Sculpt, Paint or Materials in the Inspector.
Apply surface materials previews the palette. Save and update playable
terrain publishes the source and its products. Save the scene separately.
Search Create for heightmap, shoreline or railway to find the relevant tool.

New [road splines](ROAD_SPLINES.md) follow the selected or sole eligible
landscape under the cursor. Existing routes keep their elevations. Lines
preview the draft. A point on the surface cannot guarantee clearance across
a whole bend. Add points or explicitly choose **Apply road and grade terrain**
to cut and fill. Undo restores both revisions. Keep the original files.

## Extend the Linux editor

The [plugin kit](EDITOR_PLUGINS.md) includes a versioned C interface and
examples for optional dockable panels. Enable trusted plugins explicitly.
Several panels can coexist with declared dependency and version checks.
The interfaces cover panel controls, undoable selection rename, audio clip
assignment, a bounded sphere drop and supervised local workers. A native
plugin runs with your permissions and can crash the editor. Review the
library and any worker before use. Games do not load editor plugins.

The [physics runner](PHYSICS_RUNNER.md) accepts bounded, seeded single-axis
experiments. It does not run arbitrary scenes. AI Studio is a separate
experimental consumer. The engine includes no trainer or learned gameplay.

## Desktop review

Human testing of the Linux SDK at `fabb065f` identified Scene orbit as the
remaining issue. The right-drag change above follows that review.

## Upgrade and limits

No scene conversion is required for these editor changes. Verify a copy of
your project, including Play, Stop and Export. Script compilation needs
[Node.js and the Linux authoring tools](judasjs/compiled-projects.md#launching-an-installed-linux-sdk).
The SDK targets Linux x86-64 with OpenGL and Vulkan. The plugin kit and
worker supervision are Linux desktop features. Desktop checks do not
qualify other GPUs, mobile devices, browsers, public networking, arbitrary
plugins or every prior save. See [support boundaries](ALPHA_SUPPORT_MATRIX.md)
and the [desktop checks](TEST_HARNESS.md#desktop-editor-and-sdk-checks).
