"""Regenerate the Unicode 16 -> 17 property changes for native regexes.

Offline maintainer tool. The engine links ICU 76.1. ICU 78.2 is needed
only for this comparison, never during configure, export or gameplay.
"""
import argparse
import ctypes as ct
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
INTEGER = ct.c_int32
PTR = ct.c_void_p
BYTES = ct.c_char_p
WORD = ct.c_uint16


class ICU:
    def __init__(self, path, release, minor, unicode):
        lib = ct.CDLL(str(path))

        def load(name, result, *args):
            f = getattr(lib, f"{name}_{release}")
            f.restype, f.argtypes = result, args
            return f

        for method, version in [("u_getVersion", (release, minor)), ("u_getUnicodeVersion", (unicode, 0))]:
            record = (ct.c_ubyte * 4)()
            load(method, None, PTR)(record)
            if tuple(record[:2]) != version:
                raise RuntimeError(f"{path} {method} expected {version}, found {record[:2]}")
        self.property = load("u_getPropertyEnum", INTEGER, BYTES)
        self.property_name = load("u_getPropertyName", BYTES, INTEGER, INTEGER)
        self.value_name = load("u_getPropertyValueName", BYTES, INTEGER, INTEGER, INTEGER)
        self.maximum = load("u_getIntPropertyMaxValue", INTEGER, INTEGER)
        self.open = load("uset_openPattern", PTR, PTR, INTEGER, PTR)
        self.close = load("uset_close", None, PTR)
        self.item = load("uset_getItem", INTEGER, PTR, INTEGER, PTR, PTR, PTR, INTEGER, PTR)
        self.count = load("uset_getItemCount", INTEGER, PTR)
        self.subtract = load("uset_removeAll", None, PTR, PTR)
        self.add_range = load("uset_addRange", None, PTR, INTEGER, INTEGER)
        self.empty = load("uset_openEmpty", PTR)
        self.add_word = load("uset_addString", None, PTR, PTR, INTEGER)
        self.upper = load("u_toupper", INTEGER, INTEGER)
        self.fold = load("u_foldCase", INTEGER, INTEGER, INTEGER)

    def get(self, prop):
        pattern = ("\\p{" + prop + "}").encode("utf-16-le")
        status = INTEGER()
        handle = self.open(pattern, len(pattern) // 2, ct.byref(status))
        if status.value > 0 or not handle:
            if handle:
                self.close(handle)
            raise ValueError(prop)
        try:
            return self.contents(handle)
        finally:
            self.close(handle)

    def contents(self, handle):
        ranges, words = [], []
        buffer = (WORD * 256)()
        for i in range(self.count(handle)):
            lo, hi, status = INTEGER(), INTEGER(), INTEGER()
            n = self.item(handle, i, ct.byref(lo), ct.byref(hi), buffer, len(buffer), ct.byref(status))
            if status.value > 0 or n < 0 or n > len(buffer):
                raise RuntimeError("cannot read ICU set")
            if n:
                words.append(bytes(buffer)[:n * 2].decode("utf-16-le"))
            else:
                ranges.append((lo.value, hi.value))
        return ranges, words

    def difference(self, first, second):
        # No ICU object or allocator crosses the version boundary.
        a, b = self.empty(), self.empty()
        try:
            for handle, (ranges, words) in ((a, first), (b, second)):
                for lo, hi in ranges:
                    self.add_range(handle, lo, hi)
                for word in words:
                    raw = word.encode("utf-16-le")
                    self.add_word(handle, raw, len(raw) // 2)
            self.subtract(a, b)
            return self.contents(a)
        finally:
            self.close(a)
            self.close(b)


def properties(icu):
    # General categories, their unions and both script properties.
    yield from ("Any", "Assigned", "ASCII", "L", "M", "N", "P", "S", "Z", "C", "LC")
    for key in (b"gc", b"sc"):
        prop = icu.property(key)
        for i in range(icu.maximum(prop) + 1):
            short = icu.value_name(prop, i, 0)
            if short:
                if key == b"gc":
                    yield short.decode()
                else:
                    yield "sc=" + short.decode()
                    yield "scx=" + short.decode()
    for i in range(128):
        name = icu.property_name(i, 1)
        if name:
            yield name.decode()


def changed(old, new):
    excluded = {
        "Case_Sensitive", "NFC_Inert", "NFD_Inert", "NFKC_Inert", "NFKD_Inert",
        "Segment_Starter", "alnum", "graph", "print", "xdigit",
    }
    result = {}
    for name in sorted(set(properties(new)) - excluded):
        after = new.get(name)
        try:
            before = old.get(name)
        except ValueError:
            if not name.startswith(("sc=", "scx=")):
                raise
            before = ([], [])
        if before != after:
            result[name] = (new.difference(after, before), new.difference(before, after))
    return result


def pairs(old, new):
    # Detect changes even to rules for already assigned characters.
    upper, fold = set(), set()
    for c in range(0x110000):
        if old.upper(c) != new.upper(c):
            upper.add((c, new.upper(c)))
        if old.fold(c, 0) != new.fold(c, 0):
            fold.add((new.fold(c, 0), c))
    if upper != fold or not upper:
        raise RuntimeError("case changes cannot be expressed as reversible pairs")
    return sorted(upper)


def ranges(items):
    rows = ["{" + f"{lo:#x},{hi:#x}" + "}" for lo, hi in items]
    lines = [",".join(rows[i:i+5]) for i in range(0, len(rows), 5)]
    return "{" + ",\n        ".join(lines) + "}"


def generate(old, new):
    changes = changed(old, new)
    lines = [
        "// Unicode 17.0 changes from ICU 78.2 relative to ICU 76.1 (Unicode 16.0).",
        "// Copyright © 2016-2025 Unicode, Inc. Unicode License V3.",
        "// See third_party/RUNTIME_NOTICES.txt and third_party/text/PROVENANCE.md.",
        "// Generated by tools/generate_regex_unicode.py. Do not edit by hand.",
        "",
        "constexpr struct { std::string_view code,name; } additionalScripts[]={",
    ]
    prop = new.property(b"sc")
    for i in range(old.maximum(prop) + 1, new.maximum(prop) + 1):
        code, name = (new.value_name(prop, i, k).decode() for k in (0, 1))
        if new.get("sc=" + code) == ([], []):  # Unencoded ISO aliases such as Hntl.
            continue
        if "sc=" + code not in changes:
            raise RuntimeError("unexpected script " + code)
        lines.append(f'    {{"{code}","{name}"}},')
    lines += ["};", "", "constexpr struct { UChar32 lower,upper; } additionalPairs[]={"]
    for lower, upper in pairs(old, new):
        lines.append(f"    {{{lower:#x},{upper:#x}}},")
    lines += [
        "};", "", "struct Range { UChar32 first,last; };",
        "constexpr struct {", "    std::string_view name;",
        "    std::initializer_list<Range> add,remove;", "} unicodeChanges[]={",
    ]
    for name, ((added, _), (removed, _)) in changes.items():
        if added or removed:
            lines.append(f'    {{"{name}",{ranges(added)},{ranges(removed)}}},')
    # The RGI aggregate is exactly the union of the new sequences.
    words = set()
    lines += ["};", "", "constexpr struct { std::string_view name; const char16_t *text; } additionalEmoji[]={"]
    for name, ((_, added), (_, removed)) in changes.items():
        if removed:
            raise RuntimeError("unexpected removed words")
        if name == "RGI_Emoji":
            continue
        for word in added:
            units = "".join(f"\\U{ord(c):08x}" for c in word)
            lines.append(f'    {{"{name}",u"{units}"}},')
            words.add(word)
    if words != set(changes["RGI_Emoji"][0][1]):
        raise RuntimeError("unexpected RGI aggregate")
    return "\n".join(lines + ["};", ""])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path, help="configured Linux build with pinned ICU archives")
    parser.add_argument("--icu78", default="libicuuc.so.78", help="path to ICU 78.2 common library")
    parser.add_argument("--write", action="store_true", help="replace the include instead of checking it")
    args = parser.parse_args()
    target = ROOT / "src/scripting/compiled/RegexUnicode.inc"
    lib = args.build.resolve() / "unicode/icu/lib"
    (ROOT / ".cache").mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=ROOT / ".cache") as temp:
        pinned = Path(temp) / "libicuuc.so.76"
        subprocess.run(["c++", "-shared", "-Wl,--whole-archive", lib / "libicuuc.a",
                        lib / "libicudata.a", "-Wl,--no-whole-archive", "-o", pinned], check=True)
        data = generate(ICU(pinned, 76, 1, 16), ICU(args.icu78, 78, 2, 17)).encode("utf-8")
    if args.write:
        target.write_bytes(data)
    elif target.read_bytes() != data:
        raise SystemExit(f"{target} differs from regenerated Unicode data")
    print(f"{target.name} {len(data)} bytes {'written' if args.write else 'verified'}")


if __name__ == "__main__":
    main()
