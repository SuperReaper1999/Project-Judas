"""Audit a Linux Ninja native desktop graph and its unstripped Release executables."""
import argparse
import json
from pathlib import Path
import re
import shlex
import subprocess

from compiled_matrix import REPO, digest
from player_trace import require


VM = re.compile(r"quickjs|libjudas_engine\.a|NativeGuard\.cpp\.o|"
                r"JS_(?:NewRuntime|NewContext|Eval|FreeRuntime|ParseJSON|ResolveModule|ReadObject|WriteObject)", re.I)


def inspect(*args):
    return subprocess.check_output(args, text=True, timeout=120)


def check(label, text):
    match = VM.search(text)
    require(not match, f"Unexpected dependency in {label}: {match and match.group()}")


def graph(build, tools):
    targets = inspect("ninja", "-C", build, "-t", "targets", "all")
    require("judas_desktop_tools:" in targets, "Missing desktop SDK target")
    for target in ("judas_quickjs", "judas_editor_mixed", "judas_script_vm_benchmark"):
        require(f"{target}:" not in targets, "Unexpected mixed target " + target)
    if "judas_compiled_check:" in targets:
        check("standalone validation", inspect("ninja", "-C", build, "-t", "commands", "judas_compiled_check"))
    check("default build", inspect("ninja", "-C", build, "-t", "commands", "all"))
    commands = inspect("ninja", "-C", build, "-t", "commands", "judas_desktop_tools")
    check("public desktop tools", commands)
    require("JudasBindingProbes" not in commands, "Private binding probes reached a desktop tool")
    links = {}
    for line in commands.splitlines():
        if " -o judas" not in line:
            continue
        args = shlex.split(line)
        name = args[args.index("-o") + 1]
        if name in tools:
            require(name not in links, "Duplicate link for " + name)
            require("libjudas_native_engine.a" in args and
                    any(arg.endswith("/DesktopHost.cpp.o") for arg in args), "Wrong engine for " + name)
            links[name] = line
    require(set(links) == set(tools), f"Missing desktop link commands: {set(tools) - set(links)}")
    return links


def audit_archive(build):
    archive = build / "libjudas_native_engine.a"
    members = inspect("ar", "t", archive)
    check(archive, members)
    require("JudasBindingProbes" not in members, "Private binding probes reached the engine archive")
    for member in ("ScriptSystem.cpp.o", "Values.cpp.o", "BindingAdapter.cpp.o"):
        require(members.splitlines().count(member) == 1, "Missing or duplicate " + member)
    return archive


def audit_binary(binary, host=True):
    symbols = inspect("nm", "-C", binary)
    check(binary.name + " symbols", symbols)
    check(binary.name + " dynamic dependencies", inspect("readelf", "-d", binary))
    if host:
        require("EnableNativePlay()" in symbols and "JudasCompiled::projectModules()" in symbols,
                "Missing desktop host symbols in " + binary.name)


def audit(build, selected):
    tools = json.loads((REPO / "packaging/sdk-inventory.json").read_text())["tools"]
    require(set(selected) <= set(tools), "Unknown desktop tool")
    links = graph(build, tools)
    expected = json.loads((build / "judas-build-info-Release.json").read_text())
    archive = audit_archive(build)
    proof = {"build": expected, "archive": digest(archive), "links": links, "binaries": {}}
    for name in selected or tools:
        binary = build / name
        info = json.loads(inspect(binary, "--build-info-json"))
        require(all(info.get(k) == v for k, v in expected.items()), "Stale build identity for " + name)
        audit_binary(binary)
        proof["binaries"][name] = digest(binary)
    return proof


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path)
    parser.add_argument("--tool", action="append", default=[], help="Restrict binary checks, always audit all links")
    args = parser.parse_args()
    print(json.dumps(audit(args.build.resolve(), args.tool), indent=2))
