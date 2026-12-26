# Local Linux game patches · P3
<!-- judas-feature: 2.6.0-alpha.1 | Opt-in | Prepare and verify an offline Linux game patch -->

The desktop editor and SDK tool prepare a **game** update between two trusted Linux desktop exports. It is independent of the Judas engine update feed. Normal full exports remain unchanged. Use Python 3.11+ and Linux with libc renameat2 support.

## Build & Export on Linux

1. Open **File → Build & Export**. **Prepare game patch** starts unchecked. Leave it off to export a complete game as usual.
2. Check it and choose the exact previous **full game folder** containing `judas-package.txt`. Select a new patch directory outside the project and previous game. **Choose output parent** suggests a child named `game-patch`. Edit that name for subsequent builds.
3. **Create game patch** uses the saved startup project. If prompted, choose **Save all and continue** to commit edits, **Use saved version** to leave edits out, or **Cancel** to stop before compilation. The export runs synchronously once accepted. Leave room for a temporary full export, a reconstructed copy and the patch.
4. Review the byte count, build digests and additions, changes and removals. Sizes include the manifest and payload file bytes. The report lists up to eight examples per category. Use **Copy report** to retain the patch SHA-256 for staging. A recompiled player can make the patch nearly as large as the full game.

The editor uses the SDK's `tools/game_patch.py` in isolated mode with `/usr/bin/python3` (3.11+ standard library) and its sibling `judas_export`. Development builds use an absolute `JUDAS_ENGINE_ROOT` when the helper is absent beside the editor. If the patch helper is missing, uncheck the option to return to full export. The existing scripted full exporter also needs Python 3.11+ on PATH for judas_compile_game. Restore Python before retrying either route if it is missing. No Python or patch helper ships inside the game.

## Prepare and test from the CLI

1. Keep a clean copy of the specific prior export your players received. Export the new game normally to a different directory. Use matching Linux architectures and the same game save identity. Prefer an explicit stable identity since the legacy name-based fallback can collide.
2. Close the game. Use private, idle directories without other writers. Never use a project, player profile, modded installation, or save directory as an input. Use separate fresh output names under an existing directory with room for a full staged copy plus the patch.
3. Run from the SDK or source root, substituting your own paths.

```sh
python3 tools/game_patch.py create /games/old /games/new /games/delta
# Keep the JSON receipt, including the patch digest, separately.
python3 tools/game_patch.py stage /games/old /games/delta /games/trial --sha256 "$PATCH_SHA256"
```

Set `PATCH_SHA256` to the reported `patch` value from the trusted create run. Launch `/games/trial/judas` with an isolated test profile. No command switches the installed game or deletes the previous version. If anything fails, keep the original and use a verified full export. Interrupted jobs can leave hidden temporary directories. Review those separately.

## Offline delivery to Linux players

### Developer handoff

Keep three things separate. Deliver the original full game once, the patch for that exact version, and a trusted copy of the standalone helper with its MIT licence. Players need Linux, Python 3.11+ with its standard library, GNU tar for these instructions and the game's ordinary runtime dependencies. They need no Judas SDK, compiler, project or editor.

For example, from a private directory with the original export named `A` and the patch named `patch`, set `SDK` to the installed SDK root. Use fresh archive names.

```sh
mkdir trusted
cp "$SDK/tools/game_patch.py" "$SDK/LICENSE" trusted/
tar -cf A.tar A
tar -cf patch.tar patch
sha256sum A.tar patch.tar trusted/game_patch.py trusted/LICENSE
```

Keep the original archive unchanged. Give players the four expected file hashes and **Patch SHA-256** from the editor report (CLI field `patch`) via a separately trusted channel. Include the required base version, full target size, runtime requirements and save compatibility decision. The archive hash covers transit and must be checked **before extraction**. The patch pin covers the manifest inside. Neither establishes who published the game. Only distribute content you have permission to redistribute.

### Player procedure

Close the game and back up saves. Work as a regular user in a new private folder on a Linux filesystem that supports Unix permissions and executable files. Allow space for the extracted base if needed, **the entire new game alongside the old one**, archives, extracted patch and filesystem overhead. A 10 KB patch can still require 83 MB or more for the new game.

1. Use only trusted archives and a separately obtained trusted helper. Compare the output of the same `sha256sum` command above with the trusted values. Stop on any mismatch or unknown origin. Never run a script from inside the patch. Extract each archive into an empty location, never over an installation. If you already have the exact, unmodified `A`, skip the first extraction.
2. Preserve the mode of the top-level game directory as well as every child. Avoid ZIP tools, manual permission fixes and launchers that write into the game. Use the supplied **manifest** digest below, not a digest calculated from the received patch.

```sh
tar --extract --same-permissions --no-same-owner --file=A.tar
tar --extract --same-permissions --no-same-owner --file=patch.tar
PATCH_SHA256='replace-with-trusted-64-character-manifest-digest'
python3 -I -B trusted/game_patch.py stage A patch next --sha256 "$PATCH_SHA256"
```

3. Proceed only on success with a matching receipt. Launch `./next/judas` explicitly. Staging never launches it. To return to the prior version run `./A/judas`. Both versions can share the same external save location, so keep the backup even after a successful stage.
4. **Wrong base** includes a changed permission bit, extra file or already updated game. Re-extract the exact original delivery into a fresh folder or use a verified full replacement download. For an occupied output choose a new name. For integrity failures stop and obtain verified files. Never bypass the pin or delete the working game.

## Contract and limits

- The tool checks JudasPackage 1, the packaged project and startup scene, Linux runtime provenance and SHA-256, listed scenes and auxiliary files, included asset sizes, hashes and metadata, and required notices. It does not reconstruct source or validate arbitrary game logic. The exporter does not independently hash all scene and supporting files. The two reviewed exports are the initial trust boundary.
- Base and target IDs hash sorted compact JSON inventories of all paths, file sizes, SHA-256 digests and Unix permission bits, including directories and the root. These IDs differ from an SDK revision or a save fingerprint. Timestamps, ownership, extended attributes and hard-link topology are outside the contract.
- `JudasGameDelta1` stores the base ID, target ID and complete target inventory in `patch.json`. New and changed bytes are stored once per digest under `payload/`. A mode-only edit needs no blob. Missing target entries express removals. A changed compiled game can require a whole new executable. Compare patch size with a full build.
- Create and stage verify the payload and reconstruct into private scratch, recheck the game and exact target inventory, then publish a fresh directory with no replacement. No file is linked back to the original. Reject symlinks, special files, special permissions, unsafe names, Saves trees, .save files and overlapping roots. JSON and project metadata reads are limited to 32 MiB each. Keep inputs local, trusted and stationary throughout. No isolation against concurrent malicious writers or resource-exhaustion attacks.
- A pinned digest checks **integrity**. It cannot establish publisher authenticity. Someone who can replace both the patch and receipt can supply arbitrary executable code. No signing, downloads, automatic installation, binary diffs, mobile or web support in this workflow.

## Save Evolution

Personal slots live separately under the player's game data directory. Never bundle them. Preserve backups and test old slots in an isolated profile using the project's [Save Evolution policy](SAVE_EVOLUTION.md). Retaining the save ID preserves the namespace only. A changed scene or asset can invalidate a strict save. Require explicit developer-authorized compatibility and successful validation before claiming migration. Otherwise reject the load and keep the original build and slot available.

## Qualification

Run `python3 -B tests/test_game_patch.py`. On a GL/Vulkan desktop run
`python3 tools/workspace_storage.py run -- python3 -B tests/desktop_game_patch.py SDK build/new-patch-proof`
with an absolute SDK path. This exports Browser Player Lab twice, stages a delta, compares full inventories, exercises actual player movement, and checks an original save, cold reload, rejection after a scene edit and slot preservation.

For offline delivery, run the following from the same checkout using the previous proof and a fresh output path. The test requires X11, bubblewrap and GNU tar. Keep the SDK and checkout under /home or /tmp so masking hides both. It checks a restrictive umask, mode-only drift, wrong version, movement on both renderers, original slot reload and exact inventories. The test driver uses the checkout for comparisons outside the player session.

```sh
python3 tools/workspace_storage.py run -- python3 -B tests/offline_game_patch.py "$SDK" build/new-patch-proof build/offline-proof
```
