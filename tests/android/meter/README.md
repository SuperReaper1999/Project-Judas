# Test a foreground level meter

Use the host fixture before testing on a consenting device. A host callback can verify value handling but cannot establish microphone permission or real input.

Run from the repository root with JDK 17+, Node and the verification dependencies
(`npm ci --prefix tools/verification`).

```sh
python3 tools/workspace_storage.py run -- python3 tests/android/meter/host.py
python3 tools/workspace_storage.py run -- node tests/android/meter/fixture.mjs
```

The Java harness compiles JudasAccess and JudasMicrophone unchanged with fake
Android services, controls and an in-memory synthetic signal. It exercises the
scheduler with a frozen Android clock to test the independent timeout. The
Node harness runs Meter.js with the actual JS wrappers and a simulated bridge
and HUD, then emits native code. Neither test accesses a microphone.

For a game, attach Meter.js to a behaviour with a HUD document named `meter`,
buttons `measure` and `stop`, and a text label `level`. The bar uses a square-root
display curve. Declare `microphone` for the Android build. Keep ordinary game
controls usable without this optional meter.

Device qualification requires a consenting tester. Check first launch and
resume remain silent, denial, cancellation, foreground confirmation, changing
levels from a non-speech test tone, both stop controls, the five-second limit,
focus loss, pause and revocation. Verify the OS microphone indicator ends and
no new session starts without fresh confirmation. Check portrait, landscape
and system insets. The host checks cannot establish these device behaviours.
