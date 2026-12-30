# Share the turnout between two trolleys

Dispatch the first vehicle and request the conflicting route. Compare cancellation of a waiting request with an occupied route. Save while queued to check the same order after load.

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
