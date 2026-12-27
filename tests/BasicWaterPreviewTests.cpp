#include "EngineHost.h"
#include "WorldPresentation.h"
#include <glm/gtc/matrix_transform.hpp>
#include <cmath>
#include <vector>
#include <cstdio>
#include <filesystem>
#include "ScreenshotWriter.h"

namespace {
constexpr int Width=256,Height=192;
unsigned checks=0,failures=0;
void Check(bool ok,const char* name){++checks;failures+=!ok;std::printf("%s %s\n",ok?"PASS":"FAIL",name);}
using Pixels=std::vector<unsigned char>;
Scene Fixture(bool waterFirst){
    Scene s;s.Settings().sunEnabled=false;s.Settings().ambientColor={1,1,1};
    auto water=[&](){auto& o=s.CreateObject("water");o.basicWater=BasicWaterSettings{};o.basicWater->halfExtents={3,2,2.4f};o.basicWater->waveAmplitude=0;o.basicWater->color={.02f,.4f,.8f};o.basicWater->opacity=.8f;};
    if(waterFirst)water();
    auto& floor=s.CreateObject("submerged ground");floor.transform.position={0,-1,0};floor.render=SceneRenderComponent{};floor.render->halfExtents={4,.2f,3};floor.render->color={.8f,.1f,.04f};
    auto& post=s.CreateObject("above-water occluder");post.transform.position={1,1,0};post.render=SceneRenderComponent{};post.render->halfExtents={.35f,1.5f,.35f};post.render->color={.2f,.9f,.15f};
    if(!waterFirst)water();
    return s;
}
float Difference(const Pixels& a,const Pixels& b){double sum=0;for(size_t i=0;i<a.size();++i)sum+=std::abs(int(a[i])-int(b[i]));return float(sum/a.size());}
glm::vec3 Probe(const Pixels& pixels,const glm::vec3& point,const glm::mat4& view,const glm::mat4& projection){
    auto p=projection*view*glm::vec4(point,1);auto uv=glm::vec2(p)/p.w*.5f+.5f;
    int x=int(uv.x*Width),y=int((1-uv.y)*Height);glm::vec3 sum(0);
    for(int j=-1;j<=1;++j)for(int i=-1;i<=1;++i){auto index=size_t((y+j)*Width+x+i)*3;sum+=glm::vec3(pixels.at(index),pixels.at(index+1),pixels.at(index+2));}
    return sum/9.f;
}

void CheckWaterOptics(Renderer& renderer) {
    BasicWaterInstance sea;
    sea.settings.halfExtents={1110,49,1110};
    sea.settings.waveAmplitude=0;
    sea.settings.opacity=1;
    sea.position={96,-5,0};
    const auto view=glm::lookAt(glm::vec3(473,6,233),glm::vec3(526,-6,265),glm::vec3(0,1,0));
    const auto projection=glm::perspective(glm::radians(60.f),float(Width)/Height,.05f,600.f);
    auto seaFrame=[&](bool surface,bool optics){
        renderer.BeginFrame(Width,Height);
        renderer.SetCamera(view,projection);
        renderer.SetLighting({0,1,0},{0,0,0},{1,1,1});
        if(optics)renderer.SetBasicWaterVolumes({sea});
        if(surface){
            renderer.BeginTransparentPass();
            renderer.DrawBasicWater(sea.settings,sea.position,sea.rotation,0);
            renderer.EndTransparentPass();
        }
        renderer.EndFrame();
        Pixels pixels;
        renderer.CaptureFrame(Width,Height,pixels);
        return pixels;
    };
    const auto reference=seaFrame(true,false);
    Check(Difference(reference,seaFrame(false,false))>5,"shoreline fixture renders the flat sea");
    Check(Difference(reference,seaFrame(true,true))<.1f,"flat sea seen from shore has no spurious water attenuation");

    BasicWaterInstance pool;
    pool.settings.halfExtents={3,4,3};
    pool.position={8,-3,2};
    pool.rotation=glm::angleAxis(.65f,glm::normalize(glm::vec3(1,1,0)));
    const auto toWorld=[&](glm::vec3 p){return pool.position+pool.rotation*p;};
    const auto poolView=glm::lookAt(toWorld({0,5,0}),pool.position,pool.rotation*glm::vec3(0,0,-1));
    const auto poolProjection=glm::ortho(-5.f,5.f,-3.75f,3.75f,.1f,30.f);
    auto poolFrame=[&](bool optics){
        renderer.BeginFrame(Width,Height);
        renderer.SetCamera(poolView,poolProjection);
        renderer.SetLighting({0,1,0},{0,0,0},{1,1,1});
        if(optics)renderer.SetBasicWaterVolumes({pool});
        for(glm::vec3 point: {glm::vec3(-1,-2,0),glm::vec3(1,1,0),glm::vec3(4,-2,0)})
            renderer.DrawBox(toWorld(point),pool.rotation,{.4f,.2f,.4f},{.8f,.5f,.2f});
        renderer.EndFrame();
        Pixels pixels;
        renderer.CaptureFrame(Width,Height,pixels);
        return pixels;
    };
    const auto unattenuated=poolFrame(false),attenuated=poolFrame(true);
    auto differenceAt=[&](glm::vec3 point){
        const auto world=toWorld(point);
        return glm::length(Probe(attenuated,world,poolView,poolProjection)-
                           Probe(unattenuated,world,poolView,poolProjection));
    };
    Check(differenceAt({-1,-2,0})>30,"rotated water attenuates geometry viewed through the volume");
    Check(differenceAt({1,1,0})<1,"geometry above the rotated surface remains untinted");
    Check(differenceAt({4,-2,0})<1,"geometry beyond the finite water boundary remains untinted");
    Check(Difference(unattenuated,poolFrame(false))<.1f,"a later camera starts without the previous water volumes");

    // View along a radius pointing sideways. At x=20 on a 64 m sphere
    // the sea has fallen by ~3.2 m from the tangent plane. A target 2 m
    // below the plane must be dry there. A box would tint both targets.
    BasicWaterInstance flat;
    flat.settings.halfExtents={32,3,32};
    flat.rotation=glm::angleAxis(glm::radians(-90.f),glm::vec3(0,0,1));
    auto shell=flat;
    shell.oceanRadius=64;
    shell.oceanCenter={-64,0,0};
    const auto at=[&](glm::vec3 p){return flat.rotation*p;};
    const auto down=glm::lookAt(at({0,12,0}),glm::vec3(0),at({0,0,-1}));
    const auto lens=glm::ortho(-24.f,24.f,-18.f,18.f,.1f,40.f);
    const glm::vec3 shallow{0,-2.2f,0},offshore{20,-2.2f,0},deep{0,-10,-4};
    auto render=[&](const BasicWaterInstance *w){
        renderer.BeginFrame(Width,Height);
        renderer.SetCamera(down,lens);
        renderer.SetLighting({1,0,0},{0,0,0},{1,1,1});
        if(w)renderer.SetBasicWaterVolumes({*w});
        for(auto point:{shallow,offshore,deep})
            renderer.DrawBox(at(point),flat.rotation,{1,.2f,1},{.8f,.5f,.2f});
        renderer.EndFrame();
        Pixels pixels;
        renderer.CaptureFrame(Width,Height,pixels);
        return pixels;
    };
    const auto dry=render(nullptr),tangent=render(&flat),radial=render(&shell);
    auto compare=[&](glm::vec3 p,const Pixels& a,const Pixels& b){
        return glm::length(Probe(a,at(p),down,lens)-Probe(b,at(p),down,lens));
    };
    Check(compare(shallow,dry,radial)>30 && compare(shallow,tangent,radial)<2,
          "ocean directly below the eye attenuates the same two metres as a flat reference");
    Check(compare(offshore,dry,tangent)>30 && compare(offshore,dry,radial)<1,
          "an exposed object below the tangent plane remains dry beyond the curved shore");
    Check(compare(deep,dry,radial)>30 && compare(deep,tangent,radial)<2,
          "ocean attenuation stops at the inner shell, even for an object far below it");
}
}
int main(int argc,char** argv){
    std::string error;EngineHost host;if(!host.Init("Basic Water editor depth",Width,Height,false,error)){std::puts(error.c_str());return 1;}
    auto& r=host.GetRenderer();auto& assets=host.Resources();
    const auto out=std::filesystem::absolute(argc>1?argv[1]:".cache/water-preview");std::filesystem::create_directories(out);
    for(unsigned orientation=0;orientation<2;++orientation){
        const auto q=orientation?glm::angleAxis(.9f,glm::normalize(glm::vec3(1,2,3))):glm::quat(1,0,0,0);
        const glm::vec3 shift=orientation?glm::vec3(3,-2,1):glm::vec3(0);
        const auto view=glm::lookAt(shift+q*glm::vec3(0,8,0),shift,q*glm::vec3(0,0,-1));
        const auto projection=glm::ortho(-4.f,4.f,-3.f,3.f,.1f,30.f);
        auto first=Fixture(true),last=Fixture(false);
        for(auto* s:{&first,&last})for(auto& o:s->Objects()){o.transform.position=shift+q*o.transform.position;o.transform.rotation=q*o.transform.rotation;}
        auto frame=[&](const Scene& s,bool water){r.BeginFrame(Width,Height);r.SetCamera(view,projection);DrawAuthoredScene(r,s,assets,water);r.EndFrame();Pixels pixels;r.CaptureFrame(Width,Height,pixels);return pixels;};
        auto a=frame(first,true),b=frame(last,true),dry=frame(first,false);
        Check(Difference(a,b)<.1f,"authored object order cannot hide water behind submerged ground");
        auto p=shift+q*glm::vec3(-1,0,0);auto wet=Probe(a,p,view,projection),bare=Probe(dry,p,view,projection);
        std::printf("orientation=%u order_difference=%.6f water_difference=%.6f\n",orientation,Difference(a,b),glm::length(wet-bare));
        Check(glm::length(wet-bare)>30,"water is visible over real submerged geometry");
        p=shift+q*glm::vec3(1,2.5f,0);
        Check(glm::length(Probe(a,p,view,projection)-Probe(dry,p,view,projection))<2,"nearer above-water geometry still occludes water");
        Scene local,region;local.Settings()=first.Settings();region.Settings()=first.Settings();
        for(const auto& o:first.Objects())(o.basicWater?local:region).InsertObject(o);
        r.BeginFrame(Width,Height);r.SetCamera(view,projection);
        DrawAuthoredScene(r,local,assets,false);
        DrawAuthoredScene(r,region,assets,false);
        DrawAuthoredWaterSurfaces(r,local,assets);
        DrawAuthoredWaterSurfaces(r,region,assets);
        r.EndFrame();Pixels composed;r.CaptureFrame(Width,Height,composed);
        Check(Difference(composed,a)<.1f,"neighbouring-region opaque geometry is complete before local water");
        GLboolean depth;glGetBooleanv(GL_DEPTH_WRITEMASK,&depth);Check(depth==GL_TRUE&&!glIsEnabled(GL_BLEND),"preview restores ordinary depth-write and blend state");
        auto hidden=first;for(auto& o:hidden.Objects())if(o.basicWater)o.renderVisible=false;
        Check(Difference(frame(hidden,true),dry)<.1f,"hidden water does not draw");
        auto disabled=first;for(auto& o:disabled.Objects())if(o.basicWater)o.basicWater->enabled=false;
        Check(Difference(frame(disabled,true),dry)<.1f,"disabled water does not draw");
        auto masked=first;masked.Settings().mainCameraRenderMask=CategoryBit(0);
        for(auto& o:masked.Objects())if(o.basicWater)o.renderLayer=1;
        Check(Difference(frame(masked,true),dry)<.1f,"water still respects authored camera layer masks");
        Check(WriteRgbPng((out/(std::string("water-first-")+std::to_string(orientation)+".png")).string(),Width,Height,a),"save actual preview reproduction");
        // Independent height oracle: a real physical mesh at y=2 must render
        // like a prescribed plane at y=2, not a flattened mesh at y=0.
        BasicWaterSettings style;style.halfExtents={2,2,1};style.waveAmplitude=0;
        auto surface=[&](float height){MeshData data;
            for(auto p:{glm::vec3(-2,height,-1),glm::vec3(-2,height,1),glm::vec3(2,height,1),
                        glm::vec3(-2,height,-1),glm::vec3(2,height,1),glm::vec3(2,height,-1)})
                data.vertices.push_back({shift+q*p,q*glm::vec3(0,1,0),{p.x,p.z}});
            return r.CreateMesh(data);
        };
        const auto physicalMesh=surface(2),wrongHeightMesh=surface(0);
        const auto angled=glm::lookAt(shift+q*glm::vec3(0,6,8),shift+q*glm::vec3(0,1,0),q*glm::vec3(0,1,0));
        auto waterFrame=[&](MeshHandle mesh){
            r.BeginFrame(Width,Height);r.SetCamera(angled,projection);r.BeginTransparentPass();
            if(mesh.IsValid())r.DrawWaterSurface(mesh,style,q*glm::vec3(0,1,0));
            else r.DrawBasicWater(style,shift+q*glm::vec3(0,2,0),q,0);
            r.EndTransparentPass();r.EndFrame();Pixels pixels;r.CaptureFrame(Width,Height,pixels);return pixels;
        };
        const auto reference=waterFrame({}),physical=waterFrame(physicalMesh),wrong=waterFrame(wrongHeightMesh);
        Check(physicalMesh.IsValid()&&wrongHeightMesh.IsValid(),"own physical-water test meshes");
        Check(Difference(physical,reference)<.1f,"physical water retains its actual 3D height and existing water material");
        Check(Difference(wrong,reference)>1.f,"height negative control detects a flattened physical surface");
        Check(Difference(waterFrame({}),reference)<.1f,"physical draw restores the prescribed-water shader path");
        std::printf("physical_surface orientation=%u correct_diff=%.6f wrong_height_diff=%.6f\n",orientation,Difference(physical,reference),Difference(wrong,reference));
        WriteRgbPng((out/(std::string("physical-water-")+std::to_string(orientation)+".png")).string(),Width,Height,physical);
        r.DestroyMesh(physicalMesh);r.DestroyMesh(wrongHeightMesh);

    }
    CheckWaterOptics(r);
    std::printf("BasicWaterPreviewTests: %u checks, %u failures\n",checks,failures);return failures?1:0;
}
