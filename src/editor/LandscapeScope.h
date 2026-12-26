#pragma once

#include "EditorDocument.h"
#include <cmath>

struct EditorContext;
namespace TerrainV2 { struct Source; }

// The Inspector and the drawing tools share the same explicit pair selection.
// Bounds are only a discovery hint. Each operation validates the native grids
// and its own limits before it can change the scene.
namespace LandscapeScope {
// Check the proposed revisions against unselected neighbours before cooking either tile.
bool ProtectPair(EditorContext &, SceneObjectId, SceneObjectId, const TerrainV2::Source &,
                 const TerrainV2::Source &, std::string &error);

inline bool Tile(const SceneObject *o) {
    return o && o->landscape && !o->landscape->planet && o->render && o->body;
}

inline const SceneObject *Partner(const EditorDocument &doc, SceneObjectId id) {
    if (doc.Selection().size() != 2 || !doc.IsSelected(id)) return nullptr;
    const auto &ids = doc.Selection();
    const auto *peer = doc.GetScene().Find(ids.front() == id ? ids.back() : ids.front());
    return Tile(peer) ? peer : nullptr;
}

inline const char *Edge(const SceneObject &a, const SceneObject &b) {
    if (!Tile(&a) || !Tile(&b) || a.id == b.id) return nullptr;
    const auto delta = b.transform.position - a.transform.position;
    const auto extent = a.render->halfExtents + b.render->halfExtents;
    if (delta.y != 0) return nullptr;
    if (delta.x == 0 && std::abs(delta.z) == extent.z) return delta.z < 0 ? "north" : "south";
    if (delta.z == 0 && std::abs(delta.x) == extent.x) return delta.x < 0 ? "west" : "east";
    return nullptr;
}
} // namespace LandscapeScope
