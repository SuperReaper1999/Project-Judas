#!/usr/bin/env python3
"""Inspect or update one scene object's translation through judas_scene_author."""

import argparse
import json
import math
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile


def scene_author_path(explicit):
    if explicit:
        return str(explicit)
    root = Path(__file__).resolve().parent.parent
    for name in ("judas_scene_author.exe", "judas_scene_author") if os.name == "nt" else ("judas_scene_author",):
        sibling = root / name
        if sibling.is_file():
            return str(sibling)
    found = shutil.which("judas_scene_author")
    if found:
        return found
    raise ValueError("cannot find judas_scene_author beside this script or on PATH")


def run_author(author, args):
    result = subprocess.run([author, *map(str, args)], capture_output=True, text=True)
    if result.returncode:
        message = result.stderr.strip() or result.stdout.strip() or "scene authoring command failed"
        raise ValueError(message)
    return result.stdout


def scene_data(author, scene_path):
    document = json.loads(run_author(author, ("--inspect", "scene", scene_path)))
    if document.get("kind") != "scene" or document.get("schema") != 1:
        raise ValueError("scene author returned an unsupported named document")
    data = document.get("data")
    if not isinstance(data, dict) or not isinstance(data.get("objects"), list):
        raise ValueError("scene author returned no object list")
    return data


def find_object(data, object_id):
    matches = [i for i, item in enumerate(data["objects"])
               if isinstance(item, dict) and str(item.get("id")) == object_id]
    if not matches:
        raise ValueError(f"scene object ID not found: {object_id}")
    if len(matches) != 1:
        raise ValueError(f"scene object ID is ambiguous: {object_id}")
    index = matches[0]
    item = data["objects"][index]
    fields = item.get("fields", {})
    if not isinstance(fields, dict):
        raise ValueError(f"scene object {object_id} has invalid fields")
    return index, item, fields


def position_value(value):
    if (not isinstance(value, list) or len(value) != 3 or
            any(isinstance(v, bool) or not isinstance(v, (int, float)) or not math.isfinite(v)
                for v in value)):
        raise ValueError("scene position is not a finite three-number vector")
    return value


def inspect(args, author):
    data = scene_data(author, args.scene)
    _, item, fields = find_object(data, args.object_id)
    position = position_value(fields["position"]) if "position" in fields else [0.0, 0.0, 0.0]
    result = {"id": item["id"], "name": item.get("name", ""),
              "position": position,
              "rotation_wxyz": fields.get("rotation", [1.0, 0.0, 0.0, 0.0]),
              "scale": fields.get("scale", [1.0, 1.0, 1.0])}
    print(json.dumps(result, indent=2, ensure_ascii=False))


def set_position(args, author):
    # The native patch command always writes named JSON. Never silently convert
    # an existing positional scene while changing a single property.
    with args.scene.open("rb") as source:
        for line in source:
            if line.strip(b" \t\r\n"):
                if not line.lstrip(b" \t\r\n").startswith(b"{"):
                    raise ValueError("set-position requires a named scene. First use "
                                     "judas_scene_author --convert scene INPUT COPY named")
                break
    data = scene_data(author, args.scene)
    index, item, fields = find_object(data, args.object_id)
    values = list(args.position)
    if any(not math.isfinite(value) for value in values):
        raise ValueError("position values must be finite numbers")
    pointer = f"/data/objects/{index}"
    if "fields" not in item:
        operation = "add"
        patch_path = pointer + "/fields"
        patch_value = {"position": values}
    else:
        operation = "replace" if "position" in fields else "add"
        patch_path = pointer + "/fields/position"
        patch_value = values
    patch = [
        {"op": "test", "path": pointer + "/id", "value": item["id"]},
        {"op": operation, "path": patch_path, "value": patch_value},
    ]
    with tempfile.NamedTemporaryFile(mode="w", encoding="utf-8", suffix=".json", delete=False) as stream:
        patch_path = Path(stream.name)
        json.dump(patch, stream, ensure_ascii=False, allow_nan=False)
        stream.write("\n")
    try:
        run_author(author, ("--patch", "scene", args.scene, args.scene, patch_path, "--overwrite"))
    finally:
        patch_path.unlink(missing_ok=True)
    print(f"updated scene object {item['id']} position")


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--scene-author", type=Path,
                        help="explicit judas_scene_author path (defaults to this SDK's sibling tool or PATH)")
    commands = parser.add_subparsers(dest="command", required=True)
    for name in ("inspect", "set-position"):
        command = commands.add_parser(name)
        command.add_argument("scene", type=Path)
        command.add_argument("--object-id", required=True,
                             help="stable numeric scene object ID, not its display name")
    commands.choices["set-position"].add_argument("position", nargs=3, type=float, metavar=("X", "Y", "Z"))
    args = parser.parse_args(argv)
    try:
        author = scene_author_path(args.scene_author)
        if args.command == "inspect":
            inspect(args, author)
        else:
            set_position(args, author)
    except (OSError, ValueError, json.JSONDecodeError, subprocess.SubprocessError) as error:
        print(f"scene_transform: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
