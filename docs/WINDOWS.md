# Build on Windows at your own risk

Use [the Linux SDK](FIRST_PROJECT.md) for the supported path. The native build steps below are for source contributors. They do not provide a current downloadable Windows SDK.

<!-- judas-release-status:start -->
Source identity is **Judas Engine Alpha v2.7.0** (`2.7.0-alpha.1`).
[Source notes](ALPHA_V2_7_0_NOTES.md) · [Published packages](https://github.com/SuperReaper1999/Project-Judas/releases) ·
[Support boundaries](ALPHA_SUPPORT_MATRIX.md).

Source identity and publication are separate. The
[publication record](RELEASE_STATUS.json) is a dated receipt.
Check the release page for subsequently published packages.
<!-- judas-release-status:end -->

## Platform support and executable trust

Linux is the only officially supported development and distribution platform.
**Windows is unsupported.** Judas offers no Windows compatibility, security,
functionality, performance or maintenance guarantees. Official Windows
maintenance and qualification have ended. No future official Windows SDKs or
release packages will be published. Windows-specific bugs may remain unresolved
indefinitely.

Judas previously built and ran on Windows. Earlier technical results remain
valid for their recorded builds and environments. Existing source and instructions
below are available for independent use. Previously published Windows packages
remain available as historical artifacts without current support.

Windows 11 Smart App Control blocked components of the tested
[native source build](https://github.com/SuperReaper1999/Project-Judas/issues/34)
and [unsigned exported game](https://github.com/SuperReaper1999/Project-Judas/issues/36).
Both issues are closed as Not planned. Disabling or weakening Windows security
is neither a supported installation requirement nor a recommendation.

## Build natively

Install Git, Python 3.11+, CMake and Visual Studio's Desktop development with C++.
Use Developer PowerShell. The build script accepts Visual Studio 2022/2026 or
Ninja and builds verified local SDL2/GLM sources with CMake. No dependency
package manager or downloaded metadata-validation executable is needed.

```powershell
./packaging/windows/Build-Windows.ps1 -Channel Experimental -Jobs 2
# With a prepared VS 2026 toolchain:
./packaging/windows/Build-Windows.ps1 -Channel Experimental -Generator 'Visual Studio 18 2026' -Jobs 2
```

The result is `build/windows-native-Experimental/windows-sdk`. `-ReleasePackage` requires
clean Release provenance, not merely successful compilation. `-BuildDirectory`,
`-CompilerLauncher` can be set explicitly;
see [the script](../packaging/windows/Build-Windows.ps1) and
[packaging prerequisites](../packaging/windows/README.md).
Do not run competing memory-intensive builds/VMs on a constrained host.

```powershell
python tools/package_sdk.py verify build/windows-native-Experimental/windows-sdk
python tools/inspect_sdk.py build/windows-native-Experimental/windows-sdk --host-check --system-directory C:/Windows/System32 --output build/windows-native-Experimental/sdk-check.json
```

The SDK has the common tool inventory plus its Windows readiness executable.
Bundled DLL/runtime notices are part of its checked closure. Import/loader
inspection is not minimum-Windows-version, driver or editor behaviour certification.
[MinGW cross-building from Linux](WINDOWS_CROSS_BUILD.md) is a distinct optional
workflow; a cross-build is not native execution.
