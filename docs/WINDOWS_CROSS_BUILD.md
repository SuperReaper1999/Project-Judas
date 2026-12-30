# Experiment with a Windows cross-build

Windows is unsupported. Use a separate destination for build products. A successful cross-link on Linux cannot validate Windows loader dependencies, rendering or editor behaviour. See [platform policy](WINDOWS.md#platform-support-and-executable-trust).

## Requirements

Use the ordinary [Linux build prerequisites](../README.md), CMake, GNU make,
Python 3.11+ and a POSIX-thread MinGW-w64 x64 compiler, resource compiler and
Windows development headers. On Debian/Ubuntu:

```sh
sudo apt install g++-mingw-w64-x86-64-posix binutils-mingw-w64-x86-64
```

SDL2, GLM, FreeType, HarfBuzz and ICU use the repository's pinned local archives.
ICU needs **native Linux generator tools as well as target libraries**. The
build creates both automatically; `--icu-host-build` can reuse an existing
**ICU 76.1** native build containing `config/icucross.mk`. No Wine, Windows VM,
Visual Studio, Windows SDK or GitHub login is needed to build/export.

## Build and export

From the source root, use separate native and target build directories:

```sh
python3 tools/build_windows_cross.py \
  --build build/windows-cross-Experimental \
  --host-build build/linux-cross-host-Experimental \
  --jobs 4 \
  --bundle build/windows-runtime-001 \
  --project /path/to/Project/hearthworld.judasproj \
  --output build/Hearthworld-Windows-001
```

Choose **new** bundle/package destinations. Existing content is never replaced.
Omit `--project` and `--output` to build only the checked target runtime bundle.
Use `--channel Alpha|Beta|Experimental|Stable|Local` for provenance, not branch promotion.
A relocated toolchain prefix can be supplied with `--mingw-root PREFIX`; it
must contain `bin/` and `x86_64-w64-mingw32/`, including redistribution notices.
The helper records commands, elapsed times and outcomes in its evidence directory.
First builds compile the engine and its dependencies for two platforms; allow
substantial time and disk space. Subsequent builds are incremental.

To reuse a bundle explicitly:

```sh
python3 tools/export_windows.py \
  --project /path/to/Project/hearthworld.judasproj \
  --output build/Hearthworld-Windows-002 \
  --runtime-bundle build/windows-runtime-001 \
  --host-exporter build/linux-cross-host-Experimental/judas_export \
  --host-runtime build/linux-cross-host-Experimental/judas \
  --engine-data .
python3 tools/export_windows.py --verify build/Hearthworld-Windows-002
python3 tools/windows_runtime.py verify build/windows-runtime-001
```

The Linux exporter validates and cooks the ordinary game and assets. The second
phase substitutes the checked Windows runtime and recursive non-system DLL
closure. **Host exporter and target runtime must have identical source/channel
identities.** Changing source, tracked documentation or observed untracked build
inputs requires rebuilding both; do not edit identity JSON to bypass this check.
Windows-invalid filenames, case aliases, symlinks and runtime payload collisions
are rejected before publication. An interrupted export leaves the destination
unpublished. Checksums detect substitution/corruption, not malicious signing.
