# Maintain the developer handbook

Start from the behaviour someone can reproduce. Trace a control or public
binding to its owner, inputs, lifetime, failure path and fallback. Check the
corresponding fixture and run the smallest relevant user workflow. State
the target platform and distinguish source-only tools from installed files.

## Ownership

Keep the task in its owning guide. Link related examples and the generated
reference instead of copying declarations. Preserve public anchors, feature
metadata and managed release sections. Update the documentation registry
when adding a guide. Keep test history, qualification, release notes, policy,
licences and asset provenance in their own records.

## Frozen predecessor

The source repository contains one immutable snapshot of the preceding
reference under `history/2026-12-30/`. Its manifest identifies the exact
Git revision, ZIP digest and each original path, byte length and SHA-256.
It includes tracked Markdown, the full docs tree, the guide registry and SDK
inventory. For an audit compare each member with the Git blob at that
revision. Do not extract it into the handbook, register it as a guide or
include it in a package. Subsequent edits use normal version control.

## Checks from the source checkout

```sh
python3 tools/release_docs.py --write
python3 scripts/check_current_docs.py --require-tracked
python3 -m unittest discover -s tests -p test_current_docs.py
python3 -m unittest discover -s tests -p test_release_docs.py
node scripts/check_judasjs_api.mjs
```

`tools/verification/current-docs.json` explicitly registers current owned Markdown,
including project/example entry points and the native physics module map. Add new
current guides there in the same change. The checker rejects missing files/anchors,
stale managed summaries and accidental historical exclusions; it does not prove
runtime semantics. The API checker verifies declarations/wrappers/examples with
negative drift controls; actual native/application tests supply behaviour evidence.

Validate copyable commands with matching tools and isolated output paths. An SDK
can exclude native source or source-only example projects; identify those paths
rather than implying every referenced file is installed. Verify staged SDK docs
and complete inventory/checksums after changing packaged documentation.

## Feature catalogue

Keep the practical instructions and limits in the registered guide under `docs/`.
Add one single-line comment per distinct task below its title, for example
`<!-- judas-feature: Experimental | Opt-in | Preview a room -->`.
Use **Included**, **Opt-in** or **Example**. Use a unique plain-text label.
The generator links to that guide automatically. Optionally append
` | #heading-slug` before the closing space and comment delimiter for a
specific section. The tracked-link check validates these destinations. Keep entries Experimental
through preparation and human review. After publication, replace Experimental
with the exact published version, such as `2.5.0-alpha.1`, only for confirmed
shipped work. Keep the corresponding notes registered while cited.

Run the checks above and review the generated [feature table](FEATURES.md)
in the diff. A changed or removed entry makes the previous table stale.
The checker rejects duplicate titles, invalid modes, versions ahead of the
publication receipt and missing cited notes. It cannot discover a feature
that nobody documented or verify that an author chose the right release.
Review feature scope against source, release notes and real workflow evidence.
Keep individual methods in the separate [API inventory](judasjs/API_INVENTORY.md).

## Source, publication and contributor authority

`engine-version.json` owns source identity. `RELEASE_STATUS.json` is a dated
publication receipt and is not updated by documentation cleanup or a development
checkpoint. The single current-version curated notes file is release input;
obsolete notes for an older publication are not required in the active tree.
`CURRENT_FINDINGS.json` owns the generated limitations table. Refresh managed
blocks with `tools/release_docs.py`; never rewrite a receipt as new qualification.

Finish source/document edits before source-aware builds/tests. Record actual
binary identities; a stale-binary refusal is not a pass. Work on Experimental,
preserve unrelated local work and follow root AGENTS.md for commits/pushes.
Main promotion, releases and selected consumer SDK changes require their explicit
operator authority. Ordinary docs cleanup does not grant it.

## Implementation verification map

Use these source owners when changing the corresponding guide family. Public
arguments/results are independently covered by `docs/judas.d.ts`, the module
catalogue and the API checker; native/application scopes come from the validation
manifest and exact baseline receipts, not this table alone.

| Guide family | Current source / integration boundary |
| --- | --- |
| Application, editor, SDK | EngineHost, Application, InteractivePlay, SceneSession, `src/editor/EditorCorePanels.cpp`, `src/editor/EditorToolPanels.cpp`, workspace/presenter, CMake and `packaging/sdk-inventory.json` |
| Scripts, lifecycle, debugging | ScriptSystem, `src/scripting/Modules.json`, module handlers/library fragments and debugger, compiled project modules |
| Assets, import, named content, exports | AssetDatabase/ResourceManager, ModelImport, NamedAuthoring/AuthoringDocument, `tools/SceneAuthor.cpp`, build/export services |
| Animation, retargeting, IK, physical poses | SkeletalAnimation, WorldAnimation, AnimationRetarget, FullBodyIK/PhysicalAnimation, WorldPersistence, animation binding module |
| Rigid/planar mechanics, queries, events | PhysicsWorld, production `src/physics/WorldMk2*`, geometry/filter/query and event owners; Simulation authoritative schedule |
| Vehicles, structural damage, materials | Wheels/powertrains, JointMaterial, Deformable/PanelBending, `src/deformables/MaterialBatch.h`, finite connections and persistence participants |
| Terrain, planetary charts, streaming | `src/terrain/TerrainCook.cpp`, TerrainPersistence/RenderPages, WorldStreaming, WorldOrigin, navigation publication and terrain binding module |
| Rendering, light, materials, particles | Renderer, `src/render/*`, `src/lighting/*`, particle owners, appearance/material codecs and rendering bindings |
| Water, weather, atmosphere | WorldWater/WorldWeather, `src/fluid/GameWater*`, project policy, current water bindings and explicit unsupported save/region cases |
| Saves, migrations, mods, networking | SaveService/WorldPersistence, SaveEvolution, mod registry/package owners, NetworkSession/NetworkTransport; dedicated/replica authority |
| UI, text, localization, audio/input | RuntimeUI/UIStack/RuntimeUIControls, UIAssetEditor, text/layout/localization, audio backend, InputMap/device/local-player routing |
| Build/platform/debug workflow | CMake identity/feature selection, packaging scripts, Android/browser builders, selected CI workflows, bounded storage and actual tool parsers |

The API checker reports the declaration and example counts for the current
checkout. The cookbook's native VM/world cases establish behavior separately.
Use the corresponding receipt or CI run when citing lifecycle and persistence
qualification.

## Audit a source claim

Use `tools/verification/guide-coverage.json` in the checkout. Find the
guide by its repository path and follow its owner files. For a script
member use `docs/judasjs/api-inventory.json` to find its declaration
and owning reference. Follow the operation into the module registered
in `src/scripting/Modules.json`. Check the wrapper as well as the native
handler, including omitted arguments and unavailable components.
The ledger identifies where to check a claim. It does not establish a
runtime pass. Keep the entry current when moving a guide or an owner.
