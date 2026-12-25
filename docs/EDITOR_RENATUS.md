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
Select an object to see its name and transform above the controls for its role.
A light opens with colour, intensity and range. A camera leads with its lens.
Use **Find component** to search by purpose (try “sound”) and press Enter.
Choose **All properties** or press Escape after leaving a field to return.
The menu at the end of a component row holds its actions.

</details>

<details>
<summary>World editing and camera controls</summary>

Sculpt and Paint use the selected landscape. Choose Flatten directly or start
a Raise stroke with Shift. The stroke keeps its original mode until release.
Right-drag orbits a selection. Shift + right-drag looks around in place.
Road snapping leaves the ground alone until you explicitly grade it.
Inspect a pending pond from the Play warning without restarting drawing.
Review Basic and Advanced settings on the same body. In road and water drafts
the settings scroll above the Apply and Discard controls. The separate grading
action deliberately changes the terrain. Choosing a second tile alone does
not change either surface.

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

## Editing in Scene

**Find tools...** and **Ctrl+Shift+P** open the same search. Try “pond”.
Check the name in the Inspector and the operation in Scene before drawing.
The Scene badge follows the actual draft target, even when another object
is selected. Switching objects clears the previous component search.
The [terrain controls](TERRAIN_V2.md#create-and-edit-a-landscape) add a
neighbour from the selected edge. The [road](ROAD_SPLINES.md) and
[water](PROJECT_SETTINGS_AND_WATER.md) controls let you name both tiles.
Creating a neighbour does not opt it into a cut or fill.

### Design checks

- Keep the work area still and the contextual Inspector attached.
  [Figma’s UI3 feedback](https://www.figma.com/blog/our-approach-to-designing-ui3/)
  describes the cost of panel changes during real work. Check that choosing a
  brush leaves Scene usable and a road draft keeps its target.
- Group a task’s common controls together and disclose advanced settings
  in place, following [Unity’s content organisation guidance](https://www.foundations.unity.com/patterns/content-organization).
  Check that applying or abandoning a simple pond needs no advanced section.
- Use the original Android-era Material Design
  [keylines](https://m1.material.io/layout/metrics-keylines.html) and
  [input lines](https://m1.material.io/components/text-fields.html) alongside
  [Unity's numeric fields](https://www.foundations.unity.com/components/numeric-field).
  The transform sits on the Inspector surface with shared X/Y/Z headings.
  Short fields follow a shared label and value column. Use
  [Material 3 list guidance](https://m3.material.io/components/lists/guidelines)
  to keep icons, state and trailing actions predictable. Hover or focus a value
  to see the underline change. Check that long labels wrap above the field in
  a narrow panel and secondary options remain available when folded.
- Keep common commands discoverable through one search. When closing would
  abandon work, the [dialog](https://m1.material.io/components/dialogs.html)
  should name the pending work and offer a safe way back. Test Cancel after a
  close request with both a draft and unsaved scene changes.

## Acceptance boundary

Conner reported the combined R4/R5 editor worked much better after testing
`2c91a197`. That R6 feedback covers the workflows he tried.
Conner subsequently reopened design acceptance after testing a blocked close
and the world tools. The revised layout needs fresh hands-on review. It does not
certify untried controls, a later SDK or a release. See the
[editor guide](EDITOR_GUIDE.md) and [test harness](TEST_HARNESS.md).
