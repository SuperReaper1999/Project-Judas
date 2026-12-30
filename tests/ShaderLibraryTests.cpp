#include "render/ShaderLibrary.h"
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

namespace {
unsigned checks = 0, failures = 0;
void Check(bool condition, const char *message) {
    ++checks;
    failures += !condition;
    std::printf("%s %s\n", condition ? "PASS" : "FAIL", message);
}
std::uint64_t Fingerprint(std::string_view source) {
    std::uint64_t value = 14695981039346656037ull;
    for (const unsigned char byte : source) {
        value ^= byte;
        value *= 1099511628211ull;
    }
    return value;
}
} // namespace

int main() {
    using namespace JudasRender::Shaders;
    // Five shaders retain the original Renderer.cpp extraction identities.
    // The fragment identity deliberately advances for the draw-uniform Legacy
    // lighting guard; the original was 0xbcfc7c527b10a7ba. Independent native
    // pixels and matched workloads qualify that functional change separately.
    // UI fragment advances from 0x32630b836494ebd9 for the shared HDR display
    // boundary; UIPreviewColorTests independently verifies colour and no double resolve.
    // Mesh vertex advances from 0xa489fa0ee7ef5e6f for the explicit physical-water
    // mesh flag. BasicWaterPreviewTests compares the 2-m physical surface with an
    // independent prescribed plane and a wrong-height negative control.
    // Terrain V2 deliberately advances mesh vertex/fragment and shadow vertex
    // from 4b73bb5e4885e341 / 61e1ebd9f7bdef94 / 0ef81ea9763f020d.
    // The shared lossless height/seam deformation is tested against actual GPU
    // colour-pass depth and an independent CPU-height shadow reference; ordinary
    // geometry/state restoration and existing runtime render controls remain.
    // Terrain V2 complementary LOD coverage advances only mesh/shadow fragments
    // from e02de1398961fd82 / c7555650c92125eb. Native modern/portable tests compare
    // every covered colour/shadow depth sample with both endpoint geometries;
    // unchanged terrain and ordinary-draw state restoration retain their gates.
    // Terrain material detail advances only mesh fragment a07894508176164f.
    // TerrainV2MaterialTests compares all six signed tangent projections with
    // independent analytic normals, metre tiling with ordinary UV geometry and
    // blended roughness with an ordinary PBR material on modern/portable GL.
    // Native terrain paging advances mesh/shadow vertices for lossless prepared
    // rectangular grids and mesh fragment for native material rectangles. The
    // independent CPU-height/shadow gate and paged/full-source colour, depth,
    // shadow, odd-grid and single-sample-paint controls qualify these changes.
    // All other canonical sources and the portability/negative controls remain.
    // UI vertex advances from 83393b059e8364ef only because its comment no longer
    // points at the retired ASCII FontLoader. Every executable GLSL byte is unchanged.
    // Lucifer advances only mesh.frag for cascades, point shadows, statically
    // specialised light storage and exact-zero contribution skipping. Native
    // shadow/pixel controls and the WebGL2 production-owner proof qualify it.
    // Resident structural ownership advances mesh/shadow vertices together.
    // Independent torn-skin CPU comparisons and actual colour/shadow-depth
    // controls qualify connectivity, removal and restoration without geometry uploads.
    // Mesh fragment advances from bba0b2e6da115bf8 to skip sun shadow filtering
    // at zero direct contribution. The native pixel and depth checks cover
    // both OpenGL profiles with the reviewed shader behavior.
    // UI fragment advances for bounded affine map sampling and circular coverage.
    // UIPreviewColorTests verifies orientation, clipping and ordinary UI state.
    // Mesh fragment advances from faf938a1e74d930d for the optional four-tap
    // shadow filter. ShadowSamplingRenderTests checks both filter footprints
    // against independent analytic results using the production functions.
    // Optional split shadow storage retains the portable chart footprint.
    // Mesh fragment advances for exact Basic Water ray segments. The native
    // BasicWaterPreviewTests check a flat sea and a finite rotated volume.
    // HairGroomTests exercises the shared tangent lobe through real colour and shadow passes.
    // Mesh fragment advances from d60ef46da6ecd88b for desktop depth gathers.
    // ShadowSamplingRenderTests exercises both paths against the same analytic controls.
    // Only mesh.frag advances from 5d556fdc6269586f for box-projected room
    // reflections (2cab4008). desktop_room_probe.py compares inside, doorway
    // and exterior pixels with the probe disabled and checks the relocated player.
    const std::array<Builtin, 8> builtins = {
        Builtin::MeshVertex, Builtin::MeshFragment, Builtin::ShadowVertex, Builtin::ShadowFragment,
        Builtin::UIVertex,   Builtin::UIFragment,   Builtin::DebugVertex,  Builtin::DebugFragment};
    const std::array<std::uint64_t, 8> approved = {
        // Mesh stages include height relief and per-instance PBR factors.
        // Keep the independently reviewed shadow, UI and debug hashes unchanged.
        // Mesh fragment uses radial up for planetary terrain layer exposure (e2f5e4cf).
        // WORLD-02 advances only mesh.vert and mesh.frag. The editor's
        // two-distance Atlas probes reject grass through the distant deck
        // (eye before projection). BasicWaterPreviewTests checks that a
        // radial sea leaves exposed ground dry and clips at its inner bed.
        // Point-face depth gathers advance mesh.frag and its diffuse variant below.
        // ShadowSamplingRenderTests checks the clamped filter on all six faces.
        0x22a30e27e6f8e95full, 0x43e1b9b576d89538ull, 0x35ac22cb93f43d64ull, 0x9bf89d21ce59df9eull,
        0xee3dfe2e18412c0dull, 0x6f641e8eaa5da171ull, 0x0183210d9e1a752cull, 0xcabdf66de2492589ull};
    for (std::size_t i = 0; i < builtins.size(); ++i) {
        const auto *source = Source(builtins[i]);
        if (source && Fingerprint(source) != approved[i])
            std::fprintf(stderr, "Shader identity %s: expected %016llx, actual %016llx\n",
                         Identity(builtins[i]), static_cast<unsigned long long>(approved[i]),
                         static_cast<unsigned long long>(Fingerprint(source)));
        Check(source && Fingerprint(source) == approved[i],
              "canonical built-in matches its reviewed portable shader identity");
        std::string prepared, error;
        Check(PrepareSource(source, Profile::Desktop330, prepared, error) && prepared == source &&
                  error.empty(),
              "desktop 330 preparation preserves all canonical source bytes");
        Check(
            PrepareSource(source, Profile::Desktop450, prepared, error) &&
                prepared == std::string("#version 450 core") + std::string(source).substr(17),
            "desktop 450 profile changes only the declared version before view-block preparation");
        Check(
            PrepareSource(source, Profile::ES300, prepared, error) &&
                prepared.find("#version 300 es\nprecision highp float;") == 0 &&
                prepared.find("samplerBuffer uBones") == std::string::npos &&
                std::strcmp(Identity(builtins[i]), "unknown built-in shader") != 0,
            "ES source has explicit precision, portable palette representation and named identity");
    }

    Check(MeshFragmentSource(false) == Source(Builtin::MeshFragment),
          "the ordinary path uses the actual canonical mesh fragment");
#if defined(__ANDROID__) || defined(__EMSCRIPTEN__)
    Check(MeshFragmentSource(true) == Source(Builtin::MeshFragment),
          "ES cannot request desktop bounce lighting");
#else
    // Independent integration regression for the exact Astra 28 effect, not
    // a replacement for any of the eight reviewed source identities above.
    std::string probe = MeshFragmentSource(true);
    Check(Fingerprint(probe) == 0xc6b39e128631e492ull,
          "desktop variant preserves the integrated diffuse fragment bytes");
    const auto uniforms = probe.find("uniform bool uBounceEnabled;");
    const auto room = probe.find("uniform sampler2D uRoomMap;");
    const auto environment = probe.find("ambient=texture(uEnvDiffuse");
    const auto bounce = probe.find("ambient+=weight*bounce*base*(1.0-metal)*(vec3(1.0)-f0);");
    const auto reflection = probe.find("vec4 rooms=sampleRoom(");
    Check(uniforms < room && room < environment && environment < bounce &&
              bounce < reflection && reflection != std::string::npos,
          "diffuse bounce follows environment selection and precedes room specular");
    unsigned blocks = 0;
    for (auto pos = probe.find("#ifdef JUDAS_DIFFUSE_PROBE\n"); pos != std::string::npos;
         pos = probe.find("#ifdef JUDAS_DIFFUSE_PROBE\n")) {
        const auto end = probe.find("#endif\n", pos);
        if (end == std::string::npos) break;
        probe.erase(pos, end + 7 - pos);
        ++blocks;
    }
    Check(blocks == 2 && probe == Source(Builtin::MeshFragment),
          "removing just two opt-in blocks restores the entire portable source");
#endif

    const std::string palette =
        "#version 330 core\nuniform samplerBuffer uBones;\n"
        "mat4 bone(uint joint) { int b=int(joint)*4;return mat4(texelFetch(uBones,b),"
        "texelFetch(uBones,b+1),texelFetch(uBones,b+2),texelFetch(uBones,b+3)); }\n";
    const std::string expectedES =
        "#version 300 es\nprecision highp float;\nprecision highp int;\n"
        "precision highp sampler2D;\nprecision highp sampler3D;\n"
        "precision highp sampler2DShadow;\nprecision highp sampler2DArray;\n"
        "uniform sampler2D uBones;\n"
        "mat4 bone(uint joint) { int b=int(joint)*4;return mat4(texelFetch(uBones,ivec2(0,b/4),0),"
        "texelFetch(uBones,ivec2(1,b/4),0),texelFetch(uBones,ivec2(2,b/4),0),"
        "texelFetch(uBones,ivec2(3,b/4),0)); }\n";
    std::string prepared = "previous published source", error;
    Check(PrepareSource(palette, Profile::ES300, prepared, error) && prepared == expectedES,
          "known-answer ES palette conversion exactly preserves the original four-texel mapping");
    const auto first = prepared;
    Check(PrepareSource(palette, Profile::ES300, prepared, error) && prepared == first,
          "repeated preparation is deterministic and does not depend on another profile's state");
    Check(PrepareSource(expectedES, Profile::ES300, prepared, error) && prepared == expectedES,
          "already native ES source is not adapted a second time");
    const std::string native450 = "#version 450 core\nlayout(local_size_x=32)in;void main(){}\n";
    Check(PrepareSource(native450, Profile::Desktop450, prepared, error) && prepared == native450,
          "native modern source retains its declared newer-language constructs");
    const auto previous = prepared;
    for (const auto source : {std::string_view{}, std::string_view("void main(){}"),
                              std::string_view(native450), std::string_view(expectedES)}) {
        Check(!PrepareSource(source, Profile::Desktop330, prepared, error) &&
                  prepared == previous && !error.empty(),
              "invalid or newer/native input is rejected without changing the published portable "
              "source");
    }
    std::string embeddedNul = "#version 330 core\n";
    embeddedNul.push_back('\0');
    embeddedNul += "void main(){}";
    Check(!PrepareSource(embeddedNul, Profile::Desktop450, prepared, error) && prepared == previous,
          "embedded NUL cannot silently truncate the driver input");
    Check(!PrepareSource(palette, static_cast<Profile>(255), prepared, error) &&
              prepared == previous,
          "unknown profile is rejected transactionally");
    Check(!Source(static_cast<Builtin>(255)) &&
              std::strcmp(Identity(static_cast<Builtin>(255)), "unknown built-in shader") == 0,
          "unknown built-in cannot alias an unrelated shader");
    Check(std::strcmp(ProfileName(Profile::Desktop330), ProfileName(Profile::Desktop450)) != 0 &&
              std::strcmp(ProfileName(Profile::Desktop450), ProfileName(Profile::ES300)) != 0,
          "diagnostic identities distinguish portable desktop, modern desktop and ES profiles");

    GLuint shader = 77, program = 88;
    Check(!CompileShader(GL_VERTEX_SHADER, nullptr, shader) && shader == 77,
          "invalid compile request preserves the caller's previous shader handle");
    Check(!CompileShader(GL_VERTEX_SHADER, Source(Builtin::MeshVertex), shader) && shader == 77,
          "compile without the owning context fails without publishing a partial shader");
    Check(!LinkProgram(1, 2, program) && program == 88,
          "link without the owning context preserves the previous program handle");
    std::printf("Shader library: %u checks, %u failures\n", checks, failures);
    return failures ? 1 : 0;
}
