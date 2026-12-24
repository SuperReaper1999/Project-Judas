#pragma once
#include "TextureData.h"
#include <array>
#include <vector>
#include <string>
#include <optional>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
// Factors are scene-linear. Images carry RGBA8 or cooked mip chains; shader
// interpretation is per material role. Cook mip semantics for the intended role.
enum class MaterialModel { Legacy, PBR, Unlit };
enum class MaterialAlpha { Opaque, Mask, Blend };
struct MaterialSampler {int wrapS=10497,wrapT=10497,minFilter=9987,magFilter=9729;};
struct MaterialMap {std::string asset;TextureData embedded;
 std::vector<uint8_t> encodedImage; // retained encoded PNG/JPEG for self-contained cooking, not a source path
 MaterialSampler sampler;int uvSet=0;glm::vec2 scale{1},offset{0};float rotation=0;};
struct MaterialDefinition {
 MaterialModel model=MaterialModel::PBR;
 MaterialAlpha alpha=MaterialAlpha::Opaque;
 glm::vec4 baseColor{1};float metallic=0,roughness=.5f;
 glm::vec3 emissive{0};float emissiveIntensity=1,normalStrength=1,occlusionStrength=1,alphaCutoff=.5f;
 bool doubleSided=false,flipV=false;glm::vec2 uvScale{1},uvOffset{0};
 // base colour, metallic-roughness, normal, occlusion, emissive
 std::array<MaterialMap,6> maps; // slot 5 is linear height (red), UV0
 enum class Relief { Off, Parallax, Displacement };
 Relief relief=Relief::Off;
 float heightScale=0;
 // Fractions of dry linear RGB and roughness removed at full wetness.
 float wetness=0, wetDarkening=.35f, wetSmoothing=.5f;
};
// Resolve once on a private upload copy. Explicit instance overrides still win.
inline void ResolveMaterialWetness(MaterialDefinition& m) {
 if (m.model != MaterialModel::PBR || m.wetness == 0) return;
 const float factor = 1.f - m.wetness * m.wetDarkening;
 m.baseColor.r *= factor;
 m.baseColor.g *= factor;
 m.baseColor.b *= factor;
 m.roughness *= 1.f - m.wetness * m.wetSmoothing;
 m.wetness = 0;
}
struct MaterialOverride {
 std::optional<glm::vec4> baseColor;
 std::optional<float> metallic,roughness,emissiveIntensity;
 std::optional<glm::vec3> emissive;
 std::optional<glm::vec2> uvScale,uvOffset;
 std::optional<MaterialAlpha> alpha;
 std::optional<float> alphaCutoff,normalStrength,occlusionStrength;
 std::optional<bool> doubleSided;
 // Absent inherits; empty explicitly removes. GPU handles never enter durable state.
 std::array<std::optional<std::string>,5> textures;
};
struct MaterialSlot {std::string asset;MaterialOverride overrides;bool useSource=false;};
bool ValidateMaterial(const MaterialDefinition&,std::string& error);
bool ParseMaterial(const std::string&,MaterialDefinition&,std::string& error);
std::string SerializeMaterial(const MaterialDefinition&);
bool LoadMaterial(const std::string&,MaterialDefinition&,std::string& error);
bool SaveMaterial(const std::string&,const MaterialDefinition&,std::string& error);
MaterialDefinition ApplyMaterialOverride(const MaterialDefinition&,const MaterialOverride&);
std::string EncodeMaterialSlots(const std::vector<MaterialSlot>&);
bool DecodeMaterialSlots(const std::string&,std::vector<MaterialSlot>&,std::string& error);

// Copies factors/samplers/asset IDs without transient decoded or encoded images.
MaterialDefinition MaterialSettings(const MaterialDefinition&);

MaterialOverride ComposeMaterialOverrides(const MaterialOverride&,const MaterialOverride&);
bool MaterialOverrideEmpty(const MaterialOverride&);
std::string EncodeMaterialOverrides(const MaterialOverride&);
bool DecodeMaterialOverrides(const std::string&,MaterialOverride&,std::string&);
bool PatchMaterialOverrides(const std::string&,MaterialOverride&,std::string&);
