#!/usr/bin/env python3
"""Stage/verify a native Judas SDK without Git, network access or third-party Python packages.

The inventory is shared with CMake. Build artifacts, current developer docs and
required native DLLs are copied. Unrelated full game projects and historical research are not
SDK payloads; small editable learning projects are explicitly inventoried.
Manifests detect accidental omissions/corruption, not malicious replacement.
"""

import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shlex
import shutil
import subprocess
import sys
import tempfile
import threading
import time
from urllib.parse import quote, unquote, urlsplit

ROOT = Path(__file__).resolve().parents[1]
MANIFEST = "SDK_MANIFEST.json"
CHECKSUMS = "SHA256SUMS"
VULKAN_NOTICES = Path("third_party/vulkan")
NATIVE_TEST_SUFFIX = "-native-test"
IDENTITY_FIELDS = (
    "schema", "version", "maturity", "channel", "build_id", "source_revision",
    "source_tree", "source_dirty", "source_fingerprint", "source_origin",
    "source_untracked_count", "source_untracked_fingerprint",
    "platform", "architecture", "configuration", "compiler", "compiler_version",
)


def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def read_json(path):
    with path.open(encoding="utf-8") as stream:
        return json.load(stream)


def identity(path, release=False):
    return validate_identity(read_json(path), release=release, origin=str(path))


def validate_identity(value, release=False, origin="build identity"):
    missing = set(IDENTITY_FIELDS) - value.keys()
    if missing or value.get("schema") != 1:
        raise ValueError(f"Invalid build identity {origin}; missing {sorted(missing)}")
    if any(not isinstance(value[field], str) for field in IDENTITY_FIELDS if field not in ("schema", "source_dirty", "source_untracked_count")):
        raise ValueError("Build identity fields must use their declared string/Boolean types")
    if "vulkan" in value and not isinstance(value["vulkan"], bool):
        raise ValueError("Build identity vulkan must be Boolean")
    if value["channel"] not in ("Alpha", "Beta", "Experimental", "Stable", "Local"):
        raise ValueError("Unknown build channel")
    if release and value["build_id"].endswith(NATIVE_TEST_SUFFIX):
        raise ValueError("The obsolete native test SDK cannot be used for a release")
    if not isinstance(value["source_dirty"], bool):
        raise ValueError("Build identity source_dirty must be Boolean")
    if type(value["source_untracked_count"]) is not int or value["source_untracked_count"] < 0:
        raise ValueError("Build identity source_untracked_count must be a nonnegative integer")
    if not re.fullmatch(r"[0-9a-f]{64}", value["source_untracked_fingerprint"]):
        raise ValueError("Build identity source_untracked_fingerprint must be a SHA-256")
    if release and (value["source_origin"] not in ("git", "archive") or value["source_dirty"] or
                    value["source_untracked_count"] != 0 or
                    value["configuration"] != "Release" or value["channel"] == "Local" or
                    not re.fullmatch(r"[0-9a-f]{40}", value["source_revision"]) or
                    not re.fullmatch(r"[0-9a-f]{40}", value["source_tree"]) or
                    not re.fullmatch(r"[0-9a-f]{64}", value["source_fingerprint"])):
        raise ValueError("Release SDK requires clean Git/archive provenance with no untracked build inputs, Release configuration and Alpha/Beta/Experimental/Stable channel; checkpoint inputs or build a verified source archive")
    if release and value["channel"] in ("Alpha", "Beta", "Stable") and value["maturity"] != value["channel"].lower():
        raise ValueError("Build maturity disagrees with release channel; Alpha is not Stable")
    return value


def probe_identity(executable, timeout=10, limit=16384):
    """Read a native identity with bounded time and bounded captured memory on Windows/Linux."""
    child = subprocess.Popen([str(executable), "--build-info-json"], stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    done = threading.Event()
    captured = bytearray()
    started = time.monotonic()

    def read():
        try:
            while True:
                block = child.stdout.read(min(4096, limit + 1 - len(captured)))
                if not block:
                    break
                captured.extend(block)
                if len(captured) > limit:
                    break
        finally:
            done.set()

    reader = threading.Thread(target=read, daemon=True)
    reader.start()
    try:
        if not done.wait(timeout):
            raise ValueError(f"Tool identity probe timed out: {executable}")
        if len(captured) > limit:
            raise ValueError(f"Tool identity output exceeds {limit} bytes: {executable}")
        if child.wait(timeout=max(.01, timeout - (time.monotonic() - started))) != 0:
            raise ValueError(f"Tool identity probe failed: {executable}")
        return json.loads(captured.decode("utf-8"))
    finally:
        if child.poll() is None:
            child.kill()
            child.wait()
        reader.join(timeout=1)
        child.stdout.close()


def relative_path(value):
    if not isinstance(value, str):
        raise ValueError("Inventory/manifest paths must be strings")
    path = Path(value)
    if not value or value.startswith("/") or path.is_absolute() or ".." in path.parts or "\\" in value or ":" in value:
        raise ValueError(f"Unsafe inventory/manifest path: {value!r}")
    return path


def inventory(path):
    value = read_json(path)
    if value.get("schema") != 1:
        raise ValueError("Unsupported SDK inventory schema")
    tools = value["tools"] + value["windows_tools"]
    if len(tools) != len(set(tools)) or any(not t.startswith("judas") or not t.replace("_", "").isalnum() for t in tools):
        raise ValueError("Invalid or duplicate SDK tool name")
    for name in value["files"] + value["directories"] + [value["current_markdown"]] + value.get("excluded_markdown", []) + value.get("source_only_projects", []):
        relative_path(name)
    for name in value.get("source_only_projects", []):
        if len(Path(name).parts) != 2 or Path(name).parts[0] != "projects" or name in value["directories"]:
            raise ValueError("Source-only projects must be distinct explicit projects/NAME roots")
    return value


def file_records(directory):
    records = []
    for path in sorted(directory.rglob("*"), key=lambda value: value.relative_to(directory).as_posix()):
        if path.is_symlink():
            raise ValueError(f"SDK symlinks are not supported: {path}")
        if path.is_file() and path.relative_to(directory).as_posix() not in (MANIFEST, CHECKSUMS):
            records.append({"path": path.relative_to(directory).as_posix(),
                            "bytes": path.stat().st_size, "sha256": digest(path)})
    return records


def vulkan_notices(directory):
    provenance = read_json(directory / "PROVENANCE.json")
    components = provenance.get("components", {})
    required = {"glslang", "spirv-tools"}
    if provenance.get("schema") != 1 or not isinstance(components, dict) or set(components) != required:
        raise ValueError("Vulkan compiler provenance must identify glslang and SPIR-V Tools")
    for name, record in components.items():
        if not isinstance(record, dict) or not all(isinstance(record.get(key), str) and record[key].strip()
                   for key in ("version", "source", "licence")):
            raise ValueError(f"Incomplete Vulkan compiler provenance: {name}")
        licence = relative_path(record["licence"])
        if not (directory / licence).is_file() or not (directory / licence).stat().st_size:
            raise ValueError(f"Missing Vulkan compiler licence: {name}")


def audited_player_link(build, audit):
    """Require the actual compiler invocation from this build's audited Ninja graph."""
    recorded = build / "player-link.json"
    command = read_json(recorded)
    args = shlex.split(audit["links"]["judas"])
    index = args.index("--record")
    if Path(args[index + 1]) != recorded or command != args[index + 2:args.index("&&", index)]:
        raise ValueError("Stale or different compiled player link. Rebuild judas before staging")
    return command


def install_native_player(build, root, command):
    """Stage only fixed-player inputs from the recorded native tool link."""
    if not isinstance(command, list) or not command or not all(isinstance(arg, str) and arg for arg in command):
        raise ValueError('Invalid player link command')
    kit = root / 'share/judas/player'
    kit.mkdir()
    args, inputs, skipped = [], {}, set()
    command = iter(command)
    compiler = next(command)
    for item in command:
        if item == '-o':
            if not next(command, None):
                raise ValueError('Missing player link output')
            continue
        if item == '-Wl,--export-dynamic-symbol=*13JudasCompiled*':
            args.append(item)
            continue
        if item.startswith(('-Wl,--dependency-file=', '-Wl,--export-dynamic-symbol=')):
            continue
        path = Path(item)
        if path.name in ('DesktopHost.cpp.o', 'DesktopDebugger.cpp.o'):
            skipped.add(path.name)
            continue
        if path.suffix in ('.a', '.o'):
            source = (build / path).resolve(strict=True)
            if path.name in inputs and inputs[path.name] != source:
                raise ValueError('Ambiguous link input: ' + item)
            inputs[path.name] = source
            args.append(path.name)
        elif '/' not in item and (item.startswith(('-l', '-O', '-D', '-f', '-m')) or item == '-pthread'):
            args.append(item)
        elif path.is_absolute() and '.so' in path.suffixes and path.is_relative_to('/usr/lib'):
            args.append(item)
        else:
            raise ValueError('Unsupported portable link input: ' + item)
    if len(skipped) != 2 or not {'main.cpp.o', 'libjudas_native_engine.a'} <= inputs.keys():
        raise ValueError('Incomplete installed runtime link')
    if any('quickjs' in arg.lower() or arg == 'libjudas_engine.a' for arg in args):
        raise ValueError('Interpreter dependency in installed runtime')
    for name, source in inputs.items():
        shutil.copyfile(source, kit / name)
    files = [p for p in (root / 'share/judas').rglob('*') if p.is_file()]
    hashes = {str(p.relative_to(root)): digest(p) for p in files}
    (kit / 'link.json').write_text(json.dumps(dict(compiler=compiler, args=args, hashes=hashes), indent=2))


def editor_plugin_files(spec):
    # Older SDK inventories predate the editor extension surface.
    if "editor_plugin_kit" not in spec:
        return {}
    if spec["editor_plugin_kit"] != 1:
        raise ValueError("Unknown editor plugin development kit")
    base = "share/judas/editor-plugin/v1/"
    files = {"include/JudasEditorPlugin.h": "src/editor/JudasEditorPlugin.h",
             "bundle.py": "tools/editor-plugin/bundle.py"}
    for sample in ("Counter", "Review", "Audio", "Drop", "Process", "Room", "PhysicsRoom", "Palette", "Lift", "Outdoor", "Routes", "GameBuilder"):
        files[f"examples/{sample}.c"] = f"tools/editor-plugin/{sample}.c"
    for name in ("beacon_starter.py","status.judasui"):
        files["examples/"+name]="tools/editor-plugin/"+name
    return {base + dest: src for dest, src in files.items()}


def stage_compiler(source, binaries, prepared):
    """Check the actual host graph before reusing any exported player objects."""
    audit = source / "projects/native_delivery/Tests/audit_desktop.py"
    receipt = binaries / "desktop-audit.json"
    with receipt.open("wb") as report:
        subprocess.run([sys.executable, "-B", audit, binaries], stdout=report, check=True)
    command = audited_player_link(binaries, read_json(receipt))
    subprocess.run(["cmake", "--install", binaries, "--component", "JudasSDKCompiler",
                    "--prefix", prepared], check=True)
    install_native_player(binaries, prepared, command)


def verify_compiler(directory, files):
    """Cross-check the installed exporter's inputs against the SDK inventory."""
    required = {
        "judas_compile_game", "share/judas/compiler/scripts/native_play.mjs",
        "share/judas/compiler/scripts/authoring_node.sh",
        "share/judas/compiler/scripts/native_objects.mjs", "share/judas/compiler/parser/typescript.js",
        "share/judas/compiler/parser/LICENSE.txt", "share/judas/compiler/parser/ThirdPartyNoticeText.txt",
        "share/judas/compiler/src/scripting/compiled/Values.h", "share/judas/player/link.json",
        "share/judas/compiler/src/scripting/compiled/Numeric.h",
        "share/judas/compiler/src/scripting/compiled/ArrayGuards.h",
    }
    entries = {record["path"]: record["sha256"] for record in files}
    if not required <= entries.keys() or not os.access(directory / "judas_compile_game", os.X_OK):
        raise ValueError("Incomplete compiled SDK compiler")
    link = read_json(directory / "share/judas/player/link.json")
    if not isinstance(link, dict) or not isinstance(link.get("compiler"), str) or not link["compiler"]:
        raise ValueError("Missing compiled SDK compiler command")
    hashes = {name: value for name, value in entries.items()
              if name.startswith("share/judas/") and name != "share/judas/player/link.json"}
    if link.get("hashes") != hashes:
        raise ValueError("Compiled SDK compiler input checksum mismatch")
    args = link.get("args")
    if not isinstance(args, list) or not all(isinstance(item, str) for item in args):
        raise ValueError("Invalid compiled SDK link inputs")
    objects = {item for item in args if item.endswith((".a", ".o"))}
    if (not {"main.cpp.o", "libjudas_native_engine.a"} <= objects or
            any("quickjs" in item.lower() or item in ("libjudas_engine.a", "DesktopHost.cpp.o",
                                                      "DesktopDebugger.cpp.o") for item in args) or
            {"share/judas/player/" + name for name in objects} !=
            {name for name in hashes if name.startswith("share/judas/player/")}):
        raise ValueError("Unexpected compiled SDK player inputs")


# Keep this scanner self-contained: the installed verifier runs without a checkout.
_MARKDOWN = re.compile(
    r"^ {0,3}(?P<fence>`{3,}|~{3,})[^\n]*\n.*?^ {0,3}(?P=fence)[ \t]*\r?$"
    r"|<!--.*?-->|`[^`\n]+`"
    r"|(?:!?\[[^\]]*\]\(\s*|^ {0,3}\[[^\]\n]+\]:[ \t]*)"
    r"(?P<url><[^>\n]+>|[^\s)]+)", re.MULTILINE | re.DOTALL)
_REPOSITORY = "https://github.com/SuperReaper1999/Project-Judas"


def documentation_links(directory, source=None, revision=None, relocated=None):
    """Resolve shipped files first. With no source, verify without writing."""
    directory = directory.resolve()
    destinations = {origin: dest for dest, origin in (relocated or {}).items()}
    for doc in sorted(directory.rglob("*")):
        if doc.suffix.lower() != ".md" or not doc.is_file():
            continue
        name = doc.relative_to(directory).as_posix()
        original = (relocated or {}).get(name, name)

        def replace(match):
            value = match["url"]
            if not value:
                return match[0]
            url = urlsplit(value.strip("<>"))
            if url.scheme or url.netloc or not url.path:
                return match[0]
            path = unquote(url.path, errors="strict")
            error = f"{name}: unresolved SDK documentation link {value}"
            if path.startswith("/") or "\\" in path:
                raise ValueError(error)
            local = (doc.parent / path).resolve()
            if not local.is_relative_to(directory):
                raise ValueError(error)
            if local.is_file() or local.is_dir():
                return match[0]
            if source is None:
                raise ValueError(error)
            target = (source / original).parent.joinpath(path).resolve()
            if not target.is_relative_to(source) or not (target.is_file() or target.is_dir()):
                raise ValueError(error)
            relative = target.relative_to(source).as_posix()
            if relative in destinations:
                mapped = directory / destinations[relative]
                if not mapped.is_file():
                    raise ValueError(error)
                address = quote(Path(os.path.relpath(mapped, doc.parent)).as_posix())
            else:
                if not revision or not re.fullmatch("[a-f0-9]{40}", revision):
                    raise ValueError(f"{error} requires a full source revision")
                kind = "tree" if target.is_dir() else "blob"
                address = f"{_REPOSITORY}/{kind}/{revision}/{quote(relative)}"
            # Retain the literal query, fragment, Markdown delimiters and title.
            return match[0][:match.start("url") - match.start()] + value.replace(url.path, address, 1)

        text = doc.read_bytes().decode("utf-8")
        updated = _MARKDOWN.sub(replace, text)
        if updated != text:
            doc.write_bytes(updated.encode("utf-8"))


def verify(directory):
    manifest = read_json(directory / MANIFEST)
    if manifest.get("schema") != 1 or manifest.get("kind") != "judas-native-sdk":
        raise ValueError("Unsupported SDK manifest")
    build = identity(directory / "BUILD_INFO.json", release=manifest.get("preset") == "release")
    if manifest["build"] != build:
        raise ValueError("SDK build identity does not match manifest")
    expected = manifest["files"]
    if len({entry["path"] for entry in expected}) != len(expected):
        raise ValueError("Duplicate SDK manifest file")
    for entry in expected:
        relative_path(entry["path"])
    if file_records(directory) != expected:
        raise ValueError("SDK file inventory/checksum mismatch (missing, changed or unexpected file)")
    names = {entry["path"] for entry in expected}
    spec = inventory(directory / "packaging/sdk-inventory.json")
    windows = build["platform"].lower() == "windows"
    tools = [name + (".exe" if windows else "") for name in
             spec["tools"] + (spec["windows_tools"] if windows else [])]
    if manifest["tools"] != tools or not set(tools) <= names:
        raise ValueError("SDK manifest omits a required tool")
    if manifest.get("preset") not in ("release", "development") or build["build_id"].endswith(NATIVE_TEST_SUFFIX):
        raise ValueError("Obsolete or invalid SDK preset")
    if not windows:
        if build["platform"] != "Linux" or build["configuration"] != "Release":
            raise ValueError("The compiled SDK requires Linux Release tools")
        verify_compiler(directory, expected)
        kit = editor_plugin_files(spec)
        if kit and not (set(kit) | {"docs/EDITOR_PLUGINS.md"}) <= names:
            raise ValueError("Missing editor plugin development files")
    if build.get("vulkan"):
        vulkan_notices(directory / VULKAN_NOTICES)
    checksums = "".join(f"{entry['sha256']}  {entry['path']}\n" for entry in expected)
    checksums += f"{digest(directory / MANIFEST)}  {MANIFEST}\n"
    if (directory / CHECKSUMS).read_text(encoding="utf-8") != checksums:
        raise ValueError("SDK SHA256SUMS mismatch")
    documentation_links(directory)
    return manifest


def stage(args):
    source, binaries, destination = args.source.resolve(), args.bin_dir.resolve(), args.output.resolve()
    if destination in (source, binaries, Path(destination.anchor)) or destination in source.parents or destination in binaries.parents:
        raise ValueError("SDK destination must be a separate generated directory")
    if destination.exists() and not args.replace:
        raise ValueError("Destination exists; use a new directory or explicit --replace for a generated SDK")
    if destination.exists() and any(destination.iterdir()) and not (destination / MANIFEST).is_file():
        raise ValueError("Existing destination has no SDK manifest; choose a new generated directory instead of replacing unrelated files")
    spec = inventory(args.inventory)
    release = getattr(args, "release", False)
    build = identity(args.build_info, release=release)
    if build["build_id"].endswith(NATIVE_TEST_SUFFIX):
        raise ValueError("Cannot repackage an obsolete test build as a standard SDK")
    linux = build["platform"] == "Linux"
    if linux and build["configuration"] != "Release":
        raise ValueError("The compiled SDK requires Linux Release tools")
    if build.get("vulkan"):
        notices = getattr(args, "vulkan_notices", None)
        if notices is None:
            raise ValueError("Vulkan SDK staging requires --vulkan-notices (CMake: JUDAS_VULKAN_PACKAGE_METADATA)")
        vulkan_notices(notices)
    suffix = ".exe" if build["platform"].lower() == "windows" else ""
    tools = spec["tools"] + (spec["windows_tools"] if suffix else [])
    for name in tools:
        if not (binaries / (name + suffix)).is_file():
            raise ValueError(f"Required SDK tool is missing: {binaries / (name + suffix)}")
    # Preparation failure must not remove a previously published SDK.
    destination.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix=destination.name + ".prepare-", dir=destination.parent) as temporary:
        prepared = Path(temporary) / "payload"
        prepared.mkdir()

        def copy(origin, relative):
            target = prepared / relative_path(relative)
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(origin, target)

        for name in tools:
            filename = name + suffix
            tool = binaries / filename
            if (linux or args.probe_tools) and name not in spec["windows_tools"]:
                if probe_identity(tool) != build:
                    raise ValueError(f"Tool build identity mismatch: {name}")
            copy(tool, filename)
        for name in spec["files"]:
            copy(source / name, name)
        for name in spec["directories"]:
            shutil.copytree(source / name, prepared / name,
                            ignore=shutil.ignore_patterns("Saves", ".cache", "__pycache__", "*.lock", "*.judasstate") if name.startswith("projects/") else None)
        for path in sorted((source / spec["current_markdown"]).glob("*.md")):
            name = path.relative_to(source).as_posix()
            if name not in spec.get("excluded_markdown", []):
                copy(path, name)
        copy(source / "tools/package_sdk.py", "tools/package_sdk.py")
        copy(args.inventory, "packaging/sdk-inventory.json")
        if build.get("vulkan"):
            shutil.copytree(notices, prepared / VULKAN_NOTICES, symlinks=True)
        if linux:
            for dest, origin in editor_plugin_files(spec).items():
                copy(source / origin, dest)
            stage_compiler(source, binaries, prepared)
        # Existing Windows exporter expects this layout alongside each tool.
        if suffix:
            shutil.copytree(binaries / "windows-licenses", prepared / "windows-licenses")
            copy(binaries / "windows-runtime/required-dlls.txt", "windows-runtime/required-dlls.txt")
            dlls = (prepared / "windows-runtime/required-dlls.txt").read_text().splitlines()
            if not dlls or len(dlls) != len(set(dlls)):
                raise ValueError("Windows runtime DLL inventory is empty or duplicated")
            for line in dlls:
                relative_path(line)
                if Path(line).name != line or not line.lower().endswith(".dll"):
                    raise ValueError("Invalid required DLL name")
                copy(binaries / line, line)
                copy(binaries / line, "windows-runtime/" + line)
        (prepared / "BUILD_INFO.json").write_text(json.dumps(build, sort_keys=True, indent=2) + "\n", encoding="utf-8", newline="\n")
        documentation_links(prepared, source, build["source_revision"],
                            editor_plugin_files(spec) if linux else {})
        preset = "release" if release else "development"
        manifest = {"schema": 1, "kind": "judas-native-sdk", "preset": preset, "build": build,
                    "tools": [name + suffix for name in tools], "files": file_records(prepared)}
        (prepared / MANIFEST).write_text(json.dumps(manifest, sort_keys=True, indent=2) + "\n", encoding="utf-8", newline="\n")
        sums = "".join(f"{entry['sha256']}  {entry['path']}\n" for entry in manifest["files"])
        sums += f"{digest(prepared / MANIFEST)}  {MANIFEST}\n"
        (prepared / CHECKSUMS).write_text(sums, encoding="utf-8", newline="\n")
        verify(prepared)
        # Keep the prior directory until replacement succeeds; no half SDK is published.
        previous = destination.with_name(destination.name + ".previous-" + str(os.getpid()))
        if previous.exists():
            raise ValueError(f"Previous staging directory already exists: {previous}")
        if destination.exists():
            destination.rename(previous)
        try:
            prepared.rename(destination)
        except BaseException:
            if previous.exists():
                previous.rename(destination)
            raise
        if previous.exists():
            shutil.rmtree(previous)
    return manifest


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="command", required=True)
    package = sub.add_parser("stage")
    package.add_argument("--source", type=Path, default=ROOT)
    package.add_argument("--inventory", type=Path, default=ROOT / "packaging/sdk-inventory.json")
    package.add_argument("--bin-dir", type=Path, required=True)
    package.add_argument("--build-info", type=Path, required=True)
    package.add_argument("--output", type=Path, required=True)
    package.add_argument("--vulkan-notices", type=Path, help="Vulkan shader compiler provenance and licence directory")
    package.add_argument("--replace", action="store_true")
    package.add_argument("--probe-tools", action="store_true", help="Execute each public tool's bounded identity query before publication")
    package.add_argument("--release", action="store_true", help="Require clean known source provenance and Release configuration before publication")
    check = sub.add_parser("verify")
    check.add_argument("directory", type=Path)
    args = parser.parse_args()
    try:
        result = stage(args) if args.command == "stage" else verify(args.directory)
        print(json.dumps({"ok": True, "build": result["build"], "files": len(result["files"]), "tools": len(result["tools"])}, sort_keys=True))
    except (OSError, ValueError, KeyError, subprocess.SubprocessError) as error:
        parser.exit(1, f"SDK packaging failed: {error}\n")


if __name__ == "__main__":
    main()
