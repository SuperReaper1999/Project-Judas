# Check the Android player contract

Choose a disposable package identity and test inputs. Keep package inspection separate from on-device launch. A build alone cannot establish lifecycle or permission handling.

This opt-in test uses the real JudasJS C++ emitter, value runtime and pinned ICU
to link a small standalone Android executable. There is no QuickJS reference,
engine/world adapter, SDL or APK. See the [APK exporter](../../docs/ANDROID.md) for the complete player. A successful ELF audit does not establish device execution,
APKs, gameplay or release qualification.

From the repository root on Linux, use the pinned TypeScript dependency
(`npm ci --prefix tools/verification` or the explicit `JUDAS_TYPESCRIPT`
environment variable), Node, Ninja, CMake, and an installed Android NDK.
The commands below target arm64-v8a at API 26 with NDK r27d:

```sh
out=.cache/android-native-smoke/arm64
python3 tools/workspace_storage.py run -- cmake -S . -B "$out" -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE="$ANDROID_NDK_HOME/build/cmake/android.toolchain.cmake" \
  -DCMAKE_BUILD_TYPE=Release -DANDROID_ABI=arm64-v8a \
  -DANDROID_PLATFORM=android-26 -DANDROID_STL=c++_static \
  -DJUDAS_ANDROID_COMPILED_SMOKE_ONLY=ON
python3 tools/workspace_storage.py run -- cmake --build "$out" \
  --target judas_android_compiled_smoke -j 4
python3 tests/android_native_smoke/Audit.py "$out/judas_android_compiled_smoke" \
  "$ANDROID_NDK_HOME/toolchains/llvm/prebuilt/linux-x86_64/bin"
```

The default configuration cross-builds ICU using the normal Android ICU recipe.
Set `-DJUDAS_ICU_HOST_TOOLS=/absolute/path/to/matching/host/icu/build` to reuse a
matching ICU 76.1 host build, or `-DJUDAS_ANDROID_SMOKE_ICU_PREFIX` to reuse the
matching **Android arm64** ICU installation (not the desktop one).

Optional device smoke, on an authorised disposable Android arm64 test device
with API 26 or higher. Use `adb -s SERIAL` if multiple devices are attached:

```sh
adb push "$out/judas_android_compiled_smoke" /data/local/tmp/judas_android_compiled_smoke
adb shell chmod 700 /data/local/tmp/judas_android_compiled_smoke
adb shell /data/local/tmp/judas_android_compiled_smoke
adb shell rm /data/local/tmp/judas_android_compiled_smoke
```

Expected output is
`Android native JudasJS smoke: [17,"é",true,15,true,true]`. The results check a
typed-array update, ICU normalisation and Unicode regexp, and decimal/scientific
conversion including overflow and underflow.

For a host comparison without a phone, use the Linux
[standalone comparison build](../../docs/judasjs/compiled-projects.md).
With `loop` pointing at that configured directory, run the following under
a C numeric locale. This exercises the two decimal conversion paths and
the fixture with the host compiler. It cannot verify the Android ABI or
the target C library.

```sh
python3 tools/workspace_storage.py run -- cmake -S . -B "$loop" -DJUDAS_CHECK_ANDROID_DECIMAL=ON
python3 tools/workspace_storage.py run -- cmake --build "$loop" --target judas_compiled_check -j2
python3 tools/workspace_storage.py run -- "$loop/judas_compiled_check"
python3 tools/workspace_storage.py run -- node scripts/compiled_differential.mjs "$loop/judas_compiled_check" --replay tests/android_native_smoke/Smoke.js
```

Restore the normal host parser by reconfiguring with
`-DJUDAS_CHECK_ANDROID_DECIMAL=OFF` and rebuilding the checker.

## SDL player cross-link

The installer-free compile fixture can also be linked into the real Android
`libmain.so` (SDL player, engine bindings and compiled JudasJS runtime). Use a
different build directory from the standalone smoke. This exercises the real
player link, but the fixture is **not** an exported game registry. For a
real project APK use the [Android exporter](../../docs/ANDROID.md), which
compiles the project automatically. This check does not prove APK alignment, device startup, or game
behaviour. The post-export native mod loader remains Linux-only.

```sh
out=.cache/android-native-player
mkdir -p "$out"
python3 tools/workspace_storage.py run -- node tests/android_native_smoke/Emit.mjs \
  tests/android_native_smoke/Smoke.js "$out/JudasNativeScript.cpp"
python3 tools/workspace_storage.py run -- cmake -S . -B "$out" -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE="$ANDROID_NDK_HOME/build/cmake/android.toolchain.cmake" \
  -DCMAKE_BUILD_TYPE=Debug -DANDROID_ABI=arm64-v8a \
  -DANDROID_PLATFORM=android-26 -DANDROID_STL=c++_shared \
  -DJUDAS_ANDROID_NATIVE_UNIT="$PWD/$out/JudasNativeScript.cpp"
python3 tools/workspace_storage.py run -- cmake --build "$out" --target main -j 4
python3 tests/android_native_smoke/Audit.py "$out/libmain.so" \
  "$ANDROID_NDK_HOME/toolchains/llvm/prebuilt/linux-x86_64/bin" \
  --link-map "$out/android-native-player.map"
```
