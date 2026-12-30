# Try a runtime screen with two input methods

Open `ui_showcase.judasproj` in the editor. Navigate the same controls by pointer and keyboard. Check focus after closing a panel and resizing the window.

Open `ui_showcase.judasproj` in the Judas editor. Press Play; use the left section
buttons. All content is ordinary `.judasui`, scripts and a registered font.

- **Welcome:** menu and navigation.
- **Settings:** readable scale, focus contrast and a project audio preference.
- **Inventory:** 3000 keyed rows, search, disabled rows, selection and dynamic additions.
- **Dialogue:** scrollable conversation, choices and text reply.
- **Text entry:** Unicode/IME fields, selection/clipboard and a read-only example.
- **Local players:** two independent desks, device partition and touch regions.

Mouse/touch click; wheel or drag scrolling; arrows navigate; Enter/gamepad South
activates; Tab/gamepad right shoulder moves between controls. Text fields use
native editing shortcuts. F6/F7 or SAVE/LOAD use ordinary save/load. F1 leaves the
local desks. Player one uses arrows/Enter/mouse; player two uses W/S/Space or a
connected gamepad. On Android each viewport owns its own touch region. There is
one native text keyboard/session at a time, owned by the last focused field.
