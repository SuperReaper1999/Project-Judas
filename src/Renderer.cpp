#include "render/PrimitiveDetail.h"
#include "vulkan/MeshWarmup.h"
#include <chrono>
#include "render/RendererInfrastructure.h"
#include "road/AuthoredMarkings.h"
#include "PerformanceProfiler.h"
#include "CookedTexture.h"
#include "Renderer.h"
#include "render/ShaderLibrary.h"
#include "render/StructuralSkinState.h"
#include "render/ShadowPrimitiveRange.h"
#include "render/SkinnedShadow.h"
#include "render/DrawPalette.h"
#include "SkeletalAnimation.h"
#include "Weather.h"
#include "BasicWater.h"
#include "particles/GpuParticles.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <vector>
#include <limits>
#include <stdexcept>
#include <type_traits>

#include <SDL2/SDL.h>

#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_inverse.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

namespace {
using namespace JudasRender::Shaders;

// First surviving face supplies the same winding reference as a filtered index
// stream. Prepare one candidate per owner at upload time, never scan the full
// exterior when a section is removed during gameplay.
bool StructuralOrientations(const std::vector<MeshSkinVertex>& skin,const std::vector<uint32_t>& indices,
                            const std::vector<MeshPrimitive>& parts,std::vector<std::vector<MeshSkinVertex>>& out) {
    out.clear();out.resize(parts.size());
    for(size_t i=0;i<parts.size();++i){
        std::array<bool,JudasRender::kStructuralSectionLimit> seen{};
        const auto& part=parts[i];
        if(part.first%3||part.count%3||size_t(part.first)+part.count>(indices.empty()?skin.size():indices.size()))return false;
        for(size_t t=part.first;t<size_t(part.first)+part.count;t+=3){
            const auto& binding=skin.at(indices.empty()?t:indices.at(t));
            if(binding.joints1.x>=seen.size())return false;
            for(unsigned k=1;k<3;++k)if(skin.at(indices.empty()?t+k:indices.at(t+k)).joints1.x!=binding.joints1.x)return false;
            if(!seen[binding.joints1.x]){seen[binding.joints1.x]=true;out[i].push_back(binding);}
        }
    }
    return true;
}



constexpr GLenum kMaterialAnisotropyParameter=0x84FE; // GL_TEXTURE_MAX_ANISOTROPY

// Milestone 13: the UI overlay's own tiny shader — deliberately separate
// from kVertexShaderSource/kFragmentShaderSource above rather than a
// reused/branching variant of them. The 3D shader's whole shape (a
// view/projection matrix, a world-space normal, per-fragment lighting) is
// dead weight for a screen-space rectangle, and forcing UI draws through it
// would mean disabling lighting with uniform tricks instead of just not
// having it. `uPosition`/`uSize` are already in PIXELS — this shader
// converts straight to clip space using `uScreenSize`, no separate
// orthographic projection matrix needed. `uUVOffset`/`uUVScale` select a
// sub-rectangle of whatever texture is bound (the whole [0,1] rect for a
// solid-color panel via the white fallback texture, a font atlas glyph's
// own rect for text) — see Renderer::DrawUIRect/DrawUIText.


// Milestone 30: the debug-line shader — world-space position + colour per
// vertex, one view-projection uniform, no lighting, no texture. Kept apart
// from the lit mesh shader for the same reason the UI shader is: it is a
// genuinely different pass (GL_LINES, per-vertex colour, streamed data).


}  // namespace

#include "render/NativeMeshPass.inl"
#include "vulkan/VkRelief.h"
#include "render/ReliefPatches.inl"

Renderer::Renderer():m_render(std::make_unique<JudasRender::RendererInfrastructure>()){}
Renderer::~Renderer()=default;

bool Renderer::CompileShader(GLenum type, const char* source, GLuint& result, bool solid) const {
    const auto profile = m_capabilities.modernTier ? JudasRender::Shaders::Profile::Desktop450
                                                   : JudasRender::Shaders::PortableProfile();
    std::string error;
    if(source==kVertexShaderSource || source==kFragmentShaderSource) {
        // The Android emulator's direct SwiftShader 4 driver charges std140
        // members against default uniform limits. ANGLE and hardware use the UBO.
        bool legacySwiftShader = false;
#ifdef __ANDROID__
        legacySwiftShader = m_capabilities.versionString.find("OpenGL ES 3.0 SwiftShader 4.") != std::string::npos;
        if (legacySwiftShader && source == kVertexShaderSource)
            std::fprintf(stderr, "[Graphics] SwiftShader 4 mesh view uses RGBA32F texels.\n");
#endif
        const bool diffuse = source == kFragmentShaderSource && profile != JudasRender::Shaders::Profile::ES300;
        const char* mesh = source == kFragmentShaderSource
            ? JudasRender::Shaders::MeshFragmentSource(diffuse) : source;
        auto transformed=JudasRender::MakeViewBlockSource(mesh,error,legacySwiftShader);
        if(transformed.empty()){std::fprintf(stderr,"View shader: %s\n",error.c_str());return false;}
#if !defined(__ANDROID__) && !defined(__EMSCRIPTEN__)
        if(diffuse)
            transformed.insert(transformed.find('\n')+1,"#define JUDAS_DIFFUSE_PROBE 1\n");
        if(source==kFragmentShaderSource&&m_capabilities.limits.fragmentTextureUnits>=19)
            transformed.insert(transformed.find('\n')+1,m_capabilities.limits.fragmentTextureUnits>=20
                ? "#define JUDAS_ROOM_PROBE 2\n" : "#define JUDAS_ROOM_PROBE 1\n");
        if(source==kFragmentShaderSource&&m_capabilities.modernTier&&m_capabilities.textureViews&&m_capabilities.limits.fragmentTextureUnits>16)
            transformed.insert(transformed.find('\n')+1,"#define JUDAS_CUBE_ARRAY 1\n");
#endif
        if(m_capabilities.modernTier && !JudasVulkan::Active() && (solid || source==kVertexShaderSource))
            transformed.insert(transformed.find('\n')+1,"#define JUDAS_INSTANCE_FACTORS 1\n");
        if(solid)transformed.insert(transformed.find('\n')+1,"#define JUDAS_SOLID_MESH 1\n");
        if(source==kFragmentShaderSource&&SupportsIndependentShadowResolution())
            transformed.insert(transformed.find('\n')+1,"#define JUDAS_SPLIT_SHADOWS 1\n");
        if(source==kFragmentShaderSource&&m_render->lightStorageVariant)
            transformed.insert(transformed.find('\n')+1,"#define JUDAS_LIGHT_STORAGE 1\n");
        return JudasRender::Shaders::CompileShader(type,transformed.c_str(),result,profile,solid?"mesh-solid":"mesh-view-block");
    }
    return JudasRender::Shaders::CompileShader(type, source, result, profile);
}

// Shader variants share one set of view and lighting inputs. Publish every
// change to both programs, leaving the general program current for draws
// that set additional uniforms (water, terrain, depth-only).
template<class Write>
void Renderer::SetMeshGlobals(Write&& write) {
    auto publish = [&](bool solid) {
        glUseProgram(ColourProgram(solid));
        write([&](const char* name) { return MaterialUniform(name, solid); });
    };
    if (m_solidProgram) publish(true);
    publish(false);
}

bool Renderer::Init() {
    m_render->lightStorageReady=false;m_render->lightStorageUnavailable=false;
    m_shadowContentValid.fill(false);
    m_rejectedShadowLayers=0;
    m_render->shadowCache.Clear();
    m_capabilities = QueryGraphicsCapabilities();
#if !defined(__ANDROID__) && !defined(__EMSCRIPTEN__)
    bool anisotropy = m_capabilities.version.major > 4 ||
        (m_capabilities.version.major == 4 && m_capabilities.version.minor >= 6);
    GLint extensions = 0;
    glGetIntegerv(GL_NUM_EXTENSIONS,&extensions);
    for (GLint i=0; !anisotropy && i<extensions; ++i) {
        const auto* extension=reinterpret_cast<const char*>(glGetStringi(GL_EXTENSIONS,GLuint(i)));
        anisotropy=extension && (!std::strcmp(extension,"GL_EXT_texture_filter_anisotropic") ||
                                 !std::strcmp(extension,"GL_ARB_texture_filter_anisotropic"));
    }
    if (anisotropy) {
        GLint maximum=1;
        glGetIntegerv(GL_MAX_TEXTURE_MAX_ANISOTROPY,&maximum);
        m_maxMaterialAnisotropy=unsigned(std::max(1,maximum));
    }
#endif
    const char* lightPolicy=std::getenv("JUDAS_LIGHT_LISTS");
    if(lightPolicy&&std::strcmp(lightPolicy,"auto")&&std::strcmp(lightPolicy,"texture")&&std::strcmp(lightPolicy,"cpu")&&std::strcmp(lightPolicy,"compute")){
        std::fprintf(stderr,"Unknown JUDAS_LIGHT_LISTS policy; use auto, texture, cpu or compute\n");return false;
    }
    m_render->lightStorageVariant=m_capabilities.modernTier&&m_capabilities.storageBuffers&&(!lightPolicy||
        std::strcmp(lightPolicy,"texture")!=0);
    // Vulkan renames busy transient storage by submission serial. Persistent
    // GL pages instead force intermediate Vulkan submissions and waits.
    m_render->persistentUploads=!JudasVulkan::Active();
    if(const char* setting=std::getenv("JUDAS_PERSISTENT_UPLOADS"))m_render->persistentUploads=std::strcmp(setting,"0")!=0;
    if(const char* batching=std::getenv("JUDAS_RENDER_BATCHING"))m_batchingEnabled=std::strcmp(batching,"0")!=0;
    const char* shadows=std::getenv("JUDAS_SHADOWS");m_shadowsEnabled=!(shadows&&std::string(shadows)=="0");
    std::fprintf(stderr,"Shadow maps: %s\n",m_shadowsEnabled?"on":"off");
    std::fprintf(stderr,"Graphics: %s / %s\n",glGetString(GL_VERSION),glGetString(GL_RENDERER));
    GLint units=0;glGetIntegerv(GL_MAX_TEXTURE_IMAGE_UNITS,&units);m_textureUnitLimit=unsigned(units);std::fprintf(stderr,"Renderer fragment texture units: %d (material path uses 12)\n",units);if(units<12){std::fprintf(stderr,"M57 requires 12 fragment texture units, available %d\n",units);return false;}
    GLuint vertexShader = 0;
    if (!CompileShader(GL_VERTEX_SHADER, kVertexShaderSource, vertexShader)) {
        return false;
    }

    GLuint fragmentShader = 0;
    if (!CompileShader(GL_FRAGMENT_SHADER, kFragmentShaderSource, fragmentShader)) {
        glDeleteShader(vertexShader);
        return false;
    }

    // The optional specialisation only removes fragment rejection. Keep
    // the general shader usable on portable tiers and on a failed link.
    const auto* solidPolicy = std::getenv("JUDAS_SOLID_MESH");
    const bool specialise = m_capabilities.modernTier &&
        (!solidPolicy || std::strcmp(solidPolicy,"0") != 0);
    GLuint solidFragment = 0;
    if (specialise)
        CompileShader(GL_FRAGMENT_SHADER,kFragmentShaderSource,solidFragment,true);
    const bool linked = LinkMeshPrograms(vertexShader,fragmentShader,solidFragment,
                                         m_shaderProgram,m_solidProgram);
    if (solidFragment) glDeleteShader(solidFragment);
    if (linked && specialise && !m_solidProgram)
        std::fprintf(stderr,"[Graphics] Solid mesh shader unavailable, using general mesh shader.\n");
    glDeleteShader(vertexShader);
    glDeleteShader(fragmentShader);
    if (!linked) {
        return false;
    }
    for (bool solid : {false, true}) {
        if (!ColourProgram(solid)) continue;
        const auto loc = [&](const char* name){ return glGetUniformLocation(ColourProgram(solid), name); };
        m_render->meshLocations[solid] = {
            loc("uModel"), loc("uNormalMatrix"), loc("uColor"), loc("uInstanced"),
            loc("uSkinned"), loc("uStructuralSkin"), loc("uStructuralSections[0]"),
            solid && !JudasVulkan::Active() ? loc("uInstanceFactors") : -1
        };
    }

    // Unit 1: depth array; 14: tiled lights. Material, weather and pose units
    // retain their prior assignments, within the GLES3 sixteen-unit minimum.
    // Sampler types must use distinct units even when uSkinned is false.
    // Initialize this before the first ordinary draw; a project need not
    // render a skeleton first to make its boxes and spheres valid GL draws.
#ifdef __EMSCRIPTEN__
    // WebGL validates the type of active integer attributes even when the
    // skinning branch is disabled. Unskinned VAOs use these generic constants;
    // the GL default is a float and makes their otherwise valid draws fail.
    glVertexAttribI4ui(3, 0, 0, 0, 0);
    glVertexAttribI4ui(6, 0, 0, 0, 0);
#endif
    SetMeshGlobals([&](auto loc){
        glUniform1i(loc("uTexture"),0);
        glUniform1i(loc("uBones"),15);
        glUniform1i(loc("uWeatherNoise"),13);
        glUniform1i(loc("uShadowMaps"),1);
        if(SupportsIndependentShadowResolution())
            glUniform1i(loc("uDirectionalShadowMaps"),17);
        glUniform1i(loc("uLightGrid"),14);
    });

    glClearColor(0.08f, 0.09f, 0.11f, 1.0f);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);

    m_cubeMesh=CreateMesh(JudasRender::PrimitiveDetail::cube());
#if defined(JUDAS_VULKAN)
    // Use the stock mesh VAO before loading any project resources. Even
    // streaming worlds may draw primitives before their first asset arrives.
    if (JudasVulkan::Active() && !m_nativeMesh) {
        if (auto* mesh = GetMesh(m_cubeMesh)) {
            glBindVertexArray(mesh->vao);
            JudasVulkan::WarmBoundMesh(m_shaderProgram, m_solidProgram, sizeof(JudasRender::MeshInstance));
            glBindVertexArray(0);
        }
    }
#endif
    m_sphereMesh=CreateMesh(JudasRender::PrimitiveDetail::sphere());
    m_render->curved[m_sphereMesh.id]=m_sphereMesh.generation;

    // The "no real texture" fallback DrawMesh substitutes for an invalid
    // TextureHandle (see ResolveTexture) — a single opaque white pixel, so
    // `texColor * tintColor` reduces to exactly `tintColor`, reproducing
    // every pre-Milestone-9 solid-color DrawBox/DrawSphere call exactly.
    // Colour-only meshes, untextured terrain layers and solid UI quads
    // share this pixel. On modern GL give it immutable, single-level storage
    // and initialise it directly, without the asset upload or mip generation.
#if !defined(__ANDROID__) && !defined(__EMSCRIPTEN__)
    if (!JudasVulkan::Active() && m_capabilities.modernTier && glTexStorage2D && glClearTexImage) {
        GpuTexture pixel;
        pixel.width = pixel.height = 1;
        pixel.uploadedBytes = 4;
        pixel.alive = true;
        glGenTextures(1, &pixel.textureId);
        glBindTexture(GL_TEXTURE_2D, pixel.textureId);
        glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, 1, 1);
        constexpr unsigned char white[] = {255, 255, 255, 255};
        glClearTexImage(pixel.textureId, 0, GL_RGBA, GL_UNSIGNED_BYTE, white);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glBindTexture(GL_TEXTURE_2D, 0);
        m_whiteTexture = InstallTexture(std::move(pixel));
        TraceResourceOperation(ResourceTracePoint::TextureCreated, m_whiteTexture.id, sizeof(white));
    } else
#endif
    {
        TextureData white;
        white.width = white.height = 1;
        white.pixels = {255, 255, 255, 255};
        m_whiteTexture = CreateTexture(white);
    }

    // A small default so a mesh drawn before the caller's first SetLighting
    // call (shouldn't happen in practice, but costs nothing to guard) is at
    // least dimly visible rather than pitch black.
    SetLighting(glm::vec3(0.3f, 0.6f, 0.4f), glm::vec3(1.0f), glm::vec3(0.15f));
    // Milestone 14: no dynamic lights until the caller's first
    // SetDynamicLights call — explicit rather than relying on GLSL's own
    // zero-initialized-uniform default, so this is true by construction,
    // not by an implementation detail of the driver.
    SetDynamicLights({});

    // --- Milestone 15: shadow-mapping resources ---
    GLuint shadowVertexShader = 0;
    if (!CompileShader(GL_VERTEX_SHADER, kShadowVertexShaderSource, shadowVertexShader)) {
        return false;
    }
    GLuint shadowFragmentShader = 0;
    if (!CompileShader(GL_FRAGMENT_SHADER, kShadowFragmentShaderSource, shadowFragmentShader)) {
        glDeleteShader(shadowVertexShader);
        return false;
    }
    const bool shadowLinked = LinkProgram(shadowVertexShader, shadowFragmentShader, m_shadowShaderProgram);
    glDeleteShader(shadowVertexShader);
    glDeleteShader(shadowFragmentShader);
    if (!shadowLinked) {
        return false;
    }
    m_uShadowModel = glGetUniformLocation(m_shadowShaderProgram, "uModel");
    m_uShadowInstanced=glGetUniformLocation(m_shadowShaderProgram,"uInstanced");
    m_uShadowSkinned=glGetUniformLocation(m_shadowShaderProgram,"uSkinned");m_uShadowBones=glGetUniformLocation(m_shadowShaderProgram,"uBones");
    m_uShadowStructuralSkin=glGetUniformLocation(m_shadowShaderProgram,"uStructuralSkin");m_uShadowStructuralSections=glGetUniformLocation(m_shadowShaderProgram,"uStructuralSections[0]");
    m_uShadowLightViewProj = glGetUniformLocation(m_shadowShaderProgram, "uLightViewProj");
    glUseProgram(m_shadowShaderProgram);
    glUniform1i(m_uShadowBones, 15);

    // One depth-texture/FBO pair per shadow slot (src/Light.h), created
    // once and reused every frame — never allocated/freed per-light or
    // per-draw (see docs/ARCHITECTURE.md, "Milestone 15, Resource
    // ownership"). GL_NEAREST filtering (not the usual GL_LINEAR) because
    // this engine does its own multi-tap PCF filtering in the fragment
    // shader (see kFragmentShaderSource's ComputeShadowFactor) — linearly
    // filtering raw, unblended depth VALUES before comparison would
    // average depths together in a way that's meaningless (and wrong) for
    // a shadow test, unlike ordinary color filtering. GL_CLAMP_TO_EDGE
    // wrapping plus an explicit in-shader bounds check (rather than
    // GL_CLAMP_TO_BORDER with a border color) keeps this to GL surface
    // this engine already has — see ComputeShadowFactor's own "outside
    // the shadow map's coverage counts as fully lit" comment.
    if (!ReserveShadowLayers(1)) return false;
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glBindTexture(GL_TEXTURE_2D, 0);

    // --- Milestone 13: UI overlay shader + quad ---
    GLuint uiVertexShader = 0;
    if (!CompileShader(GL_VERTEX_SHADER, kUIVertexShaderSource, uiVertexShader)) {
        return false;
    }
    GLuint uiFragmentShader = 0;
    if (!CompileShader(GL_FRAGMENT_SHADER, kUIFragmentShaderSource, uiFragmentShader)) {
        glDeleteShader(uiVertexShader);
        return false;
    }
    const bool uiLinked = LinkProgram(uiVertexShader, uiFragmentShader, m_uiShaderProgram);
    glDeleteShader(uiVertexShader);
    glDeleteShader(uiFragmentShader);
    if (!uiLinked) {
        return false;
    }

    m_uiUTextVertices=glGetUniformLocation(m_uiShaderProgram,"uTextVertices");
    m_uiUScreenSize = glGetUniformLocation(m_uiShaderProgram, "uScreenSize");
    m_uiUPosition = glGetUniformLocation(m_uiShaderProgram, "uPosition");
    m_uiUSize = glGetUniformLocation(m_uiShaderProgram, "uSize");
    m_uiUColor = glGetUniformLocation(m_uiShaderProgram, "uColor");
    m_uiUTexture = glGetUniformLocation(m_uiShaderProgram, "uTexture");
    m_uiUSceneLinear = glGetUniformLocation(m_uiShaderProgram, "uSceneLinear");
    m_uiUExposure = glGetUniformLocation(m_uiShaderProgram, "uExposure");
    m_uiUMapMode = glGetUniformLocation(m_uiShaderProgram, "uMapMode");
    m_uiUMapCross = glGetUniformLocation(m_uiShaderProgram, "uMapCross");
    m_uiUUVOffset = glGetUniformLocation(m_uiShaderProgram, "uUVOffset");
    m_uiUUVScale = glGetUniformLocation(m_uiShaderProgram, "uUVScale");
    glUseProgram(m_uiShaderProgram);
    glUniform1i(m_uiUTexture, 0);

    // A single non-indexed unit quad (two triangles, top-left origin,
    // [0,1]x[0,1]) reused for every DrawUIRect/DrawUIText glyph call —
    // per-draw placement/size/UV-rect come entirely from uniforms (see
    // kUIVertexShaderSource), so no per-call vertex upload is needed, the
    // same "one shared mesh, transform via uniforms" shape DrawBox/
    // DrawSphere already use with m_cubeMesh/m_sphereMesh.
    const float kUnitQuadVertices[12] = {
        0.0f, 0.0f, 1.0f, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 1.0f,
    };
    glGenVertexArrays(1, &m_uiQuadVao);
    glBindVertexArray(m_uiQuadVao);
    glGenBuffers(1, &m_uiQuadVbo);
    glBindBuffer(GL_ARRAY_BUFFER, m_uiQuadVbo);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(sizeof(kUnitQuadVertices)),
                 kUnitQuadVertices, GL_STATIC_DRAW);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 2 * sizeof(float), nullptr);
    glEnableVertexAttribArray(0);
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);

    glGenVertexArrays(1,&m_textVao);glBindVertexArray(m_textVao);
    glGenBuffers(1,&m_textVbo);glBindBuffer(GL_ARRAY_BUFFER,m_textVbo);
    glVertexAttribPointer(0,2,GL_FLOAT,GL_FALSE,4*sizeof(float),nullptr);glEnableVertexAttribArray(0);
    glVertexAttribPointer(1,2,GL_FLOAT,GL_FALSE,4*sizeof(float),reinterpret_cast<void*>(2*sizeof(float)));glEnableVertexAttribArray(1);
    glBindVertexArray(0);glBindBuffer(GL_ARRAY_BUFFER,0);

    // --- Milestone 30: debug-line shader + streamed VBO ---
    GLuint debugVertexShader = 0;
    if (!CompileShader(GL_VERTEX_SHADER, kDebugVertexShaderSource, debugVertexShader)) return false;
    GLuint debugFragmentShader = 0;
    if (!CompileShader(GL_FRAGMENT_SHADER, kDebugFragmentShaderSource, debugFragmentShader)) {
        glDeleteShader(debugVertexShader);
        return false;
    }
    const bool debugLinked = LinkProgram(debugVertexShader, debugFragmentShader, m_debugShaderProgram);
    glDeleteShader(debugVertexShader);
    glDeleteShader(debugFragmentShader);
    if (!debugLinked) return false;
    m_debugUViewProjection = glGetUniformLocation(m_debugShaderProgram, "uViewProjection");
    glGenVertexArrays(1, &m_debugVao);
    glBindVertexArray(m_debugVao);
    glGenBuffers(1, &m_debugVbo);
    glBindBuffer(GL_ARRAY_BUFFER, m_debugVbo);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float), nullptr);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float),
                          reinterpret_cast<const void*>(3 * sizeof(float)));
    glEnableVertexAttribArray(1);
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);

    // Milestone 15: until the first real BeginShadowPass call each frame
    // (every interactive-loop frame calls it three times — see
    // Application.cpp; TestHarness.cpp's own render path never does,
    // since shadows remain an interactive-loop-only concern, the same
    // scoping Milestone 13/14 already established for UI/dynamic
    // lighting), each shadow slot's light-space matrix must still map any
    // real-world point to an OUT-OF-RANGE shadow coordinate (z > 1), so
    // ComputeShadowFactor's own bounds check falls back to "fully lit"
    // rather than an identity matrix that could coincidentally land
    // in-range for points near the origin. This matrix maps EVERY input
    // point to the fixed point (0, 0, 2, 1) regardless of its own
    // position (every column affecting x/y/z is zero except a constant
    // z-translation of 2) — deliberately degenerate, only ever used as
    // this "definitely out of range" placeholder, never a real shadow
    // transform.
    glm::mat4 alwaysOutOfRangeMatrix(0.0f);
    alwaysOutOfRangeMatrix[3][2] = 2.0f;
    alwaysOutOfRangeMatrix[3][3] = 1.0f;
    for (int slot = 0; slot < kShadowMapCount; ++slot) {
        m_shadowLightSpaceMatrix[slot] = alwaysOutOfRangeMatrix;
        m_render->viewUniforms.SetShadow(unsigned(slot),alwaysOutOfRangeMatrix);
    }

    SetMeshGlobals([&](auto loc){
        glUniform1i(loc("uPointShadowMaps"),16);
    });
    SetDirectionalCascadeCount(1);
    m_render->viewUniforms.SetCamera(m_view,m_projection);
    if (!InitNativeMeshPass()) return false;
    m_render->geometry.Configure(m_capabilities.modernTier && m_capabilities.multiDrawIndirect &&
                                 !m_nativeMesh && m_batchingEnabled);
    return true;
}

Renderer::ScopedTerrainResources::ScopedTerrainResources(Renderer& owner)
    : renderer(owner), previous(owner.m_render->trackShadowResources) {
    renderer.m_render->trackShadowResources=false;
}
Renderer::ScopedTerrainResources::~ScopedTerrainResources() {
    renderer.m_render->trackShadowResources=previous;
}
void Renderer::TraceResourceOperation(ResourceTracePoint point, unsigned int handle, std::size_t bytes,
                                      bool trackGeometry) const {
    if(trackGeometry && m_render->trackShadowResources)++m_shadowResourceRevision;
    if (trackGeometry && m_render->trackShadowResources &&
        (point == ResourceTracePoint::MeshCreated || point == ResourceTracePoint::MeshDestroyed))
        ++m_meshBoundsRevision;
    if (!m_resourceTrace) return;
    ResourceTraceEvent event{point, {}, {}};
    event.handle = handle;
    event.bytes = bytes;
    event.contextCurrent = GraphicsContextCurrent();
    m_resourceTrace(event);
}

void Renderer::UploadPosePalette(const std::vector<glm::mat4>& pose) {
    JUDAS_PROFILE_SCOPE("Pose palette upload");
#if defined(__ANDROID__) || defined(__EMSCRIPTEN__)
    if(!m_poseTexture)glGenTextures(1,&m_poseTexture);
    glActiveTexture(GL_TEXTURE15);glBindTexture(GL_TEXTURE_2D,m_poseTexture);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA32F,4,GLsizei(pose.size()),0,GL_RGBA,GL_FLOAT,pose.data());
    glActiveTexture(GL_TEXTURE0);
#else
    if (!JudasVulkan::Active()) {
        auto lookup = m_render->poseUploads.Resolve(pose);
        if (lookup.slot < m_render->poseStorage.size()) {
            auto& storage = m_render->poseStorage[lookup.slot];
            const bool create = !storage.buffer;
            if (create) {
                glGenBuffers(1, &storage.buffer);
                glGenTextures(1, &storage.texture);
            }
            glActiveTexture(GL_TEXTURE15);
            glBindTexture(GL_TEXTURE_BUFFER, storage.texture);
            if (lookup.upload) {
                const auto bytes = pose.size() * sizeof(glm::mat4);
                glBindBuffer(GL_TEXTURE_BUFFER, storage.buffer);
                glBufferData(GL_TEXTURE_BUFFER, GLsizeiptr(bytes), pose.data(), GL_STREAM_DRAW);
                if (create) glTexBuffer(GL_TEXTURE_BUFFER, GL_RGBA32F, storage.buffer);
                JUDAS_PROFILE_COUNTER("Pose upload bytes",double(bytes),ProfileCounterMode::Sum);
            } else {
                JUDAS_PROFILE_COUNTER("Pose upload reuses",1,ProfileCounterMode::Sum);
            }
            glActiveTexture(GL_TEXTURE0);
            return;
        }
    }
    // Oversize and overflow poses keep the original streaming path.
    if(!m_poseBuffer)glGenBuffers(1,&m_poseBuffer);
    if(!m_poseTexture)glGenTextures(1,&m_poseTexture);
    glBindBuffer(GL_TEXTURE_BUFFER,m_poseBuffer);
    glBufferData(GL_TEXTURE_BUFFER,GLsizeiptr(pose.size()*sizeof(glm::mat4)),pose.data(),GL_STREAM_DRAW);
    glActiveTexture(GL_TEXTURE15);glBindTexture(GL_TEXTURE_BUFFER,m_poseTexture);
    glTexBuffer(GL_TEXTURE_BUFFER,GL_RGBA32F,m_poseBuffer);glActiveTexture(GL_TEXTURE0);
#endif
}
void Renderer::Shutdown() {
    m_nativeMesh.reset();
    for (auto& entry : m_anisotropicSamplers) glDeleteSamplers(1,&entry.second);
    m_anisotropicSamplers.clear();
    m_render->lightStorageReady=false;
    std::string lightingError;if(!m_render->lightLists.Shutdown(lightingError))std::fprintf(stderr,"Lighting shutdown: %s\n",lightingError.c_str());
    m_render->submission.Clear();m_render->skinnedBounds.Clear();if(m_instanceBuffer)glDeleteBuffers(1,&m_instanceBuffer);m_instanceBuffer=0;
    if(m_lightTexture)glDeleteTextures(1,&m_lightTexture);
    m_lightTexture=0;m_lightTextureRows=0;
    if(m_shadowArray)glDeleteTextures(1,&m_shadowArray);
    if(m_directionalShadowArray)glDeleteTextures(1,&m_directionalShadowArray);
    m_shadowArray=0;m_directionalShadowArray=0;m_shadowLayers=0;
    ShutdownWeather();
    m_render->poseUploads.Clear();
    for (auto& storage : m_render->poseStorage) {
        if (storage.texture) glDeleteTextures(1, &storage.texture);
        if (storage.buffer) glDeleteBuffers(1, &storage.buffer);
        storage = {};
    }
    if(m_poseTexture){glDeleteTextures(1,&m_poseTexture);m_poseTexture=0;}
    if(m_poseBuffer){glDeleteBuffers(1,&m_poseBuffer);m_poseBuffer=0;}
    ResetProjectText();
    for(auto& q:m_profileQueries){if(q.begin)glDeleteQueries(1,&q.begin);if(q.end)glDeleteQueries(1,&q.end);q={};}
    m_profileQueriesReady=false;
    PerformanceProfiler::Get().GPUAvailability(false,"Renderer/context shut down");
    TraceResourceOperation(ResourceTracePoint::RendererShutdownBegin);
    EndRenderTarget();
    ShutdownAppearance();
    m_spriteDraws.clear();m_spriteQuad={};m_spriteMaterials={};m_spritePixelGrid=0;
    m_render->particlePass.Shutdown();
    m_render->gpuParticlePass.Shutdown();
    m_render->waterPass.Shutdown();
    m_terrainGrids.clear();m_terrainGrid=false;
    m_render->instanceArena.Shutdown();
    m_render->geometry.Configure(false);
    m_render->viewUniforms.Shutdown();
    if(m_reliefProgram)glDeleteProgram(m_reliefProgram);
    m_reliefProgram=0;
    if (m_solidProgram) glDeleteProgram(m_solidProgram);
    m_solidProgram=0;
    m_shadowContentValid.fill(false);
    for (unsigned int i = 0; i < m_targets.size(); ++i) DestroyRenderTarget(RenderTargetHandle{i});
    m_targets.clear();
    for (std::size_t i = 0; i < m_meshes.size(); ++i) {
        DestroyMesh(MeshHandle{static_cast<unsigned int>(i),m_meshes[i].generation});
    }
    m_meshes.clear();m_freeMeshes.clear();

    for (std::size_t i = 0; i < m_textures.size(); ++i) {
        DestroyTexture(TextureHandle{static_cast<unsigned int>(i),m_textures[i].generation});
    }
    m_textures.clear();m_freeTextures.clear();

    if (m_shaderProgram) {
        if(m_waterVolumeTexture)glDeleteTextures(1,&m_waterVolumeTexture);
        m_waterVolumeTexture=0;
        m_waterVolumeCapacity=0;
        m_waterVolumeRows.clear();
        glDeleteProgram(m_shaderProgram);
        m_shaderProgram = 0;
    }

    if(m_pointShadowView){glDeleteTextures(1,&m_pointShadowView);m_pointShadowView=0;}
    for (int slot = 0; slot < kShadowMapCount; ++slot) {
        if (m_shadowFbo[slot]) {
            glDeleteFramebuffers(1, &m_shadowFbo[slot]);
            m_shadowFbo[slot] = 0;
        }
    }
    if (m_shadowShaderProgram) {
        glDeleteProgram(m_shadowShaderProgram);
        m_shadowShaderProgram = 0;
    }

    if(m_textVbo){glDeleteBuffers(1,&m_textVbo);m_textVbo=0;}
    if(m_textVao){glDeleteVertexArrays(1,&m_textVao);m_textVao=0;}
    if (m_render->uiMapSampler) glDeleteSamplers(1,&m_render->uiMapSampler);
    m_render->uiMapSampler=0;
    if (m_uiQuadVbo) {
        glDeleteBuffers(1, &m_uiQuadVbo);
        m_uiQuadVbo = 0;
    }
    if (m_uiQuadVao) {
        glDeleteVertexArrays(1, &m_uiQuadVao);
        m_uiQuadVao = 0;
    }
    if (m_uiShaderProgram) {
        glDeleteProgram(m_uiShaderProgram);
        m_uiShaderProgram = 0;
    }
    if (m_debugVbo) { glDeleteBuffers(1, &m_debugVbo); m_debugVbo = 0; }
    if (m_debugVao) { glDeleteVertexArrays(1, &m_debugVao); m_debugVao = 0; }
    if (m_debugShaderProgram) { glDeleteProgram(m_debugShaderProgram); m_debugShaderProgram = 0; }
    m_transientSurface={};m_basicWaterMesh={};m_oceanMesh={};
    m_render->waterPatches.clear();
    m_fontLoaded=false;m_uiFonts.clear();m_defaultUIFont.clear();m_defaultTextFont.reset();m_textFonts.clear();
    TraceResourceOperation(ResourceTracePoint::RendererShutdownEnd);
}

void Renderer::DrawDebugLines(const std::vector<DebugLine>& lines, bool depthTest) {
    if (lines.empty() || m_shadowPassActive || !m_debugShaderProgram) return;
    if (!depthTest) glDisable(GL_DEPTH_TEST);
    std::vector<float> vertices;
    vertices.reserve(lines.size() * 12);
    for (const DebugLine& line : lines) {
        for (const glm::vec3* p : {&line.a, &line.b}) {
            vertices.push_back(p->x); vertices.push_back(p->y); vertices.push_back(p->z);
            vertices.push_back(line.color.r); vertices.push_back(line.color.g); vertices.push_back(line.color.b);
        }
    }
    glUseProgram(m_debugShaderProgram);
    const glm::mat4 viewProjection = m_projection * m_view;
    glUniformMatrix4fv(m_debugUViewProjection, 1, GL_FALSE, glm::value_ptr(viewProjection));
    glBindVertexArray(m_debugVao);
    glBindBuffer(GL_ARRAY_BUFFER, m_debugVbo);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(vertices.size() * sizeof(float)), vertices.data(),
                 GL_STREAM_DRAW);
    glDrawArrays(GL_LINES, 0, static_cast<GLsizei>(lines.size() * 2));
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindVertexArray(0);
    if (!depthTest) glEnable(GL_DEPTH_TEST);
    ++m_stats.drawCalls;
    m_stats.debugLines += static_cast<unsigned int>(lines.size());
}

void Renderer::BeginFrame(int windowWidth, int windowHeight) {
    ++m_reliefFrame;
    m_reliefViewportHeight=windowHeight;
    m_render->detailWidth=windowWidth;
    if(++m_render->detailFrame%64==0){
        auto& tiers=m_render->cameraTiers;
        for(auto it=tiers.begin();it!=tiers.end();)
            if(it->second.frame+64<m_render->detailFrame)it=tiers.erase(it);
            else ++it;
    }
    m_render->skinnedBounds.Clear();
    m_render->poseUploads.Clear();
    m_render->submissionTimings.Begin();
    InvalidateMaterialUniformState();
    PollProfileGPU();
    glViewport(0, 0, windowWidth, windowHeight);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    if(m_linearRendering)BeginLinearPass(windowWidth,windowHeight);
}

void Renderer::SetCamera(const glm::mat4& view, const glm::mat4& projection) {
    if(!m_render->viewUniforms.SetCamera(view,projection)){
        std::fprintf(stderr,"Camera rejected: view must be invertible and matrices finite\n");
        return;
    }
    m_spritePixelGrid=0;
    m_view = view;
    m_projection = projection;
    m_frustum=Frustum(projection*view);
    if(m_shaderProgram)SetMeshGlobals([&](auto loc){
        glUniform1i(loc("uWaterVolumeCount"),0);
    });
}

void Renderer::SetBasicWaterVolumes(const std::vector<BasicWaterInstance>& waters) {
    JUDAS_PROFILE_SCOPE("Water boundary upload");
    if(!m_shaderProgram||waters.empty())return;

    // Four RGBA texels per visible box: world-to-water affine rows, then
    // extents. A reusable table avoids a uniform-array limit on older tiers.
    m_waterVolumeRows.clear();
    std::vector<glm::vec4> planes;
    for(const auto& water:waters){
        if(!water.settings.enabled)continue;
        const auto extents=water.settings.halfExtents;
        if(water.oceanRadius>0) {
            glm::dvec3 top;
            const auto axes=water.SeaFrame(glm::dvec3(glm::inverse(m_view)[3]),top);
            for(unsigned axis=0;axis<3;++axis)
                m_waterVolumeRows.emplace_back(glm::vec3(axes[axis]),float(-glm::dot(axes[axis],top)));
            // Negative W distinguishes a shell from row offsets into polygon planes.
            m_waterVolumeRows.emplace_back(extents,-float(water.oceanRadius));
            continue;
        }
        const auto& pose=water.rotation;
        const auto transform=glm::translate(glm::mat4(1),water.position)*glm::mat4_cast(pose);
        VisualBounds bounds;
        bounds.Include({-extents.x,-extents.y,-extents.z});
        bounds.Include({extents.x,0,extents.z});
        if(!m_frustum.IsVisible(TransformBounds(bounds,transform)))continue;

        const auto worldToLocal=glm::transpose(glm::mat3_cast(glm::inverse(pose)));
        for(unsigned axis=0;axis<3;++axis){
            const auto row=worldToLocal[axis];
            m_waterVolumeRows.emplace_back(row,-glm::dot(row,water.position));
        }
        // The fourth extent channel points into the packed plane tail, plus one.
        auto n=water.settings.footprint.size();
        m_waterVolumeRows.emplace_back(extents,n?float(planes.size()+1):0.f);
        for(size_t i=0;i<n;++i)planes.emplace_back(water.settings.EdgePlane(i),float(n));
    }
    constexpr unsigned volumesPerRow=64;
    constexpr unsigned width=4*volumesPerRow;
    const auto count=unsigned(m_waterVolumeRows.size()/4);
    if(!count)return;
    m_waterVolumeRows.insert(m_waterVolumeRows.end(),planes.begin(),planes.end());
    const unsigned rows=unsigned((m_waterVolumeRows.size()+width-1)/width);
    const unsigned maxRows=unsigned(m_capabilities.limits.textureSize);
    if(rows>maxRows){
        std::fprintf(stderr,"Basic Water optical volume table exceeds device texture limit\n");
        return;
    }
    m_waterVolumeRows.resize(size_t(rows)*width);
    if(!m_waterVolumeTexture)glGenTextures(1,&m_waterVolumeTexture);
    glActiveTexture(GL_TEXTURE4);
    glBindTexture(GL_TEXTURE_2D,m_waterVolumeTexture);
    if(rows>m_waterVolumeCapacity){
        m_waterVolumeCapacity=std::min(maxRows,std::max(rows,m_waterVolumeCapacity*2));
        glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA32F,width,m_waterVolumeCapacity,0,GL_RGBA,GL_FLOAT,nullptr);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
    }
    glTexSubImage2D(GL_TEXTURE_2D,0,0,0,width,rows,GL_RGBA,GL_FLOAT,m_waterVolumeRows.data());
    const auto matrix=m_projection*m_view,inverse=glm::inverse(matrix);
    SetMeshGlobals([&](auto loc){
        glUniform1i(loc("uWaterVolumeCount"),GLint(count));
        glUniform1i(loc("uWaterVolumes"),4);
        glUniformMatrix4fv(loc("uWaterViewProjection"),1,GL_FALSE,glm::value_ptr(matrix));
        glUniformMatrix4fv(loc("uWaterInverseViewProjection"),1,GL_FALSE,glm::value_ptr(inverse));
    });
    glActiveTexture(GL_TEXTURE0);
}

void Renderer::SetLighting(const glm::vec3& direction, const glm::vec3& lightColor,
                            const glm::vec3& ambientColor) {
    m_weatherSun=glm::length(direction)>1.e-6f?glm::normalize(direction):glm::vec3(0,1,0);
    m_weatherSunColour=lightColor;
    m_weatherAmbient=ambientColor;
    SetMeshGlobals([&](auto loc){
        glUniform3fv(loc("uLightDirection"),1,glm::value_ptr(m_weatherSun));
        glUniform3fv(loc("uLightColor"),1,glm::value_ptr(lightColor));
        glUniform3fv(loc("uAmbientColor"),1,glm::value_ptr(ambientColor));
    });
}

#include "RendererScale.inl"

void Renderer::BeginShadowPass(int shadowSlot, const glm::mat4& lightViewProjection) {
    if(shadowSlot<0||shadowSlot>=kShadowMapCount||!m_shadowsEnabled||m_shadowPassActive)return;
    if(!m_render->viewUniforms.SetShadow(unsigned(shadowSlot),lightViewProjection)){
        std::fprintf(stderr,"Shadow chart rejected: matrix must be finite\n");return;
    }
    m_render->shadowCache.Forget(unsigned(shadowSlot));
    if (!ReserveShadowLayers(unsigned(shadowSlot+1))) return;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&m_shadowSavedFramebuffer);glGetIntegerv(GL_VIEWPORT,&m_shadowSavedViewport.x);
    m_profileShadow=BeginProfilePass("Shadow",std::uint64_t(shadowSlot));
    m_shadowLightSpaceMatrix[shadowSlot] = lightViewProjection;
    const auto* coalesce=std::getenv("JUDAS_SHADOW_COALESCE");
    m_render->coalesceOpaqueShadow=!coalesce||std::strcmp(coalesce,"0");
    m_shadowPassActive = true;
    m_currentShadowSlot = shadowSlot;
    m_frustum=Frustum(lightViewProjection);
    ++m_stats.shadowPasses;
    if(m_nativeMesh){
        // The chart stays the current framebuffer and viewport for code that
        // inspects a shadow pass through the graphics API (gates read its depth
        // mid-pass). Drawing does not depend on this binding.
        glBindFramebuffer(GL_FRAMEBUFFER, m_shadowFbo[shadowSlot]);
        glViewport(0, 0, m_graphicsQuality.shadowResolution, m_graphicsQuality.shadowResolution);
        NativeBeginShadowPass(shadowSlot,lightViewProjection);return;
    }

    glBindFramebuffer(GL_FRAMEBUFFER, m_shadowFbo[shadowSlot]);
    const auto resolution=shadowSlot<kLocalShadowBase ? m_graphicsQuality.SunShadowResolution()
                                                     : m_graphicsQuality.shadowResolution;
    glViewport(0, 0, resolution, resolution);
    glClear(GL_DEPTH_BUFFER_BIT);
    glUseProgram(m_shadowShaderProgram);
    glUniformMatrix4fv(m_uShadowLightViewProj, 1, GL_FALSE, glm::value_ptr(lightViewProjection));
}

void Renderer::EndShadowPass() {
    if(!m_shadowPassActive)return;
    if(m_shadowPassActive && m_currentShadowSlot>=0)m_shadowContentValid[unsigned(m_currentShadowSlot)]=true;
    EndProfilePass(m_profileShadow);m_profileShadow=0;
    m_shadowPassActive = false;
    m_frustum=Frustum(m_projection*m_view);
    m_currentShadowSlot = -1;
    if(m_nativeMesh)JudasVulkan::Gfx::EndPass();
    glBindFramebuffer(GL_FRAMEBUFFER,GLuint(m_shadowSavedFramebuffer));glViewport(m_shadowSavedViewport.x,m_shadowSavedViewport.y,m_shadowSavedViewport.z,m_shadowSavedViewport.w);
}

void Renderer::InvalidateShadowSlot(int shadowSlot) {
    if(shadowSlot<0||shadowSlot>=kShadowMapCount)return;
    glm::mat4 outside(0.0f);outside[3][2]=2.0f;outside[3][3]=1.0f;
    m_shadowLightSpaceMatrix[shadowSlot]=outside;
    m_render->viewUniforms.SetShadow(unsigned(shadowSlot),outside);
}

MeshHandle Renderer::CreateMesh(const MeshData& data) {
    auto handle=BeginMeshUpload(data);
    if(!handle.IsValid())return {};
    for(size_t i=0;i<data.materials.size();++i)for(size_t j=0;j<6;++j)
        if(!UploadMeshMap(handle,data,i,j)){DestroyMesh(handle);return {};}
    return handle;
}

MeshHandle Renderer::BeginMeshUpload(const MeshData& source) {
    MeshData compact;
    const bool curved=JudasRender::PrimitiveDetail::generated(source,compact);
    const auto& data=curved?compact:source;
    JUDAS_PROFILE_SCOPE("Mesh geometry upload");
    if (data.skeletal) {
        const auto count=data.skeletal->skeleton.skinNodes.size();
        const auto& remap=data.skeletal->sourceToDraw;
        const auto& slots=data.skeletal->drawSlots;
        if(!remap.empty() || !slots.empty()){
            if(count<=JudasRender::kStructuralSectionLimit || remap.size()!=count || slots.empty() ||
               slots.size()>=count)return {};
            for(auto index:remap)if(index>=data.skeletal->DrawPaletteSize())return {};
            for(unsigned i=0;i<slots.size();++i)
                if(slots[i]>=count || remap[slots[i]]!=i)return {};
        }
        GLint texels=0;
#if defined(__ANDROID__) || defined(__EMSCRIPTEN__)
        glGetIntegerv(GL_MAX_TEXTURE_SIZE,&texels);texels*=4;
#else
        glGetIntegerv(GL_MAX_TEXTURE_BUFFER_SIZE,&texels);
#endif
        if(count==0||count>size_t(texels/4)||count>kModelPaletteLimit||data.skinVertices.size()!=data.vertices.size())return {};
        for(const auto& v:data.skinVertices){float sum=0;
            for(int i=0;i<4;++i){if(v.joints[i]>=count||!std::isfinite(v.weights[i])||v.weights[i]<0)return {};sum+=v.weights[i];if(v.joints1[i]>=count||!std::isfinite(v.weights1[i])||v.weights1[i]<0)return {};sum+=v.weights1[i];}
            if(std::abs(sum-1.f)>1e-4f)return {};
        }
    }else if(!data.skinVertices.empty())return {};
    GpuMesh mesh;
    mesh.lods=data.lods;mesh.lodPixels=data.lodPixels;
    mesh.primitives=data.primitives;for(const auto& material:data.materials)mesh.materials.push_back(CreateMaterial(MaterialSettings(material)));
    mesh.alive = true;
    mesh.structuralEligible=data.skeletal&&data.skeletal->skeleton.skinNodes.size()<=JudasRender::kStructuralSectionLimit&&std::all_of(data.skinVertices.begin(),data.skinVertices.end(),[](const auto& v){return v.weights1==glm::vec4(0);});
    if(data.skeletal){mesh.restSkin=ResolveDrawSkin(*data.skeletal,data.skeletal->skeleton.rest);for(auto& part:data.primitives)if(part.count)mesh.partOrientation.push_back(JudasRender::DrawVertex(data.skinVertices.at(data.indices.empty()?part.first:data.indices.at(part.first)),*data.skeletal));else mesh.partOrientation.emplace_back();}
    if(mesh.structuralEligible)mesh.structuralEligible=StructuralOrientations(data.skinVertices,data.indices,mesh.primitives,mesh.structuralOrientations);
    for(const auto& v:data.vertices)mesh.bounds.Include(v.position);
    mesh.vertexCount = static_cast<GLsizei>(data.vertices.size());

    if (auto range = m_render->geometry.Append(data)) {
        mesh.geometryPage = range->page;
        mesh.vao = range->vao;
        mesh.vbo = mesh.ebo = range->buffer;
        mesh.firstIndex = range->firstIndex;
        mesh.baseVertex = range->baseVertex;
        mesh.indexCount = GLsizei(data.indices.size());
    } else {
        glGenVertexArrays(1, &mesh.vao);
        glBindVertexArray(mesh.vao);

        glGenBuffers(1, &mesh.vbo);
        glBindBuffer(GL_ARRAY_BUFFER, mesh.vbo);
        glBufferData(GL_ARRAY_BUFFER,
                     static_cast<GLsizeiptr>(data.vertices.size() * sizeof(MeshVertex)),
                     data.vertices.data(), GL_STATIC_DRAW);

        JudasRender::BindMeshAttributes();
        if(!data.skinVertices.empty()){
            glGenBuffers(1,&mesh.skinVbo);glBindBuffer(GL_ARRAY_BUFFER,mesh.skinVbo);
            const auto bytes=GLsizeiptr(data.skinVertices.size()*sizeof(MeshSkinVertex));
            if(data.skeletal->sourceToDraw.empty()){
                glBufferData(GL_ARRAY_BUFFER,bytes,data.skinVertices.data(),GL_STATIC_DRAW);
            }else{
                // Bound temporary storage independently of the mesh size.
                glBufferData(GL_ARRAY_BUFFER,bytes,nullptr,GL_STATIC_DRAW);
                std::array<MeshSkinVertex,512> chunk;
                for(size_t first=0;first<data.skinVertices.size();first+=chunk.size()){
                    const auto n=std::min(chunk.size(),data.skinVertices.size()-first);
                    for(size_t i=0;i<n;++i)
                        chunk[i]=JudasRender::DrawVertex(data.skinVertices[first+i],*data.skeletal);
                    glBufferSubData(GL_ARRAY_BUFFER,GLintptr(first*sizeof(MeshSkinVertex)),
                                    GLsizeiptr(n*sizeof(MeshSkinVertex)),chunk.data());
                }
            }
            glVertexAttribIPointer(3,4,GL_UNSIGNED_INT,sizeof(MeshSkinVertex),reinterpret_cast<void*>(offsetof(MeshSkinVertex,joints)));glEnableVertexAttribArray(3);
            glVertexAttribPointer(4,4,GL_FLOAT,GL_FALSE,sizeof(MeshSkinVertex),reinterpret_cast<void*>(offsetof(MeshSkinVertex,weights)));glEnableVertexAttribArray(4);
            glVertexAttribIPointer(6,4,GL_UNSIGNED_INT,sizeof(MeshSkinVertex),reinterpret_cast<void*>(offsetof(MeshSkinVertex,joints1)));glEnableVertexAttribArray(6);
            glVertexAttribPointer(7,4,GL_FLOAT,GL_FALSE,sizeof(MeshSkinVertex),reinterpret_cast<void*>(offsetof(MeshSkinVertex,weights1)));glEnableVertexAttribArray(7);
        }

        if (!data.indices.empty()) {
            auto indices=data.indices;indices.insert(indices.end(),data.lodIndices.begin(),data.lodIndices.end());
            auto shadow=JudasRender::AppendSkinnedLod(data,indices,JudasRender::SkinPass::Shadow);
            auto camera=JudasRender::AppendSkinnedLod(data,indices,JudasRender::SkinPass::Camera);
            mesh.indexCount = static_cast<GLsizei>(indices.size());
            glGenBuffers(1, &mesh.ebo);
            if(shadow.count || camera.count)
                m_render->skinDetails.emplace(mesh.ebo,JudasRender::RendererInfrastructure::SkinDetail{
                    unsigned(data.indices.size()),std::move(shadow),std::move(camera)});
            glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, mesh.ebo);
            glBufferData(GL_ELEMENT_ARRAY_BUFFER,
                         static_cast<GLsizeiptr>(indices.size() * sizeof(std::uint32_t)),
                         indices.data(), GL_STATIC_DRAW);
        }

    }

    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    // Deliberately NOT unbinding GL_ELEMENT_ARRAY_BUFFER here — it is part
    // of the VAO's own state, and unbinding it while this VAO is still
    // bound would detach it from the VAO itself.

    const auto handle=InstallMesh(std::move(mesh));
    if(curved)m_render->curved[handle.id]=handle.generation;
    TraceResourceOperation(ResourceTracePoint::MeshCreated, handle.id,
                           data.vertices.size() * sizeof(MeshVertex) + (data.indices.size()+data.lodIndices.size()) * sizeof(std::uint32_t) + data.skinVertices.size()*sizeof(MeshSkinVertex));
    if(!data.primitives.empty() && data.primitives.front().part=="junction-0") {
        MeshData deck;
        if(RoadSpline::Markings::FilteredJunction(data,deck)){
            auto filtered=CreateMesh(deck);
            if(auto* uploaded=GetMesh(filtered)){
                auto& entry=m_render->filteredDecks[handle.id];
                entry.mesh=filtered;
                for(auto material:uploaded->materials)entry.bindings.emplace_back().handle=material;
            }
        }
    }
    return handle;
}

MeshHandle Renderer::InstallMesh(GpuMesh&& mesh) {
    MeshHandle handle;
    if (m_freeMeshes.empty()) {
        handle.id=unsigned(m_meshes.size());
        m_meshes.push_back(std::move(mesh));
    } else {
        handle.id=m_freeMeshes.back();
        m_freeMeshes.pop_back();
        handle.generation=mesh.generation=m_meshes[handle.id].generation;
        m_meshes[handle.id]=std::move(mesh);
    }
    return handle;
}

// Only WorldSystem owns these handles. The water pass culls from the physical
// grid and never casts shadows. Keep changing topology out of immutable pages
// and retain the same optical field key through dry/wet transitions.
bool Renderer::UpdateGridWaterMesh(MeshHandle& handle, const MeshData& data) {
    GpuMesh fresh;
    auto* mesh=GetMesh(handle);
    if (!mesh) {
        mesh=&fresh;
        mesh->alive=mesh->gridWater=mesh->mutableVertices=true;
        glGenVertexArrays(1,&mesh->vao);
        glGenBuffers(1,&mesh->vbo);
    } else if (!mesh->gridWater || mesh->geometryPage || mesh->geometryLease) {
        return false;
    }
    if (!data.indices.empty() && !mesh->ebo) glGenBuffers(1,&mesh->ebo);
    if (!mesh->vao || !mesh->vbo || (!data.indices.empty() && !mesh->ebo)) {
        if (mesh==&fresh) {
            glDeleteVertexArrays(1,&mesh->vao);
            glDeleteBuffers(1,&mesh->vbo);
            glDeleteBuffers(1,&mesh->ebo);
        }
        return false;
    }
    GLint previousVao=0, previousBuffer=0;
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING,&previousVao);
    glGetIntegerv(GL_ARRAY_BUFFER_BINDING,&previousBuffer);
    glBindVertexArray(mesh->vao);
    glBindBuffer(GL_ARRAY_BUFFER,mesh->vbo);
    const auto vertexBytes=data.vertices.size()*sizeof(MeshVertex);
    const auto indexBytes=data.indices.size()*sizeof(std::uint32_t);
    glBufferData(GL_ARRAY_BUFFER,GLsizeiptr(vertexBytes),data.vertices.data(),GL_DYNAMIC_DRAW);
    if (mesh==&fresh) JudasRender::BindMeshAttributes();
    if (mesh->ebo) {
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,mesh->ebo);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER,GLsizeiptr(indexBytes),data.indices.data(),GL_DYNAMIC_DRAW);
    }
    glBindVertexArray(GLuint(previousVao));
    glBindBuffer(GL_ARRAY_BUFFER,GLuint(previousBuffer));
    mesh->vertexCount=GLsizei(data.vertices.size());
    mesh->indexCount=GLsizei(data.indices.size());
    if (mesh==&fresh) {
        handle=InstallMesh(std::move(fresh));
        TraceResourceOperation(ResourceTracePoint::MeshCreated,handle.id,vertexBytes+indexBytes,false);
    }
    return true;
}

bool Renderer::UpdateMeshVertices(MeshHandle handle, const std::vector<MeshVertex>& vertices,
                                  bool invalidateShadowResources) {
    GpuMesh* mesh = GetMesh(handle);
    // Indexed deformables keep immutable topology; only their vertex stream
    // changes. Existing non-indexed transient surfaces may still resize.
    if (!mesh || mesh->geometryLease || (mesh->ebo != 0 && vertices.size()!=size_t(mesh->vertexCount))) return false;
    if (mesh->geometryPage && !mesh->mutableVertices) {
        // Keep the immutable index slice. The first vertex edit needs its
        // own VAO and VBO before orphaning any storage shared with siblings.
        GLuint vao=0, vbo=0;
        glGenVertexArrays(1, &vao);
        glGenBuffers(1, &vbo);
        if (!vao || !vbo) {
            glDeleteVertexArrays(1, &vao);
            glDeleteBuffers(1, &vbo);
            return false;
        }
        GLint previousVao=0;
        glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &previousVao);
        glBindVertexArray(vao);
        glBindBuffer(GL_ARRAY_BUFFER, vbo);
        JudasRender::BindMeshAttributes();
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, mesh->ebo);
        glBindVertexArray(GLuint(previousVao));
        mesh->vao=vao;
        mesh->vbo=vbo;
        mesh->baseVertex=0;
    }
    glBindBuffer(GL_ARRAY_BUFFER, mesh->vbo);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(vertices.size() * sizeof(MeshVertex)),
                 vertices.empty() ? nullptr : vertices.data(), GL_DYNAMIC_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    if(invalidateShadowResources)++m_shadowResourceRevision;
    // Once a mesh starts changing it takes the ordinary per-frame path.
    // Further water, hair or deformable updates must not rebuild the district.
    if (!mesh->mutableVertices) {
        mesh->mutableVertices = true;
        ++m_meshBoundsRevision;
    }
    mesh->vertexCount = static_cast<GLsizei>(vertices.size());
    if(!mesh->lods.empty())mesh->lodPixels=0; // changed geometry invalidates offline error estimates
    mesh->bounds={};for(const auto& v:vertices)mesh->bounds.Include(v.position);
    return true;
}

bool Renderer::UpdateMeshStructuralSections(MeshHandle handle,const std::vector<int>& sections) {
    auto* mesh=GetMesh(handle);
    if(!mesh||!mesh->structuralEligible||sections.empty()||sections.size()!=mesh->restSkin.size())return false;
    for(int state:sections)if(state< -1||state>=int(sections.size()))return false;
    mesh->structuralSections.resize((sections.size()+3)/4*4,0);
    std::copy(sections.begin(),sections.end(),mesh->structuralSections.begin());
    JUDAS_PROFILE_COUNTER("Structural section state publications",1,ProfileCounterMode::Sum);
    ++m_shadowResourceRevision;
    return true;
}
void Renderer::UploadStructuralSections(const GpuMesh& mesh,bool shadow,bool solid) {
    const bool enabled=!mesh.structuralSections.empty();
    const auto& locations=m_render->meshLocations[solid];
    glUniform1i(shadow?m_uShadowStructuralSkin:locations.structuralSkin,enabled);
    if(enabled){
        glUniform4iv(shadow?m_uShadowStructuralSections:locations.structuralSections,GLsizei(mesh.structuralSections.size()/4),mesh.structuralSections.data());
        JUDAS_PROFILE_COUNTER("Structural section upload bytes",double(mesh.structuralSections.size()*sizeof(int)),ProfileCounterMode::Sum);
    }
}

bool Renderer::UpdateMeshSkinTopology(MeshHandle handle,const std::vector<uint32_t>& indices,
                                     const std::vector<MeshSkinVertex>& skin,const std::vector<MeshPrimitive>& primitives){
    const auto validationStart=PerformanceProfiler::Get().Active()?PerformanceProfiler::Now():0;
    auto* mesh=GetMesh(handle);
    if(!mesh||mesh->geometryLease||!mesh->skinVbo||!mesh->ebo||!mesh->lods.empty()||indices.size()%3||indices.size()>size_t(std::numeric_limits<GLsizei>::max()))return false;
    if(!indices.empty()&&skin.size()!=size_t(mesh->vertexCount))return false;
    for(auto i:indices)if(i>=unsigned(mesh->vertexCount))return false;
    for(const auto& p:primitives)if(p.first%3||p.count%3||p.first>indices.size()||p.count>indices.size()-p.first||p.material>=int(mesh->materials.size())||p.material< -1)return false;
    for(const auto& v:skin){if(!mesh->structuralSections.empty()&&v.weights1!=glm::vec4(0))return false;float sum=0;
        for(unsigned k=0;k<4;++k){if(v.joints[k]>=mesh->restSkin.size()||v.joints1[k]>=mesh->restSkin.size()||!std::isfinite(v.weights[k])||!std::isfinite(v.weights1[k])||v.weights[k]<0||v.weights1[k]<0)return false;sum+=v.weights[k]+v.weights1[k];}
        if(std::abs(sum-1)>1e-4f)return false;
    }
    std::vector<std::vector<MeshSkinVertex>> orientations;
    const bool eligible=!mesh->restSkin.empty()&&mesh->restSkin.size()<=JudasRender::kStructuralSectionLimit&&
        std::all_of(skin.begin(),skin.end(),[](const auto& v){return v.weights1==glm::vec4(0);})&&
        StructuralOrientations(skin,indices,primitives,orientations);
    if(!mesh->structuralSections.empty()&&!eligible)return false;
    if(validationStart)JUDAS_PROFILE_COUNTER("Structural topology validation CPU ms",double(PerformanceProfiler::Now()-validationStart)*1e-6,ProfileCounterMode::Sum);
    JUDAS_PROFILE_SCOPE("Structural topology upload");
    const auto submissionStart=validationStart?PerformanceProfiler::Now():0;
    GLint previousVao=0,previousArray=0;glGetIntegerv(GL_VERTEX_ARRAY_BINDING,&previousVao);glGetIntegerv(GL_ARRAY_BUFFER_BINDING,&previousArray);
    glBindVertexArray(mesh->vao);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,mesh->ebo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER,GLsizeiptr(indices.size()*sizeof(uint32_t)),indices.empty()?nullptr:indices.data(),GL_DYNAMIC_DRAW);
    if(!skin.empty()){glBindBuffer(GL_ARRAY_BUFFER,mesh->skinVbo);glBufferData(GL_ARRAY_BUFFER,GLsizeiptr(skin.size()*sizeof(MeshSkinVertex)),skin.data(),GL_DYNAMIC_DRAW);}
    glBindVertexArray(GLuint(previousVao));glBindBuffer(GL_ARRAY_BUFFER,GLuint(previousArray));
    if(submissionStart)JUDAS_PROFILE_COUNTER("Structural topology GL submission CPU ms",double(PerformanceProfiler::Now()-submissionStart)*1e-6,ProfileCounterMode::Sum);
    JUDAS_PROFILE_COUNTER("Structural topology publications",1,ProfileCounterMode::Sum);
    ++m_shadowResourceRevision;
    mesh->structuralEligible=eligible;mesh->structuralOrientations=std::move(orientations);
    m_render->skinDetails.erase(mesh->ebo);
    mesh->indexCount=GLsizei(indices.size());mesh->primitives=primitives;mesh->partOrientation.clear();
    for(const auto& p:primitives)mesh->partOrientation.push_back(p.count?skin[indices[p.first]]:MeshSkinVertex{});
    return true;
}

MeshHandle Renderer::CloneImmutableMesh(MeshHandle source){
    auto* original=GetMesh(source);if(!original)return {};
    if(!original->geometryLease)original->geometryLease=std::make_shared<const int>(0);
    auto copy=*original;copy.materials.clear();copy.relief.clear();
    // Material slots/samplers remain independent. Their immutable images use
    // the same leases as ordinary mesh uploads; no CPU image copy/readback.
    for(auto handle:original->materials){
        const auto material=m_materials.at(handle.id);
        auto cloned=CreateMaterial(material.definition);auto& target=m_materials[cloned.id];
        target.textures=material.textures;target.imageKeys=material.imageKeys;
        for(size_t i=0;i<target.textures.size();++i){
            if(!target.imageKeys[i].empty())++m_materialImages.at(target.imageKeys[i]).users;
            if(material.samplers[i]){glGenSamplers(1,&target.samplers[i]);const auto& sampler=material.definition.maps[i].sampler;
                glSamplerParameteri(target.samplers[i],GL_TEXTURE_WRAP_S,sampler.wrapS);glSamplerParameteri(target.samplers[i],GL_TEXTURE_WRAP_T,sampler.wrapT);
                glSamplerParameteri(target.samplers[i],GL_TEXTURE_MIN_FILTER,sampler.minFilter);glSamplerParameteri(target.samplers[i],GL_TEXTURE_MAG_FILTER,sampler.magFilter);}
        }
        copy.materials.push_back(cloned);
    }
    MeshHandle result;
    if(m_freeMeshes.empty()){result.id=unsigned(m_meshes.size());copy.generation=0;m_meshes.push_back(std::move(copy));}
    else{result.id=m_freeMeshes.back();m_freeMeshes.pop_back();copy.generation=m_meshes[result.id].generation;result.generation=copy.generation;m_meshes[result.id]=std::move(copy);}
    TraceResourceOperation(ResourceTracePoint::MeshCreated,result.id,0);
    return result;
}

Renderer::GpuMesh* Renderer::GetMesh(MeshHandle handle) {
    if (!handle.IsValid() || handle.id >= m_meshes.size() || !m_meshes[handle.id].alive || m_meshes[handle.id].generation!=handle.generation) {
        return nullptr;
    }
    return &m_meshes[handle.id];
}

VisualBounds Renderer::RigidMeshBounds(MeshHandle handle) {
    const auto* mesh = GetMesh(handle);
    if (!mesh || mesh->mutableVertices || !mesh->restSkin.empty() || !mesh->structuralSections.empty()) return {};
    return mesh->bounds;
}

VisualBounds Renderer::ShadowSkinnedMeshBounds(MeshHandle handle, const std::vector<glm::mat4>& skin) {
    const auto *mesh = GetMesh(handle);
    if (!mesh || !mesh->bounds.Valid() || skin.size() != mesh->restSkin.size())
        return {};
    return m_render->skinnedBounds.Resolve(mesh->bounds, skin);
}

void Renderer::DestroyMesh(MeshHandle handle) {
    GpuMesh* mesh = GetMesh(handle);
    if (!mesh) return;
    m_render->curved.erase(handle.id);
    if(auto it=m_render->filteredDecks.find(handle.id);it!=m_render->filteredDecks.end()){
        const auto alternate=it->second.mesh;
        m_render->filteredDecks.erase(it);
        DestroyMesh(alternate);
    }
    m_render->waterPass.Forget((std::uint64_t(handle.generation)<<32)|handle.id);
    for(auto& item:mesh->relief)ReleaseRelief(item);
    mesh->relief.clear();
    const bool releaseGeometry=!mesh->geometryLease||mesh->geometryLease.use_count()==1;
    if (releaseGeometry) {
        if (!mesh->geometryPage || mesh->mutableVertices) {
            glDeleteVertexArrays(1, &mesh->vao);
            glDeleteBuffers(1, &mesh->vbo);
        }
        if (mesh->geometryPage)
            m_render->geometry.Release(mesh->geometryPage, mesh->vertexCount, mesh->indexCount);
        else if (mesh->ebo) {m_render->skinDetails.erase(mesh->ebo);glDeleteBuffers(1, &mesh->ebo);}
        if (mesh->skinVbo) glDeleteBuffers(1, &mesh->skinVbo);
    }
    for(auto material:mesh->materials)DestroyMaterial(material);
    const std::size_t bytes = static_cast<std::size_t>(mesh->vertexCount) * sizeof(MeshVertex) +
                              static_cast<std::size_t>(mesh->indexCount) * sizeof(std::uint32_t);
    const bool trackGeometry=!mesh->gridWater;
    auto generation=mesh->generation;*mesh=GpuMesh{};mesh->generation=generation;
    if(generation!=0xFFFFFFFFu){++mesh->generation;m_freeMeshes.push_back(handle.id);}
    TraceResourceOperation(ResourceTracePoint::MeshDestroyed, handle.id, bytes, trackGeometry);
}

TextureHandle Renderer::CreateTexture(const TextureData& data,bool srgb) {
    GpuTexture texture;texture.width=data.width;texture.height=data.height;texture.srgb=srgb;
    texture.alive = true;
    texture.storage=data.storage;texture.mipCount=data.levels.empty()?1:unsigned(data.levels.size());
    glGenTextures(1, &texture.textureId);
    glBindTexture(GL_TEXTURE_2D, texture.textureId);
    if(data.levels.empty()){
        glTexImage2D(GL_TEXTURE_2D,0,srgb?GL_SRGB8_ALPHA8:GL_RGBA8,data.width,data.height,0,GL_RGBA,GL_UNSIGNED_BYTE,data.pixels.data());
        glGenerateMipmap(GL_TEXTURE_2D);for(int w=data.width,h=data.height;;w=std::max(1,w/2),h=std::max(1,h/2)){texture.uploadedBytes+=size_t(w)*h*4;if(w==1&&h==1)break;}
    }else{
        GLenum format=data.storage==TextureStorage::BC1?(srgb?0x8C4C:0x83F0):(srgb?0x8C4F:0x83F3);
        GLint count=0;glGetIntegerv(GL_NUM_COMPRESSED_TEXTURE_FORMATS,&count);std::vector<GLint> formats(static_cast<size_t>(std::max(0,count)));if(count)glGetIntegerv(GL_COMPRESSED_TEXTURE_FORMATS,formats.data());
        bool compressed=m_allowBlockCompression&&data.storage!=TextureStorage::Rgba8&&std::find(formats.begin(),formats.end(),GLint(format))!=formats.end();
        texture.storage=compressed?data.storage:TextureStorage::Rgba8;
        for(size_t i=0;i<data.levels.size();++i){const auto& source=data.levels[i];if(compressed){glCompressedTexImage2D(GL_TEXTURE_2D,GLint(i),format,source.width,source.height,0,GLsizei(source.bytes.size()),source.bytes.data());texture.uploadedBytes+=source.bytes.size();}else{auto level=ExpandTextureMip(source,data.storage);glTexImage2D(GL_TEXTURE_2D,GLint(i),srgb?GL_SRGB8_ALPHA8:GL_RGBA8,level.width,level.height,0,GL_RGBA,GL_UNSIGNED_BYTE,level.bytes.data());texture.uploadedBytes+=level.bytes.size();}}
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAX_LEVEL,GLint(data.levels.size()-1));
    }

    // Linear filtering both ways (mipmapped minification), repeat wrapping —
    // ordinary, sufficient defaults for one UV-mapped demo texture; nothing
    // here yet needs per-texture control over these (see
    // docs/ARCHITECTURE.md's remaining-limitations note).
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);

    glBindTexture(GL_TEXTURE_2D, 0);

    TextureHandle handle;
    handle=InstallTexture(std::move(texture));
    TraceResourceOperation(ResourceTracePoint::TextureCreated, handle.id, texture.uploadedBytes);
    return handle;
}

void Renderer::DestroyTexture(TextureHandle handle) {
    if (!ValidTexture(handle)) {
        return;
    }
    auto colour=m_textures[handle.id].colourView;if(colour.IsValid())DestroyTexture(colour);
    glDeleteTextures(1, &m_textures[handle.id].textureId);
    const std::size_t bytes = m_textures[handle.id].uploadedBytes;
    auto generation=m_textures[handle.id].generation;m_textures[handle.id]=GpuTexture{};m_textures[handle.id].generation=generation;
    if(generation!=0xFFFFFFFFu){++m_textures[handle.id].generation;m_freeTextures.push_back(handle.id);}
    TraceResourceOperation(ResourceTracePoint::TextureDestroyed, handle.id, bytes);
}

bool Renderer::ReadMeshForDiagnostics(MeshHandle handle, MeshData& outData) const {
    if (!GraphicsContextCurrent() || !handle.IsValid() || handle.id >= m_meshes.size()) return false;
    const GpuMesh& mesh = m_meshes[handle.id];
    if (!mesh.alive || mesh.generation!=handle.generation || !glIsBuffer(mesh.vbo) || (mesh.ebo && !glIsBuffer(mesh.ebo))) return false;
    GLint previousBuffer = 0;
    glGetIntegerv(GL_COPY_READ_BUFFER, &previousBuffer);
    MeshData data;
    // Validate the requested slice against the allocation. The next mesh
    // can start immediately after it, and the index and vertex buffers may
    // be the same page, or separate again after a vertex edit.
    const auto read = [](GLuint buffer, std::size_t first, std::size_t count, bool shared, auto& dest) {
        constexpr auto stride = sizeof(typename std::decay_t<decltype(dest)>::value_type);
        glBindBuffer(GL_COPY_READ_BUFFER, buffer);
        GLint64 bytes=0;
        glGetBufferParameteri64v(GL_COPY_READ_BUFFER, GL_BUFFER_SIZE, &bytes);
        if (bytes < 0) return false;
        const auto capacity = std::size_t(bytes) / stride;
        if (first > capacity || count > capacity - first) return false;
        if (!shared && (capacity != count || bytes % stride)) return false;
        dest.resize(count);
        if (!count) return true;
        const auto offset = GLintptr(first * stride);
        const auto length = GLsizeiptr(count * stride);
#if defined(__ANDROID__) || defined(__EMSCRIPTEN__)
        const void* mapped=glMapBufferRange(GL_COPY_READ_BUFFER,offset,length,GL_MAP_READ_BIT);
        if (!mapped) return false;
        std::memcpy(dest.data(),mapped,std::size_t(length));
        return glUnmapBuffer(GL_COPY_READ_BUFFER) == GL_TRUE;
#else
        glGetBufferSubData(GL_COPY_READ_BUFFER,offset,length,dest.data());
        return true;
#endif
    };
    const bool ok = read(mesh.vbo, mesh.baseVertex, mesh.vertexCount,
                         mesh.geometryPage && !mesh.mutableVertices, data.vertices) &&
                    (!mesh.ebo || read(mesh.ebo, mesh.firstIndex, mesh.indexCount,
                                       mesh.geometryPage != 0, data.indices));
    glBindBuffer(GL_COPY_READ_BUFFER, static_cast<GLuint>(previousBuffer));
    if (!ok) return false;
    if(auto it=m_render->skinDetails.find(mesh.ebo);it!=m_render->skinDetails.end())data.indices.resize(it->second.baseCount);
    data.lods=mesh.lods;data.lodPixels=mesh.lodPixels;data.primitives=mesh.primitives;if(!data.lods.empty()){data.lodIndices.assign(data.indices.begin()+data.lods[0].count,data.indices.end());data.indices.resize(data.lods[0].count);}
    outData = std::move(data);
    return true;
}

bool Renderer::ReadTextureForDiagnostics(TextureHandle handle, TextureData& outData) const {
    if (!GraphicsContextCurrent() || !handle.IsValid() || handle.id >= m_textures.size()) return false;
    const GpuTexture& texture = m_textures[handle.id];
    if (!texture.alive || texture.generation!=handle.generation || !glIsTexture(texture.textureId)) return false;
    GLint previousTexture = 0, previousPackBuffer = 0;
    GLint alignment = 0, rowLength = 0, skipRows = 0, skipPixels = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &previousTexture);
    glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING, &previousPackBuffer);
    glGetIntegerv(GL_PACK_ALIGNMENT, &alignment);
    glGetIntegerv(GL_PACK_ROW_LENGTH, &rowLength);
    glGetIntegerv(GL_PACK_SKIP_ROWS, &skipRows);
    glGetIntegerv(GL_PACK_SKIP_PIXELS, &skipPixels);
    glBindTexture(GL_TEXTURE_2D, texture.textureId);
    TextureData data;
    data.width=texture.width;data.height=texture.height;
    if (data.width <= 0 || data.height <= 0) {
        glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(previousTexture));
        return false;
    }
    data.pixels.resize(static_cast<std::size_t>(data.width) * static_cast<std::size_t>(data.height) * TextureData::kChannels);
    glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glPixelStorei(GL_PACK_ROW_LENGTH, 0);
    glPixelStorei(GL_PACK_SKIP_ROWS, 0);
    glPixelStorei(GL_PACK_SKIP_PIXELS, 0);
#if defined(__ANDROID__) || defined(__EMSCRIPTEN__)
    GLint previousRead=0;glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING,&previousRead);
    GLuint fbo=0;glGenFramebuffers(1,&fbo);glBindFramebuffer(GL_READ_FRAMEBUFFER,fbo);
    glFramebufferTexture2D(GL_READ_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,texture.textureId,0);
    const bool complete=glCheckFramebufferStatus(GL_READ_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE;
    if(complete)glReadPixels(0,0,data.width,data.height,GL_RGBA,GL_UNSIGNED_BYTE,data.pixels.data());
    glBindFramebuffer(GL_READ_FRAMEBUFFER,GLuint(previousRead));glDeleteFramebuffers(1,&fbo);
#else
    glGetTexImage(GL_TEXTURE_2D,0,GL_RGBA,GL_UNSIGNED_BYTE,data.pixels.data());
#endif
    glPixelStorei(GL_PACK_ALIGNMENT, alignment);
    glPixelStorei(GL_PACK_ROW_LENGTH, rowLength);
    glPixelStorei(GL_PACK_SKIP_ROWS, skipRows);
    glPixelStorei(GL_PACK_SKIP_PIXELS, skipPixels);
    glBindBuffer(GL_PIXEL_PACK_BUFFER, static_cast<GLuint>(previousPackBuffer));
    glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(previousTexture));
#if defined(__ANDROID__) || defined(__EMSCRIPTEN__)
    if(!complete)return false;
#endif
    outData = std::move(data);
    return true;
}

std::uintptr_t Renderer::EditorImageToken(TextureHandle texture) const {return static_cast<std::uintptr_t>(ResolveTexture(texture));}
glm::ivec2 Renderer::TextureSize(TextureHandle texture) const {
    if (!ValidTexture(texture)) return {0, 0};
    const auto &stored = m_textures[texture.id];
    return {stored.width, stored.height};
}

GLuint Renderer::ResolveTexture(TextureHandle handle) const {
    if (ValidTexture(handle)) {
        return m_textures[handle.id].textureId;
    }
    // Falls back to the white 1x1 texture — including, harmlessly, during
    // Init() itself while m_whiteTexture is still being constructed (the
    // fallback-of-the-fallback is textureId 0, an unbound texture object,
    // which GL_TEXTURE_2D simply samples as opaque black; never reached in
    // practice since nothing draws before Init finishes).
    if (m_whiteTexture.IsValid() && m_whiteTexture.id < m_textures.size()) {
        return m_textures[m_whiteTexture.id].textureId;
    }
    return 0;
}

bool Renderer::SupportsStaticOpaqueShadowReuse(MeshHandle handle, const std::vector<MaterialBinding>& bindings) {
    const auto* mesh = GetMesh(handle);
    if (!m_shadowPassActive || m_nativeMesh || !mesh || !mesh->restSkin.empty() || !mesh->structuralSections.empty())
        return false;
    // Check all source materials so a change in chart LOD cannot select a masked or blended source.
    const bool opaqueSource = std::all_of(mesh->materials.begin(), mesh->materials.end(), [&](MaterialHandle material) {
        return !ValidMaterial(material) || m_materials[material.id].definition.alpha == MaterialAlpha::Opaque;
    });
    return opaqueSource && std::all_of(bindings.begin(), bindings.end(), [](const MaterialBinding& binding) {
        return binding.overrides.alpha.value_or(MaterialAlpha::Opaque) == MaterialAlpha::Opaque;
    });
}

void Renderer::DrawMesh(MeshHandle mesh, const glm::vec3& position, const glm::quat& rotation,
                         const glm::vec3& scale, TextureHandle texture,
                         const glm::vec3& tintColor, float alpha,const std::vector<glm::mat4>* skin,const std::vector<std::string>* hiddenParts) {
    DrawMeshBound(mesh,position,rotation,scale,texture,tintColor,alpha,skin,hiddenParts,m_materialBindings);
}

void Renderer::DrawMeshBound(MeshHandle mesh, const glm::vec3& position, const glm::quat& rotation,
                             const glm::vec3& scale, TextureHandle texture, const glm::vec3& tintColor,
                             float alpha, const std::vector<glm::mat4>* skin, const std::vector<std::string>* hiddenParts,
                             const std::vector<MaterialBinding>& supplied, bool bindingsStable) {
    GpuMesh* gpuMesh = GetMesh(mesh);
    if (!gpuMesh) return;
    // The ordinary mesh remains authoritative for overrides, material edits,
    // hidden parts, picking, shadows and collision. Both GPU backends use
    // the identical filtered copy for the two stock, fully visible finishes.
    const auto* selectedBindings=&supplied;
    if(!m_shadowPassActive && !m_submittingBatch && !m_render->filteredDecks.empty() &&
       supplied.size()>=2 && supplied.size()==gpuMesh->primitives.size() &&
       (!hiddenParts || hiddenParts->empty()) && !texture.IsValid() && !gpuMesh->mutableVertices){
        auto it=m_render->filteredDecks.find(mesh.id);
        if(it!=m_render->filteredDecks.end()){
            bool stock=true;
            for(unsigned i=0;i<supplied.size();++i){
                const auto& b=supplied[i];
                if(!ValidMaterial(b.handle) || !MaterialOverrideEmpty(b.overrides) || b.hairShading ||
                   b.failed || std::any_of(b.textureOverrides.begin(),b.textureOverrides.end(),[](bool set){return set;}) ||
                   !RoadSpline::Markings::StockFinish(m_materials[b.handle.id].definition,i) ||
                   std::any_of(m_materials[b.handle.id].textures.begin(),m_materials[b.handle.id].textures.end(),
                               [](TextureHandle t){return t.IsValid();})){
                    stock=false;break;
                }
            }
            if(stock && GetMesh(it->second.mesh)){
                mesh=it->second.mesh;
                gpuMesh=GetMesh(mesh);
                selectedBindings=&it->second.bindings;
                bindingsStable=true;
            }
        }
    }
    const auto& bindings=*selectedBindings;
    if(!gpuMesh->structuralSections.empty()&&std::none_of(gpuMesh->structuralSections.begin(),gpuMesh->structuralSections.begin()+gpuMesh->restSkin.size(),[](int section){return section>=0;}))return;
    if(!m_submittingBatch&&!m_shadowPassActive&&!AllowsLayer(m_renderLayer)){++m_stats.layerRejectedDraws;return;}

    // Use the same pose for perspective detail and culling. Joint motion can
    // move the visible mesh far from its bind pose without moving its owner.
    const auto* palette=skin&&!skin->empty()?skin:&gpuMesh->restSkin;
    if(palette->size()>kModelPaletteLimit||palette->size()!=gpuMesh->restSkin.size())return;
    VisualBounds bounds=gpuMesh->bounds;
    if(!palette->empty()){
        JUDAS_PROFILE_SCOPE("Skinned mesh bounds");
        bounds=m_render->skinnedBounds.Resolve(gpuMesh->bounds,*palette);
    }

    unsigned lod=0;
    const MeshLod* cameraDetail=nullptr;
    if(!m_shadowPassActive && gpuMesh->skinVbo && gpuMesh->structuralSections.empty() &&
       !gpuMesh->mutableVertices && !m_submittingBatch){
        const auto it=m_render->skinDetails.find(gpuMesh->ebo);
        if(it!=m_render->skinDetails.end() && it->second.camera.count)cameraDetail=&it->second.camera;
    }
    if(cameraDetail || !gpuMesh->lods.empty()){
        if(m_submittingBatch)lod=m_activeBatchLod;
        else if(m_meshLodMultiplier>0&&gpuMesh->lodPixels>0){
            if(m_render->curved.count(mesh.id)) {
                const auto center=position+rotation*((bounds.min+bounds.max)*.5f*scale);
                const float stretch=std::max({std::abs(scale.x),std::abs(scale.y),std::abs(scale.z)});
                const float radius=glm::length(bounds.max-bounds.min)*.5f*stretch;
                const bool shadow=m_shadowPassActive && m_currentShadowSlot>=0;
                const auto clip=shadow?m_shadowLightSpaceMatrix[m_currentShadowSlot]:m_projection*m_view;
                const auto res=m_currentShadowSlot<kLocalShadowBase?m_graphicsQuality.SunShadowResolution():m_graphicsQuality.shadowResolution;
                const float pixels=JudasRender::PrimitiveDetail::pixelsPerUnit(clip,center,radius,stretch,
                    shadow?res:m_render->detailWidth,shadow?res:m_reliefViewportHeight);
                // Shadows are a pure function of the chart and object. A camera
                // move cannot alter a cached local light's caster silhouette.
                auto* history=(!shadow && m_render->primitiveId)?&m_render->cameraTiers[m_render->primitiveId]:nullptr;
                const float tolerance=(shadow?.65f:.85f*m_graphicsQuality.meshLodBias)*m_meshLodMultiplier;
                lod=JudasRender::PrimitiveDetail::choose(gpuMesh->lods,pixels,tolerance,history?history->level:0);
                if(history)*history={lod,m_render->detailFrame};
            } else {
            GLint viewport[4];glGetIntegerv(GL_VIEWPORT,viewport);
            float maxScale=std::max({std::abs(scale.x),std::abs(scale.y),std::abs(scale.z)});
            float projected=maxScale*float(viewport[3])*std::abs(m_projection[1][1])*.5f;
            if(std::abs(m_projection[3][3])<.5f){
                const auto centre=position+rotation*((bounds.min+bounds.max)*.5f*scale);
                const float distance=std::max(.001f,glm::length(centre-glm::vec3(glm::inverse(m_view)[3]))-glm::length(bounds.max-bounds.min)*.5f*maxScale);
                projected/=distance;
            }
            const float bias = m_shadowPassActive ? 1.f : m_graphicsQuality.meshLodBias;
            const float tolerance=gpuMesh->lodPixels*m_meshLodMultiplier*bias;
            if(cameraDetail && cameraDetail->error*projected<=tolerance)lod=1;
            for(unsigned i=1;i<gpuMesh->lods.size();++i)if(gpuMesh->lods[i].error*projected<=tolerance)lod=i;
            }
        }
    }
    const auto* selected=&gpuMesh->primitives;
    if(lod)selected=cameraDetail?&cameraDetail->primitives:&gpuMesh->lods[lod].primitives;
    if(m_shadowPassActive && m_currentShadowSlot>=0 && gpuMesh->skinVbo &&
       gpuMesh->structuralSections.empty() && !gpuMesh->mutableVertices && m_meshLodMultiplier>0) {
        auto it=m_render->skinDetails.find(gpuMesh->ebo);
        if(it!=m_render->skinDetails.end() && it->second.shadow.count){
            const auto& light=m_shadowLightSpaceMatrix[m_currentShadowSlot];
            const float pixels=.5f*std::max(m_graphicsQuality.SunShadowResolution(),m_graphicsQuality.shadowResolution);
            const float stretch=std::max({std::abs(scale.x),std::abs(scale.y),std::abs(scale.z)});
            const auto rows=glm::transpose(light);
            const float projected=pixels*stretch*std::max(glm::length(glm::vec3(rows[0])),glm::length(glm::vec3(rows[1])));
            if(light[3][3]==1.f && projected*it->second.shadow.error<=m_meshLodMultiplier)
                selected=&it->second.shadow.primitives;
        }
    }
    const auto& primitives=*selected;
    size_t parts=std::max(size_t(1),primitives.size());
    static const GpuMaterial failed=[](){GpuMaterial m;m.definition.model=MaterialModel::Unlit;m.definition.baseColor={.8f,.02f,.65f,1};return m;}();
    static const GpuMaterial pending=[](){GpuMaterial m;m.definition.model=MaterialModel::Unlit;m.definition.baseColor={.25f,.25f,.28f,1};return m;}();
    auto materialAt=[&](size_t slot)->const GpuMaterial* {MaterialHandle handle;if(slot<bindings.size())handle=bindings[slot].handle;if(!handle.IsValid()&&slot<bindings.size()&&bindings[slot].explicitAsset)return bindings[slot].failed?&failed:&pending;if(!handle.IsValid()&&slot<primitives.size()&&m_linearRendering){int index=primitives[slot].material;if(index>=0&&size_t(index)<gpuMesh->materials.size())handle=gpuMesh->materials[index];}return ValidMaterial(handle)?&m_materials[handle.id]:nullptr;};
    static const MaterialBinding defaultBinding;
    auto bindingAt=[&](size_t slot)->const MaterialBinding&{return slot<bindings.size()?bindings[slot]:defaultBinding;};
    auto alphaAt=[&](size_t slot,const GpuMaterial* material){return bindingAt(slot).overrides.alpha.value_or(material?material->definition.alpha:MaterialAlpha::Opaque);};
    const glm::mat4 model = glm::translate(glm::mat4(1.0f), position) * glm::mat4_cast(rotation) * glm::scale(glm::mat4(1.0f), scale);
    auto orientationAt=[&](size_t i){
        glm::mat4 orientation(1);
        if(i<gpuMesh->partOrientation.size()&&!palette->empty()){
            orientation=glm::mat4(0);auto w=gpuMesh->partOrientation[i];
            if(!gpuMesh->structuralSections.empty()){
                if(i<gpuMesh->structuralOrientations.size())for(const auto& candidate:gpuMesh->structuralOrientations[i])if(gpuMesh->structuralSections[candidate.joints1.x]>=0){w=candidate;break;}
                w=JudasRender::ResolveStructuralWeights(w,gpuMesh->structuralSections);
            }
            for(int k=0;k<4;++k)orientation+=palette->at(w.joints[k])*w.weights[k]+palette->at(w.joints1[k])*w.weights1[k];
        }
        return orientation;
    };
    auto reversedAt=[&](size_t i){return m_submittingBatch?m_activeBatchReversed:glm::determinant(glm::mat3(model*orientationAt(i)))<0;};
    // Pick once per instance, before batching. Shadow charts use the same
    // camera and viewport as colour, never the shadow atlas resolution.
    auto reliefDetail=[&]() -> unsigned {
        if(m_submittingBatch)return m_activeReliefLevel;
        if(parts!=1)return 0;
        const auto* material=materialAt(0);
        if(!material || material->definition.relief!=MaterialDefinition::Relief::Displacement)return 0;
        const auto magnitude=glm::abs(scale);
        const float radius=glm::length((gpuMesh->bounds.max-gpuMesh->bounds.min)*magnitude)*.5f;
        const auto centre=m_view*model*glm::vec4((gpuMesh->bounds.max+gpuMesh->bounds.min)*.5f,1);
        float pixels=.5f*m_reliefViewportHeight*std::abs(m_projection[1][1])*
            material->definition.heightScale*std::max({magnitude.x,magnitude.y,magnitude.z});
        if(std::abs(m_projection[3][3])<.5f)pixels/=std::max(.01f,-centre.z-radius);
        return pixels>4.f?16:pixels>2.f?8:pixels>1.f?4:2;
    };
    auto submit=[&](bool shadow,bool solid){
        const bool canMerge=shadow && m_render->coalesceOpaqueShadow && primitives.size()>1 &&
                            (!hiddenParts||hiddenParts->empty()) && gpuMesh->structuralSections.empty();
        for(size_t i=0;i<parts;++i){
            std::optional<JudasRender::ShadowPrimitiveRange> merged;
            if(canMerge)
                merged=JudasRender::CoalesceOpaqueShadowRange(parts-i,[&](size_t offset){
                    const auto slot=i+offset;
                    const auto* material=materialAt(slot);
                    const auto& binding=bindingAt(slot);
                    const bool cull=material&&material->definition.model!=MaterialModel::Legacy&&
                        !binding.overrides.doubleSided.value_or(material->definition.doubleSided);
                    return JudasRender::ShadowPrimitiveState{primitives[slot].first,primitives[slot].count,
                        alphaAt(slot,material)==MaterialAlpha::Opaque,cull,reversedAt(slot)};
                });
            if(hiddenParts&&!primitives.empty()&&std::find(hiddenParts->begin(),hiddenParts->end(),primitives[i].part)!=hiddenParts->end())continue;
            if(!gpuMesh->structuralSections.empty()&&i<gpuMesh->structuralOrientations.size()&&std::none_of(gpuMesh->structuralOrientations[i].begin(),gpuMesh->structuralOrientations[i].end(),[&](const auto& v){return gpuMesh->structuralSections[v.joints1.x]>=0;}))continue;
            auto* m=materialAt(i);
            const bool isBlend=alphaAt(i,m)==MaterialAlpha::Blend;
            if((shadow&&isBlend)||(!shadow&&isBlend!=m_flushingBlends))continue;
            const auto materialStarted=m_render->submissionTimings.Start();
            BindMaterial(m,bindingAt(i),texture,tintColor,alpha,shadow,solid);
            m_render->submissionTimings.Material(materialStarted,shadow);
            if(!shadow)BindTerrainMaterial();
            BindTerrainGeometry(shadow);
            glFrontFace(reversedAt(i)?GL_CW:GL_CCW);
            unsigned first=0,count=unsigned(gpuMesh->ebo?gpuMesh->indexCount:gpuMesh->vertexCount);
            if(!primitives.empty()){
                // Keep original coverage and order for cutouts and transparent parts.
                const auto& part=gpuMesh->skinVbo && alphaAt(i,m)!=MaterialAlpha::Opaque
                    ? gpuMesh->primitives[i] : primitives[i];
                first=part.first;count=part.count;
            }
            if(merged){first=merged->first;count=merged->count;}
            glBindVertexArray(gpuMesh->vao);
            const auto drawStarted=m_render->submissionTimings.Start();
            const auto* offset=reinterpret_cast<const void*>((size_t(first)+gpuMesh->firstIndex)*sizeof(GLuint));
            unsigned triangles=count/3*(m_submittingBatch?m_activeInstances:1);
#if !defined(__ANDROID__) && !defined(__EMSCRIPTEN__)
            ReliefPatch* patch=nullptr;
            if(m && m->definition.relief==MaterialDefinition::Relief::Displacement &&
               m->definition.heightScale>0 && m->definition.model==MaterialModel::PBR &&
               alphaAt(i,m)==MaterialAlpha::Opaque && m_capabilities.modernTier &&
               (!JudasVulkan::Active() || JudasVulkan::CanCapturePatches()) &&
               !m_terrainGrid && !m_terrainMaterial && !gpuMesh->mutableVertices &&
               palette->empty() && parts==1 && gpuMesh->lods.size()<=1 &&
               count && count<=3*ReliefMaxTriangles && count%3==0 && ValidTexture(m->textures[5])){
                patch=ResolveRelief(mesh,gpuMesh,m,bindingAt(i).overrides,first,count,reliefDetail());
            }
            if(patch && patch->count){
                // Only resolved patches sample cavity visibility. Unsupported
                // meshes and the depth and shadow programs need no height reads.
                const GLint height=shadow?-1:MaterialUniform("uPatchHeight",solid);
                if(height>=0){
                    glUniform1f(height,patch->scale);
                    glUniform1i(MaterialUniform("uTerrainDetailNormal",solid),12);
                    glActiveTexture(GL_TEXTURE12);
                    glBindTexture(GL_TEXTURE_2D,patch->texture);
                    glBindSampler(12,patch->sampler);
                    glActiveTexture(GL_TEXTURE0);
                }
                // Only change vertex-rate attributes. Preserve queued instance attributes.
                glBindBuffer(GL_ARRAY_BUFFER,patch->buffer);
                JudasRender::BindMeshAttributes();
                if(m_submittingBatch){
                    glDrawArraysInstanced(GL_TRIANGLES,0,patch->count,m_activeInstances);
                    ++m_stats.instancedDraws;m_stats.instances+=m_activeInstances;
                }else glDrawArrays(GL_TRIANGLES,0,patch->count);
                if(height>=0)glUniform1f(height,0.f);
                triangles=unsigned(patch->count/3)*(m_submittingBatch?m_activeInstances:1);
                glBindBuffer(GL_ARRAY_BUFFER,gpuMesh->vbo);
                JudasRender::BindMeshAttributes();
            }else
#endif
            if(m_submittingBatch){
#if !defined(__ANDROID__) && !defined(__EMSCRIPTEN__)
                const auto& run=m_render->distantRun;
                if(run.commands){
                    glMultiDrawElementsIndirect(GL_TRIANGLES,GL_UNSIGNED_INT,
                        reinterpret_cast<const void*>(run.offset),GLsizei(run.commands),0);
                    triangles=run.triangles;
                    if(!shadow){
                        ++m_stats.distantGroups;
                        m_stats.distantCommands+=run.commands;
                        m_stats.distantTriangles+=triangles;
                    }
                }else if(gpuMesh->baseVertex)
                    glDrawElementsInstancedBaseVertex(GL_TRIANGLES,GLsizei(count),GL_UNSIGNED_INT,
                                                       offset,GLsizei(m_activeInstances),gpuMesh->baseVertex);
                else
#endif
                if(gpuMesh->ebo)glDrawElementsInstanced(GL_TRIANGLES,GLsizei(count),GL_UNSIGNED_INT,offset,GLsizei(m_activeInstances));
                else glDrawArraysInstanced(GL_TRIANGLES,GLint(first),GLsizei(count),GLsizei(m_activeInstances));
                ++m_stats.instancedDraws;
                m_stats.instances+=m_activeInstances;
            }else{
#if !defined(__ANDROID__) && !defined(__EMSCRIPTEN__)
                if(gpuMesh->baseVertex)
                    glDrawElementsBaseVertex(GL_TRIANGLES,GLsizei(count),GL_UNSIGNED_INT,offset,gpuMesh->baseVertex);
                else
#endif
                if(gpuMesh->ebo)glDrawElements(GL_TRIANGLES,GLsizei(count),GL_UNSIGNED_INT,offset);
                else glDrawArrays(GL_TRIANGLES,GLint(first),GLsizei(count));
            }
            m_render->submissionTimings.Draw(drawStarted,shadow);
            if(lod)m_stats.lodReducedInstances+=(m_submittingBatch?m_activeInstances:1);
            ++m_stats.drawCalls;
            if(merged)i+=merged->parts-1;
            m_stats.triangles+=triangles;
        }
        glFrontFace(GL_CCW);
    };
    if(!m_submittingBatch)++m_stats.renderablesConsidered;
    if(!m_submittingBatch&&!IsVisible(TransformBounds(bounds,model))){++m_stats.renderablesCulled;return;}
    if(!m_submittingBatch)++m_stats.renderablesVisible;
    if(!m_submittingBatch && (cameraDetail || gpuMesh->lods.size()>1)){
        auto& detail=m_shadowPassActive ? m_stats.shadowDetail : m_stats.cameraDetail;
        ++detail.meshes;
        detail.reduced+=lod!=0;
        detail.meshHash=((detail.meshHash ^ mesh.id)*16777619u ^ lod)*16777619u;
    }
    // A mesh can contain both covered and cutout primitives. Accept only
    // wholly opaque draws, including every tint in an instance batch. Water
    // and other draws outside the opaque collection use the general shader.
    bool solid=m_solidProgram && !m_nativeMesh && !m_shadowPassActive && !m_flushingBlends &&
        !m_terrainGrid && !m_terrainMaterial && !m_nativeTransparent &&
        !m_render->orderedInstances && alpha==1.f &&
        (m_submittingBatch ? m_activeBatchSolid : m_collectingBatch);
    bool blended=false, masked=false, opaque=false;
    for(size_t i=0;i<parts;++i){
        const auto* material=materialAt(i);
        const auto mode=alphaAt(i,material);
        if(solid){
            const auto& binding=bindingAt(i);
            const auto& base=binding.overrides.baseColor;
            solid=mode==MaterialAlpha::Opaque && !binding.hairShading &&
                (base ? base->a==1.f : !material || material->definition.baseColor.a==1.f);
        }
        blended|=mode==MaterialAlpha::Blend;
        masked|=mode==MaterialAlpha::Mask;
        opaque|=mode==MaterialAlpha::Opaque;
    }
    if(m_shadowPassActive&&!masked&&!opaque)return;
    if(blended&&!m_shadowPassActive&&!m_flushingBlends){BlendDraw draw{mesh,position,scale,tintColor,rotation,texture,alpha,skin?*skin:std::vector<glm::mat4>{},bindings,-(m_view*glm::vec4(position,1)).z,m_renderLayer,hiddenParts?*hiddenParts:std::vector<std::string>{}};m_blendDraws.push_back(std::move(draw));}

    if(m_collectingBatch&&m_batchingEnabled&&!m_submittingBatch&&!m_terrainGrid&&
       palette->empty()&&(!hiddenParts||hiddenParts->empty())){
        // A masked depth draw is order independent. Preserve its effective alpha
        // by grouping only matching values; the shared shadow shader reads it
        // from the draw uniform, rather than from the per-instance tint.
        const bool shadowBatch=m_shadowPassActive&&!m_nativeMesh&&!m_render->orderedInstances;
        // Submit masked colour draws immediately, before the deferred opaque
        // batch. With GL_LESS the first surface wins at equal depth.
        const bool opaqueBatch=!blended&&!masked;
        if((opaqueBatch||shadowBatch||m_render->orderedInstances)&&std::abs(glm::determinant(glm::mat3(model)))>1e-12f){
            QueueMeshInstance(mesh,texture,model,{tintColor,alpha},lod,reliefDetail(),shadowBatch&&masked?alpha:1.0f,
                              bindings,bindingsStable);
            return;
        }
    }
    // Milestone 15: while a shadow pass is active (see BeginShadowPass),
    // every DrawMesh call writes depth only, from that light's own view/
    // projection, through the separate minimal shadow shader — normals,
    // UVs, textures, and every lighting uniform are irrelevant to a depth-
    // only pass, so none of them are touched here.


    if(m_nativeMesh){
        NativeSubmitMesh(*gpuMesh,primitives,lod,model,*palette,texture,tintColor,alpha,hiddenParts,materialAt,bindingAt,alphaAt);
        return;
    }

    if (m_shadowPassActive) {
        glUseProgram(m_shadowShaderProgram);
        UploadStructuralSections(*gpuMesh,true);
        const bool single=m_submittingBatch && m_activeInstances==1;
        glUniform1i(m_uShadowInstanced,m_submittingBatch && !single);
        glUniform1i(m_uShadowSkinned,!palette->empty());if(!palette->empty()){UploadPosePalette(*palette);glUniform1i(m_uShadowBones,15);}
        glUniformMatrix4fv(m_uShadowModel, 1, GL_FALSE, glm::value_ptr(single ? m_render->singleShadowModel : model));
        submit(true,false);
        return;
    }

    RendererProfileScope skinGPU(*this, m_render->submissionTimings.enabled &&
        !palette->empty() && !m_flushingBlends ? "Skinned opaque mesh" : nullptr);
    // Standard correction for non-uniform scale — see the vertex shader's
    // own comment. glm::inverseTranspose is glm's dedicated helper for
    // exactly this (normal-matrix) computation.
    const glm::mat3 normalMatrix = glm::inverseTranspose(glm::mat3(model));

    const GLuint program=ColourProgram(solid);
    glUseProgram(program);
    UploadStructuralSections(*gpuMesh,false,solid);
    const auto& locations=m_render->meshLocations[solid];
    glUniform1i(locations.instanced,m_submittingBatch);
    glUniform1i(locations.skinned,!palette->empty());
    if(!palette->empty())UploadPosePalette(*palette);
    glUniformMatrix4fv(locations.model, 1, GL_FALSE, glm::value_ptr(model));
    glUniformMatrix3fv(locations.normal, 1, GL_FALSE, glm::value_ptr(normalMatrix));
    glUniform4f(locations.colour, tintColor.r, tintColor.g, tintColor.b, alpha);
    std::string viewError;const auto viewBefore=m_render->viewUniforms.Stats();
    if(!m_render->viewUniforms.Bind(program,viewError)){std::fprintf(stderr,"View upload failed: %s\n",viewError.c_str());return;}
    const auto viewAfter=m_render->viewUniforms.Stats();
    m_stats.uploadedBytes+=viewAfter.bytesUploaded-viewBefore.bytesUploaded;
    m_stats.uploadCalls+=viewAfter.uploads-viewBefore.uploads;

    glActiveTexture(GL_TEXTURE0);
    if (m_activeTarget.IsValid() && texture.IsValid() &&
        texture.id == RenderTargetTexture(m_activeTarget).id) {
        texture = m_whiteTexture; ++m_stats.feedbackFallbacks;
    }
    glBindTexture(GL_TEXTURE_2D, ResolveTexture(texture));
    glActiveTexture(GL_TEXTURE1);glBindTexture(GL_TEXTURE_2D_ARRAY,m_shadowArray);
    if(SupportsIndependentShadowResolution()){
        glActiveTexture(GL_TEXTURE17);
        glBindTexture(GL_TEXTURE_2D_ARRAY,m_directionalShadowArray ? m_directionalShadowArray : m_shadowArray);
    }
#if !defined(__ANDROID__) && !defined(__EMSCRIPTEN__)
    if(m_pointShadowView){glActiveTexture(GL_TEXTURE16);glBindTexture(GL_TEXTURE_CUBE_MAP_ARRAY,m_pointShadowView);glBindSampler(16,0);}
#endif
    glActiveTexture(GL_TEXTURE14);glBindTexture(GL_TEXTURE_2D,m_lightTexture);
    glActiveTexture(GL_TEXTURE0);  // restore the default active unit other calls (UI, texture creation) assume

    if(m_render->lightStorageReady){std::string lightError;if(!m_render->lightLists.Bind(lightError))std::fprintf(stderr,"Lighting bind: %s\n",lightError.c_str());}
    const auto before=m_stats.drawCalls;
    submit(false,solid);
    if(solid)m_stats.solidDraws+=m_stats.drawCalls-before;
}

void Renderer::DrawBox(const glm::vec3& position, const glm::quat& rotation,
                        const glm::vec3& halfExtents, const glm::vec3& colorRgb, float alpha, TextureHandle texture) {
    DrawMesh(m_cubeMesh, position, rotation, halfExtents * 2.0f, texture, colorRgb, alpha);
}

void Renderer::BeginTransparentPass() {
    m_nativeTransparent=true;
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDepthMask(GL_FALSE);
}

void Renderer::EndTransparentPass() {
    m_nativeTransparent=false;
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
}

void Renderer::SetPrimitiveIdentity(std::uint64_t id){m_render->primitiveId=id;}

void Renderer::DrawAxialPart(glm::vec3 p,glm::quat q,float r,float h,bool capsule,glm::vec3 color,float alpha) {
    auto& body=capsule?m_render->tube:m_render->cappedTube;
    auto ensure=[&](MeshHandle& handle,auto make) {
        if(!GetMesh(handle)){
            handle=CreateMesh(make());
            if(handle.IsValid())m_render->curved[handle.id]=handle.generation;
        }
    };
    ensure(body,[&]{return JudasRender::PrimitiveDetail::tube(!capsule);});
    // Multipart compound capsules use identical full-resolution 16-sided
    // rims on the sleeve and domes. Independent LOD choices would open cracks.
    const float saved=m_meshLodMultiplier;
    if(capsule)m_meshLodMultiplier=0;
    DrawMesh(body,p,q,{r,h,r},{},color,alpha);
    if(capsule) {
        auto& dome=m_render->dome;
        ensure(dome,[]{return JudasRender::PrimitiveDetail::sphere(true);});
        const auto offset=q*glm::vec3(0,h,0);
        DrawMesh(dome,p+offset,q,glm::vec3(r),{},color,alpha);
        DrawMesh(dome,p-offset,q*glm::quat(0,1,0,0),glm::vec3(r),{},color,alpha);
        m_meshLodMultiplier=saved;
    }
}

void Renderer::DrawSphere(const glm::vec3& position, float radius, const glm::vec3& colorRgb,
                          float alpha, TextureHandle texture) {
    DrawMesh(m_sphereMesh, position, glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(radius),
             texture, colorRgb, alpha);
}

void Renderer::CaptureFrame(int width, int height, std::vector<unsigned char>& outRgbPixels) const {
    const size_t rowBytes = static_cast<size_t>(width) * 3;
    outRgbPixels.assign(rowBytes * static_cast<size_t>(height), 0);

    // RGB rows need not be four-byte aligned at arbitrary test/window sizes.
    // Preserve the caller's pack state and read tightly into this exact buffer.
    GLint packAlignment = 4;
    glGetIntegerv(GL_PACK_ALIGNMENT, &packAlignment);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
#ifdef __ANDROID__
    // ES guarantees RGBA/UNSIGNED_BYTE for normalized colour buffers; RGB
    // readback is not portable. Keep CaptureFrame's public tightly packed RGB.
    std::vector<unsigned char> rgba(static_cast<size_t>(width)*static_cast<size_t>(height)*4);
    glReadPixels(0,0,width,height,GL_RGBA,GL_UNSIGNED_BYTE,rgba.data());
    for(size_t pixel=0;pixel<outRgbPixels.size()/3;++pixel)
        std::copy_n(rgba.data()+pixel*4,3,outRgbPixels.data()+pixel*3);
#else
    glReadPixels(0, 0, width, height, GL_RGB, GL_UNSIGNED_BYTE, outRgbPixels.data());
#endif
    glPixelStorei(GL_PACK_ALIGNMENT, packAlignment);

    // OpenGL's framebuffer origin is bottom-left; flip rows so row 0 of the
    // output is the top of the image, matching ordinary image conventions.
    std::vector<unsigned char> rowBuffer(rowBytes);
    for (int row = 0; row < height / 2; ++row) {
        unsigned char* top = outRgbPixels.data() + static_cast<size_t>(row) * rowBytes;
        unsigned char* bottom =
            outRgbPixels.data() + static_cast<size_t>(height - 1 - row) * rowBytes;
        std::copy(top, top + rowBytes, rowBuffer.begin());
        std::copy(bottom, bottom + rowBytes, top);
        std::copy(rowBuffer.begin(), rowBuffer.end(), bottom);
    }
}

void Renderer::EndFrame() {
    JUDAS_PROFILE_COUNTER("Geometry page bytes",double(m_render->geometry.AllocatedBytes()),ProfileCounterMode::Latest);
    JUDAS_PROFILE_COUNTER("Geometry payload bytes",double(m_render->geometry.LiveBytes()),ProfileCounterMode::Latest);
    JUDAS_PROFILE_COUNTER("Instance arena bytes",double(m_render->instanceArena.AllocatedBytes()),ProfileCounterMode::Latest);
    JUDAS_PROFILE_COUNTER("Billboard arena bytes",double(m_render->particlePass.Stats().arenaBytes),ProfileCounterMode::Latest);
    FlushMaterialBlends();FinishGridWater();const bool background=m_environmentBackground;
    if(m_weather.enabled)m_environmentBackground=false;
    ResolveLinearPass();m_environmentBackground=background;
    m_render->submissionTimings.Publish();
}

bool Renderer::LoadFont(const char* path,float pixels,std::string& error){
    auto it=m_uiFonts.find(path);if(it==m_uiFonts.end()){std::shared_ptr<const TextFont> data;if(!LoadTextFont(path,data,error))return false;if(m_uiFonts.size()>=64){error="font compatibility cache full";return false;}it=m_uiFonts.emplace(path,data).first;}
    if(!m_defaultTextFont){m_defaultTextFont=it->second;m_defaultUIFont=path;}
    m_textFonts={it->second};m_fontPixelHeight=pixels;m_fontLoaded=true;return true;
}

void Renderer::BeginUIFrame(int windowWidth, int windowHeight, bool profileUI) {
    // UI coordinates cover the output, independently of a letterboxed world view.
    glViewport(0,0,std::max(1,windowWidth),std::max(1,windowHeight));
    glActiveTexture(GL_TEXTURE0);glBindSampler(0,0);glDisable(GL_CULL_FACE);
    m_profileUI=profileUI?BeginProfilePass("Runtime UI"):0;
    m_uiDrawCalls=0;
    m_uiScreenSize = glm::vec2(static_cast<float>(std::max(windowWidth, 1)),
                                static_cast<float>(std::max(windowHeight, 1)));
    glDisable(GL_DEPTH_TEST);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glUseProgram(m_uiShaderProgram);
    glUniform2f(m_uiUScreenSize, m_uiScreenSize.x, m_uiScreenSize.y);
    glUniform1i(m_uiUTextVertices,0);
    glUniform1i(m_uiUSceneLinear,0);
    glUniform1f(m_uiUExposure,m_exposure);
    glBindVertexArray(m_uiQuadVao);
}

void Renderer::DrawUIRect(const glm::vec2& position, const glm::vec2& size,
                           const glm::vec4& colorRgba) {
    glUniform1i(m_uiUSceneLinear,0);
    glUniform2f(m_uiUPosition, position.x, position.y);
    glUniform2f(m_uiUSize, size.x, size.y);
    glUniform4f(m_uiUColor, colorRgba.r, colorRgba.g, colorRgba.b, colorRgba.a);
    glUniform2f(m_uiUUVOffset, 0.0f, 0.0f);
    glUniform2f(m_uiUUVScale, 1.0f, 1.0f);
    glBindTexture(GL_TEXTURE_2D, ResolveTexture(m_whiteTexture));
    glDrawArrays(GL_TRIANGLES, 0, 6);++m_uiDrawCalls;
}

void Renderer::DrawUIText(const std::string& text,const glm::vec2& position,float scale,const glm::vec4& tint){TextOptions o;o.pixels=m_fontPixelHeight*scale;DrawTextLayout(*LayoutText(text,o),position,tint);}
glm::vec2 Renderer::MeasureUIText(const std::string& text,float scale) const{TextOptions o;o.pixels=m_fontPixelHeight*scale;auto l=LayoutText(text,o);return {l->width,l->height};}
float Renderer::GetUITextLineHeight(float scale)const{return MeasureUIText("Mg",scale).y;}

void Renderer::EndUIFrame() {
    EndProfilePass(m_profileUI);m_profileUI=0;
    JUDAS_PROFILE_COUNTER("Runtime UI draws",double(UIDrawCalls()),ProfileCounterMode::Latest);
    ClearUIClip();
    glBindVertexArray(0);
    glDisable(GL_BLEND);
    glEnable(GL_DEPTH_TEST);
}

void Renderer::DrawParticles(const std::vector<ParticleBillboard>& particles,const VisualBounds& bounds,TextureHandle texture){
    if(m_shadowPassActive)return;
    const auto profile=m_capabilities.modernTier?JudasRender::Shaders::Profile::Desktop450:JudasRender::Shaders::PortableProfile();
    if(particles.empty()){
#if defined(JUDAS_VULKAN)
        // Burst-only emitters are empty in the first view of a loaded scene.
        if(JudasVulkan::Active()&&AllowsLayer(m_renderLayer))
            m_render->particlePass.Prewarm(m_linearRendering,profile);
#endif
        return;
    }
    if(!AllowsLayer(m_renderLayer)){++m_stats.layerRejectedEmitters;return;}
    ++m_stats.particleEmittersConsidered;
    if(!IsVisible(bounds)){++m_stats.particleEmittersCulled;return;}
    ++m_stats.particleEmittersVisible;
    if(m_linearRendering)texture=ColourTexture(texture);
    const bool imageLinear=ValidTexture(texture)&&(m_textures[texture.id].srgb||m_textures[texture.id].sceneLinear);
    if(m_activeTarget.IsValid()&&texture.id==RenderTargetTexture(m_activeTarget).id){texture={};++m_stats.feedbackFallbacks;}
    const auto before=m_render->particlePass.Stats();
    std::string error;
    if(!m_render->particlePass.Draw(m_view,m_projection,particles,ResolveTexture(texture),imageLinear,m_linearRendering,
                           m_render->persistentUploads&&m_capabilities.modernTier&&m_capabilities.bufferStorage,profile,error))
        std::fprintf(stderr,"Particle presentation failed: %s\n",error.c_str());
    const auto after=m_render->particlePass.Stats();
    m_stats.drawCalls+=unsigned(after.draws-before.draws);
    m_stats.triangles+=unsigned(after.triangles-before.triangles);
    m_stats.particlesSubmitted+=unsigned(after.particles-before.particles);
    m_stats.uploadedBytes+=after.uploadedBytes-before.uploadedBytes;
    m_stats.uploadCalls+=after.uploadCalls-before.uploadCalls;
}

void Renderer::DrawGpuParticles(JudasParticles::GpuParticles& particles,const VisualBounds& bounds,TextureHandle texture){
    if(m_shadowPassActive)return;
    if(!AllowsLayer(m_renderLayer)){++m_stats.layerRejectedEmitters;return;}
    ++m_stats.particleEmittersConsidered;
    if(!IsVisible(bounds)){++m_stats.particleEmittersCulled;return;}
    ++m_stats.particleEmittersVisible;
    if(m_linearRendering)texture=ColourTexture(texture);
    const bool imageLinear=ValidTexture(texture)&&(m_textures[texture.id].srgb||m_textures[texture.id].sceneLinear);
    if(m_activeTarget.IsValid()&&texture.id==RenderTargetTexture(m_activeTarget).id){texture={};++m_stats.feedbackFallbacks;}
    const auto before=m_render->gpuParticlePass.Stats();std::string error;
    if(!m_render->gpuParticlePass.Draw(particles,m_view,m_projection,ResolveTexture(texture),imageLinear,m_linearRendering,error))
        std::fprintf(stderr,"GPU particle presentation failed: %s\n",error.c_str());
    const auto after=m_render->gpuParticlePass.Stats();
    m_stats.drawCalls+=unsigned(after.draws-before.draws);m_stats.gpuParticleDraws+=unsigned(after.draws-before.draws);
    m_stats.gpuParticleLiveSample=particles.Stats().live;m_stats.gpuParticleSampleTick=particles.Diagnostics().sampleTick;
    JUDAS_PROFILE_COUNTER("GPU particle draws",double(after.draws-before.draws),ProfileCounterMode::Sum);
    JUDAS_PROFILE_COUNTER("GPU particle live (delayed sample)",double(particles.Stats().live),ProfileCounterMode::Latest);
}

bool Renderer::SelectUIFont(const std::string& path,std::string& error){
    auto selected=path.empty()?m_defaultUIFont:path;if(selected.empty())return false;
    return LoadFont(selected.c_str(),48,error);
}
void Renderer::SetUIClip(glm::vec2 position,glm::vec2 size){
    auto lo=glm::max(glm::vec2(0),position),hi=glm::min(m_uiScreenSize,position+size);
    glEnable(GL_SCISSOR_TEST);glScissor(int(std::floor(lo.x)),int(std::floor(m_uiScreenSize.y-hi.y)),std::max(0,int(std::ceil(hi.x)-std::floor(lo.x))),std::max(0,int(std::ceil(hi.y)-std::floor(lo.y))));
}
void Renderer::ClearUIClip(){glDisable(GL_SCISSOR_TEST);}
void Renderer::DrawUIMap(glm::vec2 position,glm::vec2 size,TextureHandle texture,glm::vec4 tint,
                         glm::vec2 origin,glm::vec2 right,glm::vec2 down,bool circular) {
    glUniform1i(m_uiUMapMode,circular ? 2 : 1);
    glUniform2f(m_uiUMapCross,down.x,-right.y);
    glUniform1i(m_uiUSceneLinear,0);
    glUniform2f(m_uiUPosition,position.x,position.y);
    glUniform2f(m_uiUSize,size.x,size.y);
    glUniform4f(m_uiUColor,tint.r,tint.g,tint.b,tint.a);
    glUniform2f(m_uiUUVOffset,origin.x,1.f-origin.y);
    glUniform2f(m_uiUUVScale,right.x,-down.y);
    // Imported texture wrapping belongs to world materials. Map margins
    // must sample their own edge even when a bilinear footprint crosses it.
    auto& sampler=m_render->uiMapSampler;
    if (!sampler) {
        glGenSamplers(1,&sampler);
        glSamplerParameteri(sampler,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
        glSamplerParameteri(sampler,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
        glSamplerParameteri(sampler,GL_TEXTURE_MIN_FILTER,GL_LINEAR_MIPMAP_LINEAR);
        glSamplerParameteri(sampler,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    }
    glBindTexture(GL_TEXTURE_2D,ResolveTexture(texture));
    glBindSampler(0,sampler);
    glDrawArrays(GL_TRIANGLES,0,6);
    glBindSampler(0,0);
    ++m_uiDrawCalls;
    glUniform1i(m_uiUMapMode,0);
}

void Renderer::DrawUIImage(glm::vec2 position,glm::vec2 size,TextureHandle texture,glm::vec4 tint,bool fit,bool flipVertical){
    if(!texture.IsValid())return;
    // Camera surfaces stay linear for world-material consumers. UI is a display
    // boundary: convert only textures whose allocation carries linear ownership.
    glUniform1i(m_uiUSceneLinear,ValidTexture(texture)&&m_textures[texture.id].sceneLinear);
    if(fit){const auto* image=ValidTexture(texture)?&m_textures[texture.id]:nullptr;
        if(image&&image->width>0&&image->height>0){auto scaled=glm::vec2(image->width,image->height);scaled*=std::min(size.x/scaled.x,size.y/scaled.y);position+=(size-scaled)*.5f;size=scaled;}}
    glUniform2f(m_uiUPosition,position.x,position.y);glUniform2f(m_uiUSize,size.x,size.y);
    // Imported TextureData stores the authored bottom row first for world
    // materials. UI's unit quad starts at its top-left, so compensate here;
    // fonts use their separate top-down atlas path. Preserve render-target UVs.
    const bool imported=ValidTexture(texture)&&!m_textures[texture.id].renderTarget;
    glUniform4f(m_uiUColor,tint.r,tint.g,tint.b,tint.a);
    const bool invert=imported!=flipVertical;glUniform2f(m_uiUUVOffset,0,invert?1:0);glUniform2f(m_uiUUVScale,1,invert?-1:1);
    glBindTexture(GL_TEXTURE_2D,ResolveTexture(texture));glDrawArrays(GL_TRIANGLES,0,6);++m_uiDrawCalls;
}

void Renderer::DrawBasicWater(const BasicWaterInstance& water,double seconds) {
    if(!(water.oceanRadius>0)) {
        DrawBasicWater(water.settings,water.position,water.rotation,seconds);
        return;
    }
    if(m_shadowPassActive || !water.settings.enabled || !AllowsLayer(m_renderLayer))return;
    RendererProfileScope gpu(*this,"Planetary sea");
    if(!m_oceanMesh.IsValid()){
        // Camera-aligned concentric rings sample the same surface at every
        // altitude. The dense end is anchored in metres at the near pole.
        // No simulation tiles, cube-face skirts or per-frame mesh uploads.
        constexpr unsigned rings=112, sectors=128;
        MeshData sphere;
        sphere.vertices.reserve(6*sectors*(rings-1));
        auto vertex=[](unsigned i,unsigned j) {
            const double theta=glm::pi<double>()*std::pow(double(i)/rings,4.);
            const double azimuth=glm::two_pi<double>()*(j%sectors)/sectors;
            const double radial=i==rings?0:std::sin(theta);
            const auto point=glm::dvec3(radial*std::cos(azimuth),std::cos(theta),radial*std::sin(azimuth));
            MeshVertex v{};
            v.normal=glm::vec3(point);
            v.position=glm::vec3(point-glm::dvec3(0,1,0));
            v.uv={float(j)/sectors,float(i)/rings};
            return v;
        };
        for(unsigned i=0;i<rings;++i)for(unsigned j=0;j<sectors;++j) {
            const auto a=vertex(i,j), b=vertex(i,j+1), c=vertex(i+1,j), d=vertex(i+1,j+1);
            if(i) sphere.vertices.insert(sphere.vertices.end(),{a,b,c});
            if(i+1<rings) sphere.vertices.insert(sphere.vertices.end(),{c,b,d});
        }
        m_oceanMesh=CreateMesh(sphere);
        if(!m_oceanMesh.IsValid())return;
    }
    glm::dvec3 top;
    const auto axes=water.SeaFrame(glm::dvec3(glm::inverse(m_view)[3]),top);
    const glm::quat pose(glm::quat_cast(axes));
    const auto up=glm::vec3(axes[1]);
    glUseProgram(m_shaderProgram);
    glUniform1i(glGetUniformLocation(m_shaderProgram,"uBasicWater"),1);
    glUniform1i(glGetUniformLocation(m_shaderProgram,"uWaterSurfaceMesh"),1);
    glUniform3f(glGetUniformLocation(m_shaderProgram,"uBasicWaterUp"),up.x,up.y,up.z);
    GLboolean cull=glIsEnabled(GL_CULL_FACE);glDisable(GL_CULL_FACE);
    DrawMesh(m_oceanMesh,glm::vec3(top),pose,glm::vec3(float(water.oceanRadius)),{},
             water.settings.color,water.settings.opacity);
    if(cull)glEnable(GL_CULL_FACE);
    glUseProgram(m_shaderProgram);
    glUniform1i(glGetUniformLocation(m_shaderProgram,"uBasicWater"),0);
    glUniform1i(glGetUniformLocation(m_shaderProgram,"uWaterSurfaceMesh"),0);
}

void Renderer::DrawBasicWater(const BasicWaterSettings& water,const glm::vec3& position,
                              const glm::quat& rotation,double seconds) {
    if(m_shadowPassActive||!water.enabled||!AllowsLayer(m_renderLayer))return;
    JUDAS_PROFILE_SCOPE("Basic water surface");
    RendererProfileScope gpu(*this,"Basic water surface");
    MeshHandle surface=m_basicWaterMesh;
    if(!water.footprint.empty()){
        std::vector<glm::vec2> shape;
        for(auto p:water.footprint)shape.push_back(p/glm::vec2(water.halfExtents.x,water.halfExtents.z));
        auto& patches=m_render->waterPatches;
        auto found=std::find_if(patches.begin(),patches.end(),[&](const auto& patch){return patch.shape==shape;});
        if(found!=patches.end())surface=found->mesh;
        else{
            MeshData fan;
            for(size_t i=2;i<shape.size();++i){
                for(auto p:{shape[0],shape[i],shape[i-1]}){
                    MeshVertex v{};
                    v.position={p.x,0,p.y};v.normal={0,1,0};v.uv=p*.5f+.5f;
                    fan.vertices.push_back(v);
                }
            }
            // Private water patches never participate in caster or scene bounds
            // queries. As with transient terrain pages, keep their allocation
            // and eviction local to the renderer. Resource tracing stays on.
            ScopedTerrainResources privateGeometry(*this);
            surface=CreateMesh(fan);
            if(surface.IsValid()){
                if(patches.size()>=32){
                    DestroyMesh(patches.front().mesh);
                    patches.erase(patches.begin());
                }
                patches.push_back({surface,std::move(shape)});
            }
        }
        if(!surface.IsValid())return;
    }else if(!m_basicWaterMesh.IsValid()){
        MeshData grid;constexpr unsigned cells=48;
        auto vertex=[&](unsigned x,unsigned z){MeshVertex v{};v.position={2.f*x/cells-1,0,2.f*z/cells-1};v.normal={0,1,0};v.uv={float(x)/cells,float(z)/cells};return v;};
        for(unsigned z=0;z<cells;++z)for(unsigned x=0;x<cells;++x){
            const auto a=vertex(x,z),b=vertex(x+1,z),c=vertex(x,z+1),d=vertex(x+1,z+1);
            for(const auto& v:{a,c,b,b,c,d})grid.vertices.push_back(v);
        }
        surface=m_basicWaterMesh=CreateMesh(grid);
        if(!m_basicWaterMesh.IsValid())return;
        // Conservative shader-displacement bounds, independent of visual phase.
        m_meshes[m_basicWaterMesh.id].bounds.Include({-1,-5,-1});
        m_meshes[m_basicWaterMesh.id].bounds.Include({1,5,1});
    }
    glUseProgram(m_shaderProgram);
    glUniform1i(glGetUniformLocation(m_shaderProgram,"uBasicWater"),1);
    glUniform4f(glGetUniformLocation(m_shaderProgram,"uBasicWaterWave"),water.waveAmplitude,
                water.wavelength,water.waveSpeed,float(std::fmod(seconds,65536.)));
    glUniform2f(glGetUniformLocation(m_shaderProgram,"uBasicWaterSize"),water.halfExtents.x,water.halfExtents.z);
    const auto up=rotation*glm::vec3(0,1,0);
    glUniform3f(glGetUniformLocation(m_shaderProgram,"uBasicWaterUp"),up.x,up.y,up.z);
    GLboolean cull=glIsEnabled(GL_CULL_FACE);glDisable(GL_CULL_FACE);
    DrawMesh(surface,position,rotation,{water.halfExtents.x,1,water.halfExtents.z},{},water.color,water.opacity);
    if(cull)glEnable(GL_CULL_FACE);
    glUseProgram(m_shaderProgram);glUniform1i(glGetUniformLocation(m_shaderProgram,"uBasicWater"),0);
}

void Renderer::DrawTransientSurface(const MeshData& data,const glm::vec3& tint,float alpha){
 JUDAS_PROFILE_SCOPE("Water surface upload and submission");
 if(m_shadowPassActive||data.vertices.empty())return;
 if(!m_transientSurface.IsValid())m_transientSurface=CreateMesh(data);else UpdateMeshVertices(m_transientSurface,data.vertices);
 GLboolean cull=glIsEnabled(GL_CULL_FACE);glDisable(GL_CULL_FACE);
 DrawMesh(m_transientSurface,{0,0,0},{1,0,0,0},{1,1,1},{},tint,alpha);
 if(cull)glEnable(GL_CULL_FACE);
}

void Renderer::DrawWaterSurface(MeshHandle mesh,const BasicWaterSettings& style,glm::vec3 up){
 if(m_shadowPassActive||!mesh.IsValid()||!style.enabled||!AllowsLayer(m_renderLayer))return;
 RendererProfileScope gpu(*this,"Physical water surface");
 glUseProgram(m_shaderProgram);
 glUniform1i(glGetUniformLocation(m_shaderProgram,"uBasicWater"),1);
 glUniform1i(glGetUniformLocation(m_shaderProgram,"uWaterSurfaceMesh"),1);
 glUniform3f(glGetUniformLocation(m_shaderProgram,"uBasicWaterUp"),up.x,up.y,up.z);
 GLboolean cull=glIsEnabled(GL_CULL_FACE);glDisable(GL_CULL_FACE);
 DrawMesh(mesh,{0,0,0},{1,0,0,0},{1,1,1},{},style.color,style.opacity);
 if(cull)glEnable(GL_CULL_FACE);
 glUseProgram(m_shaderProgram);
 glUniform1i(glGetUniformLocation(m_shaderProgram,"uBasicWater"),0);
 glUniform1i(glGetUniformLocation(m_shaderProgram,"uWaterSurfaceMesh"),0);
}

void Renderer::DrawGridWater(MeshHandle handle,const JudasWater::SurfaceField& field,
                             const BasicWaterSettings& style,double seconds,std::uint64_t revision){
    if(m_shadowPassActive||!style.enabled||!AllowsLayer(m_renderLayer))return;
    const auto* mesh=GetMesh(handle);if(!mesh||!mesh->vertexCount)return;
    JUDAS_PROFILE_SCOPE("Grid water presentation");
    RendererProfileScope gpu(*this,"Grid water presentation");
    JudasRender::WaterPass::View camera;
    camera.view=m_view;camera.projection=m_projection;camera.sun=m_weatherSun;camera.sunColour=m_weatherSunColour;
    camera.colour=style.color;camera.opacity=style.opacity;camera.seconds=float(std::fmod(seconds,65536.));
    camera.background=m_weatherBackground;camera.ambient=m_weatherAmbient;
    camera.environmentInverse=glm::mat3_cast(glm::conjugate(m_environmentRotation));
    camera.environmentIntensity=m_environmentIntensity;
    if(m_environment.IsValid()&&m_environment.id<m_environments.size()&&m_environments[m_environment.id].alive)
        camera.environment=m_environments[m_environment.id].specular;
    camera.reflectionSteps=m_graphicsQuality.waterReflectionSteps;
    camera.linear=m_linearRendering;
    std::string error;
    const auto key=(std::uint64_t(handle.generation)<<32)|handle.id;
    const auto before=m_render->waterPass.Draws(),underwater=m_render->waterPass.UnderwaterDraws();
    const auto indices=mesh->gridWater ? mesh->indexCount : 0;
    if(!m_render->waterPass.Draw(key,revision,mesh->vao,mesh->vertexCount,field,camera,error,mesh->baseVertex,indices))
        std::fprintf(stderr,"Grid water rendering failed: %s\n",error.c_str());
    const auto draws=m_render->waterPass.Draws()-before;
    m_stats.drawCalls+=unsigned(draws);
    if(draws)m_stats.triangles+=unsigned((indices?indices:mesh->vertexCount)/3)+unsigned(m_render->waterPass.UnderwaterDraws()-underwater);
    JUDAS_PROFILE_COUNTER("Grid water render GPU bytes",double(m_render->waterPass.Bytes()),ProfileCounterMode::Latest);
}

void Renderer::FinishGridWater(){
    if(!m_render->waterPass.HasPending())return;
    JUDAS_PROFILE_SCOPE("Grid water underwater");
    RendererProfileScope gpu(*this,"Grid water underwater");
    const auto before=m_render->waterPass.Draws();
    std::string error;
    if(!m_render->waterPass.Composite(error))std::fprintf(stderr,"Grid water optics failed: %s\n",error.c_str());
    const auto draws=unsigned(m_render->waterPass.Draws()-before);
    m_stats.drawCalls+=draws;m_stats.triangles+=draws;
}

#if defined(__ANDROID__) || defined(__EMSCRIPTEN__)
unsigned Renderer::BeginProfilePass(const char*,std::uint64_t){
    PerformanceProfiler::Get().GPUAvailability(false,"ES 3 timestamp queries not enabled");return 0;
}
void Renderer::EndProfilePass(unsigned){}
void Renderer::PollProfileGPU(){}
#else
unsigned Renderer::BeginProfilePass(const char* name,std::uint64_t camera){
    auto& p=PerformanceProfiler::Get();if(!p.Active())return 0;
    if(!glQueryCounter||!glGetQueryObjectui64v){p.GPUAvailability(false,"GL timestamp entry points unavailable");return 0;}
    p.GPUAvailability(true,"Asynchronous GL 3.3 timestamp pairs");
    if(!m_profileQueriesReady){for(auto& q:m_profileQueries){glGenQueries(1,&q.begin);glGenQueries(1,&q.end);}m_profileQueriesReady=true;}
    for(unsigned i=0;i<m_profileQueries.size();++i){auto& q=m_profileQueries[i];if(q.pending)continue;
        auto record=p.GPUPending(name,camera);if(!record)return 0;
        q.frame=p.FrameId();q.record=record;q.pending=true;q.ended=false;
        glQueryCounter(q.begin,GL_TIMESTAMP);return i+1;
    }p.DropGPU();return 0;
}
void Renderer::EndProfilePass(unsigned token){if(!token||token>m_profileQueries.size())return;auto& q=m_profileQueries[token-1];if(!q.pending||q.ended)return;glQueryCounter(q.end,GL_TIMESTAMP);q.ended=true;}
void Renderer::PollProfileGPU(){
    if(!m_profileQueriesReady)return;
    auto& p=PerformanceProfiler::Get();
    for(auto& q:m_profileQueries){if(!q.pending||!q.ended||q.frame==p.FrameId())continue;
        GLint available=0;glGetQueryObjectiv(q.end,GL_QUERY_RESULT_AVAILABLE,&available);if(!available)continue;
        GLuint64 a=0,b=0;glGetQueryObjectui64v(q.begin,GL_QUERY_RESULT,&a);glGetQueryObjectui64v(q.end,GL_QUERY_RESULT,&b);
        p.GPUComplete(q.frame,q.record,double(b>=a?b-a:0)/1e6,a,b);q.pending=q.ended=false;
    }
}

#endif

#include "RendererMaterials.inl"

#include "RendererText.inl"

#include "RendererWeather.inl"

#include "RendererSprites.inl"
