#include "TerrainV2Editor.h"
#include "EditorCreationMenu.h"
#include "EditorDesign.h"
#include "EditorVisuals.h"
#include "LandscapeScope.h"
#include "TerrainPair.h"
#include "TerrainRevision.h"
#include "terrain/TerrainAsset.h"
#include "terrain/TerrainComponent.h"
#include "imgui.h"
#include <filesystem>

namespace {
bool Editable(const SceneObject *tile) {
    return LandscapeScope::Tile(tile) && !tile->parent && !tile->prefabRoot &&
           tile->body->enabled && tile->render->visible && tile->renderVisible &&
           tile->transform.scale == glm::vec3(1) && tile->transform.rotation == glm::quat(1, 0, 0, 0);
}

bool ReadTile(EditorContext &c, const SceneObject &o, TerrainV2::AssetPages &pages, std::string &error) {
    if (!Editable(&o) || !TerrainV2::ValidateOwnerPlacement(o, error)) {
        error = "Use two visible, unrotated ground tiles with collision enabled.";
        return false;
    }
    const auto *asset = c.assets.Find(o.landscape->asset);
    if (!asset || asset->missing || asset->type != AssetType::Terrain) {
        error = "The terrain asset for " + o.name + " is missing.";
        return false;
    }
    if (std::filesystem::exists(std::filesystem::path(c.project.RootDir()) / "Authoring" / "Lakes" /
                                (o.landscape->asset + ".lake"))) {
        error = o.name + " has a shaped bed. Edit the water, or remove it before reshaping this pair.";
        return false;
    }
    if (!pages.Open(asset->path, error)) return false;
    const auto &meta = pages.Index().metadata;
    if (meta.chart || meta.samplesX > 513 || meta.samplesZ > 513 || !meta.edits.empty()) {
        error = "Use two planar tiles up to 513 x 513 samples without caves or rock edits.";
        return false;
    }
    return true;
}
} // namespace

// The river editor recomputes from its original dry bed. Check against the two
// currently published revisions, including when switching modes or moving a bed.
bool LandscapeScope::ProtectPair(EditorContext &c, SceneObjectId a, SceneObjectId b,
                                 const TerrainV2::Source &left, const TerrainV2::Source &right,
                                 std::string &error) {
    const auto &scene = c.document.GetScene();
    auto open = [&](const SceneObject &tile, TerrainV2::AssetPages &pages) {
        const auto *asset = c.assets.Find(tile.landscape->asset);
        if (!asset || asset->missing || asset->type != AssetType::Terrain || !pages.Open(asset->path, error)) {
            error = "Cannot check the edges of " + tile.name + ". Restore its terrain asset first.";
            return false;
        }
        return true;
    };
    auto half = [](const TerrainV2::Source &s) {
        return .5f * s.spacing * glm::vec2(s.samplesX - 1, s.samplesZ - 1);
    };
    TerrainV2::Source published[2];
    for (const auto &other : scene.Objects()) {
        if (!other.landscape || other.id == a || other.id == b) continue;
        TerrainV2::AssetPages pages;
        if (!Tile(&other) || other.parent || other.transform.rotation != glm::quat(1,0,0,0) ||
            other.transform.scale != glm::vec3(1)) {
            error = "Cannot check " + other.name + ". Use upright planar landscape tiles.";
            return false;
        }
        if (!open(other, pages)) return false;
        const auto &meta = pages.Index().metadata;
        if (meta.chart) {
            error = "Cannot combine a planar tile pair with a planet chart.";
            return false;
        }
        for (int i = 0; i != 2; ++i) {
            const auto &owner = *scene.Find(i ? b : a);
            const auto &edited = i ? right : left;
            const auto delta = other.transform.position - owner.transform.position;
            const auto gap = glm::abs(glm::vec2(delta.x, delta.z)) - half(meta) - half(edited);
            if (gap.x > 0 || gap.y > 0) continue;
            if (gap.x < 0 && gap.y < 0) {
                error = other.name + " overlaps " + owner.name + ". Separate these tiles first.";
                return false;
            }
            auto &old = published[i];
            if (old.heights.empty()) {
                TerrainV2::AssetPages current;
                if (!open(owner, current)) return false;
                const auto &base = current.Index().metadata;
                if (base.samplesX != edited.samplesX || base.samplesZ != edited.samplesZ ||
                    base.spacing != edited.spacing) {
                    error = owner.name + " changed size. Reopen the tile pair.";
                    return false;
                }
                if (!current.ReadAll(old, error)) return false;
            }
            // Protect the full facing edge for partial neighbours, only the
            // common corner for diagonal tiles. Never modify a third source.
            const unsigned nx = edited.samplesX, nz = edited.samplesZ;
            const unsigned x0 = gap.x == 0 && delta.x > 0 ? nx - 1 : 0;
            const unsigned z0 = gap.y == 0 && delta.z > 0 ? nz - 1 : 0;
            const unsigned x1 = gap.x == 0 ? x0 + 1 : nx;
            const unsigned z1 = gap.y == 0 ? z0 + 1 : nz;
            for (unsigned z = z0; z < z1; ++z) for (unsigned x = x0; x < x1; ++x) {
                const auto j = z * nx + x;
                if (old.heights[j] != edited.heights[j] || old.weights[j] != edited.weights[j]) {
                    error = "This reaches " + other.name + ". Move inward or edit that pair instead.";
                    return false;
                }
            }
        }
    }
    return true;
}

bool TerrainV2Editor::PairValid(const Scene &scene) const {
    if (!paired) return false;
    for (const auto *part : {&paired->a, &paired->b}) {
        const auto *o = scene.Find(part->id);
        if (!Editable(o) || o->transform.position != part->position ||
            o->landscape->asset != part->terrain || o->render->meshAsset != part->mesh) return false;
    }
    return true;
}

bool TerrainV2Editor::Matches(const EditorDocument &doc) const {
    if (!loaded) return false;
    if (paired)
        return doc.Selection().size() == 2 && doc.IsSelected(paired->a.id) && doc.IsSelected(paired->b.id) &&
               PairValid(doc.GetScene());
    const auto *o = doc.GetScene().Find(doc.Selected());
    return doc.Selection().size() == 1 && o && o->landscape && o->render && o->render->meshAsset == meshId;
}

bool TerrainV2Editor::Review(EditorDocument &doc) const {
    if (paired) {
        if (!PairValid(doc.GetScene())) return false;
        doc.Select(paired->b.id);
        doc.Select(paired->a.id, true);
        return true;
    }
    for (const auto &o : doc.GetScene().Objects())
        if (o.landscape && o.render && o.render->meshAsset == meshId) {
            doc.Select(o.id);
            return true;
        }
    return false;
}

bool TerrainV2Editor::OpenPair(EditorContext &c, const SceneObject &a, const SceneObject &b) {
    if (Pending()) {
        error = "Finish your landscape draft before changing the working area.";
        return false;
    }
    Pair next;
    auto capture = [&](const SceneObject &o, Pair::Tile &tile, TerrainV2::Source &s) {
        TerrainV2::AssetPages pages;
        if (!ReadTile(c, o, pages, error) || !pages.ReadAll(s, error)) return false;
        tile = {o.id, o.transform.position, o.landscape->asset, o.render->meshAsset, pages.Index().fingerprint};
        return true;
    };
    TerrainV2::Source joined;
    if (!capture(a, next.a, next.first) || !capture(b, next.b, next.second) ||
        !TerrainPair::PairGrid(next.first, next.second, next.b.position - next.a.position, joined, error, true))
        return false;
    joined.layerTextures = next.first.layerTextures;
    joined.layerColours = next.first.layerColours;
    joined.layerSurfaces = next.first.layerSurfaces;
    joined.materialDetail = next.first.materialDetail;
    joined.chunkCells = next.first.chunkCells;
    if (!TerrainV2::Validate(joined, error)) return false;
    next.scene = c.document.Path();
    paired = std::move(next);
    StartPairPreview(std::move(joined), c.panels);
    return true;
}

bool TerrainV2Editor::PairChanged() const {
    const auto &p = *paired;
    bool changed = false;
    TerrainPair::ForSamples(p.first, p.b.position - p.a.position, source, [&](size_t i, size_t l, size_t r) {
        changed |= p.first.heights[i] != source.heights[l] || p.second.heights[i] != source.heights[r] ||
                   p.first.weights[i] != source.weights[l] || p.second.weights[i] != source.weights[r];
    });
    return changed;
}

bool TerrainV2Editor::PublishPair(EditorContext &c) {
    auto &doc = c.document;
    const auto &p = *paired;
    if (!Matches(doc) || doc.EditInProgress() || Busy() || gesture || p.scene != doc.Path()) {
        error = "The selection changed. Review the original pair or discard this draft.";
        return false;
    }
    for (const auto *part : {&p.a, &p.b}) {
        TerrainV2::AssetPages pages;
        if (!ReadTile(c, *doc.GetScene().Find(part->id), pages, error)) return false;
        if (pages.Index().fingerprint != part->fingerprint) {
            error = "A tile has changed on disk. Discard the draft and reopen the pair.";
            return false;
        }
    }
    auto left = p.first, right = p.second;
    TerrainPair::ForSamples(p.first, p.b.position - p.a.position, source, [&](size_t i, size_t l, size_t r) {
        left.heights[i] = source.heights[l];
        left.weights[i] = source.weights[l];
        right.heights[i] = source.heights[r];
        right.weights[i] = source.weights[r];
    });
    if (!LandscapeScope::ProtectPair(c, p.a.id, p.b.id, left, right, error) ||
        !TerrainV2::Validate(left, error) || !TerrainV2::Validate(right, error)) return false;
    // Same immutable revisions as road grading. Neither original is overwritten
    // and the scene cannot reference only half of the new seam.
    TerrainRevision::Products a, b;
    if (!TerrainRevision::Cook(left, c, a, "brush-", error) ||
        !TerrainRevision::Cook(right, c, b, "brush-", error)) return false;
    doc.BeginEdit();
    TerrainRevision::Install(doc.GetScene().Find(p.a.id), a);
    TerrainRevision::Install(doc.GetScene().Find(p.b.id), b);
    doc.CommitEdit();
    if (!doc.ValidationError().empty()) {
        error = doc.ValidationError();
        return false;
    }
    c.requests.rescanAssets = true;
    c.panels.status = "Both tiles updated. Save the scene to keep the new surfaces.";
    return true;
}

void TerrainV2Editor::ClosePair(EditorPanelState &state) {
    paired.reset();
    loaded = dirty = productsDirty = editing = false;
    resetPending = true;
    undo.clear();
    redo.clear();
    before = source = {};
    path.clear();
    meshId.clear();
    ClearPreview();
    error.clear();
    ++revision;
    state.session.active = EditorToolSession::Select;
}

void TerrainV2Editor::ScopeControls(EditorContext &c, const SceneObject &o, const SceneObject *peer) {
    auto &doc = c.document;
    auto &ui = c.panels;
    auto &session = ui.session;
    const bool blocked = Pending() || creation.Active() || doc.EditInProgress();
    if (peer) {
        ImGui::TextColored(EditorVisuals::AccentColor(), "Two tiles");
        ImGui::TextWrapped("%s  +  %s", o.name.c_str(), peer->name.c_str());
        ImGui::BeginDisabled(blocked);
        if (ImGui::Button("Use one tile", {-1, 0})) doc.Select(o.id);
        ImGui::SetItemTooltip("Keep %s selected", o.name.c_str());
        ImGui::EndDisabled();
    } else if (LandscapeScope::Tile(&o)) {
        std::vector<const SceneObject *> neighbours;
        for (const auto &other : doc.GetScene().Objects())
            if (LandscapeScope::Edge(o, other)) neighbours.push_back(&other);
        if (!neighbours.empty()) {
            ImGui::BeginDisabled(blocked);
            auto include = [&](const SceneObject *other) {
                doc.Select(other->id);
                doc.Select(o.id, true);
                editing = false;
                session.active = EditorToolSession::Select;
            };
            if (neighbours.size() == 1) {
                const auto label = std::string("Edit both tiles  /  ") + LandscapeScope::Edge(o, *neighbours[0]);
                if (ImGui::Button(label.c_str(), {-1, 0})) include(neighbours[0]);
                ImGui::SetItemTooltip("Include %s for sculpting, painting, roads and rivers.", neighbours[0]->name.c_str());
            } else if (ImGui::BeginCombo("##editPair", "Edit across a seam")) {
                for (const auto *other : neighbours) {
                    const auto label = std::string(LandscapeScope::Edge(o, *other)) + "   " + other->name;
                    ImGui::PushID(std::to_string(other->id).c_str());
                    if (ImGui::Selectable(label.c_str())) include(other);
                    ImGui::PopID();
                }
                ImGui::EndCombo();
            }
            ImGui::EndDisabled();
        }
    }
    if (o.landscape->planet) return;
    if (!Matches(doc) && Pending()) {
        if (ImGui::Button("Review ground draft", {-1, 0})) Review(doc);
    }
    ImGui::BeginDisabled(blocked);
    const float half = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * .5f;
    const bool row = half >= ImGui::CalcTextSize("Draw water").x + 2 * ImGui::GetStyle().FramePadding.x;
    auto open = [&](bool road, const char *label, bool pending) {
        if (ImGui::Button(label, {row ? half : -1, 0}) &&
            RequestEditorCreation(ui, c.requests, road ? "open.road" : "open.water") && !pending) {
            if (paired) ClosePair(ui);
            session.active = road ? EditorToolSession::Route : EditorToolSession::Body;
            ui.showSceneView = true;
            ui.status = road ? "Choose a road shape or click in Scene to draw." : "Choose a shape and draw in Scene.";
        }
        ImGui::SetItemTooltip("%s", road ? "Roads, junctions, roundabouts and rail" :
                    peer ? "Draw a river across the shared edge" : "Pond, river or coast");
    };
    open(true, session.roadDirty ? "Road draft" : "Draw road", session.roadDirty);
    if (row) ImGui::SameLine();
    open(false, session.waterDirty ? "Water draft" : peer ? "Draw river" : "Draw water", session.waterDirty);
    ImGui::EndDisabled();
}
