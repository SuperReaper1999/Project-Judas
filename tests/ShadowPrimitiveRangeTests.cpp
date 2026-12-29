#include "render/SkinnedShadow.h"
#include "EngineHost.h"
#include "SkeletalAnimation.h"
#include "render/ShadowPrimitiveRange.h"
#include <SDL2/SDL.h>
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <array>
#include <cstdio>
#include <limits>
#include <vector>

namespace {
unsigned failures=0;
void Check(bool ok,const char* label){std::printf("%s %s\n",ok?"PASS":"FAIL",label);failures+=!ok;}
MeshData Mesh(bool indexed,bool skinned);
void SkinShadowContracts(Renderer& r){
 MeshData data;
 constexpr unsigned side=33;
 for(unsigned y=0;y<side;++y)for(unsigned x=0;x<side;++x){
    MeshVertex v;v.position={float(x),float(y),0};data.vertices.push_back(v);
    MeshSkinVertex skin;skin.joints.x=x<16?0:1;data.skinVertices.push_back(skin);
    if(x&&y){
        unsigned i=y*side+x;
        data.indices.insert(data.indices.end(),{i-side-1,i-side,i,i-side-1,i,i-1});
    }
 }
 data.primitives.push_back({0,unsigned(data.indices.size()),2,"coat"});
 data.primitives.push_back({unsigned(data.indices.size()),3,1,"button"});
 data.indices.insert(data.indices.end(),{0,1,side});
 auto indices=data.indices;
 auto shadow=JudasRender::AppendSkinnedLod(data,indices,JudasRender::SkinPass::Shadow);
 Check(shadow.count && shadow.count<data.indices.size()/2,"dense skinned grid reduces");
 Check(std::equal(data.indices.begin(),data.indices.end(),indices.begin()) &&
       *std::max_element(indices.begin(),indices.end())<data.vertices.size(),"original indices and vertex identity preserved");
 Check(shadow.primitives.size()==2 && shadow.primitives[0].part=="coat" &&
       shadow.primitives[0].first==data.indices.size() && shadow.primitives[0].material==2 &&
       shadow.primitives[1].first==data.primitives[1].first,"part metadata and small part retained");
 MeshData split;
 split.primitives=data.primitives;
 for(auto index:data.indices){
    split.indices.push_back(unsigned(split.indices.size()));
    split.vertices.push_back(data.vertices[index]);
    split.skinVertices.push_back(data.skinVertices[index]);
 }
 std::swap(split.primitives[0],split.primitives[1]);
 auto corners=split.indices;
 auto welded=JudasRender::AppendSkinnedLod(split,corners,JudasRender::SkinPass::Shadow);
 Check(welded.count && welded.count<split.indices.size()/2,"split triangle corners share equivalent skin inputs");
 Check(welded.primitives.size()==2 && welded.primitives[0].part=="button" &&
       welded.primitives[1].part=="coat","out-of-order material ranges retain authored slots");
 auto camera=JudasRender::AppendSkinnedLod(split,corners,JudasRender::SkinPass::Camera);
 Check(camera.count && camera.first==welded.first+welded.count && camera.error>0 &&
       camera.primitives[1].first==camera.first,"camera indices follow independent shadow tail");
 for(size_t i=0;i<split.vertices.size();++i)split.vertices[i].uv.x=float(i);
 corners=split.indices;
 Check(!JudasRender::AppendSkinnedLod(split,corners,JudasRender::SkinPass::Camera).count &&
       corners==split.indices,"camera does not weld distinct UV seams");
 indices=data.indices;
 data.primitives[0].count+=3;
 Check(!JudasRender::AppendSkinnedLod(data,indices,JudasRender::SkinPass::Shadow).count && indices==data.indices,"overlapping ranges keep base geometry");
 data.primitives[0].count-=3;
 data.skeletal=Mesh(true,true).skeletal;
 auto handle=r.CreateMesh(data);
 Check(handle.IsValid(),"upload camera LOD fixture");
 r.BeginFrame(128,128);
 r.SetCamera(glm::mat4(1),glm::perspective(glm::radians(60.f),1.f,.1f,500.f));
 auto triangles=[&](float depth,float multiplier,const std::vector<glm::mat4>* pose=nullptr){
    r.SetMeshLodMultiplier(multiplier);
    auto before=r.Stats().triangles;
    r.DrawMesh(handle,{-16,-16,-depth},{1,0,0,0},{1,1,1},{},{1,1,1},1,pose);
    return r.Stats().triangles-before;
 };
 const auto full=data.indices.size()/3;
 Check(triangles(24,1)==full,"near camera retains original skinned triangles");
 auto farCount=triangles(200,1);
 Check(farCount && farCount<full,"distant camera selects reduced skinned triangles");
 Check(triangles(200,0)==full,"zero multiplier forces full geometry");
 // Reuse the palette address as an animation update would. Owner depths
 // of 200 and 24 are on opposite sides of the rest-pose threshold.
 std::vector<glm::mat4> pose(2,glm::mat4(1));
 pose[1][3].z=198;
 Check(triangles(200,1,&pose)==full,"one approaching joint protects nearby detail");
 for(auto& joint:pose)joint[3].z=176;
 Check(triangles(200,1,&pose)==full,"near pose on distant owner retains full geometry");
 for(auto& joint:pose)joint[3].z=-176;
 Check(triangles(24,1,&pose)==farCount,"distant pose on near owner selects reduced geometry");
 Check(triangles(24,0,&pose)==full,"posed geometry respects the full-detail override");
 for(auto& joint:pose)joint[3].x=1000;
 Check(triangles(24,1,&pose)==0,"offscreen pose remains culled");
 pose.resize(1);
 pose[0]=glm::mat4(1);
 Check(triangles(24,1,&pose)==0,"incomplete palette cannot submit geometry");
 r.SetMeshLodMultiplier(1);
 r.EndFrame();
 r.DestroyMesh(handle);
 data.skinVertices.clear();
 Check(!JudasRender::AppendSkinnedLod(data,indices,JudasRender::SkinPass::Shadow).count && indices==data.indices,"rigid mesh unchanged");
}
void RangeContracts(){
 using S=JudasRender::ShadowPrimitiveState;
 std::vector<S> parts{{3,3,true,true,false},{6,6,true,true,false}};
 auto resolve=[&]{return JudasRender::CoalesceOpaqueShadowRange(parts.size(),[&](size_t i){return parts[i];});};
 auto range=resolve();Check(range&&range->first==3&&range->count==9,"contiguous opaque triangles retain exact index coverage");
 parts.push_back({9,3,false,true,false});
 auto prefix=resolve();
 Check(prefix&&prefix->parts==2&&prefix->count==9,"later cutout preserves the preceding opaque run");
 parts.pop_back();
 parts[1].first=9;Check(!resolve(),"gaps are not filled with unintended triangles");parts[1].first=3;Check(!resolve(),"overlapping ranges are not reordered or duplicated");parts[1].first=6;
 parts[1].count=0;Check(!resolve(),"empty ranges retain their original draw semantics");parts[1].count=5;Check(!resolve(),"incomplete triangles cannot join across draw boundaries");parts[1].count=6;
 parts[1].opaque=false;Check(!resolve(),"masked or blended parts retain material-specific draws");parts[1].opaque=true;
 parts[1].cull=false;Check(!resolve(),"different face-culling policies retain separate draws");parts[1].cull=true;
 parts[1].reversed=true;Check(!resolve(),"mirrored joint winding retains separate draws");parts[1].reversed=false;
 parts={{0,1073741823u,true,true,false},{1073741823u,1073741826u,true,true,false}};Check(!resolve(),"merged count cannot exceed signed GL draw limits");
 parts[0].first=std::numeric_limits<unsigned>::max()-2;Check(!resolve(),"index arithmetic cannot wrap");
}
MeshData Mesh(bool indexed,bool skinned){
 MeshData data;data.vertices.resize(6);
 const glm::vec3 positions[]={{-1,-.7f,0},{-.1f,-.7f,0},{-.5f,.7f,0},{.1f,-.7f,0},{1,-.7f,0},{.5f,.7f,0}};
 for(unsigned i=0;i<6;++i){data.vertices[i].position=positions[i];data.vertices[i].normal={0,0,1};}
 if(indexed)data.indices={0,1,2,3,4,5};
 data.primitives={{0,3,0,"left"},{3,3,1,"right"}};
 if(skinned){
  auto asset=std::make_shared<SkeletalAsset>();auto& s=asset->skeleton;s.names={"left","right"};s.parents={-1,-1};s.order={0,1};s.rest.local.resize(2);s.skinNodes={0,1};s.inverseBind={glm::mat4(1),glm::mat4(1)};data.skeletal=asset;data.skinVertices.resize(6);
  for(unsigned i=3;i<6;++i){data.skinVertices[i].joints.x=1;data.skinVertices[i].joints1.x=1;}
 }
 return data;
}
void RenderContract(Renderer& r,bool indexed,bool skinned,int variant){
 std::printf("CASE indexed=%d skinned=%d variant=%d\n",indexed,skinned,variant);
 auto data=Mesh(indexed,skinned);
 if(variant==9){
  data.indices.insert(data.indices.end(),{0,1,2,0,1,2,3,4,5});
  data.primitives.insert(data.primitives.end(),{{6,3,2,"mask"},{9,3,3,"again"},{12,3,4,"last"}});
 }
 auto mesh=r.CreateMesh(data);Check(mesh.IsValid(),"native test mesh uploads");
 if(variant==5||variant==6)Check(r.UpdateMeshStructuralSections(mesh,variant==5?std::vector<int>{0,0}:std::vector<int>{-1,0}),"authored structural sections publish");
 MaterialDefinition definition;definition.model=MaterialModel::Unlit;
 const auto first=r.CreateMaterial(definition);
 if(variant==1||variant==9){definition.alpha=MaterialAlpha::Mask;definition.baseColor.a=.1f;definition.alphaCutoff=.5f;}
 if(variant==2)definition.doubleSided=true;
 if(variant==7)definition.alpha=MaterialAlpha::Blend;
 const auto second=r.CreateMaterial(definition);
 MaterialBinding left;left.handle=first;MaterialBinding right;right.handle=second;
 std::vector<glm::mat4> pose{glm::mat4(1),glm::mat4(1)};
 if(variant==4)pose[1]=glm::scale(glm::mat4(1),{-1,1,1});
 std::vector<std::string> hidden;if(variant==3)hidden={"right"};
 auto capture=[&](bool merge,unsigned& draws,unsigned& triangles){
  SDL_setenv("JUDAS_SHADOW_COALESCE",merge?"1":"0",1);
  r.BeginFrame(128,128);if(variant==9)r.SetMaterialBindings({left,left,right,left,left});else r.SetMaterialBindings({left,right});
  const auto before=r.Stats().drawCalls;const auto beforeTriangles=r.Stats().triangles;
  r.BeginShadowPass(0,glm::ortho(-2.f,2.f,-2.f,2.f,.1f,10.f)*glm::lookAt(glm::vec3(0,0,3),glm::vec3(0),glm::vec3(0,1,0)));
  if(variant==8)r.BeginMeshBatch();
  r.DrawMesh(mesh,{0,0,0},{1,0,0,0},{1,1,1},{},{1,1,1},1,skinned?&pose:nullptr,&hidden);
  if(variant==8){r.DrawMesh(mesh,{.25f,0,0},{1,0,0,0},{1,1,1},{},{1,1,1},1);r.EndMeshBatch();}
  GLint viewport[4];glGetIntegerv(GL_VIEWPORT,viewport);std::vector<float> depth(size_t(viewport[2])*viewport[3]);glReadPixels(0,0,viewport[2],viewport[3],GL_DEPTH_COMPONENT,GL_FLOAT,depth.data());
  r.EndShadowPass();draws=r.Stats().drawCalls-before;triangles=r.Stats().triangles-beforeTriangles;Check(glGetError()==GL_NO_ERROR,"native shadow readback has no GL error");return depth;
 };
 unsigned originalDraws=0,mergedDraws=0,originalTriangles=0,mergedTriangles=0;const auto original=capture(false,originalDraws,originalTriangles);const auto merged=capture(true,mergedDraws,mergedTriangles);
 Check(originalTriangles==mergedTriangles,"actual submitted triangle count is unchanged");
 Check(original==merged,"actual shadow depth is identical to retained per-part submission");
 Check(std::any_of(merged.begin(),merged.end(),[](float value){return value<.99f;}),"comparison contains real rendered occluders");
 if(variant==9)Check(originalDraws==5&&mergedDraws==3,"merge both opaque runs around a cutout");
 else Check((variant==0||variant==8)?(originalDraws>0&&originalDraws==mergedDraws*2):originalDraws==mergedDraws,"only compatible opaque parts reduce draw work");
 r.DestroyMesh(mesh);r.DestroyMaterial(first);r.DestroyMaterial(second);
}
void OpaqueAndMaskedDepth(Renderer& renderer) {
    TextureData image;
    image.width = image.height = 1;
    image.pixels = {255, 255, 255, 0};
    const auto texture = renderer.CreateTexture(image);
    Check(texture.IsValid(), "transparent alpha test texture uploads");
    MaterialDefinition definition;
    definition.model = MaterialModel::Unlit;
    MaterialBinding opaque;
    opaque.handle = renderer.CreateMaterial(definition);
    MaterialBinding mask = opaque;
    mask.overrides.alpha = MaterialAlpha::Mask;
    mask.overrides.alphaCutoff = .5f;

    renderer.BeginFrame(128, 128);
    renderer.BeginShadowPass(0, glm::ortho(-2.f, 2.f, -2.f, 2.f, .1f, 10.f) *
                                    glm::lookAt(glm::vec3(0, 0, 3), glm::vec3(0), glm::vec3(0, 1, 0)));
    for (int x : {-1, 0, 1}) {
        renderer.SetMaterialBindings({x == 0 ? mask : opaque});
        renderer.DrawBox({float(x), 0, 0}, {1, 0, 0, 0}, {.25f, .25f, .1f},
                         {1, 1, 1}, 1, texture);
    }
    GLint viewport[4];
    glGetIntegerv(GL_VIEWPORT, viewport);
    float depths[3]{};
    for (int i = 0; i < 3; ++i)
        glReadPixels(viewport[2] * (i + 1) / 4, viewport[3] / 2, 1, 1,
                     GL_DEPTH_COMPONENT, GL_FLOAT, &depths[i]);
    renderer.EndShadowPass();
    renderer.EndFrame();
    Check(glGetError() == GL_NO_ERROR && depths[0] < .99f && depths[1] == 1.f && depths[2] < .99f,
          "opaque-mask-opaque draws preserve depth and only the mask samples transparent alpha");
    renderer.SetMaterialBindings({});
    renderer.DestroyMaterial(opaque.handle);
    renderer.DestroyTexture(texture);
}

void MaskedInstanceDepth(Renderer& renderer) {
    MaterialDefinition definition;
    definition.model = MaterialModel::Unlit;
    definition.alpha = MaterialAlpha::Mask;
    const auto material = renderer.CreateMaterial(definition);
    renderer.SetMaterialBindings({{material,{}}});
    const auto light = glm::ortho(-2.f, 2.f, -2.f, 2.f, .1f, 10.f) *
                       glm::lookAt(glm::vec3(0,0,3), glm::vec3(0), glm::vec3(0,1,0));
    auto capture = [&](bool batch) {
        renderer.BeginFrame(128,128);
        renderer.BeginShadowPass(0,light);
        if(batch) renderer.BeginMeshBatch();
        for(int x : {-1,0,1})
            renderer.DrawBox({float(x),0,0},{1,0,0,0},{.25f,.25f,.1f},{1,1,1},x==0?.25f:1.f);
        if(batch) renderer.EndMeshBatch();
        GLint viewport[4];
        glGetIntegerv(GL_VIEWPORT,viewport);
        std::array<float,3> depths{};
        for(int i=0;i<3;++i)
            glReadPixels(viewport[2]*(i+1)/4,viewport[3]/2,1,1,GL_DEPTH_COMPONENT,GL_FLOAT,&depths[i]);
        renderer.EndShadowPass();
        renderer.EndFrame();
        return depths;
    };
    renderer.SetBatchingEnabled(true);
    const auto reference = capture(false);
    const auto before = renderer.Stats().instancedDraws;
    const auto batched = capture(true);
    Check(reference==batched && batched[0]<.99f && batched[1]==1.f && batched[2]<.99f,
          "masked instances preserve the coverage of distinct authored alpha values");
    Check(renderer.Stats().instancedDraws-before==2,"matching alpha groups share a masked shadow draw");
    renderer.SetMaterialBindings({});
    renderer.DestroyMaterial(material);
}
}
int main(){
 RangeContracts();EngineHost host;std::string error;if(!host.Init("Opaque shadow range fidelity",128,128,false,error)){std::puts(error.c_str());return 1;}
 SkinShadowContracts(host.GetRenderer());
 for(bool indexed:{false,true})for(bool skinned:{false,true})for(int variant=0;variant<9;++variant){if((variant>=4&&variant<=6&&!skinned)||(variant==8&&skinned))continue;RenderContract(host.GetRenderer(),indexed,skinned,variant);}
 RenderContract(host.GetRenderer(),true,false,9);
 OpaqueAndMaskedDepth(host.GetRenderer());
 MaskedInstanceDepth(host.GetRenderer());
 host.Shutdown();return failures?1:0;
}
