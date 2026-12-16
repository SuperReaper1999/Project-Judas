"""Turn a disposable copy of the frozen Moon 2.1 control into a progress-only game.

Run with a Linux authoring build under the normal workspace guard. The external
control stays read-only. Only this copy adds an economy and the second wash.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
from tempfile import TemporaryDirectory

from compiled_matrix import digest
from player_trace import require, same, stage_player
from prove_moon_21 import INVENTORY, events


def replace(source, before, after):
    require(source.count(before) == 1, "unexpected 2.1 control source near " + before)
    return source.replace(before, after)


def author(control, destination):
    game = destination / "MoonProgress"
    shutil.copytree(control / "MoonLaundrette", game)
    project = game / "Moon_Laundrette.judasproj"
    identity = hashlib.sha256(b"Judas Moon progress qualification 1").hexdigest()
    previous = json.loads((control / "Baseline/save-inspect.json").read_text())["project"]
    project.write_text(replace(project.read_text(), previous, identity) +
                       '\nsave-mode "progress"\nandroid-permissions ""\n')
    readme = game / "README.md"
    readme.write_text(readme.read_text().split("- **F6/F7**")[0] + """- **F6** saves cash and unlocks. **F7** reloads rewards while keeping the current shift.
- **Escape** quits. Wait for the saved message before leaving.

This copy uses the Experimental progress service and its own profile.
Press **1**, then **Space** to earn 25 credits and unlock a second hand wash
on each ticket. Save, close the game and reopen it. The first ticket starts
fresh with the extra wash available. The original 2.1 shift is independent.
""")
    hud = game / "Assets/shift.judasui"
    hud.write_text(replace(hud.read_text(), "Static to 0 once per ticket", "Clear static. Stamp to unlock a second wash"))
    script = game / "Assets/game.js"
    text = replace(script.read_text(), "const slot = 'night-shift';", "const slot = 'rewards';")
    text = replace(text, "start(){this.bind();this.probe('fresh');}", """
  start(){
    this.profile={cash:0,unlocks:[]};
    this.bonusUsed=false;
    this.profileReady=false;
    this.bind();
    this.probe('fresh');
    this.pending={name:'scan',token:saves.refresh()};
  }""")
    text = replace(text, "event,ticket:", "event,profile:this.profile,mode:saves.mode,version:saves.progressVersion,ticket:")
    text = replace(text, "PRESSES '+s.moves;", """PRESSES '+s.moves+
      '     CASH '+this.profile.cash+'     EXTRA WASH '+(this.profile.unlocks.includes('wash')?'OPEN':'LOCKED');""")
    text = replace(text, "if(name==='quit')", "if(this.pending)return;\n    if(name==='quit')")
    text = replace(text, "if(saves.busy)", """if(name==='save'&&!this.profileReady){
        this.feedback='Load your rewards before saving.';this.refresh();return;
      }
      if(saves.busy)""")
    text = replace(text, "Sending ticket to the lunar archive…", "Saving rewards…")
    text = replace(text, "Requesting the archived ticket…", "Loading rewards…")
    text = replace(text, "name:'Municipal Moon Laundrette • Night Shift',metadata:{stamps:s.stamps,ticket:s.index+1}",
                   "name:'Moon rewards',progress:this.profile")
    text = replace(text, "s.stamps++;this.tone();", """s.stamps++;
      this.profile.cash+=25;
      if(!this.profile.unlocks.includes('wash'))this.profile.unlocks.push('wash');
      this.bonusUsed=false;
      this.tone();""")
    text = replace(text, "this.state=newShift();this.feedback", "this.state=newShift();this.bonusUsed=false;this.feedback")
    text = replace(text, "s.handUsed=false;s.resets++", "s.handUsed=false;this.bonusUsed=false;s.resets++")
    text = replace(text, "(s.handUsed?'used':'ready')",
                   "(!s.handUsed?'ready':!this.bonusUsed&&this.profile.unlocks.includes('wash')?'extra ready':'used')")
    text = replace(text, "The hand-wash sink is rationed to once per ticket.", "No washes left for this ticket.")
    text = replace(text, "if(s.handUsed){this.feedback=", """if(s.handUsed && !this.bonusUsed && this.profile.unlocks.includes('wash')){
        this.bonusUsed=true;
        this.probe('extra-wash');
      }else if(s.handUsed){this.feedback=""")
    text = replace(text, "this.feedback=q.state==='completed'?'Ticket archived. F7 recalls it.':String(q.error||q.state);",
                   """if(q.state==='completed'){
        if(name==='scan'){
          if(saves.exists(slot))this.action('load');
          else this.profileReady=true;
          return;
        }
        if(name==='load'){
          const p=q.progress;
          if(q.progressVersion!==saves.progressVersion||!p||!Number.isSafeInteger(p.cash)||
             p.cash<0||!Array.isArray(p.unlocks)||p.unlocks.some(value=>value!=='wash'))
            throw new Error('Invalid Moon profile');
          this.profile=p;this.profileReady=true;
        }
        this.feedback=name==='save'?'Rewards saved.':'Rewards loaded. Your shift stays as it is.';
      }else this.feedback=String(q.error||q.state);""")
    script.write_text(text)
    return project, identity


def prove(build, control, out):
    require(digest(control / "SHA256SUMS") == INVENTORY, "wrong Moon control")
    verify = ["sha256sum", "-c", "--quiet", "SHA256SUMS"]
    subprocess.run(verify, cwd=control, check=True)
    require(not out.is_relative_to(control), "choose a separate evidence directory")
    out.mkdir(parents=True)
    project, identity = author(control, out)
    scene = Path("Scenes/main.judas")
    report = {"identity": identity, "control": INVENTORY, "runs": {}}
    with TemporaryDirectory(prefix="moon-progress-", dir=out) as scratch:
        tmp = Path(scratch)
        env = {key: value for key, value in os.environ.items() if not key.startswith("JUDAS_")}
        env.update(JUDAS_GRAPHICS="opengl", JUDAS_VSYNC="0", JUDAS_WINDOW_SIZE="1280x720",
                   SDL_AUDIODRIVER="dummy", JUDAS_TRACE_FIXED="1")
        for key in ("DATA", "CONFIG", "STATE", "CACHE"):
            env["XDG_" + key + "_HOME"] = str(tmp / key)
        saves = tmp / "DATA/judas/games" / identity / "Saves"
        slot = saves / "ProgressSlots/rewards.save"

        def play(name, commands, shot):
            package = tmp / name
            with (out / (name + "-export.log")).open("w") as log:
                stage_player(build, "native", project, package, log, env)
            require(digest(package / scene) == digest(project.parent / scene), "stale scene")
            script = out / (name + ".txt")
            script.write_text("FRAMES 96\nLOG_EVERY 0\nWAIT_SERVICES save 12000 2\n" +
                              commands + f"SCREENSHOT {shot} {out / (name + '.png')}\n")
            log = out / (name + ".log")
            with log.open("w") as output:
                subprocess.run([package / "judas"], cwd=package, env=dict(env, JUDAS_TEST_SCRIPT=str(script)),
                               stdout=output, stderr=subprocess.STDOUT, timeout=120, check=True)
            rows = events(log.read_text())
            require(rows and all(row["mode"] == "progress" and row["version"] == 1 for row in rows),
                    "progress contract missing, see " + str(log))
            require(slot.is_file() and not list((saves / "Slots").glob("*.save")), "unexpected storage mode")
            report["runs"][name] = dict(scene=digest(package / scene), player=digest(package / "judas"),
                                        script=digest(package / "Assets/game.js"), slot=digest(slot),
                                        bytes=slot.stat().st_size, events=rows)
            return rows

        first = play("earned", """ACTION stamp 1 10 11
ACTION rinse 1 18 19
ACTION stamp 1 25 26
ACTION fold 1 32 33
ACTION save 1 42 43
WAIT_SERVICES save 12000 42
""", 70)
        reward = dict(cash=25, unlocks=["wash"])
        saved = first[-1]
        require(saved["event"] == "save-completed" and saved["profile"] == reward and
                saved["ticket"] == 2 and saved["strikes"] == 1 and saved["moves"] == 2,
                "rewards must be earned in a non-fresh shift")
        print("PASS earned extra wash and 25 credits on ticket 2", flush=True)
        source = project.parent / scene
        source.write_text(replace(source.read_text(), "background-color 0.02 0.026 0.062",
                                  "background-color 0.105 0.025 0.10"))
        second = play("reopened", """WAIT_SERVICES save 12000 10
ACTION hand 1 56 57
ACTION rinse 1 63 64
ACTION hand 1 70 71
ACTION hand 1 77 78
""", 40)
        before, after = report["runs"].values()
        require(before["scene"] != after["scene"] and before["script"] == after["script"] and
                before["slot"] == after["slot"], "changed something other than the scene")
        expected = dict(first[0], event="load-completed", profile=reward)
        require(same(second[:2], [first[0], expected]), "cold load must return rewards to a clean shift")
        require([row["event"] for row in second[2:]] == ["hand-wash", "rinse", "extra-wash", "hand-wash"]
                and second[-2]["values"][1] == 1 and second[-1]["values"][1] == 0
                and second[-1]["moves"] == 3, "extra wash did not clear static exactly once")
        print("PASS edited scene, fresh shift, unchanged rewards and usable second wash", flush=True)
    subprocess.run(verify, cwd=control, check=True)
    (out / "results.json").write_text(json.dumps(report, indent=2) + "\n")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("build", "control", "out"):
        parser.add_argument("--" + name, required=True, type=Path)
    args = parser.parse_args()
    prove(args.build.resolve(), args.control.resolve(), args.out.resolve())
