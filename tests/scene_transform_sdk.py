"""Source-hidden SDK smoke and negative controls for tools/scene_transform.py."""

import json
from pathlib import Path
import subprocess
import sys


def run(command, *, success=True):
    result = subprocess.run(command, capture_output=True, text=True)
    if (result.returncode == 0) != success:
        raise AssertionError(f"unexpected result for {command}:\n{result.stdout}\n{result.stderr}")
    return result


def main(sdk, output):
    sdk = sdk.resolve()
    output.mkdir(parents=True)
    author = sdk / "judas_scene_author"
    helper = sdk / "tools/scene_transform.py"
    assert author.is_file() and helper.is_file(), "SDK is missing scene transform tools"
    scene = output / "probe.judas"
    patch = output / "add-object.json"
    run([author, "--create", "scene", scene])
    patch.write_text(json.dumps([{
        "op": "add", "path": "/data/objects/-",
        "value": {"id": 77, "name": "Probe", "fields": {
            "position": [1, 2, 3], "rotation": [0, 0, 1, 0], "scale": [1, 2, 3]
        }}
    }]) + "\n", encoding="utf-8")
    run([author, "--patch", "scene", scene, scene, patch, "--overwrite"])

    def inspect(path):
        return json.loads(run([sys.executable, helper, "inspect", path, "--object-id", "77"]).stdout)

    expected = {"id": 77, "name": "Probe", "position": [1, 2, 3],
                "rotation_wxyz": [0, 0, 1, 0], "scale": [1, 2, 3]}
    assert inspect(scene) == expected
    run([sys.executable, helper, "set-position", scene, "--object-id", "77", "-4", "5.5", "0"])
    expected["position"] = [-4.0, 5.5, 0.0]
    assert inspect(scene) == expected
    run([author, "--validate", "scene", scene])

    before = scene.read_bytes()
    for object_id, x in (("999", "1"), ("77", "nan"), ("77", "inf"), ("77", "1e100")):
        run([sys.executable, helper, "set-position", scene, "--object-id", object_id, x, "2", "3"],
            success=False)
        assert scene.read_bytes() == before, f"invalid request {object_id}/{x} changed the scene"

    legacy = output / "legacy.judas"
    run([author, "--convert", "scene", scene, legacy, "legacy"])
    before = legacy.read_bytes()
    assert inspect(legacy) == expected
    error = run([sys.executable, helper, "set-position", legacy, "--object-id", "77", "1", "2", "3"],
                success=False)
    assert "--convert" in error.stderr and legacy.read_bytes() == before
    print("PASS position only, stable ID, legacy inspection and no-write controls")


if __name__ == "__main__":
    if len(sys.argv) != 3:
        raise SystemExit("usage: scene_transform_sdk.py PACKAGED_SDK FRESH_OUTPUT_DIRECTORY")
    main(Path(sys.argv[1]), Path(sys.argv[2]))
