# Railway Shared Turnout

Open `Railway_Shared_Turnout.judasproj` and press Play. It shares the
authored Railway switch, exported movements, and HUD assets with the
[single-trolley Workshop](README.md). Its scene and save slot are separate.

| Key | Action |
| --- | --- |
| 1 | Request Amber's through trip or return |
| 2 | Request Blue's diverging trip or return |
| 3 / 4 | Cancel Amber's or Blue's waiting request |
| K / L | Save or load the yard |

Amber starts at the stem and Blue starts at the diverging berth. Request
both to see Amber cross to the through berth before Blue backs to the
stem. Press both again to return them to their starting berths.

The dispatcher grants the oldest eligible request. Amber's input is
processed first when requests arrive on the same fixed step. A request
stays queued while another trolley occupies its destination. The route
holder releases the turnout after physics publishes its destination pose.
A waiting request can be cancelled at any time. A trolley in transit
keeps its reservation until it parks.

Both trolleys follow the existing directed paths at 6 m/s using kinematic
poses. The berth assignments, queue order, reservation and distance are
saved through the existing game save system. This yard has two trolleys,
three berths and one shared turnout.

## Verification

With the same desktop build and dependencies as the single-trolley
Workshop, use a fresh output directory for each command. Add
`--graph path/to/network.json` to match the saved paths against the
network exported from the road editor.

```sh
python3 tools/workspace_storage.py run -- python3 -B tests/test_shared_turnout.py build/native .cache/shared-turnout-check
python3 tools/workspace_storage.py run -- python3 -B tests/test_railway_turnout.py build/native .cache/single-turnout-control
```

Both fixtures check Editor Play and Stop, then move the native export
before starting it. The shared turnout fixture uses simulated physical
keys for requests and cancellations,
saves with both trolleys parked and with one waiting, and checks cold
continuation, clearance, motion along the authored tracks and both
trolleys in the rendered captures. The other command runs the unchanged
single-trolley control.
