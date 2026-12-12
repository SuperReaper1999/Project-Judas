"""Export and replay longer desktop checks, including the real editor Export command."""
from pathlib import Path
from tempfile import TemporaryDirectory
from argparse import ArgumentParser
import os
import shutil
import subprocess
import sys
from compiled_matrix import REPO, HERE, digest
from player_trace import require


def check(args, name, proof, use_editor):
    evidence = args.evidence / name
    evidence.mkdir()
    with TemporaryDirectory(dir=args.scratch, prefix="paired-") as temp:
        work = Path(temp)
        project = next((REPO / "projects" / name).glob("*.judasproj"))
        if use_editor:
            # The built-in workflow injects unsaved edits. Keep the original
            # project, editor preferences and save slots completely separate.
            shutil.copytree(project.parent, work / "game", ignore=shutil.ignore_patterns("Saves", ".cache"))
            project = work / "game" / project.name
        players = [work / mode for mode in ("native", "mixed")]
        for i, stage in enumerate(players):
            stage.mkdir()
            package = stage / "Impact"
            shutil.copy2(args.launcher, stage / "PlayVulkan.sh")
            with (evidence / (stage.name + "-export.log")).open("w") as log:
                env = dict(os.environ, JUDAS_ENGINE_ROOT=str(REPO), XDG_CONFIG_HOME=str(work / "config"),
                           XDG_DATA_HOME=str(work / "user"))
                if i == 0 and use_editor:
                    env.update(JUDAS_EDITOR_AUTOTEST=str(evidence / "editor"),
                               JUDAS_EDITOR_AUTOTEST_EXPORT=str(package),
                               JUDAS_EDITOR_AUTOTEST_EXPORT_SAVED="1")
                    cmd = [args.build / "judas_editor", project]
                else:
                    flags = ["--mixed"] if i else []
                    cmd = [args.build / "judas_export", *flags, project, package]
                subprocess.run(cmd, env=env, check=True, timeout=1500, cwd=work, stdout=log, stderr=subprocess.STDOUT)
                require((package / "judas").is_file(), "missing exported executable")
                log.write("player sha256 " + digest(package / "judas") + "\n")
                log.flush()
                if i == 0:
                    subprocess.run([sys.executable, HERE / "audit_link.py", "--desktop", args.build, package / "judas"],
                                   check=True, timeout=120, stdout=log, stderr=subprocess.STDOUT)
        subprocess.run([sys.executable, HERE / proof, evidence, *(stage / "PlayVulkan.sh" for stage in players)],
                       check=True, timeout=700)


if __name__ == "__main__":
    parser = ArgumentParser(description=__doc__)
    for field in ("build", "launcher", "scratch", "evidence"):
        parser.add_argument(field, type=lambda s: Path(s).resolve())
    parser.add_argument("--editor", action="store_true", help="Use Editor Export for Browser Player Lab")
    parser.add_argument("projects", nargs="*")
    args = parser.parse_args()
    args.evidence.mkdir(parents=True, exist_ok=False)
    games = {"browser_player_lab": "prove_browser.py", "basic_water_lab": "prove_swim.py",
             "water_v2_workshop": "prove_grid_water.py", "developer_lab": "prove_repair.py"}
    failed = []
    for name in args.projects or games:
        print("CHECK", name, flush=True)
        try:
            check(args, name, games[name], args.editor and name == "browser_player_lab")
        except Exception as error:
            print("FAIL", name, error, flush=True)
            failed.append(name)
    sys.exit(bool(failed))
