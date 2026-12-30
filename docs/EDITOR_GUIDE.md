# Using the V2 editor
<!-- judas-feature: 2.6.0-alpha.1 | Opt-in | Tune wet materials, automatic cover and drying | #wet-surfaces -->
<!-- judas-feature: 2.5.0-alpha.1 | Included | Orbit a selection and edit landscape brushes | #move-around-and-author-objects -->
<!-- judas-feature: 2.2.0-alpha.1 | Opt-in | Tune a running script with Live Inspector | #tune-a-running-script -->

The native Linux editor, engine and matching SDK share the qualified development
workflow in [the readiness matrix](DEVELOPMENT_READINESS.md). Use documentation
from your selected SDK. Automated desktop checks do not imply human or every-platform
acceptance. Start with [your first project](FIRST_PROJECT.md).
See the [Renatus changelog and interaction guide](EDITOR_RENATUS.md) for Experimental changes.

## Making a 2D game

Start with [the short 2D walkthrough](2D_QUICKSTART.md): choose a template, Play,
edit collision, attach scripts, paint a level and export. Free top-down movement,
side-view jumping and cardinal grid movement are separate templates. Choose the
one that matches your game; they do not require a hidden engine controller.

## Workspace

Open `judas_editor` with a `.judasproj` or a scene inside a project. The default
**Scene** workspace places Hierarchy left, Inspector right, Scene/Game in the
centre. **Assets** toggles the browser below Scene. Open Console from **Window**
when you need it. Drag a panel tab onto docking guides to
move, split or tab it; drag it away to float it. Panels close independently.
Reopen them through **Window** and its Scene, Content, Scripting, Animation,
World, Project and Debug categories. **Ctrl+Shift+P** searches for a tool by name.

Open the **workspace name** at the right of the top bar. **Scene** returns to
the authoring arrangement. **Playtest** brings Game and Profiler forward without
starting Play. **World Building** docks world and terrain tools beside Scene.
**Materials** puts Asset Browser tools in the centre. **Scripting**, **Animation**,
**UI** and **Audio** bring forward their existing tools. Audio uses project audio
settings. UI gives the document its own full-width dock with the other tools available as tabs.
The Scene preset leaves room to work. Select a landscape to sculpt, paint,
change materials or start a road or water body right in the Inspector.
Open the advanced settings for the selected tool to change profiles, junctions,
banks and other less frequent options.

- Use **Show selection in Inspector** to bring back a closed Inspector for the
  selected object. Selecting an object alone leaves the arrangement alone.
- Choose **Save layout…**, enter a name and press Enter or click **Save new**. Keep up to 32
  snapshots within the preference file budget. **Load saved layout** applies one.
  **Update saved layout** replaces the named snapshot you choose with the current
  arrangement. Delete snapshots in **Edit → Editor preferences → Layouts**.
- **Previous workspace** swaps with the last arrangement in this session,
  including unsaved panel placement. Save scene edits normally before quitting.
- Hover a docked panel and press **Shift+Space**, or choose **Maximize panel**
  and its name. **Restore panels** or the same shortcut returns to the prior
  splits. Temporary maximization is excluded from saved layouts.
- **Recover panels here** rebuilds the current task layout on the main display
  and brings floating dockable tools back. **Reset to Scene defaults** returns to
  the starting arrangement. Both leave named layouts and project content intact.

**Scene** uses the editor camera for authoring; during Play it observes the same
runtime with authored values read-only. **Game** presents that single played
world and its real HUD. Resize/docking changes render dimensions and pointer
mapping, not physics cadence. Press Play/F5 to instantiate the scene, focus Game
for gameplay controls, and Stop/F5 to return to authored content. Typing in a tool
must not move the player. Escape keeps its existing game pause/capture behavior.
Closing or hiding Game does not destroy or duplicate the played world.

### Inspect a selection

In shared Inspector text and numeric fields, click once to position the
caret or double-click to select the value. Drag a number deliberately to
adjust it. Escape during editing or loss of application focus cancels the
active field. Finishing a changed field gives one scene Undo. Explicit
batch, tool and Live Inspector controls retain their own Apply or lock flow.

In Edit, Ctrl-click objects or Shift-click a range in the Hierarchy. The
Inspector shows the same X, Y and Z columns as a single selection. **Mixed**
means the values differ. To raise three steps without flattening them, select
Position Y, choose **Offset each**, type `0.25` and press Enter. To put them
all at one height, choose **Set all** instead. **Apply axis** also confirms
the change. Escape cancels. A blank or invalid entry leaves the selection
unchanged. One Undo restores all affected objects.

Each selected object's local value changes, including any selected children.
Use **Move as a group** when children should follow a selected parent without a
second offset. **Change parent** keeps the world pose. **Show all** and
**Hide all** affect object visibility. **Advanced batch properties** exposes
the raw fields shared by the selection. Pending group and field inputs reset
when the selection or document revision changes.

Under the object name, read the X, Y and Z columns across position, rotation
and scale. A child uses its parent's local frame. Click a value to type, or
drag to adjust. In **Find settings...**, try `brightness` on a light or
`jump speed` on a starter player. Press Enter to focus the first matching
section. If the object lacks that capability, the picker can suggest a
component. For example, search for `make it collide` on a light. Only
choosing **Add Physics body** attaches one. Undo removes it. **Add component...**
shows all available choices. These are keyword searches, so custom script
fields live under **Scripts**. Choose **All properties** or press Escape
outside a field to return.

- For a starter player, **Movement** exposes speed, jump speed and camera
  choice on this object. **Capsule and ground support** controls body
  dimensions and slopes. **Edit shared script** opens the code used by
  every object with that script.
- For a box or sphere, pick **Shared material** in **Appearance**, or drop a
  material there from Assets. Choose **(none)** to clear it. The object's
  colour tints the finish. White keeps the material colour unchanged.
  **Material on this object** overrides values for this instance only.
  Expand a part to inspect its source. **Edit shared material** affects all
  users. **Make unique** copies the saved asset and assigns it here. Undo
  restores the binding and leaves the new file available.
- **Sound and playback** keeps volume, pitch and looping beside the clip.
  Expand streaming and mixing or spatial distance settings as needed.
  **Clip and playback** keeps pose layers, limb IK and full-body contacts
  in separate sections. Other components use their existing card names.

Open **…** on Appearance, Physics
body, Animation, Attachment, Capsule & support, Audio emitter, Particle
emitter, Joint, Ragdoll or Scripts to copy or paste a supported component.
Pasting replaces that component. Use **Paste to selection** to apply a copied
component across multiple objects. Authored changes require a scene save.
Live values and their temporary locks remain separate during Play.

- Select a landscape, choose **Sculpt** or **Paint** in the Inspector and drag
  directly in Scene. **Materials** turns the brush off. Escape during a stroke
  cancels it. Escape in Scene between strokes returns to object selection.
  Choose [**Add neighbouring tile...**](TERRAIN_V2.md#create-and-edit-a-landscape)
  and a side to extend the landscape. Manual placement is under **Advanced
  landscape properties → Landscape transform**. Use **Save & update** for
  a standalone tile. On Experimental, select one landscape to sculpt or
  paint across a [matching block](TERRAIN_V2.md#create-and-edit-a-landscape).
  **Apply terrain** changes the touched surfaces in one scene edit.
- **Draw road** offers **Road**, **T-junction**, **Crossroads** and
  **Roundabout**. Click once for a complete junction and drag the outer
  handle to turn or resize it. **Apply & grade** only appears when you
  explicitly choose to reshape the ground. **Draw water** offers **Pond**,
  **River** and **Coast**. Drag a pond out from its centre. For Basic or Advanced water on
  Experimental, start on one landscape and draw across matching neighbours.
  To limit a river to a pair, select both tiles and choose **Draw river**. The coloured preview
  shows your footprint. Check the applied result and save the scene.
  **Back to selection** restores the object Inspector. An unfinished draft
  takes priority over loading another selection.
- **Edit UI document** opens the bound shared UI asset by ID in its own dock.
  Pick a text element to edit its label and anchor above the layout details.
  An anchor preset resets the offset. A localization key can override the label.
  Save document edits separately. Check the binding if the button is disabled.
- Search **Faithful** or **Radical** in the command palette for a gravity region.
  In the Inspector, **How gravity works** links to the [gravity walkthrough](GRAVITY_SELECTION.md#first-gravity-walkthrough).

### Author a menu and HUD

1. Choose **UI** from Workspaces, double-click a UI asset, or use **Edit UI
   document** on a scene object. The dock keeps its own document selection.
   You can browse other assets without changing the canvas.
2. Choose **New menu** for a toggle and slider or **New HUD** for objective and
   score labels. Each creates a registered project asset. Click **Add to scene**
   to create a Runtime UI object in one scene edit. Undo removes the binding
   and leaves the file available. Existing bindings show **In scene**.
3. Select a row or click a visible element in the runtime preview. The cyan
   outline follows the selected layout rectangle. Choose an **Anchor preset**
   to set anchors and pivot and clear the offset. Enter reference-pixel offsets
   and use **Snap offset to grid** when wanted. Parent flow, spacing, padding
   and margins still affect the result.
4. Try **Desktop**, **Phone** and **Rotate**. Preview resolution changes the
   simulated display. The canvas reference size belongs to the document.
   **5% guide** is a framing aid only. Device cutouts and system insets are
   not simulated. Use the actual target to check text size.
5. Use **Undo UI**, **Redo UI** and **Save UI source** for the shared document.
   **Save** on the main toolbar saves the scene separately. Switching a dirty
   document offers to keep editing or discard. Apply or discard a named source
   draft before visual editing. Save before closing the project or editor.
6. In Play, release mouse capture to click non-modal controls. **Modal**
   pauses gameplay and enables keyboard focus. Bind the standard UI actions
   and provide a way to close a modal menu in game code. Starter controls
   demonstrate input. Connecting volume, hints, objectives or score to game
   state is up to the project. See Satchel Menu Workshop for a scripted menu.

### Tune a running script

1. Click **Play & tune**. The gameplay camera opens with the mouse free. Already
   playing? Press **Shift+F1** or click **Tune values** to focus the Inspector.
2. Choose an object under **Live tuning**. Larger lists let you search by name
   or ID. You can also select an object in **Hierarchy** or click it in **Scene**
   at its current position. Selecting in Scene leaves the simulation running.
   Switch to the **Game** tab to watch the changes with the mouse free.
   Click inside the game picture when you want to play again.
3. Type a number or text and press **Enter** to set it once. **Escape** cancels
   the entry. Pull **Drag** left or right to adjust a number continuously.
   Toggles and entity choices apply immediately. Hover a label for its script
   path. The Inspector reads back the actual result. For example, a game may
   cap a counter at 30 after you enter 999.
4. To hold a value, click **Lock** first, then edit it. **LOCKED** means the
   game can read the value while writes to that field are held. **Unlock**
   allows the next game write. Switching objects leaves the lock in place.
5. **Stop** discards temporary changes and locks. To keep specific values,
   click **Copy to scene…** on the script, choose the fields and click
   **Copy selected to scene** before stopping. The copy uses the current
   values in one undoable edit. Stop, then **Undo** or **Save** as usual.
   Checking a box alone changes nothing.

The live panel uses the [exposed script properties](judasjs/lifecycle.md#live-inspector-fields)
of the running instance. It does not compile source, call a constructor, or run
an extra simulation step. Gameplay must actually consume a field for a visible
change. A paused simulation applies its normal logic when it resumes. Copying is
available on matching authored slots in the original scene without active mods.
Runtime-only entity references cannot be copied.

When opening a scene, the initial editor view prefers the world-transformed
player start or CharacterMotor area, otherwise visible geometry or a spatial
fallback. A metadata owner serialized first no longer determines the camera.
Initial framing changes no project data, authored transforms or selection.

### Scene tools and contextual history

Undo or Redo back to the saved scene revision clears the unsaved indicator.
A new edit that replaces a saved redo branch stays unsaved until you save again.
The bottom bar shows the active tool, pending road or water drafts and unsaved
scene changes. Hover for the full message and scene path. In a focused Inspector
task, Escape cancels field editing first. Press Escape again with the Inspector
focused to return to all properties. Finish a camera drag or close an open menu
before using scene shortcuts.

Choose **Select** for picking without handles. Move, Rotate and Scale restore the gizmo.
In **Sculpt**, start a **Raise** stroke with Shift held to flatten to the
first contact height. The gold outline indicates Flatten. Releasing Shift
mid-drag retains that stroke's variant until mouse-up. One stroke is one Undo.
Shift + right-drag still looks around in place without sculpting.
Choose **Tool → Flatten** to work without a modifier. Lower, Smooth, Paint,
Excavate and Add rock remain available. Publish the source with
**Save & update** for a single tile or **Apply terrain** for connected
tiles. Opening a tool from Create or search leaves Scene picking available.
Choose **Draw road** or **Draw water** to start. Drawing actions on the
selected landscape enter the tool directly. **Pause drawing** returns to selection.
Escape exits drawing and retains completed draft edits. Reopen the same tool
to resume, apply or discard. A pending road or water draft blocks scene Save,
Play and project replacement. Applying changes the authored scene. Save it
separately. Road grading still requires the explicit grading action.

When you close the editor with unfinished work, choose **Review** beside the
draft to return to its controls, or **Cancel** to keep editing. Discard only
if you want to lose those changes. If a scene or project also needs saving,
you get a separate choice before the editor closes.

If Play finds an unfinished pond, **Cancel** keeps it. **Review pond draft**
shows its outline and controls without drawing. Apply the water and bed or
discard the draft. **Continue to Play** requests Play again through the
ordinary checks. If another route or body is pending, resolve that too.
Swimming queries and the water mode can be checked in **Water settings**.
The game supplies movement controls.

Check the target beside Undo and Redo. While a brush or drawing tool is active,
history stays with that tool even when its stack is empty. A point drag is one
draft edit. A terrain stroke can take time to rebuild before Undo becomes
available. Save and update terrain independently before playing. When drawing
ends, the focused document can own history again. For example, focus the UI
document to undo a UI change, or click Scene to undo a scene change. While
typing, the field handles its own edits. Save UI source separately. Saving a
scene never publishes a shared material. Reloading or saving a file is outside
scene history.

The toolbar keeps Play/Stop, Save, Create and transform actions together. Wider
windows show Undo/Redo and Move/Rotate/Scale. The axis button (**World**, **Local**,
**Axes + snap** or **Tools** on narrow windows) holds axes and snapping. Build/export remains a distinct project
operation. Status reports unsaved edits and operation results. Hover truncated
names or controls for details.

On Linux, native detached windows use the SDL **x11** backend. Vulkan also
requires [presentation fence support](VULKAN_INTEGRATION.md#detached-editor-windows).
Drag a panel out of the editor to detach it, or back to a docking target to
reattach it. Native Wayland retains docking and floating inside the main window.
On a Wayland desktop, `SDL_VIDEODRIVER=x11 ./judas_editor` requests the XWayland
route when X11 is available. See the [detachment evidence](VULKAN_PARITY.md#editor-detachment-evidence)
for the scope of detached Scene/Game qualification.
Scene/Game render targets currently use one pixel per logical UI unit, including
on HiDPI displays; native backing-pixel rendering at higher display scales is not
implemented. See the [qualification receipt](DEVELOPMENT_READINESS.md).

Layouts and colours are personal preferences, outside projects/exports. See
[appearance and saved layouts](#personal-appearance-and-saved-layouts) for storage,
migration, recovery and named snapshots.

## Find a command

Press **Ctrl+Shift+P** or choose **Edit → Find command…**. Type words in any
order, use Up/Down to pick a row and press Enter, or click a result. Escape
cancels. Finish any text edit and release camera capture before using the
shortcut. The palette is unavailable at a debugger stop.

| Search | Result |
| --- | --- |
| `tps` | Create a third-person player in front of the Scene camera. The command needs a project with the player input bindings. |
| `heightmap` | Open landscape creation. Creating the source still takes a separate confirmation. |
| `terrain tools` | Show the existing sculpt and paint panel. |
| `kerb` or `railway` | Open Road spline. Applying and grading are separate operations. |
| `shoreline` | Open Water Brush. No water is applied by opening the tool. |
| `import tools` | Open material, audio and import controls in the Asset Browser. |
| `inspect selected asset` | Open Details for the current browser selection. |

**Create** actions place objects at the scene root. Use the hierarchy row menu
to create a child. Undo reverses the scene transaction. Generated project
assets, such as a player script, can remain on disk. **Open** actions reveal
tools without applying their edits. Unavailable rows explain prerequisites.
Plugin panels appear only after you explicitly enable a trusted plugin.
Native plugins execute with your account permissions. Check the path in the
plugin menu before enabling one. Changing projects retires running plugin
jobs and clears the old asset selection while enabled panels stay available.
Searching cannot install or enable one.

## Move around and author objects

| Task | Control |
| --- | --- |
| Pan | Middle-button drag inside the scene view. |
| Zoom | Mouse wheel inside the scene view; wheel up moves closer, down moves away. F sets the focus depth. |
| Sculpt | With Raise selected, Shift + left-drag flattens. Escape cancels the stroke. |
| Orbit | Select an object in 3D and right-drag around its pivot. F centres the selection first. |
| Look / fly | In ordinary 3D scenes right-drag with no selection, or hold Shift for free look anywhere. WASD and Q/E switch to flight until release. Shift flies faster. |
| [Planet](PLANETARY_TERRAIN.md#local-roads-and-independent-ponds) | **View planet** or wheel back. Right-drag turns the globe. Double-click ground or click a landmark to visit. **F** frames the selected planet or site. In Scene use **Terrain** for brushes and **Build...** for roads, water and foundations. |
| Frame selection | F, hierarchy **Actions → Focus selection**, or right-click **Focus**. |
| Select | Left-click geometry or a hierarchy row; Ctrl adds, Shift selects a hierarchy range. |
| Transform | W / E / R: move / rotate / scale; X changes world/local axes; Ctrl temporarily snaps. |
| Undo / redo | Ctrl+Z / Ctrl+Y or Ctrl+Shift+Z. Shared transform/text/field helpers group a gesture into one edit; some specialized controls still commit each change. |
| Duplicate / delete | Ctrl+D / Delete, or hierarchy actions. |
| Save | Ctrl+S or **File → Save scene**. Unsaved scenes use a path prompt. |

Start camera gestures in the scene view. Release, Escape or window focus loss
ends capture. Camera navigation never edits scene objects. For multiple selections, orbit uses the shared gizmo centre at the start of the drag.
Wheel zoom keeps the focus point and lens unchanged and ignores panel scrolling
and active editing/camera gestures. Viewport selection tests visible box/sphere
geometry and mesh triangles in resolved hierarchy transforms, so large floor or
parent bounds cannot steal small-child clicks. Empty objects retain a small pivot
proxy that takes priority only when no visible surface is hit. The hierarchy can
select obscured objects. Edit-mode meshes are picked in the same rest pose as the
authoring view; transparent texture holes are not tested. Mesh geometry is cached
on the first click and refreshed when its source file changes.

Use **Create** on the toolbar for ordinary geometry,
lights and other starter components.
You can also right-click empty space in the hierarchy and choose the object type
directly, creating a root object at the scene-view focus. Creation selects the
new object and supports Undo/Redo. Stop Play before creating objects.

The **Hierarchy** lists scene objects. Select one and choose **Add child**
below the list, or right-click its row for **Create child**. A child such as
a spotlight starts in the parent's local frame. Use the arrow beside the
parent to show or hide its children. Right opens a focused branch and then
selects its first child. Left closes it or goes to its parent. Searching
by object name keeps the matching object's children available. Folding a
search result leaves the regular tree alone.

Select a child to edit its own components. Click the parent name under the
child's name in the Inspector to return to it. The starter player's visible
capsule and movement script live on that player. Its script positions the
game view. A **Render camera** child is an additional view. Model bones,
script fields and components don't become extra scene objects.

Drag an object or selection onto another object to change parent. Drop on
the scene title above the tree to return to the root. Both use the same
world-preserving operation as **Set parent**. Undo reverses the change.

Use **Set parent** from a row's context menu to search for a target.
Judas rejects cycles. **Actions** below the tree includes duplication,
grouping and deletion. **Add component** in the Inspector adds behaviour to
the selected object. Hover over a chosen asset for its full path and ID.

### Add gameplay to an object

Select one object. Its actual editable name is the bold primary line, with a
type icon and a smaller type subtitle. Compact **X/Y/Z** Position, Rotation and
Scale rows remain pinned above the component scroll area. Drag a numeric value
or Ctrl+click it to type. Attached components appear in separate bordered cards;
**Add component…** stays anchored at the bottom of the inspector. **Add gameplay
script** holds the script creation/attachment actions; it starts open for an
object without scripts. Scripts start expanded; other component sections are
collapsed until expanded, and newly added components open automatically.
**Object settings** holds parent, tags, render layer and visibility. Clipboard,
prefab and runtime diagnostics stay in
separate collapsed sections. Right-click a component heading to remove it.
The heading's **…** button opens that same component-action menu. Enable controls
are shown only where the underlying component supports them; there is no generic
object-enable toggle. Authored fields and Add component remain read-only in Play.
The Add component selector supports a name search and alphabetical results.

1. Expand **Add gameplay script** if needed. Click **Create script & attach**, type a file name and choose **Create & edit**.
   This writes `Assets/Scripts/<name>.js`, registers its normal metadata, attaches
   it and opens the built-in source editor. Existing files are never overwritten.
2. Write gameplay in the source window and press **Save source**. Close that
   window when you want the player to capture the mouse.
3. Save the scene to retain the attachment, then press **Play**. During Play,
   use **Reload scripts** deliberately after saving source edits.
4. For a registered script already in the project, use **Attach existing script**.
   Each attached script has **Edit script** and its exposed inspector properties.

Undoing an attachment leaves its source asset on disk. Undo is not file deletion.
The empty behaviour-slot workflow remains under **Scripts → Add another script → Add empty slot** for
specialized authoring, but is not needed for ordinary scripting.

### Make a controllable player

Use hierarchy right-click or **Create → First-person player (JS + motor)** or
**Third-person player (JS + motor)**. These author the same player with a different
starting-view property: CharacterMotor, a capsule visual and editable project JS
in `Assets/Scripts/Player*.js`. There is no native FPS controller.

Save the scene and press Play: **WASD** moves, mouse looks, **Space** jumps,
**V** switches first/third person and **Escape** releases/captures the mouse.
Escape in this minimal template releases control; add the optional pause example
below for a real paused world and Settings menu.
The third-person camera sphere-casts against physical geometry to avoid walls.
Movement/camera policy and speed/jump properties belong to the project script.
The initial third-person visual is a capsule, not an animated character model.

The template requires the named logical inputs in Project Settings → Input and
explicitly rejects legacy gameplay. It disables only the exact unedited rotating
box starter script that otherwise owns the camera. Other camera scripts are
preserved; choose one main-camera owner yourself. Gravity and ground collision
remain scene-authored; the template does not invent a ground or gravity field.

### Capsules and cylinders

**Create → Capsule / Cylinder** adds a reusable visual mesh and a native collider.
Both start static, one metre wide and two metres tall. Choose **Body → Motion → Dynamic**
to drop one. In **Body**, set the radius and straight half-height in metres along
local Y. A cylinder has flat ends. A capsule adds a hemisphere at each end.
The Inspector shows total height. Editing these fields changes collision only.

The OBJ in `Assets/Generated/Primitives` can be reused across bodies of different
sizes. Existing cooked bodies keep their assigned collision. For a faceted shape,
cook the mesh in Assets, choose a convex hull in **Collider** and assign **Cooked geometry**.
CharacterMotor keeps its own movement capsule.

New/Open/project changes and closing the editor prompt before discarding a dirty
scene. Choose **Save and continue**, **Discard** or **Cancel**. A failed save
keeps the action pending. This protects scene edits; project settings and external
script files use their own explicit save workflows. Export reads saved files.

**Before closing** lists pending edits, even if you closed their panels.
Choose **Review** beside a draft to reopen its controls. For a road or water
body, apply it and then save the scene. If you removed the original road,
**Keep points as new draft** lets you reuse its shape without recreating it
until you choose Create. **Cancel** or Escape keeps your work. **Discard drafts
and close** abandons the listed drafts. If your scene or project also has
changes, **Discard drafts and continue** opens the normal save prompt.
Cancelling that prompt keeps the drafts too. A terrain update already writing
to disk must finish before you can quit.

The **Unsaved asset draft** prompt protects UI and shared material edits
when you try to change scenes or projects, Play, run or export.
Choose **Review draft** to open its editor, **Cancel** to stay put, or
**Discard draft** to throw away just that draft, even for a missing asset.
Save the asset in its own editor and retry the original action. Resolve
multiple drafts one at a time.

## Assets and scripts

Double-click a script in **Assets** to open it directly in the built-in source
editor. Its right-click menu also offers **Edit script**, **Inspect asset** and
**Open file externally**. Other asset types keep their double-click inspection
behaviour. Missing/read-only script sources cannot open a writable editor.
During Play, source saving remains separate from deliberate script reloading;
opening a file does not change the running code. Existing unsaved source edits
remain protected when switching files.

Use **File → Import assets…** or the same button in the asset browser's **Assets** tab.
Choose a source and review the destination inside Assets. Use **Import file** for an
image, script or other ready-to-use file. For FBX, glTF, GLB or OBJ, **Cook & import model**
opens the progress and preview in **Import & tools**. Use **Place accepted model** to
place the result at the scene-view focus. The original source is preserved. Use
**Filters…** for type/missing filters; the search matches names,
paths, IDs and sources without case sensitivity. A selected script exposes
**Edit script** and **Attach to selected object** directly; attachment requires
one selected object in Edit mode. These also appear on its right-click menu.

The asset browser has three tabs:

- **Assets**: search by name, ID or source; filter type/missing state; rescan.
- **Selected asset**: inspect/edit the selected resource, expand **Organize asset** to
  rename/move/remove it, copy its
  path, or request **Open file** in your configured application.
- **Import & tools**: track existing files and use the current import/bake tools.

Select an object and use **Create script & attach**, or **Attach existing
script**. The first action creates and tracks a JavaScript file in
`Assets/Scripts`; its **Create & edit** button opens the source editor. Attached
scripts have an **Edit script** button. You can also import existing `.js` files
through the asset browser and attach them through Scripts. Edit game rules
externally or use **Window → Scripting → JudasJS developer tools → Edit source**.
The built-in source editor saves explicitly and refuses to overwrite a file
changed externally. **Check project scripts** checks registered modules in Edit
mode. During Play, **Check sources** compiles/links and **Reload scripts** applies
a deliberate safe-boundary session replacement. **Keep JSON state** retains only
supported instance state; constructors and `start` run again. Stop/Play provides
a fresh authored world. Disk changes never hot-reload automatically.
Use Stop/Play before cold saves or online sessions after a reload, as described
in [debugging, stepping and reload boundaries](SCRIPT_DEBUGGING.md).
Local file/document opening uses the
OS default handler, which must be configured to open Markdown/scripts usefully.
Use **Help → JudasJS reference** or **Making your first project** for the offline
reference and [hand-authoring guide](judasjs/getting-started.md).

## Animation retargeting

Open **Window → Animation → Animation retargeting**, or the retargeting button in **Asset
Browser → Import & tools**. This is an authoring workspace: it creates no game
world, runs no scripts and does not mutate the open scene or Play state.

1. Choose a project-relative animation source and a target `Imports/*.judasimport`
   recipe. Set the source's unit/basis conversion only when source metadata needs
   explicit conversion, then **Load source + target on worker**.
2. Create/load an `Imports/*.judasretarget` profile. Add explicit source/target
   mappings with **full hierarchy keys**. Short ambiguous bone names do not bind.
   Unmapped target helpers retain their reference/rest local transform.
3. Set model-frame alignment, positive translation scale, selected translation
   channels and any static local reference corrections. These controls calibrate
   correspondence; they do not rewrite the mesh's bind pose or skin weights.
4. Choose the source take, ordinary output name, trim, sample rate and explicit
   root policy. **Validate profile**, then **Refresh comparison (CPU only)**.
   Source and target share preview time and scale; play/pause, scrub, skeleton
   axes and reference-pose inspection are independent of the game's camera.
5. **Save profile** and **Save recipe operation** separately. **Bake / reimport
   target model** uses the normal bounded import job and guarded publication.
   Existing target geometry, materials and native clips remain ordinary content.
   Output-name collisions fail unless an existing *retarget operation* is
   explicitly selected for replacement; a native clip is not silently replaced.

**Undo draft / Redo draft / Cancel draft edits** affect the local mapping and
operation draft, not scene Undo or filesystem writes. Changed drafts mark the
comparison stale. Closing the panel or changing project cancels unpublished
work; failed or stale publication retains the last-good cooked target. Entering
Play suspends the preview and defers publication until Edit; it does not cancel
the authoring jobs. Source decoding and comparison baking run on the existing
worker pool; GPU upload and drawing stay in Renderer on the editor thread.

The game uses the resulting **ordinary named target clip** with the existing
animation API. It needs no runtime profile, source rig or retargeting service.
See [retargeting's transfer convention, bounds and limitations](ANIMATION_RETARGETING.md) and
[model import](MODEL_IMPORT.md) for the matching CLI and recipe format.

For ordinary clip preview, scrubbing and event-track authoring, use
**Window → Animation → Animation timeline**; see the [animation workflow](ANIMATION_WORKFLOW.md).
Retargeting and the runtime animation timeline are separate tools.

## Terrain authoring and live edits

## Lighting, visibility and materials

In the ordinary object inspector, **Entity render visible** is a local render
gate. Under Render, **Render component visible** and imported **Part visible**
remain independent. Hiding geometry leaves hierarchy/inspector access available
and preserves physics/scripts/audio/animation. Children keep their own gates.

### Finding assets and making a material variation

Open a reference field and search by name, folder, source or ID. The field
restricts the type. Check the path and hover for the ID before choosing
same-named files. Missing entries stay visible but cannot be assigned. Drag
a compatible asset from the Browser, or use the star beside a picker row.
**Filters → Collection** shares favourites and the last 24 choices with the
picker for this project session. **View** switches between thumbnails and list.

1. On an imported mesh, choose the source key for every matching part,
   a numeric slot for a position, or an exact part to affect only that part.
   Later layers take precedence. Check the inherited asset and instance overrides.
2. **Edit shared material** opens the registered source. To isolate a variation,
   choose **Make unique → Copy and assign** on a binding with a saved shared
   material. Embedded defaults need a registered material first. Undo restores
   the binding. The new project file remains available for reuse.
3. Edit the copy in Asset Details. Check the base colour swatch and height
   texture preview, then confirm **Save shared material** to see relief in Scene.
   Save the scene separately to keep the assignment. Shared saves affect all
   users of that ID and are outside scene Undo.
4. Switching assets retains unsaved drafts in this project session. Return
   to the same ID to continue or discard and reload. Save before closing.
   A changed source blocks stale saves. Record your draft values before
   reloading an externally edited file.

### Wet surfaces

Select a shared PBR material in Asset Details and expand **Wet surface**.
**Wetness** ranges from 0 (dry) to 1 (soaked). **Darken colour** and
**Reduce roughness** are fractions removed at full strength. Try 0.65 and
0.20 on porous clay, 0.35 and 0.60 on stone or 0.05 and 0.80 on sealed glaze.
The swatch shows the resulting linear colour factor before texture and lighting.
A smooth surface needs a light or environment to show highlights.

**Undo draft** and **Redo draft** affect this material only (32 changes per
draft, one per continuous drag). Reload clears its history. After saving,
Undo edits the draft again. Confirm another shared save to change the file.
Use **Make unique** first for one object. Check for explicit colour or roughness
overrides, which take precedence over the shared factors.

The optional `wetness amount darkening smoothing` line in a `.judasmat` is
omitted for defaults. Older readers reject this new line. Legacy and unlit
shading ignore it. No friction, contact names, rain simulation, reflections
pass or shader variant is added. See [runtime switching](judasjs/materials.md).

**Respond to rain** is optional. On a rendered object with a dry PBR material,
choose **Scripts → Create script & attach → Rain wetness (PBR slot 0)**.
Name the script, create it, then reuse that script on other objects. Set
**Exposure** to 0 under a roof or 1 outdoors. Set **Wet seconds** and
**Dry seconds** for a full change. For moving roofs, enable **Automatic cover**
on the new template. Set **Drain seconds** above zero for faster initial drying.
Try two exposed copies side by side in steady rain. Slide a solid roof over one
origin and watch that copy dry, then move it away to see the sheen return.
Stop the rain to compare drying with Drain seconds set to 1 versus 0.
Save the scene and use a Weather region
with rain in Play. See [weather response and saves](judasjs/weather.md#rain-on-materials).

**Appearance → Material on this object** overrides material parameters and maps
for this instance. **Positional material slots** and each imported **Part material** select shared material
assets and more specific overrides. Factor controls include **Base colour / opacity (linear)**, **Alpha mode**
(Opaque/Cutout/Alpha blend), **Cutout threshold**, PBR/emission/normal/occlusion/UV
settings and the five texture roles. Texture selectors offer inheritance, explicit
removal or a registered asset. **Clear parameter and texture overrides** restores
the inherited factors/maps. Shared material-source saves remain deliberate disk
operations. Instance changes use normal scene Undo/Redo.

Scene settings expose authored sun enable/intensity/direction/colour, ambient and
the existing environment/background/exposure controls. Direction points toward
the source in world coordinates. Exposure is independent of lighting. There is
no native day/night clock; project scripts choose transitions.

## Play, stop and ship

**F5 / Play** runs the authored scene in **Game**. Click Game to give it
input. Press **Shift+F1** to use the editor while the game is running.
Project scripts control the camera, gameplay and pause behaviour.
**Stop / F5** discards runtime state and returns to the authored scene.

Choose **Play → Show FPS and frame time** to see the
[frame counter](PROFILER.md#in-game-frame-rate) in Game and on the next
**Run project**. This setting lasts for the editor session.

Select the startup scene and input bindings in **File → Project settings**.
Open **File → Build & Export…**. **Run project** launches the separate runtime.
To create a movable package, choose a destination outside your project and click
**Export desktop game**. [Export reference](EXPORTS.md) · [Windows](WINDOWS.md)

The same window links to export settings for scene and asset inclusion. It shows
**Build for browser…** only with the [experimental browser opt-in](BROWSER_SUPPORT.md).
Save scenes, settings and source before exporting. JavaScript completion comes
from [judas.d.ts](judas.d.ts), with setup in [practices](judasjs/practices.md).

## Local mods and game kits

Open **Window → Project → Local mods**. Export only a game's explicitly published
kit. Create a separate kit-bound project and open it normally. Published Kit/base
references are read-only; fork terrain into Imports before sculpting. The ordinary
Terrain sculpt / paint panel, Save/Cook and navigation Bake remain the workflow.
The manifest draft has validation, Undo/Redo, cancel/reopen and guarded Save;
Package is a separate publication. The same panel inspects/installs local packages,
requires explicit exact-payload script trust, selects versions and launches an
installed game with or without mods. Selection changes apply next session/launch.
See [full contracts, limits and CLI commands](MODDING.md).

## Published release updates

Use **Help → Check this channel for updates** for a manual check. **Editor
preferences → Updates** controls automatic checking at startup and the selected
channel. Alpha follows Alpha by default; Experimental is an explicit opt-in.
The notice shows the installed and available versions and the expected SHA-256.
Long release notes scroll independently so **Download** and **Dismiss** stay
visible. Download opens the browser. Verify the downloaded bytes with the
packaged release tool before extraction. See [versioning and integrity](VERSIONING.md#updates).

## Project documents and first-project workflow

### Personal appearance and saved layouts

Open **Edit → Editor preferences** (also available in **Window**).

- **Appearance:** choose Dark or Light, primary and secondary accent, background,
  text colour and UI scale. The default dark palette uses teal for primary
  interactions and magenta for secondary tool accents. Changes preview on the
  next frame. Switching themes restores its base colours while retaining scale.
- **Layouts:** choose a built-in workspace, dock/tab/float panels, choose visible
  tools, enter a name and **Save as new layout**. Use **Apply selected**,
  **Update selected** or **Delete selected** deliberately. Saving a new name does
  not silently overwrite an existing one; deletion asks for confirmation.
- **Reset panel layout** restores the Scene workspace. Saved named layouts remain
  available. Off-screen floating tools are recovered into available monitor space;
  recovery changes editor placement, not project or scene data.

Preference format **3** records workspace identity, docking/window settings and
independent panel visibility. Version 1/2 preferences still load: appearance and
named layouts remain, while layouts without a dock graph obtain a fresh V2
arrangement. A reset may change old rail placement; it never converts or rewrites
project content. Scene state, selection and editor camera are not layout data.

Named save/update/delete/apply actions request preference saving automatically.
For manual colour, scale and panel changes, use **Save preferences** or close
normally. Files live in SDL's per-user `Judas/Editor` directory as `workspace.json`
and `windows.ini`, not in game projects. Existing workspace JSON is retained as
`.bak` during replacement; failures preserve the current file and report an error.
Invalid preferences fall back to defaults rather than preventing startup.

Linux image review covers Dark at scales 0.85/1.0/1.5 and Light at 1.0/1.25.
These agent-reviewed captures do not constitute operator acceptance. These checks do not substitute for combined usability
acceptance or qualify every monitor/DPI configuration.

The main **Create** menu and hierarchy creation menus have a search field.
Search names or descriptions, for example `player`, `light` or `swimming`; hover
an item for its purpose and defaults. Each opening starts with the full list.
Select one object and press **F2**, or use **Edit → Rename**, to rename it in the
hierarchy. Enter confirms; Escape cancels. Text fields retain keyboard ownership.

### Optional pause menu and rebindable controls

In Edit mode, use **Create → Pause menu + controls (JS + UI)**, or the same
hierarchy right-click item. This adds an ordinary, editable UI asset and
`PauseMenu.js`; it does not change existing scenes automatically. Save the scene
and press Play. **Escape** opens Pause; **Settings** lists the current project's
logical controls and their physical bindings.

Select a binding, choose **Change selected binding**, find a keyboard, mouse or
gamepad control, then choose **Apply selected control**. This example uses a
searchable control list rather than a “press any key” capture dialog. **Restore
project defaults** restores the map from Project Settings. UI navigation bindings
are protected in the example to avoid making the menu inaccessible; edit the
project script to change that policy. Keyboard navigation uses arrows and Enter.

The generated first/third-person player cooperates with this menu. The menu's
modal state pauses normal fixed-step gameplay while UI callbacks continue.
Custom player/camera scripts should likewise respect the modal state rather than
recapturing the mouse while a menu is open. Restart reloads the current scene;
Quit exits the standalone game and ends Play when running inside the editor.

Bindings are runtime preferences, not edits to the project file. This example
keeps them in ordinary script save state when the game saves; it does not create
an automatic preferences file on every exit. A production game should choose its
own save/preferences policy. The example targets the main project input map;
local-player-specific maps remain owned by their respective players. See
[runtime rebinding](judasjs/input.md) and the editable
[pause script](judasjs/examples/pause-menu.js).

New project offers **Visible script starter** (an ordinary tracked `Assets/game.js`
and render-only owner/camera) or **Empty scene**. Use Browse to choose a folder.
Scene/project Open and Save As, asset source import and export destinations also
have a bounded integrated file picker. It caches listings until navigation or
Refresh; choosing a path does not create/overwrite content.
Single-click selects an entry without closing the picker. Double-click a folder
or select it and press **Open folder** to browse inside it. **Parent** goes up;
enter a location and press Enter or **Go** to jump there. **Choose folder/file**
confirms the selection; **Cancel** leaves the original path unchanged.

## Finding specialized tools

Ordinary scene editing keeps specialist windows closed unless your saved layout
opens them. **Window → World**, **Animation**, **Project** and **Debug** group the
existing terrain, world, animation, mod and profiler tools. Find **JudasJS developer
tools** under **Window → Scripting**. Use **Editor preferences → Layouts** to save
layouts for different tasks, including panel visibility, dock splits/tabs and
floating-window placement. Themes,
custom colours and UI scale apply to the common editing controls.


## Inspect runtime ownership, readiness and saves

During Play use **Window → Debug → Runtime Inspector**, or a
selected object's **Ownership & readiness → Open Runtime Inspector**. The optional
floating tool includes streamed entities, actual region demand/retention reasons,
script lifecycle phases, physical publication and existing save identity diagnostics.
It is read-only and its visibility participates in saved layouts. Start/restore
completion does not imply all project-specific resources are ready. Follow the
[editable workflow lessons](DEVELOPER_WORKFLOWS.md) before treating those observations
as gameplay contracts. Save loading/migration stays under project control.

## Terrain preview ownership

`TerrainV2PreviewRenderer` owns editor GPU presentation. It reuses `HeightLod`,
stitched height grids and `RenderPages`, rather than adding a second terrain LOD
algorithm. Ordinary heightfields use the runtime's two-pixel geometric error
criterion. Volumetric/cave chunks and planetary chart meshes retain their real
geometry. Brush interests pin affected heightfield chunks to full resolution.

Picking and the shared authored mesh retain full-resolution geometry. Physics,
runtime collision, saves and source brush operations are unchanged. Rendering
reads an immutable worker-published source snapshot; it cannot combine new
heights with an old hierarchy during asynchronous preparation. Excavation
shares the unchanged height hierarchy; sculpting replaces it. Changed chunk
bounds invalidate relevant GPU pages, including normal/stitching halos.

The GPU page cache is bounded to 32 MiB, separately from the shared material
textures and CPU authoring products. Editor pages borrow the current full-detail
material weights, so painting does not leave stale colours or rebuild heights.
Shutdown and project changes explicitly release owned pages.

## Extending editor panels

The shell reuses the existing document, engine host and runtime. It does not add
a scene model, physics world or scripting engine per panel or platform window.

| Owner | Responsibility |
|---|---|
| [EditorApplication](../src/editor/EditorApplication.cpp) | Startup/shutdown and frame coordination over explicit service owners. |
| [EditorShell](../src/editor/EditorShell.cpp), [EditorWorkspace](../src/editor/EditorWorkspace.cpp) | Menus/toolbars/status, dock host, preset arrangement and platform-window presentation. |
| [EditorPanelRegistry](../src/editor/EditorPanelRegistry.cpp), [EditorContext](../src/editor/EditorContext.h) | Setup-time panel descriptors, stable ordering, phase/visibility dispatch and frame-scoped borrowed services. |
| [EditorDocument](../src/editor/EditorDocument.h) | Authored scene, selection, mutations and undo history. |
| [EditorProjectWorkflow](../src/editor/EditorProjectWorkflow.cpp), [EditorRequestWorkflow](../src/editor/EditorRequestWorkflow.cpp), [EditorExportWorkflow](../src/editor/EditorExportWorkflow.cpp) | Project/document commands, file/confirmation state, request application and export. |
| [EditorPlaySession](../src/editor/EditorPlaySession.cpp) | Start/Stop and exactly one RuntimeWorld/InteractivePlay session. |
| [EditorSceneViewport](../src/editor/EditorSceneViewport.cpp), [EditorViewportPresenter](../src/editor/EditorViewportPresenter.cpp) | Camera, picking, gizmos and scene preview; Scene/Game images, render targets and native-window/input coordinate mapping. |
| [HierarchyPanel](../src/editor/HierarchyPanel.cpp), [InspectorPanel](../src/editor/InspectorPanel.cpp) | Actual hierarchy and inspector bodies, with document actions through existing services. |
| [AssetBrowserPanel](../src/editor/AssetBrowserPanel.cpp), [AssetListPanel](../src/editor/AssetListPanel.cpp), [AssetDetailsPanel](../src/editor/AssetDetailsPanel.cpp), [AssetImportTools](../src/editor/AssetImportTools.cpp) | Browser tabs, folder/list/grid interaction, selected-asset tools and import authoring. |
| [AssetBrowserModel](../src/editor/AssetBrowserModel.cpp), [AssetPublicationWorkflow](../src/editor/AssetPublicationWorkflow.cpp), [EditorAssetPreview](../src/editor/EditorAssetPreview.cpp) | Deterministic folder/filter projection, safe completion publication and render-only resource previews. |
| [EditorConsolePanel](../src/editor/EditorConsolePanel.cpp), scene settings, profiler, streaming and UI-asset modules | Their own panel bodies and local drafts; no private application dependency. |
| [EditorToolPanels](../src/editor/EditorToolPanels.cpp), existing specialized editors | Registration/adaptation of scripting, terrain, AI, animation, sprite/tilemap and mod tools. |
| [EditorPreferences](../src/editor/EditorPreferences.cpp) | Personal appearance, visibility and versioned named layouts. |

`EditorContext` is a borrow for the current draw, not a retained global model.
Panel drafts belong to their panel-owned state; shared selection, project
services and persistent visibility remain explicit. Specialized tools keep their
existing implementation when it is already cohesive. This is an incremental
decomposition, not a claim that every component editor is now independent.

Completed cook/import results are pumped by the authoring workflow independently
of Asset Browser visibility. Publication remains Edit-only and rejects a result
belonging to a previous project. Hiding a panel must not stall or prematurely
publish asynchronous work.

An existing panel's implementation belongs in its own source, not the application
frame. A new panel supplies a registration function owning its descriptor and
draw callback, then the appropriate setup catalogue calls that function.
[Core panels](../src/editor/EditorCorePanels.cpp) and
[specialized tools](../src/editor/EditorToolPanels.cpp) are separate catalogues.

A descriptor declares a stable ID, visible title, Window-menu category, allowed
phases and an optional visibility member. The registry rejects duplicate IDs,
invalid descriptors, registration during drawing and recursive dispatch. The
draw callback borrows `EditorContext`; it must not retain it or create a runtime.
Use `BeginEditorPanel` for dock-aware windows, and pair every ImGui Begin with
End even when its content is collapsed.

The Console is the focused extension proof: its registration lives in its own
module and is called from the core catalogue. Qualification must demonstrate
that enabling it changes only the panel/catalogue wiring while the application
frame remains byte-identical, and that the registered callback actually draws.
Source locations alone are not that proof.

Build registration and persistent preference visibility are still explicit.
Adding a panel is not a dynamic plug-in loader or automatic schema generator;
if it needs saved visibility, add the named preference member/mapping and tests.
Do not add a panel-specific branch to the main frame or an unrelated panel.

## Curved primitive detail

Select a sphere or an editor-generated cylinder or capsule. In **Textures,
shadows and distance**, leave **LOD tolerance multiplier** at **1** for
automatic detail. Set it to **0** to keep the original silhouette at every
distance, including in shadows. Higher values allow more shape error on screen.

The renderer keeps the close mesh and selects coarser rings when the projected
difference is small. A margin between camera thresholds prevents rapid switching.
Shadows use the light's projection independently. The automatic ring conversion
requires the original untextured generator layout. Edited meshes that no longer
match retain their own geometry and LOD policy. Multipart compound capsules keep
their rims at full detail. None of these settings change
[collision shapes or cooked assets](COLLISION_AUTHORING.md).
