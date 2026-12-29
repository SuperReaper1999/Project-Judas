# Local mods and curated game kits

Modding is optional and off by default. Ordinary projects do not discover or
execute mods. Game authors opt in through their project-owned `mod-contract`
(quoted JSON in text projects, `modContract` in JSON projects).
See the [JudasJS catalog](judasjs/mods.md) and [authoring reference](SDK_AUTHORING.md).

## Game-owned contract

A contract declares the game identity, exact game/contract versions, allowed
content kinds, explicitly published references, replacements and extension
points. Mods cannot enlarge it. Get the current registry fingerprint with:

```sh
judas_mod registries /path/game.judasproj
```

Use that output in `registries`; changing input, classification, navigation,
localization or audio registries requires a newly matching contract. A minimal
contract is:

```json
{
  "format": 1, "enabled": true, "executable": false,
  "game": "my-game", "gameVersion": "1.0.0", "version": "1.0.0",
  "registries": "REPLACE_WITH_THE_64_HEX_DIGIT_REGISTRY_FINGERPRINT",
  "additions": ["mesh", "scene"],
  "published": {}, "behaviors": {}, "replacements": {},
  "extensions": {}, "editableSources": []
}
```

This permits additions but publishes none of the game's private content. Publish
all dependencies of any shared resource explicitly. Include source licences and
notices in `editableSources` when distributing them. A contract is not a security
sandbox: executable mods are trusted project JavaScript with ordinary world APIs.
Enabling them requires game permission and user consent to the exact payload hash.

## Author and package

Use a matching SDK. Packaging needs no C++ compiler. Preparing executable
mods for Linux requires the native authoring toolchain described below. The editor's local-mods
panel and `judas_mod` use the same kit, validation and packaging services.

```sh
judas_mod kit /game/game.judasproj /new/CuratedKit /sdk/docs
judas_mod new /new/CuratedKit /new/MyMod my-mod
judas_editor /new/MyMod/my_mod.judasproj
judas_mod validate /new/MyMod/my_mod.judasproj
judas_mod package /new/MyMod/my_mod.judasproj /new/my-mod.judasmod
judas_mod inspect /new/my-mod.judasmod
```

Use the project filename actually printed by `new`. Its `mod.json` is an author
draft: change the name, licence, notices and declarations before packaging.
The [minimal manifest](judasmod.example.json) has no historical lab dependencies.
The packer fills and verifies owned asset/file inventories. Base kit resources
are read-only; copy an explicitly published source before editing it.

Kits use `Judas-ModKit-1`. Previous milestone-labelled kits are intentionally
retired. The kit copies only declared base resources and matching offline docs;
it never copies the private game wholesale. Terrain V2 authoring uses the normal
native terrain pipeline; retired M75 terrain fork/cook commands no longer exist.
A game can allow ordinary native `.judasterrain` additions by including
`"terrain"` in its contract's `additions`. In a kit-bound mod project, track
the native file in Assets and use its assigned ID in a landscape's
`terrain.asset`. Its layer and normal textures must be owned by the mod or
declared imports of published textures. The packer and installer validate the
source pages even when the terrain is exported without a scene. The usual
8 MiB per-file package limit and 1,024 active chunks per landscape both apply.

A landscape uses the installed read-only source for collision. Runtime edits
are saved against that source and the selected loadout. To let a mod reskin an
existing planar landscape, grant its base terrain asset ID at an exact file
revision in `replacements`, with `"interface":{"terrain":"appearance-only"}`.
The provider is an ordinary mod-owned native terrain addition. Start from the
target supplied in the kit and change layer colours, textures or material
detail. Keep its dimensions, bounds, sample heights, paint weights, surface
labels and volume edits identical. The packer and installer reject changes
to these fields.

To allow a mod to reshape a planar heightfield, grant
`"interface":{"terrain":"interior-heights"}` instead. Use a base source
without volume edits. Copy the exact kit source into a mod-owned native
terrain asset, sculpt its height samples and request the named replacement
with the kit's base revision and your provider ID. For example, on an 81×33
grid the editable zero-based range is x=2…78, z=2…30. The outer two sample
rings stay fixed, including on partial pages. Heights must remain within
the native source bounds. Keep all paint weights and header fields unchanged,
including spacing, chunk layout, surface labels and materials. Neither source
may contain volume edits. The two terrain permissions cannot be combined.

The grant applies to every use of the target asset ID. Check spawns, placed
objects and any navigation data against the new relief. This workflow does
not reposition objects or rebake navigation. The resolver rejects a second
provider for the same target or a stale request. Composition verifies the
base file revision before publishing the view. Existing scenes keep their
base terrain ID, which resolves to the read-only provider while enabled.
Disabling the mod restores the original source for a new session. To resume
saved edits, select the same contract and exact loadout, including package
hashes. Projected terrain and merging edits across loadouts remain unsupported.

## Install, select and launch

```sh
judas_mod install /game/game.judasproj /new/my-mod.judasmod
judas_mod list /game/game.judasproj
judas_mod enable /game/game.judasproj my-mod 1.0.0 EXACT_SHA256
judas /game/game.judasproj
judas /game/game.judasproj --no-mods
judas_mod disable /game/game.judasproj my-mod
judas_mod remove /game/game.judasproj my-mod 1.0.0 EXACT_SHA256
```

Add `--trust-executable` to enable only when intentionally trusting executable
content. Installation does not enable it. Changes apply to a new session, not a
live hot reload. Bind authoring dependencies with `judas_mod bind-dependency
PROJECT PACKAGE`, declare them in the manifest, and use published imports/exports
rather than private filesystem paths. Scripts see detached `mods.active`,
`mods.contributions(point)` and `mods.resolve(owner,name)` descriptors.

## Native Linux standalone games

For an export built with native mod support, use the matching Linux authoring
kit on the player's machine. Run the following from the exported directory.
The example assumes you have reviewed the executable mod and verified its
exact hash. Use the same user account and data directory for setup and play.

```sh
judas_mod install game.judasproj /path/my-mod.judasmod
judas_mod list game.judasproj
judas_mod enable game.judasproj my-mod 1.0.0 EXACT_SHA256 --trust-executable
judas_mod prepare-native game.judasproj --expect-hash EXACT_SHA256
./judas
```

For one self-authored package, use the hash from your own reviewed build.
The optional `--expect-hash` requires exactly one selected package with that
hash, explicit executable trust and an active script. It never installs,
selects or grants trust. Omit the option to prepare an already reviewed
multi-mod loadout. Preparation compiles the effective script graph locally
and publishes only the selected mod images. It does not run gameplay. The authoring tool needs
the [native Linux prerequisites](judasjs/compiled-projects.md). The exported
game and base scripts stay unchanged. At launch the player checks the
selection again, loads only prepared modules for the matching build and
content, and checks their identities and imports. It needs no compiler or
SDK at play time. Existing binaries from before this feature need a new
export once. No QuickJS fallback is provided.

The private receipt binds the image digest and cache identity to the
matching compiler inputs, flags and toolchain identity. Older receipts
are rejected before loading. The player also requires the matching
ABI-specific entry point before exchanging C++ objects. Rebuild the player
and SDK together when updating. The source package remains installed for
identity, content and trust checks. Do not distribute prepared libraries.

To reproduce the timed pottery UI replacement from a checkout with a staged
Linux authoring kit, run with a fresh output directory:

```sh
python3 -B projects/native_delivery/Tests/prove_script_mod.py /path/to/kit/bin /tmp/pottery-proof --backend opengl
```

This creates a disposable game and mod, exports and relocates the game,
checks rejection before preparation and reads back both UI text changes.
Use `--isolate` where Bubblewrap user namespaces are available.

Repeat preparation after a loadout or engine change. If preparation fails,
disable the affected mod or use `./judas --no-mods`. The private generated
files under `$XDG_DATA_HOME/judas/native-modules` (default
`~/.local/share/judas/native-modules`) can be cleared with the game stopped.
Prepare again before running with scripted mods. Use a local filesystem
supporting executable mappings. Never copy native files from a mod author
into this directory. File hashes detect corruption. The local account, its
private storage and its toolchain are trusted, just as for the loadout.

## Validation and limits

Package format 1 inventories every regular file with path, size and SHA-256.
Versions are exact `x.y.z` or `>=x.y.z <a.b.c`, numeric components 0..65535;
no caret, wildcard, prerelease range or automatic version selection. Paths are
portable UTF-8 compared after NFC/case folding. Traversal, absolute/drive paths,
backslashes, reserved names, aliases, links and undeclared references reject.

Limits: metadata 1 MiB, individual file 8 MiB, package 64 MiB, 4096 files,
16 selected mods, 128 dependency edges, 512-byte paths; installed payload and
cache budgets are separately 512 MiB. A kit copy permits 8192 files/512 MiB.
Content must fit those limits. Mods cannot add numeric registries. Owned world
manifests, deformables, environments, audio effects, localization catalogs and
sprite-sheet assets remain unsupported by the mod package validator; ordinary
base-game capabilities are unaffected. There is no online mod distribution,
hostile-code isolation, registry merging or arbitrary JSON patching.

Missing, changed, disabled or conflicting saved mod context refuses load before
replacing the live world. Saves retain exact versions, hashes and resolution and
contract identities. No silent enabling, downloading or migration occurs.
Inspection and packaging compile scripts where needed but do not evaluate them.
Fix the named phase/reference and republish instead of disabling validation.

## Offline copy for one landscape colour update (Linux)

For a trusted, unpackaged development project, close the game and editor.
Keep both versions installed. Select only the newer version of the same
provider. The original slot must be a desktop world save in the current
profile. Build the optional tool and inspect the exact package hashes first.

```sh
python3 tools/workspace_storage.py run -- cmake --build build --target judas_meadow_copy -j 4
build/judas_meadow_copy /path/Orchard.judasproj spring --check
# Substitute the full target package SHA-256 printed by the successful check.
build/judas_meadow_copy /path/Orchard.judasproj spring --copy autumn TARGET_SHA256
```

Open the new slot under the selected version. To use the old slot again,
select the old version. The tool never switches the loadout. It uses slot IDs,
refuses an existing primary or backup at the destination and never recovers a
damaged primary from a backup. Both commands run the same preflight, including
two ordinary cold loads in a temporary profile. Only `--copy` writes a game
slot. Keep project files and the profile idle during this offline operation.

The supported case is deliberately small.

- The source has a stable project save ID, v4 integrity protection through
  save evolution, the current compatibility version and the base startup
  scene. It contains one landscape with the same entity and base asset ID as
  the authored scene. Streaming, progress, older containers, script assets,
  prefab assets and script state are outside the supported case.
- Each package supplies one data-only planar terrain replacement pinned to
  the same base revision. No imports, dependencies, exports or contributions.
  Apart from the newer version and terrain inventory digest/size, the manifest
  and all other payloads, including mod scenes, must match. A standalone
  native terrain addition has its own owner and cannot be substituted.
- Changing just the first layer colour in the decoded old asset must reproduce
  the new asset exactly. Heights, weights, surface labels, material detail,
  geometry and authored edits stay fixed. Saved metadata must still match the
  old native header. Runtime raster edits are carried across byte for byte.
  A changed runtime volume journal, a procedural source or extra owners stop
  preflight. This workflow does not merge edits or support arbitrary reskins.

### Integration and regression

`Store::Preview` and `ComposeContent` reconstruct both installed views under
the store lock. `ModSaveContext`, `ComputeSaveContentFingerprint` and exact
`EvolveSave` admission bind the old slot to its source. The candidate changes
only the two envelope identities and the native reference digest and metadata
inside the single v1 `runtime-terrain` record. The normal loader checks both
views and the tool recaptures each reference for exact comparison before
calling `SaveStorage::Write` with `onlyNew`. Changes to the terrain reference
layout, participant schema or mod context need a fresh audit. No changes to
streaming ownership, terrain capture/restore or automatic migration are required.

```sh
python3 tools/workspace_storage.py run -- cmake --build build -j 4 --target judas_meadow_copy_tests judas_mod_terrain_tests
python3 tools/workspace_storage.py run -- build/judas_meadow_copy_tests "$PWD/docs"
python3 tools/workspace_storage.py run -- build/judas_mod_terrain_tests "$PWD/docs"
```
