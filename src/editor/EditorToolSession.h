#pragma once
#include <glm/vec3.hpp>
#include <vector>
#include <cstdint>
#include <string>

// A request contains values only. Never retain a panel, document or UI callback.
struct EditorHistoryTarget {
    enum Kind { Scene, Terrain, Road, Water, Asset } kind = Scene;
    std::string label, key;
    uint64_t revision = 0;
    bool undo = false, redo = false;

    bool Matches(const EditorHistoryTarget &other, bool forward) const {
        return kind == other.kind && label == other.label && key == other.key &&
               revision == other.revision && (forward ? redo && other.redo : undo && other.undo);
    }
};

struct EditorToolSession {
    enum Tool { Select, Transform, Brush, Route, Body, Tiles, PlanetStamp, PlanetBase } active = Transform;
    // Visiting a place or preparing a new base must never move the selected one.
    struct Placement {
        double latitude = 0, longitude = 0;
        float baseWidth = 8, baseDepth = 6, bearing = 0;
        bool levelBase = false;
        bool ValidLocation() const {
            return latitude >= -90 && latitude <= 90 && longitude >= -180 && longitude <= 180;
        }
    };
    Placement site, selectedBase;
    uint64_t baseObject = 0;
    std::string baseRevision;
    uint64_t visitPlanet = 0, visitFeature = 0;
    uint64_t placeBase = 0, foundation = 0;
    uint64_t stampOwner = 0;
    bool workLight = false;
    std::string surfaceError;
    void BeginSurface(Tool tool, uint64_t id) {
        active = tool;
        stampOwner = id;
        stampPath.clear();
        surfaceError.clear();
        stampTextureLayer = -1;
    }
    double stampRadius = 12, stampHeight = 2, volumeDepth = 3, volumeRadius = 2;
    int stampLayer = -1;
    std::string stampTexture;
    int stampTextureLayer = -1;
    std::vector<glm::dvec3> stampPath;
    const char *SurfaceBrush() const {
        switch (stampLayer) {
        case -1: return "Raise";
        case -2: return "Smooth";
        case -3: return "Flatten";
        case -4: return "Lower";
        case -5: return "Excavate";
        case -6: return "Fill rock";
        default: return stampLayer >= 4 ? "Paint globe" : "Paint terrain";
        }
    }
    EditorHistoryTarget world, asset, pending;
    bool roadDirty = false, waterDirty = false;
    bool reviewPlay = false;
    std::string waterLabel = "pond";
    const char *brushLabel = "Brush"; // Static tool label supplied by the terrain controls.
    bool resetRoad = false, resetWater = false;
    bool assetSeen = false, requested = false, forward = false, text = false;

    EditorHistoryTarget Resolve(uint64_t generation, bool undo, bool redo) const {
        using H = EditorHistoryTarget;
        if (active == Brush || active == Route || active == Body) {
            auto kind = active == Brush ? H::Terrain : active == Route ? H::Road : H::Water;
            if (world.kind == kind) return world;
            return {kind, "draft", {}};
        }
        if (asset.kind == H::Asset) return asset;
        return {H::Scene, "scene", {}, generation, undo, redo};
    }
    bool Take(const EditorHistoryTarget &target, bool next) {
        if (!requested || next != forward || !pending.Matches(target, next)) return false;
        requested = false;
        return true;
    }
};
