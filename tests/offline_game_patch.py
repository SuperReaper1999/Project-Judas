"""Deliver a desktop_game_patch proof to an isolated Linux player. Requires GNU tar and bubblewrap."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT/'tools'))
import game_patch


def deliver(sdk, proof, out):
    out.mkdir()
    helper = out/'trusted'
    helper.mkdir()
    shutil.copyfile(sdk/'tools/game_patch.py', helper/'game_patch.py')
    shutil.copyfile(sdk/'LICENSE', helper/'LICENSE')
    receipt = json.loads((proof/'create.log').read_text())
    for name in ('A', 'patch'):
        subprocess.run(['tar', '-cf', out/(name+'.tar'), '-C', proof, name], check=True)
    # Only the player's delivery directory is writable. No exporter, target or repo in it.
    script = """
set -euo pipefail
test ! -e "$1/src" && test ! -e "$2/judas_export"
umask 077
tar --extract --same-permissions --no-same-owner --file=A.tar
tar --extract --same-permissions --no-same-owner --file=patch.tar
stage() {
    /usr/bin/python3 -I -B trusted/game_patch.py stage "$1" patch "$2" --sha256 "$3"
}
play() {
    printf 'FRAMES 120\\nFRAME_SECONDS 0.016666667\\n%s\\nSCREENSHOT 90 /tmp/player/%s.png\\n' "$3" "$1" > "$1.route"
    JUDAS_GRAPHICS="$4" JUDAS_TEST_SCRIPT="$PWD/$1.route" timeout 90 "$2/judas" > "$1.log" 2>&1
    test -s "$1.png"
    grep -q '^119,' "$1.log"
}
play save A 'ACTION save_game 1 20 23' opengl
grep -q '"operation":"save","slot":"player","state":"completed"' save.log
slot=$(find data -name player.save)
sha256sum "$slot" > slot.sha256
# Change just a read permission on a second extraction, never the player's original.
mkdir negative
tar -C negative --extract --same-permissions --no-same-owner --file=A.tar
mode=$(stat -c %a negative/A)
chmod "$(printf '%o' "$((8#$mode ^ 4))")" negative/A
if stage negative/A refused "$3" > permissions.log 2>&1; then exit 1; fi
grep -q 'wrong base' permissions.log
test ! -e refused
stage A next "$3" > receipt.json
if stage next refused "$3" > wrong.log 2>&1; then exit 1; fi
grep -q 'wrong base' wrong.log
test ! -e refused
for api in opengl vulkan; do
    play "$api" next 'HOLD W 5 80' "$api"
    grep -q PLAYER_PROBE "$api.log"
    awk -F, '$1=="0" {z=$5} $1=="119" && z-$5>4 {ok=1; print FILENAME,z,$5} END {exit !ok}' "$api.log"
done
grep -q 'API=OpenGL' opengl.log
grep -q 'Vulkan backend:' vulkan.log
play reload A 'ACTION load_game 1 20 23' opengl
grep -q '"restored":true' reload.log
sha256sum -c slot.sha256
"""
    env = {k: v for k, v in os.environ.items() if not k.startswith(('JUDAS_', 'PYTHON'))}
    env.update(HOME='/tmp/player', XDG_DATA_HOME='/tmp/player/data', XDG_CONFIG_HOME='/tmp/player/config',
               XDG_CACHE_HOME='/tmp/player/cache', SDL_AUDIODRIVER='dummy', SDL_VIDEODRIVER='x11')
    subprocess.run(['bwrap', '--die-with-parent', '--ro-bind', '/', '/', '--dev-bind', '/dev', '/dev',
                    '--proc', '/proc', '--tmpfs', '/home', '--tmpfs', '/tmp',
                    '--bind', out, '/tmp/player', '--ro-bind', '/tmp/.X11-unix', '/tmp/.X11-unix',
                    '--chdir', '/tmp/player', '/bin/bash', '-c', script, '--', ROOT, sdk, receipt['patch']],
                   check=True, env=env)
    assert json.loads((out/'receipt.json').read_text()) == receipt
    for delivered, reference in [('A', 'A'), ('next', 'B')]:
        assert game_patch.package(out/delivered) == game_patch.package(proof/reference)
    print('PASS offline delivery, mode and wrong-base refusals, both renderers, original save and inventories')


if __name__ == '__main__':
    deliver(*(Path(arg).resolve() for arg in sys.argv[1:]))
