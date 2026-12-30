# Create, play and export a rotating box

Start with the Linux SDK. You will get a project you can reopen, a script
you can change and a game you can move to another directory. Use the tools
from one SDK together. Windows source experiments are outside the supported
distribution.

## Prepare the machine

Extract the whole SDK into its own directory. You need a graphics session,
Node.js for the authoring tools and a compatible C++ compiler and system
development libraries for native Play and Export. Check the installed
[Linux requirements](DISTRIBUTION.md#native-sdk) and [Node lookup rules](judasjs/compiled-projects.md#launching-an-installed-linux-sdk).
The SDK supplies the parser. You do not need the engine repository or a
project-local npm install. Only open projects you trust.

From the extracted directory run these commands. Python 3 runs the verification tool. The verification step
checks the installed files against the package manifest.

```sh
python3 tools/package_sdk.py verify .
node --version
c++ --version
./judas_editor
```

## Create the project

1. Choose **File → New project…**. In **Directory** enter the path of a
   new writable folder outside the SDK. Give it the name **SDK First Game**.
2. Pick **3D script starter** under **Template**, then **Create**. The
   empty template has no script camera or spinning box.
3. Look for **My rotating box - edit Assets/game.js** in Hierarchy.
   The project folder now contains `SDK_First_Game.judasproj`, the startup
   scene `Scenes/main.judas` and the tracked script `Assets/game.js`.

## Play and make one change

Press **F5** or **Play**. Allow the first native compilation to finish.
The **Game** view shows a blue-green box spinning about its Y axis.
Press **F5** again to stop. The Scene camera is independent of the game
camera.

Select the box. In **Inspector → Scripts** open **Script settings** if
collapsed. Set **Rotation Speed** (`rotationSpeed` in code) to **0**,
save the scene with **Ctrl+S** and play again. The box should stay still. Stop, set it to **1**, save and
reopen the project file. Check the rotation once more. Changes made in
ordinary Play are temporary.

[Read the starter](judasjs/examples/first-project.js) to see how it works.
The constructor stores per-instance state. The `update(dt)` callback
accumulates frame time and writes a quaternion to the transform. It does
not run on the `fixedUpdate` physics clock. The presentation
callback places the view at (0, 2, 6), facing the box at (0, 2, 0).
Destroy releases the view. Adding a dynamic Body would give physics control
over motion and change the premise of this example.

## Export a desktop game

Stop Play. With the project saved, choose **File → Build & Export…**. Confirm **Startup scene** is
`Scenes/main.judas`. Set **Package directory** to a fresh sibling of your
project and choose **Export desktop game**. Save pending edits first.

For the same operation from a terminal, run the following in the SDK
directory with a fresh destination. Set these paths to the folders you chose.

```sh
project="$HOME/Games/First/SDK_First_Game.judasproj"
output="$HOME/Games/First-build"
./judas_script_check "$project"
./judas_export "$project" "$output"
cd "$output"
./judas game.judasproj
```

Close the editor, move the entire output folder and launch the game again
from the new directory. The packaged player needs its data and compatible
runtime libraries. Players do not need Node.js, the compiler or the SDK.
Keep the original project for editing.

## If you get stuck

| Symptom | Check |
|---|---|
| Starter script missing | Restore the full SDK including `docs/judasjs/examples/first-project.js`. The template refuses to overwrite an existing `Assets/game.js`. |
| Play fails before the game opens | Read the first compiler diagnostic. If a desktop launcher cannot find Node, launch from a terminal using `JUDAS_NODE="$(command -v node)" ./judas_editor` with an absolute Node path. |
| The box is absent | Check the selected startup scene, active script and camera callback. A scene viewport camera does not become a game camera. |
| The package shows an older edit | Save the scene in Edit mode, verify the startup scene and export to a fresh destination. |

Continue with [input](INPUT.md), [adding a character](CHARACTER_MOTOR.md)
or [a 2D project](2D_QUICKSTART.md).
