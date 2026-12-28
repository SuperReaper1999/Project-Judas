#pragma once

struct EditorContext;
struct EditorSceneViewport;
struct SceneObject;

namespace EditorPlanetView {
// Scene tools share the ordinary editor session, document and camera.
void Draw(EditorContext &, EditorSceneViewport &, const SceneObject &, bool &owns);
const char *OrbitHint(const EditorContext &, const EditorSceneViewport &, const SceneObject &);
// Consume globe clicks before a brush or construction tool runs.
bool Landing(EditorContext &, EditorSceneViewport &, const SceneObject *, bool mouse);
void PreviewBase(EditorContext &, EditorSceneViewport &, const SceneObject *, bool mouse, bool cancel);
}
