# Editor Renatus · Experimental changelog
<!-- judas-feature: Experimental | Included | Find commands, edit in context and review pending drafts -->

<!-- judas-update-summary:start -->
Renatus adds command search, saved workspaces and selection-driven editing for terrain, roads, water, materials and HUDs. Back up your project and saves first.
<!-- judas-update-summary:end -->

This is development documentation. The installed SDK version determines which
tools you have. Keep backups of projects, source assets and saves. These editor
changes require no scene or save format migration. Native plugins still run with
your account privileges. Only enable plugins you trust.

**Known limits.** Detached windows depend on desktop support. Native Wayland
uses one window. Undo applies to the active document. Saving a scene cannot
publish a pending terrain cook or an independent asset draft. Review the
active tool, history label and pending edits before Play.

<details>
<summary>Finding tools and recovering a layout</summary>

Use Ctrl+Shift+P to find an action by name or alias. Use the workspace picker
to save a named arrangement, return to the previous workspace or recover panels
on the current display. Shift+Space toggles a docked panel's temporary zoom.
Selecting an object keeps the Scene in place. The Inspector offers tools for
that object. All properties returns to the complete list.

</details>

<details>
<summary>World editing and camera controls</summary>

Sculpt and Paint use the selected landscape. Choose Flatten directly or start
a Raise stroke with Shift. The stroke keeps its original mode until release.
Right-drag orbits a selection. Shift + right-drag looks around in place.
Road snapping leaves the ground alone until you explicitly grade it.
Inspect a pending pond from the Play warning without restarting drawing.
Review Basic and Advanced settings on the same body.

</details>

<details>
<summary>Characters, materials, HUDs and history</summary>

Use movement settings on a scripted player, inspect shared materials before
editing, and make a separate variation for an individual assignment. The UI
workspace edits labels, anchors and document layout. Save the UI source itself.
Ctrl+Z undoes the indicated history. Ctrl+Y or Ctrl+Shift+Z redoes it where
available. A focused text field owns its buffer. Escape cancels a field first.
Temporary Live Inspector changes disappear on Stop unless explicitly copied.

</details>

## Acceptance boundary

Conner reported the combined R4/R5 editor worked much better after testing
`2c91a197`. That R6 feedback covers the workflows he tried. It does not
certify untried controls, a later SDK or a release. See the
[editor guide](EDITOR_GUIDE.md) and [test harness](TEST_HARNESS.md).
