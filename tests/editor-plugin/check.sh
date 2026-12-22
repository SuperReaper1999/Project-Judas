#!/usr/bin/env bash
# Run from the source root through tools/workspace_storage.py run.
set -euo pipefail
build=${1:?provide the native build directory}
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
cc -std=c11 -fPIC -shared -Isrc/editor tools/editor-plugin/Counter.c -o "$work/counter.so"
c++ -std=c++20 -fPIC -shared -Isrc/editor tests/editor-plugin/Fault.cpp -o "$work/fault.so"
c++ -std=c++20 -Isrc/editor -Ithird_party/imgui tests/editor-plugin/Lifecycle.cpp \
    src/editor/EditorPluginHost.cpp "$build/libjudas_imgui.a" -ldl -o "$work/check"
"$work/check" "$work/counter.so" "$work/fault.so"
