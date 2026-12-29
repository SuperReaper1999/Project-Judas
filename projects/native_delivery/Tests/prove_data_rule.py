"""Run scene-supplied meal rules through the normal desktop host and export."""
import json
import os
from pathlib import Path
import shutil
import sys
from tempfile import TemporaryDirectory

from player_trace import require, run_trace, same, stage_player
from prove_authored import make_fixture


def prove(build, evidence):
    evidence.mkdir(parents=True)
    os.environ["JUDAS_TRACE_BINDINGS"] = "1"
    with TemporaryDirectory(dir=build, prefix="meal-") as temp:
        work = Path(temp)
        game = work / "author"
        project = make_fixture(game)
        shutil.copyfile(Path(__file__).with_name("data_rule.js"), game / "Assets/player.js")
        scene = game / "Scenes/main.judas"
        marker = 'script.0.properties "{}"'
        source = scene.read_text()
        require(source.count(marker) == 1, "missing scene property slot")
        props = {"price": "$0 - $1", "eligible": "$0 && $1 > 0 && $2 >= $3"}
        scene.write_text(source.replace(marker, "script.0.properties " + json.dumps(json.dumps(props))))
        for mode in ("source", "native"):
            (work / mode).mkdir()
            stage_player(build, mode, project, work / mode / "Impact")
        # Both packages own their content. The export must still pass its
        # normal integrity checks on the packaged .js files.
        game.rename(work / "hidden")
        require(not project.exists(), "author project still available")
        for mode in ("source", "native"):
            root = evidence / mode
            root.mkdir()
            stage = work / mode
            launcher = stage / "play"
            launcher.write_text('#!/bin/sh\ncd Impact && exec ./judas\n')
            launcher.chmod(0o700)
            if mode == "native":
                # No compiler or Node on the exported player's search path.
                os.environ["PATH"] = str(work / "no-tools")
            run_trace(launcher, root, evidence / "source" if mode == "native" else None,
                      "meal", 13, 36, "RELOAD_SCENE 15\nWAIT_SERVICES scene 30000 15\n")
            lines = (root / "meal.log").read_text().splitlines()
            results = [json.loads(s[10:]) for s in lines if s.startswith("JS: MEALS ")]
            expected = dict(price=2, decisions=[False, True, True, False],
                            state=dict(coins=1, stock=1, meals=2), touched=False, recovered=True, faults=0,
                            errors=["syntax", "division-by-zero", "missing-input", "type",
                                    "type", "nonfinite", "limit", "syntax"])
            require(same(results, [expected, expected]), f"{mode}: {results}")
            trace = (root / "meal.trace").read_text().splitlines()
            outcomes = [line.split()[-1] for line in trace
                        if line.startswith(f"JudasJSParity {mode} operation scriptRule ")]
            require(outcomes == (["number", "false", "true", "true", "false"] +
                                 ["string"] * 8 + ["true"]) * 2, f"{mode}: {outcomes}")
            print(mode, "PASS", json.dumps(results[0]), flush=True)


if __name__ == "__main__":
    prove(*(Path(arg).resolve() for arg in sys.argv[1:]))
