# Audio assets and emitters
<!-- judas-feature: 2.6.0-alpha.1 | Opt-in | Route obstructed sound through an opening | #sound-through-a-doorway -->

**The original listening pass was accepted on 2026-09-30. Doorway routing still needs listening validation.** Automated
checks do not establish perceptual quality, clicks, natural volume or stereo realism.

## Ownership and backend

Judas `AudioSystem` encapsulates vendored **miniaudio 0.11.23**, used under its MIT-0 (MIT No Attribution)
license (`third_party/miniaudio/LICENSE`; upstream also offers public-domain terms).
Copyright 2025 David Reid. The full upstream license and header notices are
preserved; MIT-0 does not impose an attribution requirement.
[Upstream](https://github.com/mackron/miniaudio/tree/0.11.23) and
[manual](https://miniaud.io/docs/manual/index.html). No backend objects appear in
scene, gameplay or editor APIs. Renderer owns no audio objects.

EngineHost owns the service; it opens the default output device lazily at the first
voice. Unused scenes start no audio device/thread. AudioSystem owns clip handles,
voices, listener and backend lifetime. RuntimeWorld owns its emitter bindings and
releases its voices on Stop, scene destruction or emitter destruction/disable.
Project handoff stops service voices before dropping old resources. Shutdown stops
voices, drains resources/jobs, closes audio, then destroys renderer/window services.
Worlds must be torn down before their borrowed host/resource services, as before.

Loaded PCM is immutable and shared. Each voice owns its backend cursor and retains
PCM until released, even if the resource entry is invalidated. Clip handles/voice
IDs are never reused during the service lifetime. Runtime state does not enter
scene serialization or saved deltas.

## Assets and loading

Import **WAV, MP3 or FLAC** in the ordinary asset browser. Audio has normal stable
`.judasmeta` identity (`type audio`); rename/move preserves scene references.
Emitters select an asset ID, never a filesystem path. ResourceManager coalesces
requests, reads/decode on its existing workers, and installs decoded clips during
its normal main-thread Pump. Existing cancellation/generation/demand semantics
apply. The decoder call is indivisible. Missing/corrupt assets expose errors;
correct the file and invalidate/retry through the existing resource path.

Buffered clips decode to float PCM at 48 kHz (mono/stereo). Choose streamed
loading for long clips. See [streaming and audio settings](judasjs/audio.md).
Residency counts decoded clips and
a voice can retain old PCM after explicit resource invalidation until that voice
ends. Resource entries pinned by a world cannot be evicted during Play.

## Authoring and runtime controls

Create **Audio emitter** or **Audio listener** in World → Create, or add components
through the inspector registry. All settings participate in undo/redo and save/load.

Emitter: audio asset, enabled, play-on-start, loop, spatial, volume [0,1], pitch
[0.125,8], reference distance > 0, maximum distance > reference, nonnegative
rolloff, attenuation (none/inverse/linear). These are explicit validation ranges,
not post-update clamps. Source position follows the presented runtime entity pose;
static physics-body motion is also read from its actual current transform.

Listener: enabled and optional **Follow active camera view**. Without that flag,
its entity transform supplies position and full orientation (local -Z forward,
+Y up). With the flag, it uses the active view matrix, not PlayerController or an
offscreen camera. Gravity is irrelevant to listener orientation. More than one
enabled authored listener is a configuration error. Spatial voices are suppressed
and reported if there is no active listener; non-spatial voices remain usable.

`RuntimeWorld::PlayAudio/StopAudio/PauseAudio/ResumeAudio/SetAudioEnabled` control
an authored emitter by stable entity ID. AudioSystem also exposes reusable clip,
voice and auto-retired one-shot APIs for game code. Play restarts a clip; Stop
rewinds; Pause/Resume retains playback. Authored one-shot voices remain in Finished
state until stopped/replayed or their world ends; the service's standalone
`PlayOneShot` voices auto-release after completion. Reenabled/reconstructed emitters
restart when play-on-start was requested. Voice state is not save-game state.
Runtime-created body definitions retain their existing body/render/celestial-only
contract; use the service voice API for transient game sounds.

Only the ordinary InteractivePlay frame updates audio, once per rendered frame.
It observes the same world; secondary camera-target cameras do not move the listener or tick
audio. Old scripted blocking screenshot harnesses are not audio playback evidence.
Edit mode plays no runtime sounds. Play constructs runtime state; Stop releases it
without modifying authored data. There is no editor clip-preview tool in audio.

## Sound through a doorway

Select a spatial emitter. Enable **Geometry obstruction**, then **Route around
walls through a doorway**. Set **Opening centre** to a point in empty air in
the doorway in scene coordinates. Give the wall and the door leaf solid
colliders on the chosen sound layers. Open the physical door to clear both
segments. Reuse the same point on several emitters if appropriate. Save the
scene. Clear the checkbox to remove the link.

An unobstructed source always wins. If a wall blocks it, two clear segments
through the point pan the original voice toward the opening. Distance falloff
uses their summed length with the existing attenuation settings. Blocking
either leg restores normal muffling. A short ramp smooths the transition.
The listener's existing reverb zone and source send still control the room
effect. Gameplay hearing, source velocity and Doppler stay independent.

One fixed point per emitter. It does not follow a moving frame or chain across
rooms. Reposition it when moving or reusing the scene layout. Geometry outside
resident physics, very thin doors, gaps and corner diffraction are limitations.
The route is recomputed during play. Allow a query cycle and ~125 ms to settle
before judging a change. See [query budget](judasjs/audio.md#geometry-obstruction).

## Spatial and non-spatial scope

Miniaudio performs stereo spatialization and attenuation; Judas applies optional Doppler from real source and listener motion.
Non-spatial voices bypass spatialization and ignore transform changes. Inverse and
linear attenuation clamp distance at the reference/maximum limits; maximum is not
a hard source-culling radius. A linear curve with rolloff 1 reaches zero at maximum.
Geometry obstruction and shared environmental reverb are opt-in. No HRTF or microphone input.
`None` disables distance falloff while retaining panning, using the backend inverse
model with zero rolloff; its native `none` model also bypasses spatial panning.
The caller must mix reasonable voice volumes; no universal real-time guarantee is
claimed. These properties still require operator listening on an actual device.

## Compatibility

Authored scene grammar stays version 3, adding `audio-emitter`, `audio.*`,
`audio-listener`, `listener.*`. At audio, canonical fingerprint **schema 4** included every
authored audio property. prefab superseded it with current **schema 5**. The original
strict FTFT1 compatibility rejected older schema-3 saves;
existing authored scenes remain readable. No silent migration/deletion occurs.
