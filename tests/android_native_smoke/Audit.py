#!/usr/bin/env python3
"""Check that the test really linked the native runtime for Android arm64."""
import argparse
import re
import subprocess
from pathlib import Path


def audit(binary, ndk_bin, link_map=None):
    def inspect(tool, *args):
        return subprocess.check_output([str(ndk_bin / tool), *args, str(binary)], text=True)

    elf = inspect("llvm-readelf", "--file-header", "--program-headers", "--dynamic-table", "--notes")
    for name, pattern in {
        "ELF64": r"Class:\s+ELF64\b",
        "AArch64": r"Machine:\s+AArch64\b",
        "Android ABI note": r"\bAndroid\s+0x[0-9a-fA-F]+\s+",
        "Bionic libc": r"Shared library: \[libc\.so\]",
    }.items():
        if not re.search(pattern, elf):
            raise ValueError(f"Missing {name} in {binary}")
    symbols = inspect("llvm-nm", "--defined-only", "--demangle")
    for symbol in ("JudasCompiled::projectModules()", "JudasCompiled::Context::invoke(", "u_getPropertyEnum_76"):
        if symbol not in symbols:
            raise ValueError(f"Expected compiled code or bundled ICU symbol {symbol}")
    if link_map is None:
        if not re.search(r"/system/bin/linker64\b", elf):
            raise ValueError("Missing Android dynamic loader in smoke executable")
        evidence = elf + symbols
        result = "smoke executable: Android loader"
    else:
        if not re.search(r"Type:\s+DYN\b", elf) or re.search(r"^\s*INTERP\b", elf, re.MULTILINE):
            raise ValueError("Expected the SDL player shared library, not an executable")
        exported = inspect("llvm-nm", "--dynamic", "--defined-only")
        if not re.search(r"\bT\s+SDL_main$", exported, re.MULTILINE):
            raise ValueError("SDL_main was not exported by the player")
        mapped = link_map.read_text()
        if not re.search(r"JudasCompiledLibrary\.cpp\.o\b", mapped):
            raise ValueError("Compiled engine bindings absent from the player link map")
        evidence = elf + symbols + mapped
        result = "shared player: exported SDL_main, compiled engine bindings"
    if re.search(r"\b(?:lib(?:judas_)?quickjs\.(?:a|so)|quickjs\.c\.o|JS_(?:Eval|NewRuntime|NewContext))\b",
                 evidence, re.IGNORECASE):
        raise ValueError("Unexpected QuickJS evidence in Android native link")
    print(f"Android arm64 native JudasJS {result}, generated code, pinned ICU, no QuickJS")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("ndk_bin", type=Path)
    parser.add_argument("--link-map", type=Path, help="Audit a shared SDL player, including its unstripped link map")
    args = parser.parse_args()
    audit(args.binary.resolve(strict=True), args.ndk_bin.resolve(strict=True), args.link_map)
