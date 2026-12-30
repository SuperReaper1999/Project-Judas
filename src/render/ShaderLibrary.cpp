#include "ShaderLibrary.h"
#include "TerrainShader.h"
#include "TerrainMaterialShader.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iomanip>
#include <sstream>
#include <vector>

// Shared by colour and shadow passes: authoritative connectivity is a tiny
// per-section table; detailed vertices and original influences stay resident.
#define JUDAS_STRUCTURAL_SKIN_GLSL R"(
uniform bool uStructuralSkin;
uniform ivec4 uStructuralSections[64];
int sectionState(uint section) { return uStructuralSections[int(section>>2u)][int(section&3u)]; }
mat4 vertexSkin() {
    if(!uSkinned)return mat4(1.0);
    if(!uStructuralSkin)return bone(aJoints.x)*aWeights.x+bone(aJoints.y)*aWeights.y+bone(aJoints.z)*aWeights.z+bone(aJoints.w)*aWeights.w+bone(aJoints1.x)*aWeights1.x+bone(aJoints1.y)*aWeights1.y+bone(aJoints1.z)*aWeights1.z+bone(aJoints1.w)*aWeights1.w;
    uint owner=aJoints1.x;int component=sectionState(owner);vec4 weights=aWeights;
    for(int k=0;k<4;++k)if(sectionState(aJoints[k])!=component)weights[k]=0.0;
    float sum=weights.x+weights.y+weights.z+weights.w;
    if(sum<=0.0)return bone(owner);
    weights/=sum;
    return bone(aJoints.x)*weights.x+bone(aJoints.y)*weights.y+bone(aJoints.z)*weights.z+bone(aJoints.w)*weights.w;
}
)"

namespace JudasRender::Shaders {

// Canonical portable shaders. Extracted byte-for-byte from Renderer.cpp;
// profile preparation is centralized below, not repeated by individual passes.
const char *const kVertexShaderSource = R"(#version 330 core
layout(location = 0) in vec3 aLocalPos;
layout(location = 1) in vec3 aLocalNormal;
layout(location = 2) in vec2 aUV;
layout(location = 8) in vec2 aUV1;
layout(location = 5) in vec4 aTangent;

layout(location = 3) in uvec4 aJoints;
layout(location = 4) in vec4 aWeights;
uniform bool uSkinned;
layout(location = 6) in uvec4 aJoints1;
layout(location = 7) in vec4 aWeights1;
uniform samplerBuffer uBones;
mat4 bone(uint joint) { int b=int(joint)*4;return mat4(texelFetch(uBones,b),texelFetch(uBones,b+1),texelFetch(uBones,b+2),texelFetch(uBones,b+3)); }
)" JUDAS_STRUCTURAL_SKIN_GLSL R"(
uniform mat4 uModel;
uniform bool uInstanced;
layout(location=9) in mat4 aInstanceModel;
layout(location=13) in vec4 aInstanceTint;
uniform mat4 uView;
uniform mat4 uProjection;
uniform mat3 uNormalMatrix;
uniform vec4 uColor;
uniform bool uBasicWater;
uniform bool uWaterSurfaceMesh;
uniform vec4 uBasicWaterWave; // amplitude, wavelength, speed, time
uniform vec2 uBasicWaterSize;
out vec4 vTint;
#ifdef JUDAS_INSTANCE_FACTORS
layout(location=14) in vec4 aBaseFactor;
layout(location=15) in vec2 aSurface;
flat out vec4 vBaseFactor;
flat out vec2 vSurface;
#endif

out vec3 vWorldNormal;
out vec4 vWorldTangent;
out vec3 vWorldPos;
out vec2 vUV;
out vec2 vUV1;



)" JUDAS_TERRAIN_VERTEX_GLSL R"(

void main() {
    mat4 model=uInstanced?aInstanceModel:uModel;
    mat3 normalMatrix=uInstanced?transpose(inverse(mat3(model))):uNormalMatrix;
#ifdef JUDAS_INSTANCE_FACTORS
    vBaseFactor=aBaseFactor;
    vSurface=aSurface;
#endif
    vTint=uInstanced?aInstanceTint:uColor;
    // uNormalMatrix = transpose(inverse(mat3(model))), computed on the CPU
    // once per draw call (see DrawMesh) — the standard correction so
    // normals stay perpendicular to their surface under non-uniform scale
    // (DrawBox's halfExtents are rarely a uniform scale), not just rotation.
    mat4 skin=vertexSkin();
    vec4 localPosition=skin*vec4(aLocalPos,1.0);
    mat3 linear=mat3(skin);
    vec3 normal=abs(determinant(linear))>1e-8?transpose(inverse(linear))*aLocalNormal:linear*aLocalNormal;
    if(uBasicWater&&!uWaterSurfaceMesh){
        vec2 p=aLocalPos.xz*uBasicWaterSize;
        float k=6.2831853/uBasicWaterWave.y;
        float a=k*(p.x*.8+p.y*.6)+uBasicWaterWave.z*uBasicWaterWave.w;
        float b=k*1.71*(p.x*-.6+p.y*.8)-uBasicWaterWave.z*uBasicWaterWave.w*1.37;
        localPosition.y=uBasicWaterWave.x*(.7*sin(a)+.3*sin(b));
        vec2 d=uBasicWaterWave.x*k*(.7*cos(a)*vec2(.8,.6)+.513*cos(b)*vec2(-.6,.8));
        normal=vec3(-d.x*uBasicWaterSize.x,1,-d.y*uBasicWaterSize.y);
    }
    if(uTerrainGrid){localPosition.y=terrainGridHeight(aUV);normal=terrainGridNormal(aUV);}
    vWorldNormal = normalMatrix * normal;
    vec3 tangent=mat3(model)*linear*aTangent.xyz;
    vWorldTangent=vec4(tangent,aTangent.w*(determinant(mat3(model)*linear)<0.0?-1.0:1.0));
    // Milestone 14: the fragment's own world-space position, needed so the
    // fragment shader can compute a per-fragment vector TO each dynamic
    // point/spot light (distance-based attenuation, cone angle) — the
    // Milestone 9 directional light never needed this, since a directional
    // light's contribution doesn't depend on fragment position at all.
    vWorldPos = vec3(model * localPosition);
    vUV = aUV;vUV1=uTerrainGrid?terrainSamplePoint(aUV)/(uTerrainDimensions-vec2(1.0)):aUV1;
    // Cancel the camera and model translations before projection. Multiplying
    // projection * view first loses near-plane precision on distant editor
    // charts, letting terrain win the depth test through centimetres of road.
    vec4 eyePosition = (uView * model) * localPosition;
    gl_Position = uProjection * eyePosition;
    if(uStructuralSkin&&sectionState(aJoints1.x)<0)gl_Position=vec4(2.0,2.0,2.0,1.0);
}
)";

const char *const kFragmentShaderSource = R"(#version 330 core
)" JUDAS_TERRAIN_FRAGMENT_GLSL R"(
in vec3 vWorldNormal;
in vec4 vWorldTangent;
in vec3 vWorldPos;
in vec2 vUV;
in vec2 vUV1;



out vec4 FragColor;

uniform sampler2D uTexture;
in vec4 vTint;
#ifdef JUDAS_INSTANCE_FACTORS
uniform bool uInstanceFactors;
flat in vec4 vBaseFactor;
flat in vec2 vSurface;
#endif
uniform bool uBasicWater;
uniform vec3 uBasicWaterUp;
uniform int uWaterVolumeCount;
uniform sampler2D uWaterVolumes;
uniform mat4 uWaterViewProjection;
uniform mat4 uWaterInverseViewProjection;
uniform vec3 uLightDirection;  // world-space, normalized, points FROM the surface TOWARD the light
uniform vec3 uLightColor;
uniform vec3 uAmbientColor;
uniform vec3 uRectCentre;
uniform vec3 uRectRadiance;
uniform vec4 uRectRightWidth;
uniform vec4 uRectNormalHeight;

// Prescribed weather shares its cloud map and wind phase with the sky pass.
// This is an inexpensive projected cloud shadow and artistic surface response,
// not a replacement for authored physical materials or accumulated snow mass.
uniform bool uWeatherEnabled;
uniform sampler3D uWeatherNoise;
uniform vec3 uWeatherEye,uWeatherUp,uWeatherPhase;
uniform vec4 uWeatherAmounts; // coverage,density,rain,snow
uniform vec4 uWeatherLayer; // base,thickness,eye altitude,radial radius
uniform float uWeatherFlash;
float spotWeight(float outerCos,float innerCos,float angle){return innerCos<=outerCos+1e-7?step(outerCos,angle):smoothstep(outerCos,innerCos,angle);}
float weatherCloud(vec3 p){return texture(uWeatherNoise,p/262144.0).r*.65+texture(uWeatherNoise,p/65536.0).r*.35;}

// Lighting keeps logical chart indices when depth storage is split.
uniform sampler2DArray uShadowMaps;
#ifdef JUDAS_SPLIT_SHADOWS
uniform sampler2DArray uDirectionalShadowMaps;
uniform bool uSeparateShadowMaps;
#endif
uniform int uSunCascadeCount;
uniform int uFastShadows;
#ifdef JUDAS_CUBE_ARRAY
uniform samplerCubeArray uPointShadowMaps;
#endif
vec3 cubeDirection(int face,vec2 uv){
    vec2 p=uv*2.0-1.0;
    if(face==0)return vec3(1.0,-p.y,-p.x);
    if(face==1)return vec3(-1.0,-p.y,p.x);
    if(face==2)return vec3(p.x,1.0,p.y);
    if(face==3)return vec3(p.x,-1.0,-p.y);
    if(face==4)return vec3(p.x,-p.y,1.0);
    return vec3(-p.x,-p.y,-1.0);
}
uniform mat4 uLightSpaceMatrix[54];
uniform sampler2D uLightGrid;
uniform bool uHasDynamicLights;
uniform vec4 uLightViewport;
#ifdef JUDAS_LIGHT_STORAGE
layout(std430,binding=6) readonly buffer JudasLightLists {vec4 judasLightData[];};
vec4 lightTexel(int i){return judasLightData[i];}
#else
vec4 lightTexel(int i){return texelFetch(uLightGrid,ivec2(i%1024,i/1024),0);}
#endif
ivec2 lightTile(){vec4 meta=lightTexel(0);ivec2 n=ivec2(meta.xy);ivec2 tile=clamp(ivec2((gl_FragCoord.xy-uLightViewport.xy)/uLightViewport.zw*meta.xy),ivec2(0),n-1);return ivec2(tile.y*n.x+tile.x,int(meta.z));}
// Capture geometric derivatives in uniform flow before material/light branches.
vec3 shadowWorldDx, shadowWorldDy;
bool samplingPointShadow=false;

float ShadowComparison(sampler2DArray depthMaps, int layer, int slot, ivec2 pixel, ivec2 size,
                       vec3 projected, vec2 slope, float bias) {
    vec2 uv=(vec2(pixel)+0.5)/vec2(size);
    float receiver=projected.z+dot(slope,uv-projected.xy);
    float stored;
#ifdef JUDAS_CUBE_ARRAY
    if(samplingPointShadow)stored=textureLod(uPointShadowMaps,vec4(cubeDirection((slot-6)%6,uv),float((slot-6)/6)),0.0).r;
    else
#endif
    stored=texelFetch(depthMaps,ivec3(pixel,layer),0).r;
    return receiver-bias<=stored?1.0:0.0;
}

#if __VERSION__ >= 400 && !defined(GL_ES)
// Compare one column of the 4x4 filter at the four receiver depths.
// Preserve the scalar tap order when accumulating fractional weights.
void ShadowColumn(inout float lit, vec4 depths, float dx, vec4 dy, float z,
                  vec2 slope, float bias, float wx, vec4 wy) {
    vec4 receiver = z + (slope.x*dx + slope.y*dy);
    vec4 taps = (wx*wy)*vec4(lessThanEqual(receiver-bias,depths));
    lit += taps.x;
    lit += taps.y;
    lit += taps.z;
    lit += taps.w;
}
#endif

// A sloped receiver has a different depth at each shadow texel. Correct that
// depth across the PCF footprint instead of hiding acne with more bias.
float ComputeShadowFromChart(sampler2DArray depthMaps, int layer, int slot, vec3 worldPosition, float ndotl) {
    if(slot<0||slot>=54)return 1.0;
    vec4 clip=uLightSpaceMatrix[slot]*vec4(worldPosition,1.0);
    if(clip.w<=0.0)return 1.0;
    vec3 ndc=clip.xyz/clip.w;
    vec3 projected=ndc*0.5+0.5;
    if(any(lessThan(projected,vec3(0.0)))||any(greaterThan(projected,vec3(1.0))))return 1.0;
    // Project geometric world-plane directions, not derivatives of a selected
    // light matrix: adjacent tiled-light fragments may select different lights.
    vec4 clipDx=uLightSpaceMatrix[slot]*vec4(shadowWorldDx,0.0);
    vec4 clipDy=uLightSpaceMatrix[slot]*vec4(shadowWorldDy,0.0);
    vec3 dx=0.5*(clipDx.xyz-ndc*clipDx.w)/clip.w;
    vec3 dy=0.5*(clipDy.xyz-ndc*clipDy.w)/clip.w;
    float determinant=dx.x*dy.y-dx.y*dy.x;
    vec2 slope=vec2(0.0);
    if(determinant!=0.0){
        slope=vec2(dx.z*dy.y-dy.z*dx.y,dx.x*dy.z-dy.x*dx.z)/determinant;
    }
    if(any(isnan(slope))||any(isinf(slope)))slope=vec2(0.0);
    ivec2 size=textureSize(depthMaps,0).xy;
    // Interpolate comparison results, never raw depths. A nearest 3x3 kernel
    // changes a whole row/column at a texel boundary and visibly snaps. Blend
    // its four adjacent placements continuously using their shared 4x4 taps.
    vec2 texel=projected.xy*vec2(size)-0.5;
    ivec2 center=ivec2(floor(texel));
    vec2 phase=fract(texel);
    float bias=slot>=6?max(0.00004*(1.0-ndotl),0.00001):max(0.006*(1.0-ndotl),0.0015); // Existing numerical bias, unchanged.
    float lit=0.0;
#if __VERSION__ >= 400 && !defined(GL_ES)
    if (uFastShadows==0) {
        // PointFace already chose the array layer aliased by the cube view.
        // Keep all taps on that face, as in the clamped scalar filter.
        // Gather at the corner shared by each group of four texels.
        // Array samplers clamp to edge, so clamp the receiver plane too.
        vec2 corner = vec2(center);
        vec4 a = textureGather(depthMaps,vec3(corner/vec2(size),float(layer)));
        vec4 b = textureGather(depthMaps,vec3((corner+vec2(0,2))/vec2(size),float(layer)));
        vec4 c = textureGather(depthMaps,vec3((corner+vec2(2,0))/vec2(size),float(layer)));
        vec4 d = textureGather(depthMaps,vec3((corner+vec2(2,2))/vec2(size),float(layer)));
        vec4 offsets = vec4(-1,0,1,2);
        vec4 du = (clamp(corner.x+offsets,0.0,float(size.x-1))+0.5)/float(size.x)-projected.x;
        vec4 dv = (clamp(corner.y+offsets,0.0,float(size.y-1))+0.5)/float(size.y)-projected.y;
        vec4 wy = vec4(1.0-phase.y,1.0,1.0,phase.y);
        // Gather wx is the left column bottom to top, zy the right.
        ShadowColumn(lit,vec4(a.wx,b.wx),du.x,dv,projected.z,slope,bias,1.0-phase.x,wy);
        ShadowColumn(lit,vec4(a.zy,b.zy),du.y,dv,projected.z,slope,bias,1.0,wy);
        ShadowColumn(lit,vec4(c.wx,d.wx),du.z,dv,projected.z,slope,bias,1.0,wy);
        ShadowColumn(lit,vec4(c.zy,d.zy),du.w,dv,projected.z,slope,bias,phase.x,wy);
        return lit/9.0;
    }
#endif
    // Keep one scalar filter for both footprints. Fixed nested loops
    // duplicate the entire cube-face projection at every tap on some drivers.
    int taps=uFastShadows!=0?2:4;
    ivec2 origin=center-ivec2(taps/2-1);
    for(int x=0;x<taps;++x){
        float wx=x==0?1.0-phase.x:(x==taps-1?phase.x:1.0);
        for(int y=0;y<taps;++y){
            float wy=y==0?1.0-phase.y:(y==taps-1?phase.y:1.0);
            ivec2 pixel=clamp(origin+ivec2(x,y),ivec2(0),size-1);
            lit+=wx*wy*ShadowComparison(depthMaps,layer,slot,pixel,size,projected,slope,bias);
        }
    }
    return uFastShadows!=0?lit:lit/9.0;
}

float ComputeShadowFactor(int slot, vec3 worldPosition, float ndotl) {
#ifdef JUDAS_SPLIT_SHADOWS
    if(uSeparateShadowMaps){
        if(slot>=0 && slot<6)
            return ComputeShadowFromChart(uDirectionalShadowMaps,slot,slot,worldPosition,ndotl);
        return ComputeShadowFromChart(uShadowMaps,slot-6,slot,worldPosition,ndotl);
    }
#endif
    return ComputeShadowFromChart(uShadowMaps,slot,slot,worldPosition,ndotl);
}

int PointFace(vec3 direction){
    vec3 a=abs(direction);
    if(a.x>=a.y&&a.x>=a.z)return direction.x>=0.0?0:1;
    if(a.y>=a.z)return direction.y>=0.0?2:3;
    return direction.z>=0.0?4:5;
}
float LocalShadow(int slot,int isSpot,vec3 lightPosition,vec3 position,float ndotl){
    samplingPointShadow=slot>=6&&isSpot==0;
    if(samplingPointShadow)slot+=PointFace(position-lightPosition);
    float result=ComputeShadowFactor(slot,position,ndotl);
    samplingPointShadow=false;return result;
}
float SunShadow(vec3 position,float ndotl){
    for(int i=0;i<3;++i){
        if(i>=uSunCascadeCount)break;
        vec4 clip=uLightSpaceMatrix[i]*vec4(position,1.0);
        if(clip.w<=0.0)continue;
        vec3 p=clip.xyz/clip.w;
        float edge=max(abs(p.x),abs(p.y));
        if(edge<=1.0&&abs(p.z)<=1.0){
            // One filter call site for the selected cascade and its optional
            // neighbour. The second projection still handles out-of-chart UVs.
            int last=(i+1<uSunCascadeCount && edge>.85)?i+1:i;
            float value=1.0;
            for(int chart=i;chart<=last;++chart){
                float sampleValue=ComputeShadowFactor(chart,position,ndotl);
                value=chart==i?sampleValue:mix(value,sampleValue,smoothstep(.85,1.0,edge));
            }
            return value;
        }
    }return 1.0;
}


uniform int uMaterialModel,uAlphaMode;
uniform bool uHairShading;
uniform bool uTerrain;
uniform sampler2D uMR,uNormal,uOcclusion,uEmissive,uEnvDiffuse,uEnvSpecular,uBRDF;
)" JUDAS_TERRAIN_MATERIAL_GLSL R"(
uniform float uAlphaCutoff,uMetallic,uRoughness,uNormalStrength,uOcclusionStrength,uEmissionIntensity;
uniform bool uFlipV,uModern,uEnvironmentEnabled,uBaseLinear;
uniform vec4 uBaseFactor,uUVTransform;
uniform int uMapUVSet[5];uniform vec4 uMapUVTransform[5];uniform float uMapUVRotation[5];
uniform bool uHasMR,uHasNormal,uHasOcclusion,uHasEmissive,uEmissiveLinear;
vec2 reliefOffset=vec2(0);
float reliefAmbient=1.0;
vec2 mapUV(int i){vec2 p=(uMapUVSet[i]==1?vUV1:vUV+reliefOffset)*uMapUVTransform[i].xy;float c=cos(uMapUVRotation[i]),s=sin(uMapUVRotation[i]);p=mat2(c,s,-s,c)*p+uMapUVTransform[i].zw;p=p*uUVTransform.xy+uUVTransform.zw;if(uFlipV)p.y=1.0-p.y;return p;}
uniform vec3 uEmission,uCameraPosition;
#if __VERSION__ >= 450 && !defined(GL_ES)
uniform float uParallax;
uniform float uPatchHeight;
vec4 reliefNeighbours(vec2 st,vec2 stepUV,float lod){
    vec2 du=vec2(stepUV.x,0),dv=vec2(0,stepUV.y);
    return vec4(textureLod(uTerrainDetailNormal,st-du,lod).r,
                textureLod(uTerrainDetailNormal,st+du,lod).r,
                textureLod(uTerrainDetailNormal,st-dv,lod).r,
                textureLod(uTerrainDetailNormal,st+dv,lod).r);
}
// Integrate cosine-weighted visibility over four horizon directions.
// A wider sample catches the opposing shoulder of a broad recess.
float reliefVisibility(vec2 st,float h,vec2 stepUV,float lod,vec4 nearHeights,vec2 scale){
    // Authored AO already resolves broad cavities at the source resolution.
    vec4 farHeights=uHasOcclusion && uOcclusionStrength>=1.0
        ? vec4(h) : reliefNeighbours(st,stepUV*2.5,lod+0.5);
    vec4 horizon=max(vec4(0),max(nearHeights-h,(farHeights-h)*0.4))*abs(scale.xxyy);
    return dot(1.0/(1.0+horizon*horizon),vec4(0.25));
}
float patchVisibility(){
    vec2 st=vUV*uUVTransform.xy+uUVTransform.zw;
    if(uFlipV)st.y=1.0-st.y;
    vec2 dx=dFdx(st),dy=dFdy(st);
    vec3 a=dFdx(vWorldPos),b=dFdy(vWorldPos);
    float area=max(length(cross(a,b)),1e-12);
    // The inverse-transposed unit normal converts local height into the
    // perpendicular distance between transformed tangent planes.
    float height=uPatchHeight/max(length(vWorldNormal),1e-6);
    vec2 amplitude=height*vec2(length(dx.x*b-dy.x*a),length(dx.y*b-dy.y*a))/area;
    vec2 size=vec2(textureSize(uTerrainDetailNormal,0));
    float width=max(1.0,max(length(dx*size),length(dy*size)));
    float lod=log2(width);
    vec2 stepUV=max(width/size,0.25*amplitude);
    float h=textureLod(uTerrainDetailNormal,st,lod).r;
    return reliefVisibility(st,h,stepUV,lod,reliefNeighbours(st,stepUV,lod),amplitude/stepUV);
}
vec2 reliefRay(inout vec3 n){
    vec3 t=vWorldTangent.xyz-n*dot(vWorldTangent.xyz,n);
    if(dot(t,t)<1e-8 || min(abs(uUVTransform.x),abs(uUVTransform.y))<1e-5)return vec2(0);
    t=normalize(t);
    vec3 b=cross(n,t)*vWorldTangent.w;
    vec3 eye=normalize(uCameraPosition-vWorldPos);
    float z=max(dot(eye,n),0.08);
    vec2 ray=-vec2(dot(eye,t),dot(eye,b))*uParallax/z;
    vec2 uv=vUV*uUVTransform.xy+uUVTransform.zw;
    vec2 travel=ray*uUVTransform.xy;
    if(uFlipV){uv.y=1.0-uv.y;travel.y=-travel.y;}
    // The original UV footprint is constant along a ray. Resolve the mip
    // once, then budget samples in filtered texels, not just by angle.
    vec2 size=vec2(textureSize(uTerrainDetailNormal,0));
    vec2 dx=dFdx(uv)*size,dy=dFdy(uv)*size;
    float width=max(1.0,max(dot(dx,dx),dot(dy,dy)));
    float lod=0.5*log2(width);
    float distanceTexels=length(travel*size)*inversesqrt(width);
    // With both surface detail maps authored, trace at one step per filtered
    // texel. The crossing is interpolated and requires no neighbourhood reads.
    bool baked=uHasNormal && uNormalStrength>=1.0 && uHasOcclusion && uOcclusionStrength>=1.0;
    float layers=clamp(distanceTexels*(baked?1.0:1.5)+2.0,4.0,32.0);
    vec2 delta=travel/layers;
    float prev=0.0;
    for(int i=0;i<=32;++i){
        float gap=1.0-textureLod(uTerrainDetailNormal,uv+float(i)*delta,lod).r-float(i)/layers;
        if(gap<=0.0){
            float hit=max(0.0,float(i)+gap/max(prev-gap,1e-6));
            if(baked)return ray*(hit/layers);
            // Resolve the slope and sky obstruction at the actual intersection.
            // Keep the stencil at least one filtered texel wide as the view recedes.
            vec2 st=uv+hit*delta;
            vec2 amplitude=uUVTransform.xy*uParallax;
            if(uFlipV)amplitude.y=-amplitude.y;
            vec2 stepUV=max(vec2(sqrt(width))/size,0.25*abs(amplitude));
            vec4 heights=reliefNeighbours(st,stepUV,lod);
            vec2 scale=amplitude/stepUV;
            vec2 slope=(heights.yw-heights.xz)*0.5*scale;
            // Blend the macro slope with authored detail without doubling a
            // full-strength normal map from the same height source.
            float amount=uHasNormal?1.0-clamp(uNormalStrength,0.0,1.0):1.0;
            n=normalize(n-(t*slope.x+b*slope.y)*amount);
            reliefAmbient=reliefVisibility(st,1.0-hit/layers,stepUV,lod,heights,scale);
            return ray*(hit/layers);
        }
        prev=gap;
    }
    return vec2(0);
}
#endif

#ifdef JUDAS_ROOM_PROBE
uniform sampler2D uRoomMap;
uniform vec4 uRoomCentre,uRoomHalfSize;
uniform float uRoomLevels;
#if JUDAS_ROOM_PROBE >= 2
uniform sampler2D uRoomMapB;
uniform vec4 uRoomCentreB,uRoomHalfSizeB;
uniform float uRoomLevelsB;
#endif
#endif
uniform float uEnvironmentIntensity,uEnvLevels;
uniform mat3 uEnvironmentInverse;
const float PI=3.14159265358979323846;
vec3 decodeSRGB(vec3 c){return mix(c/12.92,pow((c+0.055)/1.055,vec3(2.4)),step(vec3(0.04045),c));}
vec2 envUV(vec3 d){return vec2(atan(d.z,d.x)/(2.0*PI),acos(clamp(d.y,-1.0,1.0))/PI);}
#ifdef JUDAS_ROOM_PROBE
// RGB is premultiplied radiance, alpha is coverage inside the nearest face.
vec4 sampleRoom(sampler2D panorama,vec4 centre,vec4 halfSize,float levels,vec3 ray,float rough){
    if(levels<=0.0) return vec4(0.0);
    vec3 p=vWorldPos-centre.xyz;
    vec3 margin=halfSize.xyz-abs(p);
    float edge=min(margin.x,min(margin.y,margin.z));
    if(edge<=0.0) return vec4(0.0);
    vec3 face=mix(-halfSize.xyz,halfSize.xyz,greaterThanEqual(ray,vec3(0.0)));
    vec3 t=abs(face-p)/max(abs(ray),vec3(1e-8));
    vec3 hit=p+ray*min(t.x,min(t.y,t.z));
    float weight=centre.w>0.0?smoothstep(0.0,centre.w,edge):1.0;
    vec3 localSpec=textureLod(panorama,envUV(normalize(hit)),rough*(levels-1.0)).rgb;
    return vec4(localSpec*halfSize.w*weight,weight);
}
#endif
vec3 BRDF(vec3 base,float metal,float rough,vec3 n,vec3 v,vec3 l){
 float nl=max(dot(n,l),0.0),nv=max(dot(n,v),0.0001);if(nl<=0.0)return vec3(0.0);
 // Nearly coincident directions can round above one. Keep the Fresnel
 // pow base nonnegative and the GGX half-angle cosine in range.
 vec3 h=normalize(v+l);float nh=clamp(dot(n,h),0.0,1.0),vh=clamp(dot(v,h),0.0,1.0);
 float a=max(rough*rough,0.0025),a2=a*a,den=nh*nh*(a2-1.0)+1.0;
 float D=a2/(PI*den*den);
 float visibility=0.5/max(nl*sqrt(nv*nv*(1.0-a2)+a2)+nv*sqrt(nl*nl*(1.0-a2)+a2),0.000001);
 vec3 f0=mix(vec3(0.04),base,metal),f=f0+(vec3(1.0)-f0)*pow(1.0-vh,5.0);
 return ((vec3(1.0)-f)*(1.0-metal)*base/PI+D*visibility*f)*nl;
}
// Tangent lobe for the procedural fibres. Lighting, shadow visibility and
// ambient/environment contributions stay owned by the shared material pass.
vec3 SurfaceReflectance(vec3 base,float metal,float rough,vec3 n,vec3 v,vec3 l){
    if(!uHairShading)return BRDF(base,metal,rough,n,v,l);
    vec3 tangent=normalize(vWorldTangent.xyz);
    float normalLight=max(dot(n,l),0.0);
    float tf=dot(tangent,l);
    float aniso=dot(tangent,normalize(v+l));
    float broad=pow(max(0.0,1.0-aniso*aniso),mix(50.0,7.0,rough));
    return base*(.23+.27*sqrt(max(0.0,1.0-tf*tf)))*normalLight+vec3(.10*broad*normalLight);
}
// Integral of projected area / squared distance over a cell, evaluated
// at a corner relative to the receiver projected onto the emitter plane.
float rectCorner(vec2 p,float h){
    return atan(p.x*p.y,h*sqrt(dot(p,p)+h*h));
}

vec3 rectDirect(vec3 base,float metal,float rough,vec3 n,vec3 v){
    vec3 centre=uRectCentre-vWorldPos;
    vec3 facing=uRectNormalHeight.xyz;
    float h=-dot(centre,facing);
    if(h<=0.00001)return vec3(0.0);
    vec3 right=uRectRightWidth.xyz,up=cross(facing,right);
    vec2 origin=vec2(dot(centre,right),dot(centre,up));
    const int steps=5;
    vec2 cell=vec2(uRectRightWidth.w,uRectNormalHeight.w)/float(steps);
    vec3 sum=vec3(0.0);
    for(int y=0;y<steps;++y)for(int x=0;x<steps;++x){
        vec2 offset=(vec2(x,y)+0.5-0.5*float(steps))*cell;
        vec3 to=centre+right*offset.x+up*offset.y;
        if(dot(n,to)<=0.0)continue;
        float d2=dot(to,to);
        if(d2<=1.e-12)continue;
        float invD=inversesqrt(d2);
        // Midpoint solid angle in the far field avoids cancellation.
        // Close cells use their actual solid angle to bound grazing/contact
        // response. The BRDF (including N.L) is sampled once per cell.
        float omega=cell.x*cell.y*h*invD/d2;
        if(d2<16.0*dot(cell,cell)){
            vec2 lo=origin+offset-0.5*cell,hi=lo+cell;
            omega=max(0.0,rectCorner(hi,h)+rectCorner(lo,h)
                          -rectCorner(vec2(lo.x,hi.y),h)-rectCorner(vec2(hi.x,lo.y),h));
        }
        sum+=omega*SurfaceReflectance(base,metal,rough,n,v,to*invD);
    }
    return sum*uRectRadiance;
}
vec3 pbrLight(vec3 base,float metal,float rough,vec3 n,vec3 v,float sunDiffuse,float dirShadow){
 // BRDF returns zero here. Avoid projecting and filtering the shadow when
 // sunlight cannot contribute. The receiver derivatives are captured in main.
 vec3 result=sunDiffuse==0.0?vec3(0.0):
     SurfaceReflectance(base,metal,rough,n,v,uLightDirection)*uLightColor*dirShadow;
 if(uRectRightWidth.w>0.0)result+=rectDirect(base,metal,rough,n,v);
 ivec2 tileInfo=uHasDynamicLights?lightTile():ivec2(0);vec4 tileHeader=uHasDynamicLights?lightTexel(1+tileInfo.x):vec4(0);
 for(int item=0;item<int(tileHeader.y);++item){int record=tileInfo.y+int(lightTexel(int(tileHeader.x)+item).x)*4;
 vec4 lp=lightTexel(record),lc=lightTexel(record+1),ld=lightTexel(record+2),ls=lightTexel(record+3);
 vec3 lightPosition=lp.xyz,lightColor=lc.xyz,lightDirection=ld.xyz;
 float lightRange=lp.w,innerCos=ld.w,outerCos=ls.x;int isSpot=int(lc.w),shadowSlot=int(ls.y);vec3 to=lightPosition-vWorldPos;float distance=length(to);vec3 l=distance>0.00001?to/distance:n;float f=clamp(distance/max(lightRange,0.0001),0.0,1.0),w=clamp(1.0-f*f*f*f,0.0,1.0);float attenuation=w*w/(distance*distance+1.0);float spot=isSpot!=0?spotWeight(outerCos,innerCos,dot(-l,lightDirection)):1.0;if(attenuation<=0.0||spot<=0.0||dot(n,l)<=0.0)continue;float shadow=1.0;shadow=LocalShadow(shadowSlot,isSpot,lightPosition,vWorldPos,max(dot(n,l),0.0));result+=SurfaceReflectance(base,metal,rough,n,v,l)*lightColor*attenuation*spot*shadow;}
 float ao=(uHasOcclusion&&!uTerrain)?mix(1.0,texture(uOcclusion,mapUV(3)).r,uOcclusionStrength):1.0;
 ao*=reliefAmbient;
 vec3 f0=mix(vec3(0.04),base,metal);
 vec3 ambient=uAmbientColor*base*(1.0-metal);
 vec3 spec=vec3(0.0);
 float nv=max(dot(n,v),0.0);
 vec3 reflection=reflect(-v,n);
 bool useSpec=uEnvironmentEnabled;
 if(uEnvironmentEnabled){
    vec3 f=f0+(max(vec3(1.0-rough),f0)-f0)*pow(1.0-nv,5.0);
    ambient=texture(uEnvDiffuse,envUV(uEnvironmentInverse*n)).rgb*base*(vec3(1.0)-f)*(1.0-metal)*uEnvironmentIntensity;
    spec=textureLod(uEnvSpecular,envUV(uEnvironmentInverse*reflection),rough*(uEnvLevels-1.0)).rgb*uEnvironmentIntensity;
 }
#ifdef JUDAS_ROOM_PROBE
 if(!uTerrain){
    vec4 rooms=sampleRoom(uRoomMap,uRoomCentre,uRoomHalfSize,uRoomLevels,reflection,rough);
#if JUDAS_ROOM_PROBE >= 2
    rooms+=sampleRoom(uRoomMapB,uRoomCentreB,uRoomHalfSizeB,uRoomLevelsB,reflection,rough);
#endif
    // Preserve global light in uncovered regions. Normalize overlapping interiors.
    if(rooms.a>0.0){
       spec=spec*max(0.0,1.0-rooms.a)+rooms.rgb/max(1.0,rooms.a);
       useSpec=true;
    }
 }
#endif
 if(useSpec){
    vec2 brdf=textureLod(uBRDF,vec2(nv,rough),0.0).rg;
    ambient+=spec*(f0*brdf.x+brdf.y);
 }
 result+=ambient*ao;
 return result;
}

#if __VERSION__ >= 400 && !defined(GL_ES)
uniform bool uOpaqueDepthOnly;
#endif
void main() {
    vec4 baseFactor=uBaseFactor;
    float metallicFactor=uMetallic,roughnessFactor=uRoughness;
#ifdef JUDAS_INSTANCE_FACTORS
    if(uInstanceFactors){
        baseFactor=vBaseFactor;
        metallicFactor=vSurface.x;
        roughnessFactor=vSurface.y;
    }
#endif
#if __VERSION__ >= 400 && !defined(GL_ES)
    if(uOpaqueDepthOnly){FragColor=vec4(0);return;}
#endif
    shadowWorldDx=dFdx(vWorldPos);
    shadowWorldDy=dFdy(vWorldPos);

    vec3 normal = normalize(vWorldNormal);if(uMaterialModel!=0&&!gl_FrontFacing)normal=-normal;
#if __VERSION__ >= 450 && !defined(GL_ES)
    if(uParallax>0.0 && !uTerrain && uMaterialModel==1 && uAlphaMode==0)
        reliefOffset=reliefRay(normal);
    else if(uPatchHeight>0.0 && !(uHasOcclusion && uOcclusionStrength>=1.0))
        reliefAmbient=patchVisibility();
#endif
    vec2 materialUV=mapUV(0);
    if(uMaterialModel!=0&&uHasNormal&&!uTerrain){vec3 t=vWorldTangent.xyz-normal*dot(normal,vWorldTangent.xyz);if(dot(t,t)>0.000001){t=normalize(t);vec3 b=cross(normal,t)*vWorldTangent.w;t*=uUVTransform.x<0.0?-1.0:1.0;b*=uUVTransform.y<0.0?-1.0:1.0;vec3 map=texture(uNormal,mapUV(2)).xyz*2.0-1.0;map.xy*=uNormalStrength;normal=normalize(mat3(t,b,normal)*map);}}


#if __VERSION__ >= 450 && !defined(GL_ES)
    // Without an irradiance map, account for the sky-facing fraction of a
    // relief facet relative to the undetailed surface. Preserve flat faces.
    if(!uEnvironmentEnabled && !uTerrain && (uParallax>0.0 || uPatchHeight>0.0)){
        vec3 reference=normalize(vWorldNormal);
        if(!gl_FrontFacing)reference=-reference;
        reliefAmbient*=clamp((1.0+0.8*normal.y)/(1.0+0.8*reference.y),0.35,1.85);
    }
#endif
    // Share the PBR call site. Inlining a second copy of the tiled light
    // and shadow loops here makes desktop drivers compile both copies.
    vec3 terrainGeometricNormal=normal;
    vec4 terrainLayerWeights=vec4(1.0,0.0,0.0,0.0);
    if(uTerrain){
        terrainLayerWeights=terrainWeights(normalize(mat3(uTerrainFromWorld)*normal));
        normal=terrainNormal(normal);
    }
    float diffuseFactor = max(dot(normal, uLightDirection), 0.0);
    vec3 lighting = vec3(0.0);
    // Material model is uniform for the draw. PBR evaluates its own BRDF/light
    // loop below; Unlit needs neither light loop. Geometric derivatives above
    // remain outside all branches, and weather still uses diffuseFactor.
    float dirShadow = (uMaterialModel == 2 || diffuseFactor == 0.0)
        ? 1.0 : SunShadow(vWorldPos, diffuseFactor);
    if (uMaterialModel == 0) {
    lighting = uAmbientColor + uLightColor * diffuseFactor * dirShadow;

    ivec2 tileInfo=uHasDynamicLights?lightTile():ivec2(0);vec4 tileHeader=uHasDynamicLights?lightTexel(1+tileInfo.x):vec4(0);
 for(int item=0;item<int(tileHeader.y);++item){int record=tileInfo.y+int(lightTexel(int(tileHeader.x)+item).x)*4;
 vec4 lp=lightTexel(record),lc=lightTexel(record+1),ld=lightTexel(record+2),ls=lightTexel(record+3);
 vec3 lightPosition=lp.xyz,lightColor=lc.xyz,lightDirection=ld.xyz;
 float lightRange=lp.w,innerCos=ld.w,outerCos=ls.x;int isSpot=int(lc.w),shadowSlot=int(ls.y);
        vec3 toLight = lightPosition - vWorldPos;
        float distance = length(toLight);
        vec3 lightDir = distance > 1.0e-5 ? toLight / distance : vec3(0.0, 1.0, 0.0);

        // Smooth-windowed inverse-square attenuation (see Renderer.cpp,
        // SetDynamicLights, for the full derivation/citation) — genuinely
        // inverse-square close to the light, smoothly reaches exactly zero
        // at lightRange instead of a hard cliff or a never-zero
        // tail, and the "+1.0" keeps it finite as distance approaches 0.
        float rangeFraction = clamp(distance / max(lightRange, 1.0e-4), 0.0, 1.0);
        float windowed = 1.0 - rangeFraction * rangeFraction * rangeFraction * rangeFraction;
        windowed = clamp(windowed, 0.0, 1.0);
        float attenuation = (windowed * windowed) / (distance * distance + 1.0);

        float spotFactor = 1.0;
        if (isSpot != 0) {
            float cosAngle = dot(-lightDir, lightDirection);
            spotFactor = spotWeight(outerCos, innerCos, cosAngle);
        }

        float lightDiffuse = max(dot(normal, lightDir), 0.0);

        if(attenuation<=0.0||spotFactor<=0.0||lightDiffuse<=0.0)continue;
        float shadow = 1.0;
        int shadowIndex = shadowSlot;
        shadow=LocalShadow(shadowIndex,isSpot,lightPosition,vWorldPos,lightDiffuse);

        lighting += lightColor * lightDiffuse * attenuation * spotFactor * shadow;
    }
    }

    vec4 texColor = uTerrain ? vec4(1.0) : texture(uTexture,materialUV);
    vec4 base=vec4((uMaterialModel==0||uBaseLinear)?texColor.rgb:decodeSRGB(texColor.rgb),texColor.a)*baseFactor*vTint;
#ifndef JUDAS_SOLID_MESH
    if(uAlphaMode==1&&base.a<uAlphaCutoff)discard;
#endif
    if(uTerrain)base.rgb*=terrainBase(terrainGeometricNormal,terrainLayerWeights);
    if(uHairShading&&vUV1.x<-.5){
        // Undercoat fibres are too fine for additional geometry at distance.
        // Fade their comb-aligned variation as the projected width shrinks.
        float u=vUV.x+.005*sin(vUV.y*19.0+vUV.x*25.132741)+.0025*sin(vUV.y*37.0-vUV.x*62.831853);
        float across=u*233.0;
        float visible=1.0-smoothstep(.17,.72,fwidth(across));
        float grain=.56*cos(across*6.2831853+sin(vUV.y*45.0+u*75.398224))
                   +.44*cos(u*1935.2211+sin(vUV.y*52.0)*.6);
        float tufts=sin(u*144.513262+sin(vUV.y*21.0))*sin(vUV.y*34.0+u*81.681409);
        // Angular grain converges at the tip of the dome; fade it there.
        base.rgb*=1.0+smoothstep(0.0,.19,vUV.y)*(grain*.24*visible+tufts*.095);
    }
    if(uMaterialModel==0){FragColor=vec4(lighting*base.rgb,base.a);if(uModern)FragColor.rgb=decodeSRGB(FragColor.rgb);}
    else {vec3 emission=uEmission*(uHasEmissive?(uEmissiveLinear?texture(uEmissive,mapUV(4)).rgb:decodeSRGB(texture(uEmissive,mapUV(4)).rgb)):vec3(1.0))*uEmissionIntensity;float metal=metallicFactor,rough=roughnessFactor;if(uTerrain)rough*=dot(terrainLayerWeights,uTerrainRoughness);if(uHasMR&&!uTerrain){vec4 mr=texture(uMR,mapUV(1));rough*=mr.g;metal*=mr.b;}vec3 v=normalize(uCameraPosition-vWorldPos);FragColor=vec4((uMaterialModel==2?base.rgb:pbrLight(base.rgb,metal,clamp(rough,0.05,1.0),normal,v,diffuseFactor,dirShadow))+emission,uAlphaMode==0?1.0:base.a);}

    if(uBasicWater){
        vec3 n=normalize(gl_FrontFacing?normal:-normal);
        vec3 eye=normalize(uCameraPosition-vWorldPos);
        float fresnel=.035+.965*pow(1.0-clamp(abs(dot(n,eye)),0.0,1.0),5.0);
        vec3 sky=mix(vec3(.17,.34,.43),vec3(.57,.74,.83),clamp(dot(n,uBasicWaterUp)*.5+.5,0.0,1.0));
        float glint=pow(max(0.0,dot(reflect(-uLightDirection,n),eye)),160.0);
        vec3 water=base.rgb*(.35+uAmbientColor+.32*uLightColor*max(0.0,dot(n,uLightDirection)));
        FragColor=vec4(mix(water,sky,fresnel*.8)+uLightColor*glint*.85,
                       mix(base.a,1.0,fresnel*.65));
    }
    if(uWaterVolumeCount>0){
        vec4 clip=uWaterViewProjection*vec4(vWorldPos,1.0);
        vec4 nearPoint=uWaterInverseViewProjection*vec4(clip.xy/clip.w,-1.0,1.0);
        vec3 origin=nearPoint.xyz/nearPoint.w;
        vec3 segment=vWorldPos-origin;
        float first=1.0,last=0.0;
        bool polygon=false;
        for(int i=0;i<uWaterVolumeCount;++i){
            ivec2 texel=ivec2(4*(i%64),i/64);
            vec4 x=texelFetch(uWaterVolumes,texel,0);
            vec4 y=texelFetch(uWaterVolumes,texel+ivec2(1,0),0);
            vec4 z=texelFetch(uWaterVolumes,texel+ivec2(2,0),0);
            vec4 info=texelFetch(uWaterVolumes,texel+ivec2(3,0),0);
            vec3 extent=info.xyz;
            vec4 start=vec4(origin,1.0);
            vec3 p=vec3(dot(x,start),dot(y,start),dot(z,start));
            vec3 d=vec3(dot(x.xyz,segment),dot(y.xyz,segment),dot(z.xyz,segment));
            if(info.w<0.0){
                // Tangent coordinates at the nearest point. Avoid subtracting
                // planet-sized squared radii to measure centimetres of water.
                float r=-info.w;
                float a=dot(d,d), b=dot(p,d)+r*d.y, c=dot(p,p)+2.0*r*p.y;
                float disc=b*b-a*c;
                if(a<1e-14 || disc<=0.0)continue;
                float q=-b-(b>=0.0?1.0:-1.0)*sqrt(disc);
                vec2 roots=vec2(q/a,c/q);
                float lo=max(0.0,min(roots.x,roots.y));
                float hi=min(1.0,max(roots.x,roots.y));
                c+=(2.0*r-extent.y)*extent.y;
                disc=b*b-a*c;
                if(disc>0.0){
                    q=-b-(b>=0.0?1.0:-1.0)*sqrt(disc);
                    roots=vec2(q/a,c/q);
                    float nearBed=min(roots.x,roots.y);
                    if(nearBed>lo)hi=min(hi,nearBed);
                    else lo=max(lo,max(roots.x,roots.y));
                }
                if(hi>lo && lo<first){first=lo;last=hi;polygon=false;}
                continue;
            }
            vec3 upper=vec3(extent.x,0.0,extent.z);
            float enter=0.0,leave=1.0;
            for(int axis=0;axis<3;++axis){
                if(abs(d[axis])<1e-7){
                    if(p[axis]<-extent[axis]||p[axis]>upper[axis])leave=-1.0;
                }else{
                    float a=(-extent[axis]-p[axis])/d[axis];
                    float b=(upper[axis]-p[axis])/d[axis];
                    enter=max(enter,min(a,b));
                    leave=min(leave,max(a,b));
                }
            }
            if(info.w>0.0 && leave>enter){
                int baseIndex=4*uWaterVolumeCount+int(info.w)-1;
                for(int k=0;k<16;++k){
                    int index=baseIndex+k;
                    vec4 plane=texelFetch(uWaterVolumes,ivec2(index%256,index/256),0);
                    float side=dot(plane.xyz,vec3(p.xz,1.0)),slope=dot(plane.xy,d.xz);
                    if(abs(slope)<1e-7){if(side<0.0)leave=-1.0;}
                    else if(slope>0.0)enter=max(enter,-side/slope);
                    else leave=min(leave,-side/slope);
                    if(k+1>=int(plane.w) || leave<=enter)break;
                }
            }
            // Adjacent brush strips share a submerged boundary. Integrate
            // across it from either viewing direction, retaining the nearest
            // interval for separate volumes and overlapping legacy boxes.
            if(leave>enter){
                if(polygon && info.w>0.0 &&
                   (abs(enter-last)<1e-5 || abs(leave-first)<1e-5)){
                    first=min(enter,first);
                    last=max(leave,last);
                }else if(enter<first){
                    first=enter;
                    last=leave;
                    polygon=info.w>0.0;
                }
            }
        }
        if(last>first){
            float waterLength=(last-first)*length(segment);
            vec3 transmission=exp(-vec3(.32,.12,.075)*waterLength);
            FragColor.rgb=FragColor.rgb*transmission+vec3(.025,.18,.24)*(vec3(1.0)-transmission);
        }
    }
    if(uWeatherEnabled){
        vec3 relative=vWorldPos-uWeatherEye;
        float altitude=uWeatherLayer.z+dot(relative,uWeatherUp);
        float sunUp=dot(uLightDirection,uWeatherUp);
        float travel=max(0.0,uWeatherLayer.x-altitude)/max(sunUp,.12);
        float map=weatherCloud(uWeatherPhase+relative+uLightDirection*min(travel,30000.0));
        float shadow=smoothstep(1.0-uWeatherAmounts.x*.82,1.0,map)*min(.72,uWeatherAmounts.y*.65);
        FragColor.rgb*=1.0-shadow;
        float facing=max(0.0,dot(normal,uWeatherUp));
        float wet=uWeatherAmounts.z*(.2+.8*facing);
        FragColor.rgb*=1.0-wet*.28;
        vec3 eyeDirection=normalize(uWeatherEye-vWorldPos);
        FragColor.rgb+=vec3(.08,.1,.12)*wet*pow(max(0.0,dot(reflect(-uLightDirection,normal),eyeDirection)),48.0);
        float snow=uWeatherAmounts.w*smoothstep(.3,.8,facing);
        FragColor.rgb=mix(FragColor.rgb,vec3(.78,.84,.9)*(.4+.6*diffuseFactor),snow*.88);
        FragColor.rgb+=vec3(.38,.43,.52)*uWeatherFlash*(.2+.8*facing);
    }
    // All implicit texture derivatives are evaluated before nonuniform coverage.
    terrainCoverage();
    if(uModern||uMaterialModel!=0)FragColor.rgb=clamp(FragColor.rgb,vec3(0.0),vec3(60000.0));
    if(!uModern&&uMaterialModel!=0){vec3 c=max(FragColor.rgb,vec3(0.0));if(uMaterialModel==1)c/=1.0+dot(c,vec3(.2126,.7152,.0722));FragColor.rgb=mix(c*12.92,1.055*pow(c,vec3(1.0/2.4))-0.055,step(vec3(.0031308),c));}
}
)";

// Keep the public portable source byte-identical across profiles. A desktop
// renderer explicitly requests the probe-capable source before UBO rewriting.
const char *MeshFragmentSource(bool diffuse) {
#if !defined(__ANDROID__) && !defined(__EMSCRIPTEN__)
    if (diffuse) {
        static const std::string variant = [] {
            std::string text(kFragmentShaderSource);
            const auto declarations = text.find("#ifdef JUDAS_ROOM_PROBE\nuniform sampler2D uRoomMap;");
            const auto lighting = text.find("#ifdef JUDAS_ROOM_PROBE\n if(!uTerrain){");
            if (declarations == std::string::npos || lighting == std::string::npos || declarations >= lighting)
                return std::string{};
            // Insert backwards so both positions refer to the canonical bytes.
            text.insert(lighting, R"glsl(#ifdef JUDAS_DIFFUSE_PROBE
 if(uBounceEnabled && !uTerrain && !uHairShading){
    vec3 margin=uBounceHalfSize-abs(vWorldPos-uBounceCentre.xyz);
    float edge=min(margin.x,min(margin.y,margin.z));
    if(edge>0.0){
       float weight=uBounceCentre.w>0.0?smoothstep(0.0,uBounceCentre.w,edge):1.0;
       vec3 pos=max(n,vec3(0.0)),neg=min(n,vec3(0.0));
       vec3 bounce=uBouncePositive*(pos*pos)+uBounceNegative*(neg*neg);
       ambient+=weight*bounce*base*(1.0-metal)*(vec3(1.0)-f0);
    }
 }
#endif
)glsl");
            text.insert(declarations, R"glsl(#ifdef JUDAS_DIFFUSE_PROBE
uniform bool uBounceEnabled;
uniform vec4 uBounceCentre;
uniform vec3 uBounceHalfSize;
uniform mat3 uBouncePositive,uBounceNegative;
#endif
)glsl");
            return text;
        }();
        return variant.c_str();
    }
#else
    (void)diffuse;
#endif
    return kFragmentShaderSource;
}

const char *const kShadowVertexShaderSource = R"(#version 330 core
layout(location = 0) in vec3 aLocalPos;
layout(location = 2) in vec2 aUV;
layout(location = 8) in vec2 aUV1;
out vec2 shadowUV;out vec2 shadowUV1;

layout(location = 3) in uvec4 aJoints;
layout(location = 4) in vec4 aWeights;
uniform bool uSkinned;
layout(location = 6) in uvec4 aJoints1;
layout(location = 7) in vec4 aWeights1;
uniform samplerBuffer uBones;
mat4 bone(uint joint) { int b=int(joint)*4;return mat4(texelFetch(uBones,b),texelFetch(uBones,b+1),texelFetch(uBones,b+2),texelFetch(uBones,b+3)); }
)" JUDAS_STRUCTURAL_SKIN_GLSL R"(
uniform mat4 uModel;
uniform bool uInstanced;
layout(location=9) in mat4 aInstanceModel;
layout(location=13) in vec4 aInstanceTint;
uniform mat4 uLightViewProj;
)" JUDAS_TERRAIN_VERTEX_GLSL R"(

void main() {
    mat4 model=uInstanced?aInstanceModel:uModel;
    shadowUV=aUV;
    shadowUV1=aUV1;
    vec4 local=vec4(aLocalPos,1.0);
    if(uSkinned)local=vertexSkin()*local;
    if(uTerrainGrid)local.y=terrainGridHeight(aUV);
    gl_Position = uLightViewProj * model * local;
    if(uStructuralSkin&&sectionState(aJoints1.x)<0)gl_Position=vec4(2.0,2.0,2.0,1.0);
}
)";

const char *const kShadowFragmentShaderSource = R"(#version 330 core
)" JUDAS_TERRAIN_FRAGMENT_GLSL R"(
in vec2 shadowUV;in vec2 shadowUV1;uniform sampler2D uTexture;uniform int uAlphaMode;uniform float uAlphaCutoff,uAlphaFactor;uniform bool uFlipV;uniform vec4 uUVTransform;uniform int uMapUVSet[5];uniform vec4 uMapUVTransform[5];uniform float uMapUVRotation[5];
void main() {
    if(uAlphaMode!=1&&!uTerrainGrid)return;
    vec2 uv=(uMapUVSet[0]==1?shadowUV1:shadowUV)*uMapUVTransform[0].xy;float c=cos(uMapUVRotation[0]),s=sin(uMapUVRotation[0]);uv=mat2(c,s,-s,c)*uv+uMapUVTransform[0].zw;uv=uv*uUVTransform.xy+uUVTransform.zw;if(uFlipV)uv.y=1.0-uv.y;
    if(uAlphaMode==1&&texture(uTexture,uv).a*uAlphaFactor<uAlphaCutoff)discard;
    terrainCoverage();
    // This FBO has no color attachment (see
    // Renderer::Init's glDrawBuffer(GL_NONE)) — only gl_FragDepth's
    // implicit default (gl_FragCoord.z) is ever written, by the ordinary
    // depth test every draw call already performs.
}
)";

const char *const kUIVertexShaderSource = R"(#version 330 core
layout(location = 0) in vec2 aUnit;  // unit quad, or streamed pixel position
layout(location = 1) in vec2 aUV;
uniform int uTextVertices;

uniform vec2 uScreenSize;
uniform vec2 uPosition;  // pixels, top-left of this rect
uniform vec2 uSize;      // pixels

out vec2 vUnit;

void main() {
    vUnit = uTextVertices != 0 ? aUV : aUnit;
    vec2 pixelPos = uTextVertices != 0 ? aUnit : uPosition + aUnit * uSize;
    // Pixel space is top-down (y grows downward, matching uPosition's own
    // "top-left corner" convention); NDC y grows upward, so it's flipped
    // here rather than by pre-flipping any texture data — see
    // the runtime text shader contract for why the glyph atlas needs
    // no separate flip convention as a result.
    vec2 ndc = vec2(pixelPos.x / uScreenSize.x * 2.0 - 1.0,
                     1.0 - pixelPos.y / uScreenSize.y * 2.0);
    gl_Position = vec4(ndc, 0.0, 1.0);
}
)";

const char *DisplayTransformSource() {
    return R"(
vec3 JudasDisplayColour(vec3 colour, float exposure) {
    colour = max(colour, vec3(0.0)) * exposure;
    float luminance = dot(colour, vec3(.2126, .7152, .0722));
    colour = clamp(colour / (1.0 + luminance), 0.0, 1.0);
    return mix(colour * 12.92,
               1.055 * pow(colour, vec3(1.0 / 2.4)) - 0.055,
               step(vec3(0.0031308), colour));
}
)";
}
namespace {
const std::string kUIFragmentShaderText = std::string(R"(#version 330 core
in vec2 vUnit;
out vec4 FragColor;

uniform sampler2D uTexture;
uniform vec4 uColor;
uniform vec2 uUVOffset;
uniform vec2 uUVScale;
uniform int uMapMode;
uniform vec2 uMapCross;
uniform bool uSceneLinear;
uniform float uExposure;
)" ) + DisplayTransformSource() + R"(

void main() {
    vec2 uv = uUVOffset + vUnit * uUVScale;
    float coverage = 1.0;
    if (uMapMode != 0) {
        uv += vUnit.yx * uMapCross;
        if (any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0)))) coverage = 0.0;
        if (uMapMode == 2) {
            float radius = length(vUnit - 0.5);
            float edge = max(fwidth(radius), 0.00001);
            coverage *= 1.0 - smoothstep(0.5 - edge, 0.5, radius);
        }
    }
    vec4 sampled = texture(uTexture, uv);
    sampled.a *= coverage;
    if (uSceneLinear) sampled.rgb = JudasDisplayColour(sampled.rgb, uExposure);
    FragColor = sampled * uColor;
}
)";
} // namespace
const char *const kUIFragmentShaderSource = kUIFragmentShaderText.c_str();

const char *const kDebugVertexShaderSource = R"(#version 330 core
layout(location = 0) in vec3 aPosition;
layout(location = 1) in vec3 aColor;
uniform mat4 uViewProjection;
out vec3 vColor;
void main() {
    vColor = aColor;
    gl_Position = uViewProjection * vec4(aPosition, 1.0);
}
)";

const char *const kDebugFragmentShaderSource = R"(#version 330 core
in vec3 vColor;
out vec4 FragColor;
void main() {
    FragColor = vec4(vColor, 1.0);
}
)";

namespace {
constexpr Builtin builtins[] = {Builtin::MeshVertex,     Builtin::MeshFragment, Builtin::ShadowVertex,
                                Builtin::ShadowFragment, Builtin::UIVertex,     Builtin::UIFragment,
                                Builtin::DebugVertex,    Builtin::DebugFragment};
constexpr std::string_view desktop330 = "#version 330 core";
constexpr std::string_view desktop450 = "#version 450 core";
constexpr std::string_view es300 = "#version 300 es";
constexpr const char *esPrelude = "#version 300 es\nprecision highp float;\nprecision highp int;\n"
                                  "precision highp sampler2D;\nprecision highp sampler3D;\n"
                                  "precision highp sampler2DShadow;\nprecision highp sampler2DArray;";

void ReplaceAll(std::string &text, const std::string &from, const std::string &to) {
    std::size_t at = 0;
    while ((at = text.find(from, at)) != std::string::npos) {
        text.replace(at, from.size(), to);
        at += to.size();
    }
}

const char *SourceIdentity(const char *source, const char *explicitIdentity) {
    if (explicitIdentity && *explicitIdentity)
        return explicitIdentity;
    for (const auto builtin : builtins)
        if (source == Source(builtin))
            return Identity(builtin);
    return "inline shader";
}

// A stable diagnostic identity, not a security checksum or a shader-cache key.
// It identifies the exact prepared driver input even for inline/lazy passes.
std::string Fingerprint(std::string_view source) {
    std::uint64_t value = 14695981039346656037ull;
    for (const unsigned char byte : source) {
        value ^= byte;
        value *= 1099511628211ull;
    }
    std::ostringstream result;
    result << std::hex << std::setfill('0') << std::setw(16) << value;
    return result.str();
}
} // namespace

const char *ProfileName(Profile profile) {
    switch (profile) {
    case Profile::Desktop330:
        return "desktop GLSL 330";
    case Profile::Desktop450:
        return "desktop GLSL 450";
    case Profile::ES300:
        return "GLSL ES 300";
    }
    return "unknown profile";
}

const char *Source(Builtin shader) {
    switch (shader) {
    case Builtin::MeshVertex:
        return kVertexShaderSource;
    case Builtin::MeshFragment:
        return kFragmentShaderSource;
    case Builtin::ShadowVertex:
        return kShadowVertexShaderSource;
    case Builtin::ShadowFragment:
        return kShadowFragmentShaderSource;
    case Builtin::UIVertex:
        return kUIVertexShaderSource;
    case Builtin::UIFragment:
        return kUIFragmentShaderSource;
    case Builtin::DebugVertex:
        return kDebugVertexShaderSource;
    case Builtin::DebugFragment:
        return kDebugFragmentShaderSource;
    }
    return nullptr;
}

const char *Identity(Builtin shader) {
    switch (shader) {
    case Builtin::MeshVertex:
        return "judas/mesh.vert";
    case Builtin::MeshFragment:
        return "judas/mesh.frag";
    case Builtin::ShadowVertex:
        return "judas/shadow.vert";
    case Builtin::ShadowFragment:
        return "judas/shadow.frag";
    case Builtin::UIVertex:
        return "judas/ui.vert";
    case Builtin::UIFragment:
        return "judas/ui.frag";
    case Builtin::DebugVertex:
        return "judas/debug.vert";
    case Builtin::DebugFragment:
        return "judas/debug.frag";
    }
    return "unknown built-in shader";
}

bool PrepareSource(std::string_view canonical, Profile profile, std::string &prepared,
                   std::string &error) {
    error.clear();
    if (canonical.empty() || canonical.find('\0') != std::string_view::npos) {
        error = "shader source is empty or contains an embedded NUL";
        return false;
    }
    if (profile != Profile::Desktop330 && profile != Profile::Desktop450 && profile != Profile::ES300) {
        error = "unknown shader profile";
        return false;
    }
    const auto lineEnd = canonical.find('\n');
    const auto version = canonical.substr(0, lineEnd);
    const bool portable = version == desktop330;
    const bool nativeModern = version == desktop450 && profile == Profile::Desktop450;
    const bool nativeES = version == es300 && profile == Profile::ES300;
    if (!portable && !nativeModern && !nativeES) {
        error = "shader must declare portable #version 330 core or the selected native profile; "
                "newer/native sources cannot be silently downgraded";
        return false;
    }
    // Use a private candidate so validation never changes published source.
    std::string candidate(canonical);
    if (portable && profile == Profile::Desktop450) {
        candidate.replace(0, desktop330.size(), desktop450);
    } else if (portable && profile == Profile::ES300) {
        // These are the existing ES adaptations, centralized without changing
        // their prepared GLSL bytes. No runtime backend may rewrite them again.
        candidate.replace(0, desktop330.size(), esPrelude);
        ReplaceAll(candidate, "samplerBuffer uBones", "sampler2D uBones");
        for (int i = 0; i < 4; ++i) {
            const auto component = i ? "b+" + std::to_string(i) : "b";
            ReplaceAll(candidate, "texelFetch(uBones," + component + ")",
                       "texelFetch(uBones,ivec2(" + std::to_string(i) + ",b/4),0)");
        }
    }
    prepared.swap(candidate);
    return true;
}

bool CompileShader(GLenum type, const char *source, GLuint &outShader, Profile profile,
                   const char *identity) {
    const auto *name = SourceIdentity(source, identity);
    std::string prepared, error;
    if (!source || !PrepareSource(source, profile, prepared, error)) {
        std::fprintf(stderr, "Shader preparation error [%s; %s]: %s\n", name, ProfileName(profile),
                     source ? error.c_str() : "null source");
        return false;
    }
    if (!GraphicsContextCurrent()) {
        std::fprintf(stderr, "Shader compile error [%s; %s]: no owning graphics context\n", name,
                     ProfileName(profile));
        return false;
    }
    const GLuint shader = glCreateShader(type);
    if (!shader) {
        std::fprintf(stderr, "Shader compile error [%s; %s]: shader allocation failed\n", name,
                     ProfileName(profile));
        return false;
    }
    const char *driverSource = prepared.c_str();
    glShaderSource(shader, 1, &driverSource, nullptr);
    glCompileShader(shader);
    GLint success = GL_FALSE;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &success);
    if (!success) {
        GLint length = 0;
        glGetShaderiv(shader, GL_INFO_LOG_LENGTH, &length);
        std::vector<char> log(static_cast<std::size_t>(length > 0 ? length : 1));
        glGetShaderInfoLog(shader, static_cast<GLsizei>(log.size()), nullptr, log.data());
        std::fprintf(stderr, "Shader compile error [%s; %s; source=%s]: %s\n", name,
                     ProfileName(profile), Fingerprint(prepared).c_str(), log.data());
        glDeleteShader(shader);
        return false;
    }
    outShader = shader;
    return true;
}

namespace {
GLuint StartLink(GLuint vertex, GLuint fragment, const char *name) {
    if (!GraphicsContextCurrent() || !vertex || !fragment) {
        std::fprintf(
            stderr, "Program link error [%s]: current context and both shader stages required\n", name);
        return 0;
    }
    const GLuint program = glCreateProgram();
    if (!program) {
        std::fprintf(stderr, "Program link error [%s]: program allocation failed\n", name);
        return 0;
    }
    glAttachShader(program, vertex);
    glAttachShader(program, fragment);
    glLinkProgram(program);
    return program;
}
bool FinishLink(GLuint program, GLuint &outProgram, const char *name) {
    if (!program) return false;
    GLint success = GL_FALSE;
    glGetProgramiv(program, GL_LINK_STATUS, &success);
    if (!success) {
        GLint length = 0;
        glGetProgramiv(program, GL_INFO_LOG_LENGTH, &length);
        std::vector<char> log(static_cast<std::size_t>(length > 0 ? length : 1));
        glGetProgramInfoLog(program, static_cast<GLsizei>(log.size()), nullptr, log.data());
        std::fprintf(stderr, "Program link error [%s]: %s\n", name, log.data());
        glDeleteProgram(program);
        return false;
    }
    outProgram = program;
    return true;
}
} // namespace

bool LinkProgram(GLuint vertex, GLuint fragment, GLuint &outProgram, const char *identity) {
    const auto *name = identity && *identity ? identity : "render program";
    return FinishLink(StartLink(vertex, fragment, name), outProgram, name);
}

bool LinkMeshPrograms(GLuint vertex, GLuint fragment, GLuint solidFragment,
                      GLuint &general, GLuint &solid) {
    if (!solidFragment) return LinkProgram(vertex, fragment, general, "mesh");
#if !defined(__ANDROID__) && !defined(__EMSCRIPTEN__)
    // Some desktop drivers block inside glLinkProgram unless explicitly
    // given a worker count. Limit the hint to this pair of expensive links.
    using SetThreads = void (GLAD_API_PTR *)(GLuint);
    SetThreads setThreads = nullptr;
    GLint64 previous = 0;
    if (!JudasVulkan::Active() && SDL_GL_GetCurrentContext() &&
        SDL_GL_ExtensionSupported("GL_ARB_parallel_shader_compile")) {
        setThreads = reinterpret_cast<SetThreads>(SDL_GL_GetProcAddress("glMaxShaderCompilerThreadsARB"));
        if (setThreads) {
            constexpr GLenum maxShaderCompilerThreadsARB = 0x91B0;
            glGetInteger64v(maxShaderCompilerThreadsARB, &previous);
            setThreads(2);
        }
    }
#endif
    const auto required = StartLink(vertex, fragment, "mesh");
    const auto variant = required ? StartLink(vertex, solidFragment, "mesh-solid") : 0;
    const bool linked = FinishLink(required, general, "mesh");
    if (variant) {
        if (linked) FinishLink(variant, solid, "mesh-solid");
        else glDeleteProgram(variant);
    }
#if !defined(__ANDROID__) && !defined(__EMSCRIPTEN__)
    if (setThreads) setThreads(static_cast<GLuint>(previous));
#endif
    return linked;
}
bool LinkComputeProgram(GLuint compute, GLuint &outProgram, const char *identity) {
    const auto *name = identity && *identity ? identity : "compute program";
#if defined(__ANDROID__) || defined(__EMSCRIPTEN__)
    (void)compute;
    (void)outProgram;
    std::fprintf(stderr, "Program link error [%s]: compute is unavailable on this backend\n", name);
    return false;
#else
    if (!GraphicsContextCurrent() || !compute) {
        std::fprintf(stderr, "Program link error [%s]: current context and compute shader required\n", name);
        return false;
    }
    const GLuint program = glCreateProgram();
    if (!program) {
        std::fprintf(stderr, "Program link error [%s]: program allocation failed\n", name);
        return false;
    }
    glAttachShader(program, compute);
    glLinkProgram(program);
    GLint success = GL_FALSE;
    glGetProgramiv(program, GL_LINK_STATUS, &success);
    if (!success) {
        GLint length = 0;
        glGetProgramiv(program, GL_INFO_LOG_LENGTH, &length);
        std::vector<char> log(static_cast<std::size_t>(length > 0 ? length : 1));
        glGetProgramInfoLog(program, static_cast<GLsizei>(log.size()), nullptr, log.data());
        std::fprintf(stderr, "Program link error [%s]: %s\n", name, log.data());
        glDeleteProgram(program);
        return false;
    }
    outProgram = program;
    return true;
#endif
}
} // namespace JudasRender::Shaders
