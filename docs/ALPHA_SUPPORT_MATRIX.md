# V2 support boundaries

<!-- judas-release-status:start -->
Source identity is **Judas Engine Alpha v2.7.0** (`2.7.0-alpha.1`).
[Source notes](ALPHA_V2_7_0_NOTES.md) · [Published packages](https://github.com/SuperReaper1999/Project-Judas/releases) ·
[Support boundaries](ALPHA_SUPPORT_MATRIX.md).

Source identity and publication are separate. The
[publication record](RELEASE_STATUS.json) is a dated receipt.
Check the release page for subsequently published packages.
<!-- judas-release-status:end -->

## Linux editor extensions

The [plugin kit](EDITOR_PLUGINS.md) supports explicitly trusted native
panels and reviewed local workers on Linux. Libraries run in-process.
Version and dependency checks do not sandbox code. Exported games need
neither the editor plugin nor a trainer. The [physics runner](PHYSICS_RUNNER.md)
is limited to its documented axis experiment. Validate custom integrations
and assets independently. [Roads](ROAD_SPLINES.md) can use one eligible landscape
or a selected matching planar pair. Drawing and lifting leave terrain alone.
Only explicit grading writes new terrain revisions.

## Qualification versus capability

The authoritative [development-readiness matrix](DEVELOPMENT_READINESS.md) records
exact builds, native application/SDK checks, platform scope and performance limits.
The [baseline receipt](qualification/baseline.json) identifies its evidence.
This page describes the supported product boundaries; it does not extend that
qualification to every device or imply main promotion/publication.

| Target | Development scope | Boundary |
| --- | --- | --- |
| Native Linux x86-64 | Only officially supported development and distribution platform. Alpha V2 release SDK candidates include OpenGL by default and Vulkan by explicit selection. Ubuntu 24.04 is the reference build. | Vulkan needs a usable loader and driver. Host-native SDKs inherit the host ABI. Other distributions and devices need their own checks. |
| Windows x64 MSVC or MinGW | **Unsupported.** Existing build instructions and historical packages are available for independent use. | Official Windows maintenance, qualification and distribution have ended. See [Windows policy](WINDOWS.md#platform-support-and-executable-trust). |
| Portable GL / GLES3 | Capability-selected fallback code; portable controls on the tested desktop | Code-path testing is not every GLES/Android device certification |
| Android | Optional game export with compiled JudasJS for ARM64 and x86-64. Games choose [permissions and foreground GPS](ANDROID.md#per-game-permissions). | Requires a JDK, Android SDK and NDK. Location depends on player consent, device settings and fix quality. No background tracking or Android editor. Emulator checks do not qualify physical phones. |
| Browser | Optional compiled game export through WebAssembly/WebGL2 | Requires Emscripten and isolation-capable hosting. Browser results apply to the versions tested. No browser editor. |
| macOS, iOS, consoles | No supported distribution pipeline | Unsupported |

Older recorded human acceptance remains scoped to its original build/device. It
is neither withdrawn nor inherited by this changed source. See [Windows](WINDOWS.md),
[Android](ANDROID.md), [browser](BROWSER_SUPPORT.md) and [Linux baseline](LINUX_BASELINE_BUILD.md).

## Supported feature boundaries

- [JudasJS](judasjs/compiled-projects.md) is compiled for Play and Export.
  Unsupported source fails compilation. There is no QuickJS fallback.
  Live fields and the source debugger are editor tools. Standalone games
  include the compiled project and need no local compiler to run.
- Production MK2 owns rigid contacts/CCD/joints. Dense/severe contacts, nominal
  elastic energy loss and extreme-spin/arrival limits remain content-dependent.
- CharacterMotor, kinematics and planar physics expose mechanics; game scripts
  supply controllers. Native planar and 3D physical bodies cannot coexist.
- Vehicles/materials/fracture use finite authored representations. Full sheet CCD,
  automatic semantic vehicle/panel discovery and universal industrial mechanics
  are not promised. Recovery Lab demonstrates opt-in
  driven get-up from supported poses. Clearance and available limb strength
  can prevent a rise. Arbitrary rigs and terrain remain unqualified.
- Terrain supports native heightfields, local excavation, independent residency,
  geographic charts, navigation, exports and cold persistence. One local physical
  chart and bounded owners/journals are deliberate limits. [Mods](MODDING.md)
  require a game contract for native terrain additions or appearance-only
  replacements. Old terrain and liquid formats have no compatibility shim.
- Desktop GL and Vulkan support height-map parallax and bounded adaptive
  displacement on eligible meshes and devices. A height map alone cannot
  guarantee a displaced silhouette on unsupported hardware.
- Rigid meshes support separate caster geometry and a per-mesh casting switch.
  [Distant mesh grouping](RENDERER_V2.md#distant-mesh-submission) requires
  compatible geometry and desktop driver support. Camera and shadow visibility
  remain independent. Large scenes can still exceed the frame budget.
  Directional cascades and point/spot shadows are implemented. Local shadow budgets,
  exact invalidation and conservative redraw are explicit. True area/LTC emitters,
  universal GPU residency and arbitrary per-mip streaming are not supplied.
- CPU particle fallback and portable graphics remain valid policies. Required-GPU
  authoring must fail meaningfully when unavailable rather than silently weakening it.
- Linux Vulkan uses the shared renderer. The explicit native mesh experiment
  remains opt-in and outside release qualification. Live backend switching is
  supported for standalone games within the [settings contract](judasjs/settings.md).
- Hair and fur uses fitted patches, bone sockets and bounded guide collision.
  Human visual review was completed during 2.5 testing. The GTX 970 crowd benchmark
  missed the 120 FPS p99 target. [Hair and fur limits](HAIR_AND_FUR.md)
- Basic Water/swimming are default-enabled prescribed effects. Advanced Fluids
  uses one conservative game-water backend, default-off project opt-in in every
  V2 channel. A river across a selected pair can use a single bounded grid.
  Exchange across independent grids needs explicit matching faces. Cold restores
  can diverge in body motion at generated terrain contacts even with equal volume.
- [Save modes](PERSISTENCE.md) include off, progress only and full world.
  Existing games default to full world. Progress stores up to 64 KiB of
  game-defined JSON and uses a separate version. Scripts own migration between
  progress versions. Switching modes leaves the other slots on disk.
  Full-world saves and streaming use explicit participants, content identities
  and controlled migrations. No automatic topology merge or reconstruction of
  missing historical physical state. Live articulations/unsupported assemblies
  retain documented region pins or reject unsupported suspension.
- [Protocol 2](NETWORKING.md) requires matching builds. Hosts replicate
  authored roots, supported single-object runtime prefabs and passive ragdolls.
  Dedicated checkpoints restore before joins. Four remote identities are the
  default. Tests up to 24 used loopback. A separate earlier test with two local
  Z-Night clients exercised 30 animated infected on one GTX 970. Physical LAN and other GPUs
  remain unqualified for this workload. [Dedicated region streaming](NETWORKING.md#dedicated-streamed-worlds-on-linux-loopback)
  is limited to Linux loopback, pinned base or data-only loadouts and authored
  root replicas. Public hosting and arbitrary assembly replication remain outside scope.
- Linux editor native detachment requires the SDL X11 video driver. Vulkan
  also requires [presentation fence support](VULKAN_INTEGRATION.md#detached-editor-windows).
  Native Wayland uses single-window docking. Scene/Game render at logical UI resolution.
  Browser/Android exports do not distribute the desktop editor.

Use the corresponding guide/reference for API phase, format, resource and persistence
rules. The [current limitations register](CURRENT_FINDINGS.md) tracks unresolved
engineering issues; it does not retain closed milestone checklists as future work.
