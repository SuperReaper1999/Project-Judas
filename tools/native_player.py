"""Check actual Android/Web linker inputs before publishing a native player."""
import hashlib
import re
from pathlib import Path


def audit_native_link(link_map: Path, unit: Path, expected_sha256: str) -> str:
    if hashlib.sha256(unit.read_bytes()).hexdigest() != expected_sha256:
        raise ValueError(f'{unit.name} changed during compilation. Rebuild using an isolated cache.')
    if not link_map.is_file():
        raise ValueError(f'Missing native player link map {link_map}. Rebuild the player in a fresh cache.')
    data = link_map.read_bytes()
    # Both supported linkers emit archive(member) and object:(section) entries.
    # Check the registry definition in the generated object, not a reference
    # from elsewhere or just a CMake variable that requested native support.
    definition = re.escape(unit.name.encode()) + rb'\.o:[^\n]*JudasCompiled14projectModules'
    if b'libjudas_native_engine.a(' not in data or not re.search(definition, data):
        raise ValueError(f'{link_map} does not link the native engine and {unit.name} project registry')
    for forbidden in (b'libjudas_engine.a(', b'libjudas_quickjs.a(', b'libquickjs.a(',
                      b'quickjs.c.o:', b'JS_NewRuntime', b'JS_EvalInternal'):
        if forbidden in data:
            raise ValueError(f'Unexpected reference runtime input {forbidden.decode()} in {link_map}')
    return hashlib.sha256(data).hexdigest()
