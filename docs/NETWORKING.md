# Networking, sessions and replication
<!-- judas-feature: 2.6.0-alpha.1 | Opt-in | Check local host status and checkpoint on clean shutdown | #local-dedicated-status-on-linux -->
<!-- judas-feature: 2.4.0-alpha.1 | Opt-in | Replicate runtime actors and restore a dedicated checkpoint -->

Networking is optional and server-authoritative. Project JudasJS
supplies game rules; a session supplies bounded transport, peer identities, input
delivery and selected entity replication. It shares the existing authoritative
world rather than creating a second network physics engine.

## Initial support boundary

- One host and a small number of independently running clients, either a normal
  listen-server application or a headless dedicated host.
- The server owns physical simulation. Remote input is validated data, not a
  command to mutate arbitrary engine state. Project scripts decide how accepted
  controls affect ordinary entities and CharacterMotors.
- Explicit registration of authored roots and [runtime single-object prefabs](judasjs/network.md#authority-and-replication).
  Every publication lists all relevant IDs. New entries include prefab asset ID,
  scale, host identity, pose and public state. Clients resolve local assets and allocate
  local handles. Missing runtime entries retire their physics and presentation
  together. A later snapshot can recreate a still-live entry without a spawn log.
  Ordinary living runtime rigs receive the clip name, authoritative time, speed,
  loop, playback and pause flags. Clients sample the matching asset locally
  between updates. A newly loading skeleton can wait while other entries update.
  Layered animation, blends, IK and explicit pose overrides use resolved poses.
- Client presentation interpolates received motion. It does not claim predicted
  local physics, rollback, deterministic lockstep or lag-compensated shooting.
- A connection peer, a session peer, a `LocalPlayer` and a controlled entity are
  distinct identities. Disconnecting a device is not disconnecting a network peer.
- Save/scene replacement remains an offline boundary. Live sockets, transient
  ownership and remote input are not durable save data. Reconnect and re-establish
  a session after changing the authoritative world. Script reload is refused while
  connected; after a deliberate reload, Stop/Play before opening a new session.

These are declared limits, not automatic compatibility promises for every Judas
subsystem. Games must choose authoritative behaviour deliberately.

## Host-driven passive ragdolls

Register the existing animated root with `network.replicate` while alive.
Use an enabled animation and passive ragdoll mapping with play-on-start off.
Keep a separate movement collider if needed. A root with a body, motor or
physical-animation controller is outside this mapping. Living playback and
clothing selection still belong to the game.

When the game decides to stop movement, disable its controller, then call
`avatar.ragdoll.enter()` on the host once the animation is ready. The same
record continues carrying root motion. Resolved joints update as bandwidth permits. Clients report `ragdoll.active` and present that sample directly,
without constructing physics bodies. The host alone has joint body handles.
Leaving the ragdoll, losing relevance or closing clears the pose override.
No death event replay is required on join.

Keep ownership of gear in authoritative game state. Validate the requesting
peer, reach, current holder, item generation and destination before transferring
an item. Publish the changed inventory with the existing records.

Resolved poses cost 80 wire bytes per skeleton node plus framing. Each peer
gets up to 48 KiB per second for these samples with a 48 KiB burst. Samples
rotate across relevant actors. Clients hold the previous pose between samples
and may initially wait for the first one. An individual sample above 48 KiB
cannot be sent. Root and game data take priority and still need to fit the
64 KiB packet limit independently. A 120 KiB/s combined allowance for pose
selection reserves space for control traffic. Sustained gameplay data alone
above the transport budget will still reduce cadence.

## Transport and bounded work

`NetworkTransport` uses nonblocking IPv4 TCP sockets, four-byte unsigned network
endian frame lengths, and a bounded payload length. Numeric IPv4 addresses avoid
blocking DNS. Windows uses lazy Winsock initialization; Linux and Android use
native POSIX sockets. No external networking library or service is required.

TCP supplies ordered reliable delivery. Packet loss can therefore delay later
state behind retransmissions; this initial transport is suitable for modest
cooperative/party games, not a claim of competitive shooter latency. Protocol 2 requires matching builds on both ends. Rebuild server
and clients together. Within one connection, unchanged entity fields are
omitted against the last queued snapshot. TCP preserves their order. The
server skips new publications while more than 64 bytes remain queued for a
peer. It never replaces a queued delta. Reconnection clears the baseline,
and interest re-entry sends the complete entry again.

Clients display root motion 100 ms behind receipt time and retain up to 16
distinct receipt times per replica. When a burst arrives at one client time,
the client decodes each ordered delta and keeps the final pose for that time.
During silence it holds the latest endpoint once playback catches up. A gap
over 250 ms starts a fresh history, so sparse updates below 4 Hz normally
step directly to the new pose. Leaving interest clears presentation history
immediately. Returning roots start at the new baseline. These rules affect
presentation only and cannot recover a missing TCP delta.

Default transport limits are eight connections, 65,536 payload bytes per frame,
262,144 queued wire bytes and 131,072 bytes/second per peer in each direction.
The session defaults to four remote identities and can opt in to at most twenty-four.
Its configured capacity replaces the transport connection default; the eight
ordinary local-player slots remain separate. Measure a project's actual host
work and network traffic before choosing a higher capacity. Each peer also has at most 1,024
queued frames. A poll accepts at most 16 sockets, sends at most 32 socket calls per peer,
receives at most 32 complete messages per peer, and processes at most 65,536 bytes
per peer in either direction. The shared event batch is bounded to 256 records and
1 MiB of message bodies. Round-robin service prevents a low-ID sender permanently
starving later peers. Inbound saturation applies TCP backpressure instead of
growing an unbounded application queue.

Connection and receive-idle deadlines are explicit. Server connection IDs are
monotonic and are not recycled during a transport object's lifetime. Malformed
lengths are rejected before payload allocation; incomplete frames are discarded
when their connection closes. Diagnostics report failures rather than silently
changing gameplay quality or simulation cadence.

## Trust and security

This is **not an Internet security perimeter**. The initial transport has no TLS,
cryptographic authentication, account service, matchmaking, NAT traversal, relay or
host migration. A reconnect identity must not be treated as proof of a person's
identity. Run trusted development/LAN games, or place an authenticated secure
transport around a deployment. Validation and bounds reduce accidental/malformed
input risk; they do not make trusted JudasJS scripts or a listening game a sandbox.

The host is authoritative. A client must not be allowed to choose arbitrary peer
ownership, entity creation, scores or physical impulses merely by sending data.
Custom replicated JSON remains project-owned and should contain public game state,
not secrets. Interest management is a bandwidth mechanism, not access control.

## Desktop and Android LAN testing

Use two independent processes, not two views in one process. For a phone-to-Linux
test, use a Linux host plus the Android APK built from the **same** game content:

1. Connect the phone and Linux machine to the same Wi-Fi/LAN. Guest networks may
   isolate devices, and mobile data is not a substitute for the same LAN.
2. Start the host listening on an appropriate local interface. `127.0.0.1` accepts
   only that device; `0.0.0.0` listens on all local IPv4 interfaces.
3. Find Linux's LAN IPv4 address, for example with `hostname -I`. Enter that address
   on the phone. Do not enter the Linux loopback address on Android.
4. Allow the selected TCP port through the Linux firewall for the trusted LAN.
   The default session port is **27999/TCP**. No GitHub login or `gh` is involved.
5. Host and client must use matching project/content identities. Active mod overlays
   are unsupported for these sessions. If a handshake refuses the content, use
   matching builds; do not bypass the compatibility check.
6. Leave and reconnect deliberately, checking the visible session diagnostic.

Android requires its normal `INTERNET` application permission. LAN reachability,
router isolation and OS firewall failures should produce connection diagnostics;
they are not evidence of a successful multiplayer connection. Emulator validation
and physical-phone acceptance are separate results.

The desktop runtime accepts `--host PORT` or `--join IPv4:PORT` alongside an ordinary
project path. These populate `network.launch`; project scripts choose whether/how
to start the session. A dedicated process runs the same game scripts without a
window, renderer or audio device:

```sh
build/judas_server path/to/game.judasproj 27999 0
```

The final `0` means run until interrupted; a positive duration bounds an automated
server run. The host still needs the project and collision/script assets. This is
not a browser host or a promise to convert every graphical project into a server
without checking its script dependencies.

## Local dedicated status on Linux

Start the server with a positive whole-second interval to write one line of
JSON to standard output per interval. Each line starts with `Dedicated status `.
Omit the flag or set it to zero for the usual quiet behaviour. Status works
without a checkpoint slot. It opens no new network service.

```sh
build/judas_server path/to/game.judasproj 27999 0 --status-seconds 10 --checkpoint yard --save-on-stop &
server_pid=$!
# Only after "Judas dedicated initialized" appears, request an extra sample.
kill -USR2 "$server_pid"
```

SIGUSR2 requests coalesce (at most four extra reports per second) and leave
the periodic schedule intact. An initialized quiet host ignores SIGUSR2.
Before initialization Linux may terminate the process on this signal.
SIGUSR1 remains a separate manual save request for configured hosts.
Use a continuously drained log or terminal. A blocked stdout can stall the
host, as with other server logs. Rotate logs outside the game.

Read schema 1 as follows.

- `uptimeSeconds` and `fixedSteps` count this run. `fixedHz` is completed
  steps divided by `windowSeconds` since the last report, including on-demand
  samples. Short windows are noisy. `discardedCatchupSeconds` is accumulated
  simulation backlog discarded at the catch-up cap.
- `network` reports session status, bound port, connected remote clients
  excluding the host and disconnected records, disconnects, replicated entries,
  traffic bytes, session and transport rejections, drops and backpressure.
  `snapshotCycles` counts host snapshot passes, even without recipients.
  Use client observations to measure successful delivery. Session counters
  can restart when a game recreates its network session.
- `checkpoint` reports the destination, timer interval, save-on-stop policy,
  active state, wait reason and whether another capture is queued.
  `lastResult` is none, committed or refused. A refusal increments
  `failures` and preserves the last successful byte count and age. Look for
  the refusal reason on stderr. Age is null before the first commit this run.
  `restore` distinguishes none, primary and previous. Loading an old slot
  does not count as a new commit. Use the final shutdown receipt for exit status.

The status record omits player identities, addresses, gameplay payloads and
filesystem paths. Other log lines can include project or script details.
Run `python3 tests/test_dedicated_status.py --server BUILD/judas_server --observer BUILD/judas_network_session_tests`
on a local Linux filesystem supporting file leases for the loopback regression.

### Hold or resume admissions on Linux

For a trusted, local operator, add `--admission-control` to a launch with
positive `--status-seconds`. The project still controls the game bind address.
Use a project that explicitly hosts on `127.0.0.1` for a local rehearsal.
The server prints the two signal numbers when enabled. Only signal the
verified PID after both that line and `Judas dedicated initialized` appear.
These real-time signals can terminate a process without installed handlers.

With Bash and the PID of that enabled server, request a hold and check a fresh
status sample before scheduling maintenance.

```bash
kill -RTMIN "$server_pid"
kill -USR2 "$server_pid"
# Wait for admission.held to be true. When ready to reopen, run the next two lines.
kill -RTMIN+1 "$server_pid"
kill -USR2 "$server_pid"
```

The owner thread samples the requested state before a network pump. Each
signal sets an absolute state. Wait for confirmation before sending the
opposite request because different signals can arrive out of order. During
a hold, connected players continue to play. Valid new handshakes, including
reconnects, close before assigning a player. Existing reservations still
expire normally. The listener remains open and transport limits still apply.

Only enabled hosts add `admission` to status. `reason` is the fixed local
label `maintenance` while held and null otherwise. `refusals` counts valid
hellos refused by the hold. `roster` lists session peer IDs and `connected`
flags for up to 24 remote players, including disconnected reservations.
No names, addresses or reconnect secrets are included. A process restart
starts open with a fresh roster and counter, even after checkpoint restore.
OS signal permissions determine local control. There is no game protocol
command, additional listener or access protection for untrusted networks.

## Dedicated checkpoints on Linux

Choose full-world saves and give the project a stable save identity. Start a
dedicated host with a named checkpoint destination. Once the game is
listening, send SIGUSR1 to that process to request one checkpoint.

```sh
build/judas_server path/to/game.judasproj 27999 0 --checkpoint yard &
server_pid=$!
# After the host is listening and the gameplay event has completed
kill -USR1 "$server_pid"
# Wait for "Dedicated checkpoint committed" before stopping the host
kill -TERM "$server_pid"
wait "$server_pid"
build/judas_server path/to/game.judasproj 27999 0 --restore yard --checkpoint yard
```

With `--checkpoint SLOT`, the host automatically saves every **300 seconds**
of monotonic elapsed time and on connected peer departures, including drops
once detected by the transport. Set `--autosave-seconds N` to a whole number
of seconds. Zero disables only the timer. Without a destination there are no
automatic writes and an explicit interval is rejected. SIGUSR1 remains available.
For example, `--checkpoint yard --autosave-seconds 60` saves every minute.

**Optional final checkpoint.** Add `--save-on-stop` with `--checkpoint SLOT`
on each launch that should save at graceful shutdown. For example, run
`build/judas_server path/to/game.judasproj 27999 0 --checkpoint yard --save-on-stop`.
After initialization use SIGINT (Ctrl+C), SIGTERM or the normal duration limit.
Without this flag the host only drains existing requests. SIGKILL, power loss
and crashes cannot request a final save.

At stop, the owner stops accepting network work and advancing gameplay. The
checkpoint covers the last completed host work, excluding inputs still in
transit. A request waiting for capture can share that snapshot. If a worker
already has older data it finishes first, then a single final capture includes
queued triggers. The worker reads the published primary back and compares the
entire decoded snapshot against the captured data. A previous-generation
recovery cannot count as a successful final write.

Wait for exit code 0 and a local stdout line like
`Dedicated final checkpoint verified reason=SIGTERM slot=yard fixedSteps=720 bytes=30436`.
The step count is for this process. A normal periodic acknowledgement alone
does not confirm the final cut. A failed final checkpoint reports the reason,
slot and error on stderr and exits 2, including when no step completed. The
drain has a 65-second deadline. Allow a longer service-manager stop timeout.
If a worker stalls, the server exits 2 without waiting indefinitely for it.
After a timeout or a failure following rename, the commit is uncertain.
Preserve both generations and check restore before resuming play.

Run `python3 tests/test_dedicated_stop.py --server BUILD/judas_server --observer BUILD/judas_network_session_tests`
on a local Linux filesystem supporting file leases. It blocks an older write,
retires a replicated rig via client input and verifies the cold restart.
Add `--stall` to test the real 65-second timeout on Linux with a lease break
time of at least 40 seconds. The test never changes that system setting.

Keep durable player data keyed by game identity in the same snapshot as the
shared world. Retain it when peers leave, including through the next fixed
update. The disconnect trigger saves the whole host state, not a player file.
Overlapping requests share a capture, with one more capture queued if the
current write already started. The commit log identifies each trigger.
A crash before acknowledgement can lose the latest changes.

The destination flag alone does not load a slot. The server captures after a
completed fixed step. Repeated pending signals can coalesce. A worker writes
immutable data through the regular save storage, synchronizes the file,
renames it and synchronizes its directory before acknowledgement. Check the
operator log for refusals. A refused manual or automatic write during play leaves the game running. Wait for
the acknowledgement before relying on a new generation.

Server slots live in the game's separate `Saves/DedicatedSlots` directory.
Use the same service account, data directory, project and matching content
when restarting. Incompatible destinations are protected. A damaged current
generation can recover from a valid previous generation, logged as
`recovered=1`. A failed restore exits before accepting connections. Desktop
Play, clients and listen servers retain the offline save/load guard.

Single-object runtime spawns carry an optional `spawn-origins` world-save
participant. Restore validates each surviving root against a locally available
single-object prefab and keeps the saved mutable definition, physical state and
animation playback. Existing saves without this record still load. An older
flattened runtime object has no reliable prefab ID for republication.
Destroyed roots contribute no record. Do not spawn a second copy in restore.

Run the separate-process regression with
`python3 tests/test_dedicated_runtime_rig.py --server BUILD/judas_server --observer BUILD/judas_network_session_tests`.
It uses a disposable project and isolated save directory.

Persist gameplay identifiers and authoritative values in script `this.state`.
Keep session handles, peer IDs, reconnect tokens and input sequences out of
that state. In `restore()`, recover game data, call `network.host` and register
replication again using the restored entities. Never run fresh loot rolls or
assign a spawn transform to a returning character. Match new connections to
saved players using the game's identity policy. The engine does not authenticate
player claims. The headless server restores emitter settings without opening
audio playback devices. The default path requires a single unmodded startup scene.

Run the focused process regression from the repository root with
`python3 -Bu tools/workspace_storage.py run -- python3 tests/test_dedicated_checkpoint.py --server build/judas_server`.

## Dedicated streamed worlds on Linux loopback

For a project with an authored startup scene, a registered world manifest
and full-world saving, explicitly select the empty loadout with `base`.

```sh
build/judas_server workshop.judasproj 27999 0 --stream-regions base --checkpoint shift --save-on-stop
# Once the script is listening and region changes have settled, send SIGTERM.
# Confirm "Dedicated final checkpoint verified" before restarting.
build/judas_server workshop.judasproj 27999 0 --stream-regions base --restore shift
```

For data-only packages replace `base` with the exact resolved loadout
signature on both launches. A mismatched pin reports the resolved signature
and exits before gameplay. Check the selected package versions and hashes
before accepting that signature. The pin never enables, disables or merges
packages. The existing content handshake also covers registered scenes and
assets. Keep project files immutable while playing. Changed content needs a
separate slot. There is no dedicated migration or automatic fresh fallback.

- Bind and join explicitly at `127.0.0.1`. Only the dedicated process can
  host. The client must load matching content locally. No region files are
  sent and no residency demands are synchronized.
- In dedicated `start()` and `restore()`, open the session and replicate only
  persistent authored roots. Keep gameplay region demands on the authority.
  Publish selected results on those roots, such as the workshop delivery
  count. Client scripts can still request local presentation separately.
  Runtime replicas and ownership transfers are refused in this mode.
- Save persistent keys in script state. Reissue transient requests after
  restore. Manual pins, active membership and suspended snapshots use the
  ordinary streaming archive. Wait for region work to settle before stopping.
  A frozen partial install or unload refuses capture and reports final-save
  failure (exit 2). Check earlier committed generations before retrying.
- This is a local process test. It does not qualify LAN or public hosting,
  executable mods, whole-region replication or platform performance.

Run the disposable acceptance fixture from the repository root.

```sh
python3 tools/workspace_storage.py run -- cmake --build build --target judas_server judas_dedicated_region_tests -j4
python3 tools/workspace_storage.py run -- python3 -Bu tests/test_dedicated_regions.py --server build/judas_server --helper build/judas_dedicated_region_tests
```

## Human review checklist

1. Host the lab; join from a second desktop process or the phone on the same LAN.
2. Move independently and interact with the same physical objects; compare both views.
3. Confirm client controls cannot directly seize a host-owned object or alter scores.
4. Disconnect, observe the retained/retired player state, then reconnect.
5. Try a wrong port and incompatible content; verify useful failure messages.
6. Try delay/loss and observe interpolation and the documented TCP delay limit.
7. Close the session, save/reload or change scene, then host/join again.
8. Repeat with the relocated standalone package. save-evolution save-evolution testing remains
   part of the combined operator review.

Measured results and exact tested combinations belong to the evidence report;
the mechanisms and limits above do not imply universal cross-platform acceptance.
