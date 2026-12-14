#!/usr/bin/env python3
"""Check that the test really linked the native runtime for Android arm64."""
import re
import subprocess
import sys
from pathlib import Path


def audit(binary, ndk_bin):
    def inspect(tool, *args):
        return subprocess.check_output([str(ndk_bin / tool), *args, str(binary)], text=True)

    elf = inspect("llvm-readelf", "--file-header", "--program-headers", "--dynamic-table", "--notes")
    for name, pattern in {
        "ELF64": r"Class:\s+ELF64\b",
        "AArch64": r"Machine:\s+AArch64\b",
        "Android dynamic loader": r"/system/bin/linker64\b",
        "Android ABI note": r"\bAndroid\s+0x[0-9a-fA-F]+\s+",
        "Bionic libc": r"Shared library: \[libc\.so\]",
    }.items():
        if not re.search(pattern, elf):
            raise ValueError(f"Missing {name} in {binary}")
    symbols = inspect("llvm-nm", "--defined-only", "--demangle")
    for symbol in ("JudasCompiled::projectModules()", "JudasCompiled::Context::invoke(", "u_getPropertyEnum_76"):
        if symbol not in symbols:
            raise ValueError(f"Expected compiled code or bundled ICU symbol {symbol}")
    if re.search(r"quickjs|\bJS_(?:Eval|NewRuntime|NewContext)\b", elf + symbols, re.IGNORECASE):
        raise ValueError("Unexpected QuickJS evidence in Android native smoke link")
    print("Android arm64 native JudasJS ELF: verified loader, generated code, pinned ICU, no QuickJS")


if __name__ == "__main__":
    if len(sys.argv) != 3:
        raise SystemExit("Usage: Audit.py ANDROID_SMOKE_ELF NDK_LLVM_BIN")
    audit(Path(sys.argv[1]).resolve(strict=True), Path(sys.argv[2]).resolve(strict=True))
