# Inspect recovery after a fall

Begin with a clear landing and repeat under an obstruction. Watch support during the rise and check actual displacement after the handover. A refused transition should retain physical control. The alternate brace is a test policy.

From the repo root with NumPy, a desktop session and a Release build containing
judas and judas_model_import_cli, supply the binary directory and a new output directory.

```sh
python3 -Bu tools/workspace_storage.py run -- bash tests/recovery_lab/run.sh build/native /tmp/judas-rise-review
```

The harness generates a disposable Animation Studio performer project, imports it
and starts the normal player three times. Open lab/lab.judasproj to replay the full arm
strength case. The moderate route holds jump for 50% shoulder and elbow effort. The weak route holds the run action at startup to reduce one
shoulder and elbow to 8% effort. Both use identical authored joint targets.
Each directory contains a log and screenshots every three simulation ticks.
Run measure.py with the output directory to recheck all three logs.

The opt-in solverDrives setting uses bounded relative angular drives on the
full active rig. Reserve driven joints for the controller. The authored clip
supplies intent. The feet and centre of mass feed back into ankle control.
The script reads solved palm contacts against the floor and releases the drives
on sustained asymmetric support. It waits for sustained upright foot support
before requesting character movement. The normal animation path remains the default.

This single flat-floor rig uses simplified joint geometry. The tuck is stiff.
No obstacle handling, universal joint limits or general recovery policy is implied.

Run `bash tests/recovery_lab/compare.sh /path/to/output` with FFmpeg and DejaVu
Sans installed for a synchronized comparison. The first knee leads in mid-tuck,
then both legs converge for the transfer. The test checks the change from
palm-dominant pressure to sustained foot loading as well as the motor handover.

## Five-degree grade check

Append `slopes` to the run.sh command to test full strength on flat ground,
head uphill, head downhill and across the grade. The fixture rotates the
floor and prone performer around the same origin. Gravity stays vertical.
The controller receives no heading or incline parameter. The same model,
clip, muscle settings and input run in every case.

Use `bash tests/recovery_lab/compare_slopes.sh /path/to/output` for a four-way
video. The player logs and slopes.json include normal force averaged over
ticks 51–65 for the press and 200–220 for the planted feet, horizontal sole
centre travel from tick 220 to handover, pivot displacement at handover and
horizontal movement during the 22 idle samples before walking. Centre travel
includes rocking on a contact patch. It does not measure pure friction slip.

## Clearance and face-up starts

Run the same guarded command twice with distinct output directories, appending
`blocked` for the prone attempt below a static slab and `supine` for the clear
face-up start. To reuse a test cache across launches, set RECOVERY_CACHE to
a dedicated cache directory. With both output directories available, run

```sh
bash tests/recovery_lab/compare_cases.sh /tmp/blocked /tmp/supine /tmp/cases.mp4
```

The slab underside is 1.16 m above the floor. At tick 75 an upward sphere sweep
tests the remaining space above the pivot. Any hit releases the drives. The
test checks the hit identity, passive torque, head clearance and absence of
motor takeover. This single preflight assumes a static obstruction covering the
rise. It cannot guarantee clearance against a moving beam or a lateral obstacle.

The supine fixture imports a different Rise target clip on the same skeleton.
It draws the heels in, braces on the palms and rotates the soles onto the floor.
The controller reads the pivot orientation to distinguish the prone pressure
check from a seated brace. Both paths share the drive settings, balance and
motor gate. The fixture selects the initial clip at generation time. Selecting
a recovery clip after an arbitrary fall in gameplay remains outside this lab.

## Live gameplay fall

Append `fall` to the guarded run command. The generated project contains both
recovery clips. Open its lab.judasproj and press E once after spawn. Hold Left
Shift before E for a backward knock, Space for a lateral hit, or both for a
torso impact. Relaunch for a new trial. The input selects only the impulse.
An upright Idle character hands off to passive physics before the impulse.
The fixed-step script waits for 18 consecutive low-speed, load-bearing samples,
checks facing and support distribution and switches targets on the existing
rig. It does not place the body at either clip's starting pose.

The backward case must brace, transfer load and walk. The tested forward fall
leaves a hand unsupported, so it must release after sustained imbalance. The
side and torso cases must remain passive. These checks describe the measured
landings of this stock rig, not a promise about arbitrary impacts. The pose
test assumes the performer's local forward axis and world-Y gravity.

### Motor return preflight

Run the opt-in [recovery query](../../docs/judasjs/animation-ragdolls.md) in
three generated variants with a matching desktop Release build. Use a new
guarded output directory. The harness keeps the stock poses and effort
policy, substitutes the motor check for the lab-specific ceiling cast and
requests a guarded return with a 1.1 m limit for this rig. It exercises Editor Play and relocated
exports on OpenGL and Vulkan at 720p and 1080p.

```sh
SDL_VIDEODRIVER=x11 python3 tools/workspace_storage.py run -- python3 -Bu tests/recovery_lab/admission.py build/native build/return-check
```

Open the generated normal, supine or blocked lab/lab.judasproj and press
Play. Both unobstructed actors should settle onto their feet and walk. Under
the low ceiling the actor should release effort and remain physical.
The independent three-link native fixture checks a rotated field and
different capsule dimensions. It tests placement and support, not a second
humanoid controller. These are geometric checks, not learned motion.

## Weakened brace after a gameplay fall

For an additional bounded proof, run the normal game with a fresh output directory:

```sh
SDL_VIDEODRIVER=x11 python3 tools/workspace_storage.py run -- python3 -Bu tests/recovery_lab/hand_support.py build/native .cache/recovery-hand --size 1280x720 --graphics opengl
```

The generated test project uses the same backward impulse and waits for the same settled landing in both trials. In the weak trial the left shoulder and elbow are limited to 8% effort from startup; the clear control uses full effort. During this particular supine clip's expected brace window, a fixture-specific check reads actual floor-contact impulses and releases to passive physics after eight consecutively loaded samples with either palm below its small threshold. The clear actor must pass `recoveryStatus`, perform the distance-guarded motor return and walk; the weak actor must release all drives and never return the motor. A separate process loads each run during the rise and repeats the outcome. Results and logs remain in the supplied output directory.

This is a deliberately narrow refusal policy for the stock rig and clip. It does not choose an alternate hand placement, establish a general injury response, or prove recovery after arbitrary falls. `--graphics vulkan` and `--size 1920x1080` select other available configurations; successful offscreen runs alone are not desktop hardware or human acceptance.

## Alternate asymmetric brace

`alternate_brace.py` builds on the preceding fixture without changing it. From the same settled backward fall, the opt-in trial limits A shoulder and elbow effort to 65%. When four consecutive solver samples show an unloaded A palm and a loaded B palm, it changes the existing B shoulder and elbow effort weights from 1.0 to 0.7. It does not move a body or place a hand. The test compares that physically changed brace with the same 65% case without adjustment, verifies a measurable difference in actual B-palm trajectory and contact, checks sustained bilateral foot support and the guarded motor return, and requires subsequent walking. It also keeps the clear control and the 8% passive-refusal case. A cold save is taken during the four-sample decision.

```sh
SDL_VIDEODRIVER=x11 python3 tools/workspace_storage.py run -- python3 -Bu tests/recovery_lab/alternate_brace.py build/native .cache/recovery-alternate --size 1280x720 --graphics opengl
```

Both 65% cases recover in this fixture. The 8% case remains passive.
The adjustment changes the palm path. Keep it confined to this experiment.

### Effort sweep (P7)

The follow-up found **no net benefit**. On one fixed backward fall at 60 Hz,
the original brace recovered at **3 of 7** preselected intermediate effort
settings. The alternate brace recovered at **2 of 7**. Fresh and separate-process
restore outcomes agreed throughout the cloud OpenGL run (llvmpipe, 1280×720).

| Arm A effort | Original brace | Alternate brace |
| --- | --- | --- |
| 40%, 45% | Passive | Passive |
| 50%, 55% | Released at rise ticks 141 and 137 respectively | Released later at tick 351 for both |
| 60% | Walked 1.02 m | Released at tick 351 |
| 65%, 70% | Walked 1.02 m | Walked 1.02 m |

Both also passed the separate controls for refusal at 8% and walking at 100%.
At the two settings where both recovered, mean foot-load imbalance over the
last 24 rise samples fell from 0.252 to 0.191, short of the predeclared 0.10
absolute improvement. Mean maximum sole-centre travel increased from 7.0 to
10.3 mm, including rocking. Losing the 60% recovery also failed the no-loss
criterion. These results describe one rig and landing. The game and engine
defaults remain unchanged.
