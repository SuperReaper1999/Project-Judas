#include "EditorPluginComponents.h"
#include "AssetDependencies.h"
#include "EditorContext.h"
#include "EditorDocument.h"
#include "EditorScriptWorkflow.h"
#include "Project.h"
#include "SceneFingerprint.h"
#include "planet/PlanetGeography.h"
#include <algorithm>
#include <cmath>
#include <filesystem>

namespace PluginComponents {
uint32_t AssetKind(const AssetRecord *asset) {
    if (!asset || !IsValidAssetId(asset->id) || asset->missing || asset->readOnly || !asset->owner.empty()) return 0;
    switch (asset->type) {
    case AssetType::Material: return JUDAS_MATERIAL;
    case AssetType::Audio: return JUDAS_EMITTER;
    case AssetType::Script: return JUDAS_SCRIPT;
    default: return 0;
    }
}

namespace {
bool ValidRange(float x, float lo, float hi) {
    return std::isfinite(x) && x >= lo && x <= hi;
}

}

bool LocalReceipt(const EditorContext &c, const std::string &id, std::string &receipt) {
    namespace fs = std::filesystem;
    const auto *a = c.assets.Find(id);
    if (!IsValidAssetId(id) || !a || a->missing || a->readOnly || !a->owner.empty()) return false;
    std::error_code ec;
    const auto root = fs::canonical(c.project.AssetsDir(), ec);
    if (ec) return false;
    const std::string meta = a->path + kAssetMetaExtension;
    for (const auto &path : {a->path, meta}) {
        const auto file = fs::canonical(path, ec);
        if (ec || !fs::is_regular_file(file, ec) || ec || fs::is_symlink(path, ec) || ec) return false;
        const auto rel = file.lexically_relative(root);
        if (rel.empty() || *rel.begin() == ".." || fs::file_size(file, ec) > 8*1024*1024 || ec) return false;
    }
    std::string source, actual, error, hash, metaHash;
    AssetType type;
    if (!AssetDatabase::ReadMeta(meta, actual, type, source, error) || actual != id || type != a->type ||
        !AssetDatabase::ValidateAssetFile(a->path, type, error) ||
        !SceneFingerprintSha256File(meta, metaHash, error) || !SceneFingerprintSha256File(a->path, hash, error)) return false;
    receipt = id + "/" + a->relativePath + "/" + hash + "/" + metaHash;
    return true;
}

bool AssetReceipt(const EditorContext &c, const std::string &id, uint32_t kind, std::string &receipt) {
    const auto *a=c.assets.Find(id);
    if (!a) return false;
    // Kind zero is reserved for direct texture dependencies of a material.
    if (kind ? AssetKind(a) != kind : a->type != AssetType::Texture) return false;
    if (!LocalReceipt(c,id,receipt)) return false;
    std::string error;
    if (kind == JUDAS_MATERIAL) {
        std::set<AssetId> maps;
        std::set<std::string> auxiliary;
        if (!CollectAssetDependencies(*a, maps, auxiliary, error) || !auxiliary.empty()) return false;
        for (const auto &map : maps) {
            std::string texture;
            if (!AssetReceipt(c, map, 0, texture)) return false;
            receipt += "/" + texture;
        }
    }
    return true;
}

JudasComponentView Describe(const SceneObject &o, const Scene &scene) {
    JudasComponentView view{};
    auto &v = view.values;
    if (o.ui) view.present |= JUDAS_BOUND_UI;
    const bool box = o.render && o.render->shape == SceneShape::Box;
    if (box) {
        view.present |= JUDAS_BOX_RENDER;
        for (int i=0; i<3; ++i) {
            v.half_extents[i] = o.render->halfExtents[i];
            v.color[i] = o.render->color[i];
        }
        if (!o.render->materials.empty() && !o.render->materials.front().asset.empty()) {
            view.present |= JUDAS_MATERIAL;
            view.material = o.render->materials.front().asset.c_str();
        }
    }
    const bool body = o.body && o.body->shape == SceneShape::Box && !o.body->planar &&
                      o.body->motion != SceneBodyMotion::Kinematic;
    const unsigned axial = !o.body || o.body->planar || o.body->motion==SceneBodyMotion::Kinematic ? 0u :
        o.body->shape==SceneShape::Cylinder ? unsigned(JUDAS_CYLINDER_BODY) :
        o.body->shape==SceneShape::Capsule ? unsigned(JUDAS_CAPSULE_BODY) : 0u;
    if (body || axial) {
        view.present |= axial ? axial : unsigned(JUDAS_BOX_BODY);
        if(axial){v.radius=o.body->radius;v.half_height=o.body->halfExtents.y;}
        v.mass = o.body->mass;
        v.dynamic_body = o.body->motion == SceneBodyMotion::Dynamic;
        for (int i=0; i<3; ++i) view.collider_half_extents[i] = o.body->halfExtents[i];
    }
    if (o.light && o.light->kind == SceneLightKind::Point) {
        view.present |= JUDAS_POINT_LIGHT;
        v.intensity = o.light->intensity;
        v.range = o.light->range;
    }
    if (o.renderCamera && o.renderCamera->lens.projection == CameraProjectionKind::Perspective) {
        view.present |= JUDAS_RENDER_CAMERA;
        v.fov = o.renderCamera->verticalFovDegrees;
    }
    if (o.audioEmitter) {
        view.present |= JUDAS_EMITTER;
        view.audio = o.audioEmitter->asset.c_str();
        v.volume = o.audioEmitter->volume;
    }
    if (o.characterMotor) {
        view.present |= JUDAS_MOTOR;
        v.radius = o.characterMotor->radius;
        v.half_height = o.characterMotor->halfHeight;
    }
    if (!o.scripts.empty()) {
        view.present |= JUDAS_SCRIPT;
        view.script_count = uint32_t(o.scripts.size());
        view.first_script = o.scripts.front().asset.c_str();
    }
    const SceneObject *planet = nullptr;
    if (o.prefabRoot || o.landscape || o.planet || o.basicWater || o.fluidVolume ||
        PlanetGeography::Find(scene, o.id, planet)) {
        view.reason = "Use the prefab or world authoring tools for this object.";
        return view;
    }
    view.writable = JUDAS_EMITTER | JUDAS_SCRIPT;
    if (!o.render || box) view.writable |= JUDAS_BOX_RENDER;
    if (box) view.writable |= JUDAS_MATERIAL;
    if (!o.light || (view.present & JUDAS_POINT_LIGHT)) view.writable |= JUDAS_POINT_LIGHT;
    if (!o.renderCamera || (view.present & JUDAS_RENDER_CAMERA)) view.writable |= JUDAS_RENDER_CAMERA;
    if (!o.wheel && !o.deformable && !o.socket && !o.ragdoll && !o.powertrain && !o.joint &&
        o.transform.scale == glm::vec3(1)) {
        if (!o.characterMotor && (!o.body || body)) view.writable |= JUDAS_BOX_BODY;
        if (!o.characterMotor)
            view.writable |= o.body ? axial : unsigned(JUDAS_CYLINDER_BODY | JUDAS_CAPSULE_BODY);
        if (!o.body) view.writable |= JUDAS_MOTOR;
    }
    return view;
}

std::string Stage(EditorDocument &doc, SceneObject &o, const JudasComponentEdit &e, const EditorContext &c,
                  std::string &receipt) {
    auto view = Describe(o, doc.GetScene());
    if (!e.kind || (e.kind & (e.kind-1)) || !(view.writable & e.kind))
        return view.reason ? view.reason : "Incompatible component, motion owner or scale.";
    std::string asset, error;
    if (e.kind == JUDAS_EMITTER || e.kind == JUDAS_MATERIAL || e.kind == JUDAS_SCRIPT) {
        if (e.asset[32]) return "Expected a terminated asset ID.";
        asset.assign(e.asset, 32);
        if (!AssetReceipt(c, asset, e.kind, receipt))
            return "Check the local asset type and material maps (8 MiB per file).";
    }
    if (e.kind == JUDAS_BOX_RENDER || e.kind == JUDAS_BOX_BODY) {
        glm::vec3 half;
        for (int i=0; i<3; ++i) {
            if (!ValidRange(e.half_extents[i], .001f, 10000)) return "Invalid box half extents.";
            half[i] = e.half_extents[i];
        }
        if (e.kind == JUDAS_BOX_RENDER) {
            if (!o.render) o.render.emplace();
            o.render->halfExtents = half;
            for (int i=0; i<3; ++i) {
                if (!ValidRange(e.color[i], 0, 1)) return "RGB values must be in [0,1].";
                o.render->color[i] = e.color[i];
            }
        } else {
            if (e.dynamic_body > 1 || !ValidRange(e.mass, .001f, 1e6f)) return "Invalid motion or mass.";
            if (!o.body) o.body.emplace();
            o.body->halfExtents = half;
            o.body->mass = e.mass;
            o.body->motion = e.dynamic_body ? SceneBodyMotion::Dynamic : SceneBodyMotion::Static;
        }
        return {};
    }
    switch (e.kind) {
    case JUDAS_CYLINDER_BODY:
    case JUDAS_CAPSULE_BODY:
        if (!ValidRange(e.radius,.001f,10000) || !ValidRange(e.half_height,.001f,10000) ||
            !ValidRange(e.mass,.001f,1e6f) || e.dynamic_body>1)
            return "Invalid axial collider radius, straight half-height, mass or motion.";
        if (!o.body) o.body.emplace();
        o.body->shape=e.kind==JUDAS_CYLINDER_BODY?SceneShape::Cylinder:SceneShape::Capsule;
        o.body->radius=e.radius;
        o.body->halfExtents={e.radius,e.half_height,e.radius};
        o.body->mass=e.mass;
        o.body->motion=e.dynamic_body?SceneBodyMotion::Dynamic:SceneBodyMotion::Static;
        break;
    case JUDAS_POINT_LIGHT:
        if (!ValidRange(e.intensity,0,10000) || !ValidRange(e.range,.01f,10000)) return "Invalid light.";
        if (!o.light) o.light.emplace();
        o.light->intensity = e.intensity;
        o.light->range = e.range;
        break;
    case JUDAS_RENDER_CAMERA:
        if (!ValidRange(e.fov,1,178)) return "Invalid perspective FOV.";
        if (!o.renderCamera) o.renderCamera.emplace();
        o.renderCamera->verticalFovDegrees = e.fov;
        break;
    case JUDAS_MOTOR:
        if (!o.characterMotor) o.characterMotor.emplace();
        o.characterMotor->radius = e.radius;
        o.characterMotor->halfHeight = e.half_height;
        if (!ValidCharacterMotor(*o.characterMotor,error)) return error;
        break;
    case JUDAS_MATERIAL:
        if (o.render->materials.empty()) o.render->materials.emplace_back();
        o.render->materials.front().asset = asset;
        break;
    case JUDAS_EMITTER:
        if (!o.audioEmitter) o.audioEmitter.emplace();
        o.audioEmitter->asset = asset;
        o.audioEmitter->volume = e.volume;
        if (!ValidAudioSettings(*o.audioEmitter)) return "Invalid audio settings.";
        break;
    case JUDAS_SCRIPT:
        if (!AttachEditorScript(doc, o.id, c.assets, asset, error)) return error;
        break;
    default: return "Unknown component.";
    }
    return {};
}
}
