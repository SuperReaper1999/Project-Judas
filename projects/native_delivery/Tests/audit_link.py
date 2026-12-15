"""Audit a Linux Release player before stripping or reconfiguring its build."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import subprocess

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("build", type=Path)
parser.add_argument("exported_player", type=Path)
parser.add_argument("--desktop", action="store_true", help="Audit the separate desktop export link target")
parser.add_argument("--objects", action="store_true", help="Check the compiled object profile and shared C++ scheduler")
args = parser.parse_args()
player = args.build / ("judas_compiled_player" if args.desktop else "judas")
link_map = args.build / ("judas-compiled.map" if args.desktop else "judas-native.map")


def require(condition, message):
    if not condition:
        raise SystemExit(message)


def inspect(*command):
    return subprocess.check_output(command, text=True)


def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


# An installed SDK ships audited archive inputs and a hash-checked
# link plan. Unlike the build tree it does not retain generated objects.
kit = args.build / "share/judas/player"
if args.desktop and (args.build / "SDK_MANIFEST.json").is_file():
    player = args.exported_player
    receipt = json.loads((player.parent / "BUILD_PROVENANCE.json").read_text())
    identity = json.loads((args.build / "BUILD_INFO.json").read_text())
    require(receipt["runtime_sha256"] == digest(player) and
            receipt["exporter"] == receipt["runtime"] == identity, "Incorrect SDK player identity")
    plan = json.loads((kit / "link.json").read_text())
    require("libjudas_native_engine.a" in plan["args"], "Missing native player archive")
    for name in plan["args"]:
        if name.endswith((".o", ".a")):
            path = kit / name
            key = str(path.relative_to(args.build))
            require(digest(path) == plan["hashes"][key], "Changed SDK link input " + name)
    engine = kit / "libjudas_native_engine.a"
    members = inspect("ar", "t", engine)
    symbols = inspect("nm", "-C", player)
    for name in ("ScriptSystem.cpp.o", "BindingAdapter.cpp.o", "Values.cpp.o", "JudasCompiledLibrary.cpp.o"):
        require(name in members, "Missing archive member " + name)
    for name in ("ScriptSystem::Fixed(", "JudasCompiled::projectModules()", "JudasCompiled::buildLibrary(",
                 "JudasCompiled::Context::invoke("):
        require(name in symbols, "Missing compiled implementation " + name)
    for text in (json.dumps(plan["args"]), members, symbols, inspect("readelf", "-d", player)):
        require(not re.search(r"quickjs|libjudas_engine\.a|NativeGuard\.cpp\.o|DesktopHost\.cpp\.o|"
                              r"DesktopDebugger\.cpp\.o|NativeDebugHook|DebugActivation::point|"
                              r"JS_(?:NewRuntime|NewContext|Eval|FreeRuntime|ParseJSON|ResolveModule|ReadObject|WriteObject)",
                              text, re.I), "Unexpected source host or interpreter input in SDK player")
    print("PASS installed link plan, archive, symbols, dynamic dependencies and receipt", digest(player))
    raise SystemExit(0)

identity = digest(player)
require(identity == digest(args.exported_player), "Packaged player differs from build")
mapping = link_map.read_text()
inputs = [line for line in mapping.splitlines() if line.startswith("LOAD ")]
members = inspect("ar", "t", args.build / "libjudas_native_engine.a")
symbols = inspect("nm", "-C", player)
dynamic = inspect("readelf", "-d", player)
if args.objects or args.desktop:
    for expected in ("ScriptSystem.cpp.o", "BindingAdapter.cpp.o", "Values.cpp.o", "JudasCompiledLibrary.cpp.o"):
        require(expected in members and expected in mapping, "Compiled backend missing " + expected)
    for symbol in ("JudasCompiled::projectModules()", "JudasCompiled::buildLibrary(", "JudasCompiled::Context::invoke("):
        require(symbol in symbols, "Missing compiled implementation " + symbol)
    # Source-host bookkeeping in the shared runtime never puts interactive
    # statement probes, inspectors or the module loader in a fixed game.
    for name in ("DesktopDebugger.cpp.o", "DesktopHost.cpp.o", "NativeDebugHook", "DebugActivation::point"):
        require(name not in mapping and name not in symbols, "Source-host debugger code in export: " + name)
    if args.desktop:
        game = args.build / "CMakeFiles/judas_compiled_player.dir/JudasGameScript.cpp.o"
        game_symbols = inspect("nm", "-C", game)
        require("DebugActivation" not in game_symbols and "DebugSession" not in game_symbols,
                "Interactive debugger probes in generated game object")
    # Verify the scheduler in the archive came from the compiled target.
    compiled = args.build / "CMakeFiles/judas_compiled_scripts.dir/src/ScriptSystem.cpp.o"
    archived = subprocess.check_output(["ar", "p", args.build / "libjudas_native_engine.a", "ScriptSystem.cpp.o"])
    require(archived == compiled.read_bytes(), "Unexpected script scheduler object")
    require("JS_NewRuntime" not in inspect("nm", "-C", compiled), "VM-dependent script scheduler")
else:
    require("StandaloneScripts.cpp.o" in members and "StandaloneScripts.cpp.o" in mapping,
            "Standalone backend missing from archive or link map")
require("ScriptSystem::Fixed(" in symbols, "Missing player symbols, audit before stripping")
for expected in ("libjudas_native_engine.a", "JudasGameScript.cpp.o" if args.desktop else "JudasNativeScript.cpp.o"):
    require(any(line.endswith(expected) for line in inputs), "Missing link input " + expected)
for label, data in (("map", mapping), ("archive", members), ("symbols", symbols),
                    ("dynamic dependencies", dynamic)):
    if not (args.objects or args.desktop):
        require("ScriptSystem.cpp.o" not in data, "Unexpected mixed scheduler in " + label)
    match = re.search(r"quickjs|libjudas_engine\.a|NativeGuard\.cpp\.o|"
                      r"JS_(?:NewRuntime|NewContext|Eval|FreeRuntime|ParseJSON|ResolveModule|ReadObject|WriteObject)", data, re.I)
    require(not match, f"Unexpected {label} entry {match and match.group()}")
print("Player SHA-256", identity)
print(*inputs, sep="\n")
print("PASS standalone link map, engine members, symbols, dynamic dependencies and package")
