#!/usr/bin/env python3
"""Build an unsigned single-base Android App Bundle from a trusted Judas arm64 APK."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import xml.etree.ElementTree as ET
import zipfile

sys.dont_write_bytecode = True

from build_android import (BUILD_TOOLS, check_apk_permissions, digest,
                           manifest_permissions, package_permissions)
from verify_android import verify_apk


def invoke(*args, cwd=None):
    return subprocess.run(args, cwd=cwd, check=True, stdout=subprocess.PIPE, text=True).stdout


def payload_hashes(archive, prefix=""):
    """Compare all shipped assets, code and libraries independent of ZIP compression."""
    result = {}
    for item in archive.infolist():
        if item.is_dir() or not item.filename.startswith(prefix):
            continue
        name = item.filename[len(prefix):]
        if name.startswith(("assets/", "lib/")) or name == ("dex/" if prefix else "") + "classes.dex":
            with archive.open(item) as stream:
                result[name.removeprefix("dex/")] = hashlib.file_digest(stream, "sha256").hexdigest()
    return result


def make_module(proto, module):
    # AAPT2 converts compiled XML and the resource table. Never carry APK signatures.
    rename = {"AndroidManifest.xml": "manifest/AndroidManifest.xml",
              "classes.dex": "dex/classes.dex", "resources.pb": "resources.pb"}
    with zipfile.ZipFile(proto) as src, zipfile.ZipFile(module, "w") as dst:
        for item in src.infolist():
            name = item.filename
            if item.is_dir() or name.startswith("META-INF/"):
                continue
            if name not in rename and not name.startswith(("assets/", "lib/", "res/")):
                raise ValueError(f"Unexpected APK entry {name}")
            with src.open(item) as source, dst.open(rename.get(name, name), "w") as target:
                shutil.copyfileobj(source, target)
        for name in rename.values():
            if not dst.getinfo(name).file_size:
                raise ValueError(f"Empty module entry {name}")


def verify_bundle(path, payload, manifest, permissions, package):
    with zipfile.ZipFile(path) as archive:
        names = archive.namelist()
        if len(names) != len(set(names)) or any(
                name != "BundleConfig.pb" and not name.startswith(("base/", "BUNDLE-METADATA/"))
                for name in names):
            raise ValueError("Expected exactly one base module without duplicate entries")
        for name in ("BundleConfig.pb", "base/manifest/AndroidManifest.xml",
                     "base/resources.pb", "base/dex/classes.dex"):
            if not archive.getinfo(name).file_size:
                raise ValueError(f"Empty bundle entry {name}")
        if not any(name.startswith("base/res/") and not name.endswith("/") for name in names):
            raise ValueError("Missing Android resources")
        if payload_hashes(archive, "base/") != payload:
            raise ValueError("Bundle assets, DEX or native libraries changed")
    root = ET.fromstring(manifest)
    actual = [node.get("{http://schemas.android.com/apk/res/android}name")
              for node in root if node.tag.startswith("uses-permission")]
    if root.get("package") != package or None in actual or sorted(actual) != sorted(permissions):
        raise ValueError("Bundle package or permissions differ from APK")


def export(apk, output, tools, bundletool):
    if apk.suffix.lower() != ".apk" or output.suffix.lower() != ".aab":
        raise ValueError("Expected .apk input and .aab output")
    if os.path.lexists(output):
        raise FileExistsError(f"Choose a new bundle path: {output}")
    if not bundletool.is_file():
        raise FileNotFoundError(f"Missing local bundletool JAR: {bundletool}")
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output.parent) as folder:
        stage = Path(folder)
        # Keep verification and conversion on one immutable snapshot across APK rebuilds.
        source = stage / "input.apk"
        shutil.copyfile(apk, source)
        invoke(tools / "apksigner", "verify", source)
        return assemble_verified(source, output, tools, bundletool, verify_apk(source))


def assemble_verified(source, output, tools, bundletool, verified):
    """Consume a private, verified builder intermediate or signed APK snapshot."""
    with tempfile.TemporaryDirectory(dir=output.parent) as folder:
        stage = Path(folder)
        if set(verified["engine"]) != {"arm64-v8a"}:
            raise ValueError("Export a single arm64-v8a APK first")
        with zipfile.ZipFile(source) as archive:
            payload = payload_hashes(archive)
            project = stage / "game.judasproj"
            project.write_bytes(archive.read("assets/content/game.judasproj"))
            for name in archive.namelist():
                if not (name.startswith(("assets/", "lib/", "res/", "META-INF/"))
                        or name in ("AndroidManifest.xml", "classes.dex", "resources.arsc")):
                    raise ValueError(f"Unsupported APK entry {name}")
        aapt = tools / "aapt2"
        declared = manifest_permissions(package_permissions(project))
        permissions = check_apk_permissions(invoke(aapt, "dump", "permissions", source), declared)
        package = invoke(aapt, "dump", "packagename", source).strip()
        proto, module, bundle = stage / "proto.apk", stage / "base.zip", stage / "game.aab"
        invoke(aapt, "convert", "--output-format", "proto", "-o", proto, source)
        make_module(proto, module)
        # Keep extractNativeLibs=false compatible with 16 KiB devices. Use a relative
        # module path because bundletool parses commas as module separators.
        config = {"optimizations": {"uncompressNativeLibraries": {
            "enabled": True, "alignment": "PAGE_ALIGNMENT_16K"}}}
        (stage / "config.json").write_text(json.dumps(config), encoding="utf-8")
        cmd = ["java", "-jar", bundletool.resolve()]
        invoke(*cmd, "build-bundle", "--modules=base.zip", "--config=config.json",
               "--output=game.aab", cwd=stage)
        invoke(*cmd, "validate", f"--bundle={bundle}")
        manifest = invoke(*cmd, "dump", "manifest", "--module=base", f"--bundle={bundle}")
        verify_bundle(bundle, payload, manifest, permissions, package)
        report = {"kind": "judas-android-bundle", "schema": 1, "signed": False,
                  "package": package, "permissions": permissions, "abi": "arm64-v8a",
                  "apkSha256": verified["sha256"], "sha256": digest(bundle),
                  "bundletoolSha256": digest(bundletool), "contentFiles": verified["contentFiles"],
                  "payloadSha256": payload}
        os.link(bundle, output)  # Atomic, same filesystem, no clobber even on concurrent export.
        return report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("apk", type=Path)
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--bundletool", required=True, type=Path)
    parser.add_argument("--build-tools", type=Path,
                         default=Path(os.getenv("ANDROID_HOME", "")) / "build-tools" / BUILD_TOOLS)
    args = parser.parse_args()
    try:
        report = export(args.apk, args.output, args.build_tools, args.bundletool)
    except (OSError, ValueError, KeyError, ET.ParseError, zipfile.BadZipFile,
            subprocess.CalledProcessError) as error:
        if isinstance(error, subprocess.CalledProcessError) and error.stdout:
            print(error.stdout, file=sys.stderr)
        parser.error(str(error))
    print(json.dumps(report, sort_keys=True))


if __name__ == "__main__":
    main()
