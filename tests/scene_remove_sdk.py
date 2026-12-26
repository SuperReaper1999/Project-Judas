"""Exercise stable-ID removal through a packaged judas_scene_author."""
import json
import os
from pathlib import Path
import subprocess
import sys


def main(sdk, output):
    author = sdk.resolve() / ("judas_scene_author.exe" if os.name == "nt" else "judas_scene_author")
    output.mkdir(parents=True)
    scene = "probe.judas"

    def run(*args, reject=None):
        result = subprocess.run([author, *map(str, args)], cwd=output, capture_output=True, text=True)
        if reject is None:
            assert result.returncode == 0, (args, result.stderr)
        else:
            assert result.returncode != 0 and reject in result.stderr, (args, result.stderr)
        return result.stdout

    def inspect(file):
        return json.loads(run("--inspect", "scene", file))

    def patch(operations, dest=scene):
        (output / "patch.json").write_text(json.dumps(operations), encoding="utf-8")
        run("--patch", "scene", scene, dest, "patch.json", "--overwrite")

    run("--create", "scene", scene)

    def template(component):
        path = component + ".judas"
        run("--object-template", component, "Probe", "./" + path)
        return inspect(path)["data"]["objects"][0]

    # Adjacent IDs above binary64 precision and identical display names. The
    # referenced camera and the parent must survive the leaf removal.
    camera = template("camera")
    parent = template("render")
    leaf = template("empty")
    camera["id"] = 31
    parent["id"] = 9007199254740992
    leaf["id"] = parent["id"] + 1
    parent["fields"]["render.texture-camera"] = camera["id"]
    leaf["fields"]["parent"] = parent["id"]
    patch([{"op": "add", "path": "/data/objects/-", "value": obj} for obj in (parent, leaf, camera)])
    before = (output / scene).read_bytes()
    original = inspect(scene)

    def remove(target, dest=scene, *flags, reject=None):
        return run("--remove-object", "scene", scene, dest, target, *flags, reject=reject)

    for target, reason in ((parent["id"], "missing parent"), (camera["id"], "references no camera"),
                           (49, "ID not found"), ("18446744073709551615", "ID not found"),
                           ("0", "nonzero"), ("-1", "nonzero"), ("", "nonzero"),
                           ("1.0", "nonzero"), ("31x", "nonzero"), ("18446744073709551616", "nonzero")):
        remove(target, scene, "--overwrite", reject=reason)
        assert (output / scene).read_bytes() == before, target
    other = output / "review.judas"
    other.write_bytes(before)
    remove(parent["id"], other, "--overwrite", reject="missing parent")
    assert other.read_bytes() == before
    remove(leaf["id"], scene, reject="destination exists")
    remove(leaf["id"], scene, "--overwrite", "--typo", reject="unknown remove-object option")
    remove(leaf["id"], scene, "--dry-run")
    assert (output / scene).read_bytes() == before
    remove(leaf["id"], "unused.judas", "--dry-run")
    assert not (output / "unused.judas").exists()
    run("--convert", "scene", scene, "legacy.judas", "legacy")
    legacy = (output / "legacy.judas").read_bytes()
    run("--remove-object", "scene", "legacy.judas", "legacy.judas", leaf["id"], "--overwrite", reject="--convert")
    assert (output / "legacy.judas").read_bytes() == legacy
    print("PASS invalid IDs, missing IDs, hierarchy, camera reference, existing output, flags and dry run")

    # The pre-existing --patch contract is an independent oracle for the
    # surviving records, their order, next-id and normalized output bytes.
    patch([{"op": "test", "path": "/data/objects/1/id", "value": leaf["id"]},
           {"op": "remove", "path": "/data/objects/1"}], "expected.judas")
    remove(leaf["id"], "copy.judas")
    assert (output / scene).read_bytes() == before
    remove(leaf["id"], scene, "--overwrite")
    for path in (scene, "copy.judas"):
        run("--validate", "scene", path)
        assert (output / path).read_bytes() == (output / "expected.judas").read_bytes()
        saved = inspect(path)
        expected = original["data"]["objects"]
        assert saved["data"]["objects"] == [expected[0], expected[2]]
        assert saved["data"]["settings"] == original["data"]["settings"]
    assert f'{parent["id"]} / textureCamera -> {camera["id"]}' in run("--references", "scene", scene)
    after = (output / scene).read_bytes()
    remove(leaf["id"], scene, "--overwrite", reject="ID not found")
    assert (output / scene).read_bytes() == after
    remove(parent["id"], scene, "--overwrite")
    remove(camera["id"], scene, "--overwrite")
    assert inspect(scene)["data"] == {"objects": [], "settings": original["data"]["settings"]}
    print("PASS stable-ID copy and in-place removal, native patch parity, reopen and retry")


if __name__ == "__main__":
    if len(sys.argv) != 3:
        raise SystemExit("usage: scene_remove_sdk.py PACKAGED_SDK FRESH_OUTPUT_DIRECTORY")
    main(Path(sys.argv[1]), Path(sys.argv[2]))
