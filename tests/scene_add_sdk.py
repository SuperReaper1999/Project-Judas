"""Create ordinary named-scene objects through the packaged native author."""
import json
import os
from pathlib import Path
import subprocess
import sys


def main(sdk, out):
    out.mkdir(parents=True)
    author = sdk.resolve() / ("judas_scene_author.exe" if os.name == "nt" else "judas_scene_author")

    def run(*args, reject=None):
        result = subprocess.run([author, *map(str, args)], cwd=out, capture_output=True, text=True)
        if reject is None:
            assert result.returncode == 0, (args, result.stderr)
        else:
            assert result.returncode != 0 and reject in result.stderr, (args, result.stderr)
        return result.stdout

    def inspect(scene):
        return json.loads(run("--inspect", "scene", scene))["data"]

    def add(src, dest, id_, name, *options, reject=None):
        return run("--add-object", "scene", src, dest, id_, name, *options, reject=reject)

    def patch(src, dest, operations):
        (out / "operations.json").write_text(json.dumps(operations), encoding="utf-8")
        run("--patch", "scene", src, dest, "operations.json")

    scene = "ordinary.judas"
    run("--create", "scene", scene)
    empty = (out / scene).read_bytes()
    add(scene, "unused.judas", 77, "Root", "--dry-run")
    assert not (out / "unused.judas").exists()
    add(scene, scene, 77, "Root", "--dry-run", "--overwrite")
    add(scene, scene, 77, "Root", reject="destination exists")
    assert (out / scene).read_bytes() == empty
    add(scene, scene, 77, "Root", "--overwrite")
    default = {"position":[0,0,0], "rotation":[1,0,0,0], "scale":[1,1,1]}
    root = {"id":77, "name":"Root", "fields":default}
    initial = inspect(scene)
    assert initial["objects"] == [root] and initial["settings"]["next-id"] == 78

    # Use a quoted UTF-8 display name, non-identity local transform and an ID
    # above 2**53. Compare the native edit and the general patch byte for byte.
    child_id = 9007199254740993
    name = 'Café "west" \\ marker'
    transform = {"position":[-2,3.5,4], "rotation":[0,0,1,0], "scale":[1,2,3]}
    fields = dict(transform, parent=77)
    child = {"id":child_id, "name":name, "fields":fields}
    args = [arg for key, values in transform.items() for arg in ("--" + key, json.dumps(values))]
    patch(scene, "oracle.judas", [
        {"op":"add", "path":"/data/objects/-", "value":child},
        {"op":"replace", "path":"/data/settings/next-id", "value":child_id + 1}
    ])
    before = (out / scene).read_bytes()
    add(scene, "copy.judas", child_id, name, "--parent", 77, *args)
    assert (out / scene).read_bytes() == before
    add(scene, scene, child_id, name, *args, "--parent", 77, "--overwrite")
    for file in (scene, "copy.judas"):
        run("--validate", "scene", file)
        assert (out / file).read_bytes() == (out / "oracle.judas").read_bytes()
        data = inspect(file)
        assert data == {"settings":dict(initial["settings"], **{"next-id":child_id + 1}), "objects":[root, child]}
        assert f"{child_id} / parent -> 77" in run("--references", "scene", file)
    print("PASS typed create, dry run, copy and in-place publication; patch byte parity, exact ID, parent and transform on reopen")

    before = (out / scene).read_bytes()
    for id_, label, opts, reason in (
        (child_id, name, [], "duplicate object id"), (0, "x", [], "nonzero"), ("-2", "x", [], "nonzero"),
        ("77x", "x", [], "nonzero"), (2**64, "x", [], "nonzero"), (2**63 - 1, "x", [], "next-id"),
        (34, " ", [], "blank"), (34, "x\ny", [], "newline"),
        (34, "x", ["--parent", 33], "missing parent"), (34, "x", ["--parent", 34], "cyclic"),
        (34, "x", ["--position", "[1,2]"], "numeric vector"),
        (34, "x", ["--rotation", "[0,true,0,0]"], "numeric vector"),
        (34, "x", ["--rotation", "[0,0,0,0]"], "nonzero squared length"),
        (34, "x", ["--rotation", "[1e36,0,0,0]"], "finite, nonzero squared length"),
        (34, "x", ["--scale", '[1,"2",3]'], "numeric vector"),
        (34, "x", ["--position", "[1,NaN,3]"], "numeric vector"),
        (34, "x", ["--position", "[1,1e100,3]"], "finite numbers"),
        (34, "x", ["--parent", 77, "--parent", 77], "repeated"),
        (34, "x", ["--typo"], "unknown"), (34, "x", ["--position"], "missing")
    ):
        add(scene, scene, id_, label, "--overwrite", *opts, reject=reason)
        assert (out / scene).read_bytes() == before, (id_, label, opts)
    add(scene, "copy.judas", 34, "x", "--parent", 33, "--overwrite", reject="missing parent")
    assert (out / "copy.judas").read_bytes() == before
    run("--convert", "scene", scene, "old.judas", "legacy")
    legacy = (out / "old.judas").read_bytes()
    add("old.judas", "old.judas", 34, "x", "--overwrite", reject="--convert")
    assert (out / "old.judas").read_bytes() == legacy
    print("PASS rejected IDs, names, numeric vectors, reference cycles, missing parents and malformed requests preserve files")

    # A dormant prefab mapping reserves 42 even though no live object has it.
    # An unclaimed lower ID is usable without lowering the allocator watermark.
    mapping = {"prefab.root":77, "prefab.source":1, "prefab.asset":"a"*32,
               "prefab.ids":'2 "1" "77" "2" "42"', "prefab.overrides":"0"}
    patch(scene, "mapped.judas", [{"op":"add", "path":"/data/objects/0/fields/" + key, "value":value}
                                  for key, value in mapping.items()])
    mapped = (out / "mapped.judas").read_bytes()
    add("mapped.judas", "mapped.judas", 42, "Root", "--overwrite", reject="reserved by a prefab")
    assert (out / "mapped.judas").read_bytes() == mapped
    add("mapped.judas", "gap.judas", 41, "Root")
    gap = inspect("gap.judas")
    assert gap["settings"]["next-id"] == child_id + 1 and gap["objects"][-1]["id"] == 41
    add(scene, "limit.judas", 2**63 - 2, "Last representable successor")
    assert inspect("limit.judas")["settings"]["next-id"] == 2**63 - 1
    print("PASS free and prefab-reserved gaps, duplicate display names and representable next-id boundary")


if __name__ == "__main__":
    if len(sys.argv) != 3:
        raise SystemExit("usage: scene_add_sdk.py PACKAGED_SDK FRESH_OUTPUT_DIRECTORY")
    main(Path(sys.argv[1]), Path(sys.argv[2]))
