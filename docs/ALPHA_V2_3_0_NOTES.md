# Judas Engine Alpha v2.3.0

<!-- judas-update-summary:start -->
Judas 2.3 adds configurable saves, optional Android GPS and faster rendering
in dense scenes. Back up your projects and saves before updating.
<!-- judas-update-summary:end -->

`2.3.0-alpha.1` follows [Alpha v2.2.0](ALPHA_V2_2_0_NOTES.md).

## Choose what survives a restart

Open **Project Settings → World and persistence → Game saves**.

- **Full world** remains the default for existing games. It restores the
  scene and participating systems. [Content compatibility](SAVE_EVOLUTION.md)
  still applies.
- **Progress only** lets your script save up to 64 KiB of JSON. For example,
  keep cash and unlocks and start a new shift in an edited scene. Keep the
  game identity stable. Version the data separately from the scene and
  migrate changed formats explicitly.
- **Off** disables slot operations. Changing modes leaves previous slots on
  disk. Progress and world slots are separate. Back up saves before upgrading.
  See [save modes](PERSISTENCE.md) and the [script API](judasjs/saves.md).

Use **Scripting → Check project scripts** to find setup that a full-world load
may skip. [Full-world save warnings](SCRIPT_DEBUGGING.md#check-a-full-world-save-before-playing)
can point to a HUD handle or subscription created only in `start()`. Rebuild
temporary connections in `restore()` and test the next gameplay action after
a cold load. The check is advisory and can miss dynamic code.

## Android permissions and location

- Choose [Android permissions](ANDROID.md#per-game-permissions) per game.
  New projects start with an empty list. Existing projects with no setting
  retain Internet and vibration. Rebuild the APK after changing the list.
- Scripts can request access when the player uses a feature and check for
  denial or revocation. [Foreground GPS](judasjs/input.md#android-permissions-and-foreground-gps)
  stops on pause. Games can show an estimated position while waiting for a
  satellite fix. Check age and accuracy before triggering gameplay. Keep touch
  available when the player declines access or turns off precise location.
  Android can restart the app when precision changes.

## Editor and rendering

- In the [update notice](EDITOR_GUIDE.md#published-release-updates), long
  notes scroll while the download and dismiss buttons stay in view. Downloads
  still open in the browser.
- The renderer rejects off-screen static groups early and reuses checked
  transforms and mesh lookups. Camera and shadow views make independent
  decisions so an off-camera building can still cast a visible shadow.
- On capable desktops, compatible distant meshes can share a colour submission.
  Each retains its own detail selection. Fully opaque draws can skip fragment
  rejection, and small single instances can skip an extra depth draw.
  Cutouts and fades keep their existing paths. See the
  [renderer rules](RENDERER_V2.md#submission-and-visibility).
- The [opaque](OPAQUE_RENDERING_23.md), [distant grouping](DISTANT_GROUPS_23.md)
  and [per-object](VISIBLE_OBJECTS_23.md) comparisons use different development
  baselines. The largest gains were in dense aerial views. The Millbrook
  market still exceeded 16.67 ms on the test GTX 970. Frame times depend on
  the game, route, driver and display.

## Upgrade and platform limits

Extract the entire [Linux SDK](judasjs/compiled-projects.md#full-linux-sdk)
to a fresh directory, open a writable project copy and re-export games to
pick up runtime changes. Linux x86-64 is the supported SDK platform, with
Ubuntu 24.04 as the reference. OpenGL remains the default and Vulkan is
available on Linux. Android and browser exports require separate toolchains.
See the [support matrix](ALPHA_SUPPORT_MATRIX.md).

JudasJS remains compiled. [Runtime rules](judasjs/compiled-projects.md#runtime-rules-and-eval)
describe alternatives to dynamic code evaluation. The previous Alpha's
Challenger peak timing and display pacing limitations remain open.
