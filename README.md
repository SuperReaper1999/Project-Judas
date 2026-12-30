# Judas Engine

Build a game in the Linux editor, write gameplay in JudasJS and export a
native player. A project owns the editable scenes, assets, scripts and
settings. An export is the runnable result.

<!-- judas-release-status:start -->
Source identity is **Judas Engine Alpha v2.7.0** (`2.7.0-alpha.1`).
[Source notes](docs/ALPHA_V2_7_0_NOTES.md) · [Published packages](https://github.com/SuperReaper1999/Project-Judas/releases) ·
[Support boundaries](docs/ALPHA_SUPPORT_MATRIX.md).

Source identity and publication are separate. The
[publication record](docs/RELEASE_STATUS.json) is a dated receipt.
Check the release page for subsequently published packages.
<!-- judas-release-status:end -->

## Start here

- **Using a package?** [Make your first game](docs/FIRST_PROJECT.md).
  Use the reference inside that SDK for its exact commands and interfaces.
- **Building a game?** Open the [developer handbook](docs/README.md),
  [feature catalogue](docs/FEATURES.md) or [JudasJS API](docs/JUDASJS.md).
- **Working on the engine?** Read [ownership and data flow](docs/ARCHITECTURE.md),
  [build instructions](docs/DISTRIBUTION.md) and [testing](docs/TEST_HARNESS.md).

## Build and test

Use Linux for supported development and distribution. The published
2.6 package and this Experimental 2.7 checkout have different interfaces.
Use [platform support](docs/ALPHA_SUPPORT_MATRIX.md) before choosing a
target. Windows source builds have no supported SDK distribution.

In a source checkout install the [native prerequisites](docs/DISTRIBUTION.md).
Use the [workspace guard](docs/WORKSPACE_STORAGE.md) for builds. Keep
build outputs separate from projects and from the installed SDK.
See [compiled projects](docs/judasjs/compiled-projects.md) for the parser,
toolchain and runtime split.

## Develop with the current platform

Use [diagnostics](docs/PROFILER.md) to check what is actually running.
Make a [relocated desktop export](docs/EXPORTS.md) before distributing a game.
Keep the [licence](LICENSE) and [runtime notices](third_party/RUNTIME_NOTICES.txt)
with the appropriate distribution.
