# Local Linux game patches · P1

This source-tree tool prepares a **game** update between two trusted Linux desktop exports. It is independent of the Judas engine update feed. Normal full exports remain unchanged. Use Python 3.11+ and Linux with libc renameat2 support.

## Prepare and test

1. Keep a clean copy of the specific prior export your players received. Export the new game normally to a different directory. Use matching Linux architectures and the same game save identity. Prefer an explicit stable identity since the legacy name-based fallback can collide.
2. Close the game. Use private, idle directories without other writers. Never use a project, player profile, modded installation, or save directory as an input. Use separate fresh output names under an existing directory with room for a full staged copy plus the patch.
3. Run from the source checkout, substituting your own paths.

```sh
python3 tools/game_patch.py create /games/old /games/new /games/delta
# Keep the JSON receipt, including the patch digest, separately.
python3 tools/game_patch.py stage /games/old /games/delta /games/trial --sha256 "$PATCH_SHA256"
```

Set `PATCH_SHA256` to the reported `patch` value from the trusted create run. Launch `/games/trial/judas` with an isolated test profile. No command switches the installed game or deletes the previous version. If anything fails, keep the original and use a verified full export. Interrupted jobs can leave hidden temporary directories. Review those separately.

## Contract and limits

- The tool checks JudasPackage 1, the packaged project and startup scene, Linux runtime provenance and SHA-256, listed scenes and auxiliary files, included asset sizes, hashes and metadata, and required notices. It does not reconstruct source or validate arbitrary game logic. The exporter does not independently hash all scene and supporting files. The two reviewed exports are the initial trust boundary.
- Base and target IDs hash sorted compact JSON inventories of all paths, file sizes, SHA-256 digests and Unix permission bits, including directories and the root. These IDs differ from an SDK revision or a save fingerprint. Timestamps, ownership, extended attributes and hard-link topology are outside the contract.
- `JudasGameDelta1` stores the base ID, target ID and complete target inventory in `patch.json`. New and changed bytes are stored once per digest under `payload/`. A mode-only edit needs no blob. Missing target entries express removals. A changed compiled game can require a whole new executable. Compare patch size with a full build.
- Both commands verify the payload and reconstruct into private scratch, recheck the game and exact target inventory, then publish a fresh directory with no replacement. No file is linked back to the original. Reject symlinks, special files, special permissions, unsafe names, Saves trees, .save files and overlapping roots. JSON and project metadata reads are limited to 32 MiB each. Keep inputs local, trusted and stationary throughout. No isolation against concurrent malicious writers or resource-exhaustion attacks.
- A pinned digest checks **integrity**. It cannot establish publisher authenticity. Someone who can replace both the patch and receipt can supply arbitrary executable code. No signing, downloads, automatic installation, binary diffs, mobile or web support in P1.

## Save Evolution

Personal slots live separately under the player's game data directory. Never bundle them. Preserve backups and test old slots in an isolated profile using the project's [Save Evolution policy](SAVE_EVOLUTION.md). Retaining the save ID preserves the namespace only. A changed scene or asset can invalidate a strict save. Require explicit developer-authorized compatibility and successful validation before claiming migration. Otherwise reject the load and keep the original build and slot available.

## Qualification and P2

Run `python3 -B tests/test_game_patch.py`. On a GL/Vulkan desktop run
`python3 tools/workspace_storage.py run -- python3 -B tests/desktop_game_patch.py SDK build/new-patch-proof`
with an absolute SDK path. This exports Browser Player Lab twice, stages a delta, compares full inventories, exercises actual player movement, and checks an original save, cold reload, rejection after a scene edit and slot preservation.

P2 will add an initially **unchecked** Prepare game patch option to desktop Export. Choose a specific prior full export, show its identity and proposed operations, confirm a separate destination, and retain the full-build alternative. Keep save compatibility reporting separate from patch verification. No editor UI is enabled by P1.
