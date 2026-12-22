#!/usr/bin/env bash
# From the checkout root, run through tools/workspace_storage.py run.
set -euo pipefail
build=$(realpath "${1:?native build or SDK}")
out=$(realpath -m "${2:?new output directory}")
mkdir "$out"
export XDG_DATA_HOME="$out/data" XDG_CONFIG_HOME="$out/config" XDG_CACHE_HOME="$out/cache"
export XDG_STATE_HOME="$out/state" SDL_AUDIODRIVER=dummy
export SDL_VIDEODRIVER=${SDL_VIDEODRIVER:-x11}
export JUDAS_EDITOR_AUTOTEST_PLAY_CYCLES=1
project="$PWD/projects/native_delivery/Delivery.judasproj"
for mode in counter review reject; do
    case "$mode" in
        counter) source=tools/editor-plugin/Counter.c;;
        review) source=tools/editor-plugin/Review.c;;
        reject) source=tests/editor-plugin/Reject.c;;
    esac
    cc -std=c11 -fPIC -shared -Isrc/editor "$source" -o "$out/$mode.so"
done
for api in ${JUDAS_PLUGIN_TEST_APIS:-opengl vulkan}; do
    for mode in review counter reject; do
        prefix="$out/$api-$mode"
        JUDAS_GRAPHICS="$api" JUDAS_EDITOR_AUTOTEST="$prefix" JUDAS_EDITOR_PLUGIN="$out/$mode.so" \
            JUDAS_EDITOR_AUTOTEST_PLUGIN="$mode" timeout 90 "$build/judas_editor" "$project" >"$prefix.log" 2>&1
        case "$mode" in
            review) grep 'reopen without plugin: PASS' "$prefix.log";;
            counter) grep 'ABI 1 leaves document unchanged: PASS' "$prefix.log";;
            reject)
                grep 'rejected edits leave no history: PASS' "$prefix.log"
                for check in oversized malformed stale newline unavailable; do
                    grep -q "plugin control: $check" "$prefix.log"
                done;;
        esac
    done
    saved="$out/$api-review.saved.judas"
    env -u JUDAS_EDITOR_PLUGIN JUDAS_GRAPHICS="$api" JUDAS_EDITOR_AUTOTEST="$out/$api-reopen" \
        JUDAS_EDITOR_AUTOTEST_PLUGIN=reopen timeout 90 "$build/judas_editor" "$saved" \
        >"$out/$api-reopen.log" 2>&1
    grep 'cold reopen without plugin: PASS' "$out/$api-reopen.log"
    JUDAS_GRAPHICS="$api" JUDAS_EDITOR_AUTOTEST="$out/$api-closed" JUDAS_EDITOR_PLUGIN="$out/reject.so" \
        JUDAS_EDITOR_AUTOTEST_PLUGIN=reject timeout 90 "$build/judas_editor" "$saved" \
        >"$out/$api-closed.log" 2>&1
    grep -q 'plugin control: closed project' "$out/$api-closed.log"
    grep 'rejected edits leave no history: PASS' "$out/$api-closed.log"
done
