"""Audit a Linux Release player before stripping or reconfiguring its build."""
import argparse
import hashlib
from pathlib import Path
import re
import subprocess

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("build", type=Path)
parser.add_argument("exported_player", type=Path)
args = parser.parse_args()
player = args.build / "judas"
link_map = args.build / "judas-native.map"


def require(condition, message):
    if not condition:
        raise SystemExit(message)


def inspect(*command):
    return subprocess.check_output(command, text=True)


def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


identity = digest(player)
require(identity == digest(args.exported_player), "Packaged player differs from build")
mapping = link_map.read_text()
inputs = [line for line in mapping.splitlines() if line.startswith("LOAD ")]
members = inspect("ar", "t", args.build / "libjudas_native_engine.a")
symbols = inspect("nm", "-C", player)
dynamic = inspect("readelf", "-d", player)
require("StandaloneScripts.cpp.o" in members and "StandaloneScripts.cpp.o" in mapping,
        "Standalone backend missing from archive or link map")
require("ScriptSystem::Fixed(" in symbols, "Missing player symbols, audit before stripping")
for expected in ("libjudas_native_engine.a", "JudasNativeScript.cpp.o"):
    require(any(line.endswith(expected) for line in inputs), "Missing link input " + expected)
for label, data in (("map", mapping), ("archive", members), ("symbols", symbols),
                    ("dynamic dependencies", dynamic)):
    match = re.search(r"quickjs|libjudas_engine\.a|ScriptSystem\.cpp\.o|NativeGuard\.cpp\.o|"
                      r"JS_(?:NewRuntime|NewContext|Eval|FreeRuntime|ParseJSON)", data, re.I)
    require(not match, f"Unexpected {label} entry {match and match.group()}")
print("Player SHA-256", identity)
print(*inputs, sep="\n")
print("PASS standalone link map, engine members, symbols, dynamic dependencies and package")
