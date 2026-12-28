#pragma once

struct EditorContext;
struct EditorSceneViewport;
struct SceneObject;

namespace EditorPlanetView {
// Scene tools share the ordinary editor session, document and camera.
void Draw(EditorContext &, EditorSceneViewport &, const SceneObject &, bool &owns);
}
