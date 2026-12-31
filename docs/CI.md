# Choose a validation suite

Find the workload in `tools/validation/suites.json`. Match the build configuration and inputs used by the job. Check which commands actually ran and retain the first failing command. A hosted build cannot establish local device behaviour.

## Routine feedback

On Experimental pushes and pull requests, guide-only changes use the tracked
documentation checks. Workflow and release bookkeeping changes use CI tooling
checks. Mixed changes with native inputs still run the engine gates. Keep
the route tests in `tests/test_ci_workflows.py` aligned with both events.
These filters assume no branch rule requires an excluded workflow. Check
required contexts before changing branch protection.

`.github/workflows/prealpha.yml` builds one Alpha-labelled V2 engine/SDK on
Ubuntu 24.04 and the `judas_ci_tests` target. CTest's `routine` label selects
registered ordinary cases. `releaseOnly` cases require the full suite;
`workflow_dispatch` with `full=true` selects `judas_prealpha_tests` / `prealpha`.
Do not copy old hard-coded test counts into the selection policy.

`tools/validation/suites.json` owns cases, arguments, groups, explicit manual
findings, `releaseOnly` and audited `parallel` booleans. Each invocation has isolated
scratch/user data and validates the executable's embedded source identity before
running. Cold, portable and loss/recovery variants remain distinct when they
exercise different contracts. Use `scripts/prealpha_validate.py --list` and
`--check-manifest` for the current declaration.

`linux-vulkan.yml` runs on Experimental. Its Ubuntu 24.04 build exercises
OpenGL and Vulkan through the relocated SDK, with dedicated Vulkan synchronization
checks and a detached viewport run on each backend. The detached viewport case
is explicitly selected there and requires SDL X11 and present-fence capability
for its Vulkan path. This job owns the full Experimental source registry
on automatic runs. It uses the Release build with validation, Vulkan and
Challenger enabled. Inspect the Vulkan qualification artifact for the registry
results and per-test logs. The Alpha routine build has different flags and
keeps its own checks.

`linux-native-test-sdk.yml` exercises the standard Linux SDK
on relevant Experimental pushes, pull requests targeting Experimental and
manual runs. It audits the build graph and links, then moves the test installation
and fixtures to a second Ubuntu 24.04 job without the engine checkout. The
consumer verifies the read-only SDK and host ABI, checks all shipped script
projects, exercises the public tools and relocated games on software graphics,
and checks incremental Play, Export,
save, fresh-process reload and scene reset. The transfer archive has one day
of retention. A standalone manual dispatch also runs the source registry,
so it can diagnose scripting changes without a separate Vulkan dispatch.
Neither this workflow nor its artifacts promote a release.

Compiler caches validate actual inputs and preserve source-path semantics.
Dependency keys include toolchain/dependency identities; SDKs are freshly staged.
A cache hit is not qualification. Local [storage budgets](WORKSPACE_STORAGE.md)
and bounded Actions retention own generated outputs; no tracked capture archive
is required to keep ordinary CI running.

## Complete candidate qualification

`linux-release-candidate.yml` prepares Linux candidates and never publishes.
Only an owner dispatch can prepare an exact Alpha commit on Experimental
or the designated maintenance branch. The API check precedes compilation.
Vulkan synchronization checks run after SDK verification and before the full
registry, which reuses the same build directory. A normal push never
prepares a release.
Linux preparation includes coordinated native gates, SDK editor/tool and relocation
workflows, API checks and declared Ubuntu/ABI inspection.

Windows qualification and dependency bootstrap workflows are retired.

`ci-tooling.yml` covers packaging, updates, identity/routing and storage controls.
`current-docs.yml` checks managed source/publication summaries and current links.
The [documentation reference manifest](../tools/verification/current-docs.json)
contains current owned docs, not retired progress reports. Required license and
asset provenance files remain under their owners.

[Build identity](BUILD_RELEASES.md), [release authority](RELEASING.md),
[the harness](TEST_HARNESS.md) and [the readiness matrix](DEVELOPMENT_READINESS.md)
separate a build, unit/integration test, actual application, performance result,
platform qualification and human acceptance. An old green run cannot certify a
changed source or an unavailable device.
