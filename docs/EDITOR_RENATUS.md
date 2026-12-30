# Find an editor command and resolve a blocked action
<!-- judas-feature: 2.6.0-alpha.1 | Included | Find commands, edit in context and review pending drafts -->

<!-- judas-update-summary:start -->
Find a tool by name, check which object owns the edit and resolve drafts before saving, playing or closing the editor.
<!-- judas-update-summary:end -->

Select the object you want to change. Read its name at the top of Inspector.
Use **Find tools…** to look up the action by purpose. If you cannot edit,
check whether you are in Play and whether a draft belongs to another object.

**Known limits.** A workspace saves panel placement. It does not save the
scene, an unfinished road or a modified material. Detached windows also
depend on the desktop backend.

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

## Resolve a blocked close

Cancel the close to return to the scene. If the dialog lists a draft, choose
the option to resume it, then apply it to the intended target or explicitly
discard it. Save changes to the scene after applying. Check any independent
asset editor for its own pending work. [Full editor controls](EDITOR_GUIDE.md).
