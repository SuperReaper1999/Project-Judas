# Generated workspace storage

This is a source-checkout developer workflow. Packaged SDK consumers keep the
checksum-verified SDK read-only and place their projects/exports outside it;
the source build/test commands below are not SDK consumer commands.

## Shared guard setup (Linux)

Run `python3 tools/workspace_storage.py check` with Python 3.10 or later.
Clean checkouts, CI and source archives include the reviewed
[AgentStorageGuard](https://github.com/SuperReaper1999/AgentStorageGuard)
module and MIT license in `third_party/agent_storage_guard/`. The check
works offline and installs no hooks. SDK users need no guard setup.

The wrapper uses an absolute `AGENT_STORAGE_GUARD_PATH` if set, otherwise
the shared module at `~/.local/share/agent-storage-guard/agent_storage_guard.py`
if present, otherwise the bundled file. It verifies the selected bytes against
`CORE_SHA256` before use. A broken link, missing override or different hash
stops the command. To use a checkout with a different pin, explicitly set
`AGENT_STORAGE_GUARD_PATH="$PWD/third_party/agent_storage_guard/agent_storage_guard.py"`
from that checkout's root for the command.

For an update, import the upstream module and license unchanged from a reviewed
commit. Update `PROVENANCE.json` and the adapter hash together. Run the storage
tests with a clean home and with the same shared revision before merging.

Keep using the Judas entry point below. It runs commands from the checkout
root even when invoked from a subdirectory. Checks return `allocated_bytes`
and `limit_bytes` per directory. A hard-linked file counts once per directory
budget, so a link across the two roots counts toward both in the combined sum.
Guard errors exit 2. A completed command returns its own status. Unreadable
output directories stop the check. Inspect their ownership and purpose
before changing anything.

## Budgets and commands

The allocated-byte limits in `tools/storage-policy.json` are 14 GiB for
`.cache`, 23 GiB for `build`, 31 GiB combined and 256 MiB per whole-engine
capture. These limits apply to the workspace only. Both directory limits
and the combined limit apply at the same time.

The working budget allows a native development build, a verified SDK
and bounded integration checks to coexist. Reuse the
active desktop build in `build/native` and review obsolete outputs before
starting another campaign. The example below configures a fresh OpenGL build.
For an existing Vulkan build, reuse its configuration with
`python3 tools/workspace_storage.py run -- cmake -S . -B build/native`.

```sh
python3 tools/workspace_storage.py check
npm ci --ignore-scripts --prefix tools/verification
python3 tools/workspace_storage.py run -- cmake -S . -B build/native -G Ninja -DCMAKE_BUILD_TYPE=Release -DJUDAS_VULKAN=OFF -DJUDAS_BUILD_CHANNEL=Experimental -DJUDAS_ENABLE_VALIDATION=ON
python3 tools/workspace_storage.py run -- cmake --build build/native --target judas_linux_sdk -j2
python3 tools/workspace_storage.py run -- python3 -Bu projects/native_delivery/Tests/qualify_native_suite.py build/native .cache/registered --jobs 2 --batch-size 4 --temporary-binaries
```

The guard checks before launch, every five seconds, and after completion. On
budget exhaustion it terminates its own process group on Linux, returns failure
and leaves outputs for review. It never deletes, rotates, follows root symlinks or
touches other repositories. Sampling permits overshoot between checks; this is
not a filesystem quota. The shared supervisor requires POSIX process groups.
It refuses native Windows runs. Manually bypassing the wrapper bypasses its
ongoing monitor.

The focused validation runner also checks the repository budget before creating
output and between test cases. The whole-engine capture driver rejects reused
output directories and stops a capture at its byte budget, checked every two
seconds. Run campaigns through the wrapper too, so repeated captures share the
repository-wide ceiling. Storage checks are diagnostic overhead; disclose them
in performance evidence. External output directories are not covered by the two
repository ceilings; a capture's own ceiling still applies. Moving an unbounded
campaign elsewhere is not a retention policy.

Reuse one build directory per active toolchain/configuration. Prefer focused
targets for changes and a periodic full integration run. Keep only the current
experiment campaign; record its owner and purpose in a small README. Do not use
timestamped output directories as indefinite archives. Do not place source
worktrees under generated roots: use ordinary Git branches and a source-owned
location outside them. Do not duplicate private models into every run; reuse
immutable inputs or independent copy-on-write staging, never writable hardlinks.

When the guard stops work, inspect exact owned paths, active processes and Git
worktrees. Preserve unique source changes/commits on explicit branches without
merging or accepting them. Review cleanup scope with the operator before any
further deletion; the one-time authorization does not authorize future automatic
purges. The guard contains no deletion command.

Do not raise the limits merely to pass a gate. Explain the workload's actual
minimum storage and review a revised budget when necessary. Commit compact
verified findings and reproducible tests, not temporary executables or raw
diagnostic history. Audit/qualification documentation must identify incomplete
runs rather than implying that discarded build artifacts passed.
