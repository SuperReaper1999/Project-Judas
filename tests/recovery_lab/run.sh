#!/bin/bash
# From the repository root, inside the workspace_storage.py run wrapper.
set -euo pipefail
bin=$(realpath "$1")
out=$(realpath -m "$2")
mkdir "$out"  # refuse to overwrite a project, slot or an earlier result
export XDG_CACHE_HOME="${RECOVERY_CACHE:-$out/cache}" XDG_CONFIG_HOME="$out/config" XDG_DATA_HOME="$out/data"
export SDL_AUDIODRIVER=dummy JUDAS_WINDOW_SIZE=960x540 JUDAS_GRAPHICS=opengl
python3 -B tests/recovery_lab/generate.py "$out/lab" "${3:-}"
"$bin/judas_model_import_cli" --recipe "$out/lab/Imports/performer.judasimport" >"$out/cook.json"
sha256sum "$bin/judas" "$bin/judas_model_import_cli" "$out/lab/Scenes/studio.judas" "$out/lab/Assets/models/performer.judasmodel" "$out/lab/Assets/scripts/lab.js" >"$out/identity"
runs=(normal moderate weak)
if [[ ${3:-} == fall ]]; then runs=(chest forward backward side); fi
if [[ ${3:-} == supine || ${3:-} == blocked ]]; then runs=("$3"); fi
if [[ ${3:-} == slopes ]]; then runs=(normal uphill downhill across); fi
cp "$out/lab/Scenes/studio.judas" "$out/flat.judas"
for run in "${runs[@]}"; do
    dir="$out/$run"
    mkdir "$dir"
    if [[ ${3:-} == slopes ]]; then
        python3 -B tests/recovery_lab/grade.py "$out/flat.judas" "$out/lab/Scenes/studio.judas" "$run"
        cp "$out/lab/Scenes/studio.judas" "$dir/scene.judas"
    fi
    {
        frames=452
        if [[ ${3:-} == fall ]]; then frames=780; fi
        echo "FRAMES $frames"
        echo 'FRAME_SECONDS 0.016666667'
        if [[ ${3:-} == fall ]]; then echo "ACTION strike 1 20 23"; fi
        if [[ $run == backward ]]; then echo "ACTION run 1 15 24"; fi
        if [[ $run == side ]]; then echo "ACTION jump 1 15 24"; fi
        if [[ $run == chest ]]; then echo "ACTION jump 1 15 24"; echo "ACTION run 1 15 24"; fi
        if [[ $run == weak ]]; then echo 'ACTION run 1 0 390'; fi
        if [[ $run == moderate ]]; then echo "ACTION jump 1 0 390"; fi
        for i in $(seq 2 3 $((frames-3))); do
            echo "SCREENSHOT $i $dir/frame$(( (i-2)/3 )).png"
        done
    } >"$dir/route"
    JUDAS_TEST_SCRIPT="$dir/route" timeout 150 "$bin/judas" "$out/lab/lab.judasproj" >"$dir/log" 2>&1
done
if [[ ${3:-} == fall ]]; then exec python3 -B tests/recovery_lab/falls.py "$out"; fi
if [[ ${3:-} == supine || ${3:-} == blocked ]]; then exec python3 -B tests/recovery_lab/cases.py "$out" "$3"; fi
if [[ ${3:-} == slopes ]]; then
    cp "$out/flat.judas" "$out/lab/Scenes/studio.judas"
    exec python3 -B tests/recovery_lab/slopes.py "$out"
fi
python3 -B tests/recovery_lab/measure.py "$out"
