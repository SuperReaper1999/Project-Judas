#include "AssetCook.h"
#include "vulkan/VulkanBackend.h"
#include "TextureLoader.h"
#include <chrono>
#include <algorithm>
#include <cstdlib>

// Opt-in GL fixture. The same two source triangles cover every run.
static int ReliefFixture(Renderer& r,const std::filesystem::path& out){
    using Mode=MaterialDefinition::Relief;
    MeshData mesh;
    mesh.vertices={{{-1,-1,0},{0,0,1},{0,0}},{{1,-1,0},{0,0,1},{1,0}},
                   {{1,1,0},{0,0,1},{1,1}},{{-1,1,0},{0,0,1},{0,1}}};
    mesh.indices={0,1,2,0,2,3};
    mesh.primitives.emplace_back(0,6,0);
    MaterialDefinition m;
    m.roughness=.8f;
    for(int role:{0,5}){
        auto& image=m.maps[role].embedded;
        image.width=image.height=256;
        for(int y=0;y<256;++y)for(int x=0;x<256;++x){
            float wave=.5f+.5f*std::cos(x*.09817477f)*std::cos(y*.09817477f);
            unsigned char value=role==5?int(255*wave):((x/16+y/16)%2?230:60);
            image.pixels.insert(image.pixels.end(),{value,value,value,255});
        }
    }
    m.relief=Mode::Displacement;m.heightScale=.18f;
    mesh.materials={m};
    std::string error;
    AssetCookSettings settings;settings.textureMode=1;settings.lodLevels=1;
    std::vector<uint8_t> bytes;MeshData cooked;
    if(!CookMeshAsset(mesh,settings,std::string(64,'a'),bytes,error)||
       !DecodeCookedMesh(bytes.data(),bytes.size(),cooked,error)||
       cooked.materials.at(0).heightScale!=m.heightScale||
       cooked.materials.at(0).relief!=m.relief||!cooked.materials.at(0).maps[5].embedded.HasImage()){
        std::fprintf(stderr,"Height cook failed: %s\n",error.c_str());return 1;
    }
    mesh.materials.clear();mesh.primitives[0].material=-1;
    const char* real=std::getenv("JUDAS_RELIEF_BRICK");
    if(real){
        for(auto [slot,suffix]:{std::pair{0,"Color"}, {2,"NormalGL"}, {5,"Displacement"}}){
            if(!LoadTextureFromFile(std::string(real)+suffix+".jpg",m.maps[slot].embedded,error)){
                std::fprintf(stderr,"%s\n",error.c_str());return 1;
            }
        }
    }
    const bool edge=std::getenv("JUDAS_RELIEF_EDGE");
    auto handle=r.CreateMesh(mesh);
#if !defined(__ANDROID__) && !defined(__EMSCRIPTEN__)
    // A caller may still be constructing its draw target when a static
    // prop becomes resident. Capture must not depend on that target or
    // overwrite a different pass's feedback stream and texture selection.
    if(!JudasVulkan::Active() && !std::getenv("JUDAS_RELIEF_EXPECT_FLAT")){
        const auto material=r.CreateMaterial(m);
        GLint priorFbo=0,priorUnit=0;
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&priorFbo);
        glGetIntegerv(GL_ACTIVE_TEXTURE,&priorUnit);
        GLuint target=0,sentinel=0;
        glGenFramebuffers(1,&target);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER,target);
        glGenBuffers(1,&sentinel);
        glBindBuffer(GL_TRANSFORM_FEEDBACK_BUFFER,sentinel);
        glBufferData(GL_TRANSFORM_FEEDBACK_BUFFER,256,nullptr,GL_STATIC_COPY);
        glBindBufferBase(GL_TRANSFORM_FEEDBACK_BUFFER,0,sentinel);
        glActiveTexture(GL_TEXTURE3);
        glEnable(GL_RASTERIZER_DISCARD);
        r.PrepareMeshRelief(handle,{{material,{}}});
        GLint fbo=0,feedback=0,unit=0;
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&fbo);
        glGetIntegeri_v(GL_TRANSFORM_FEEDBACK_BUFFER_BINDING,0,&feedback);
        glGetIntegerv(GL_ACTIVE_TEXTURE,&unit);
        const bool discard=glIsEnabled(GL_RASTERIZER_DISCARD);
        GLenum err=glGetError();
        glDisable(GL_RASTERIZER_DISCARD);
        glActiveTexture(priorUnit);
        glBindBufferBase(GL_TRANSFORM_FEEDBACK_BUFFER,0,0);
        glDeleteBuffers(1,&sentinel);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER,priorFbo);
        glDeleteFramebuffers(1,&target);
        r.DestroyMaterial(material);
        if(err || !discard || GLuint(fbo)!=target || GLuint(feedback)!=sentinel || unit!=GL_TEXTURE3){
            std::fprintf(stderr,"capture state error=%x discard=%d fbo=%d feedback=%d unit=%x\n",err,discard,fbo,feedback,unit);
            return 1;
        }
    }
#endif
    const auto view=glm::lookAt(glm::vec3(2.7f,.3f,edge?.16f:1.12f),glm::vec3(0),glm::vec3(0,1,0));
    const auto projection=glm::ortho(-1.95f,1.95f,-1.096875f,1.096875f,.1f,10.f);
    r.SetSceneAppearance(true,1,{},1,{1,0,0,0},false);
    r.SetLighting({0,0,1},{1,1,1},{.2f,.2f,.2f});
    for(int h:{720,1080}){
        int w=h*16/9;
        for(int mode=0;mode<3;++mode){
            m.relief=Mode(mode);m.heightScale=real?(mode==1?.008f:.016f):(mode==1?.045f:.18f);
            // A previous case may have left the oblique shadow chart populated.
            r.BeginShadowPass(0,projection*view);r.EndShadowPass();
            auto mat=r.CreateMaterial(m);
            auto draw=[&]{
                r.SetMaterialBindings({{mat,{}}});
                r.BeginMeshBatch();
                r.DrawMesh(handle,{0,0,0},{1,0,0,0},{1,1,1},{},{1,1,1});
                r.EndMeshBatch();
            };
            auto frame=[&]{
                r.ResetStats();r.BeginFrame(w,h);r.SetCamera(view,projection);
                draw();r.EndFrame();glFinish();
            };
            for(int i=0;i<12;++i)frame();
            std::vector<double> times;
            for(int i=0;i<120;++i){
                auto start=std::chrono::steady_clock::now();frame();
                times.push_back(std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count());
            }
            std::sort(times.begin(),times.end());
            const auto triangles=r.Stats().triangles;
            std::printf("height=%d mode=%d triangles=%llu ms p50 %.3f p95 %.3f p99 %.3f max %.3f\n",
                h,mode,(unsigned long long)triangles,times[59],times[113],times[118],times.back());
            std::vector<unsigned char> pixels;r.CaptureFrame(w,h,pixels);
            auto prefix=out/(std::to_string(h)+"-"+std::to_string(mode));
            std::ofstream file(prefix.string()+".ppm",std::ios::binary);
            file<<"P6\n"<<w<<" "<<h<<"\n255\n";
            file.write((char*)pixels.data(),pixels.size());
            r.ResetStats();r.BeginShadowPass(0,projection*view);draw();
            GLint viewport[4];glGetIntegerv(GL_VIEWPORT,viewport);
            std::vector<float> depth(viewport[2]*viewport[3]);
            glReadPixels(0,0,viewport[2],viewport[3],GL_DEPTH_COMPONENT,GL_FLOAT,depth.data());
            r.EndShadowPass();
            std::ofstream shadow(prefix.string()+".pgm",std::ios::binary);
            shadow<<"P5\n"<<viewport[2]<<" "<<viewport[3]<<"\n255\n";
            for(auto v:depth)shadow.put(v<1?255:0);
            auto writeDepth=[&](const std::string& suffix){
                std::ofstream raw(prefix.string()+suffix,std::ios::binary);
                raw.write(reinterpret_cast<const char*>(depth.data()),depth.size()*sizeof(float));
            };
            writeDepth(".depth");
            const auto light=glm::lookAt(glm::vec3(-2,1.1f,1.7f),glm::vec3(0),glm::vec3(0,1,0));
            r.ResetStats();r.BeginShadowPass(0,projection*light);draw();
            glReadPixels(0,0,viewport[2],viewport[3],GL_DEPTH_COMPONENT,GL_FLOAT,depth.data());
            r.EndShadowPass();
            writeDepth(".cast");
            const auto shadowTriangles=r.Stats().triangles;
            // Show the cast alone on a neutral surface behind the caster.
            MaterialDefinition receiver;
            receiver.roughness=1;
            auto wall=r.CreateMaterial(receiver);
            r.BeginFrame(w,h);
            r.SetCamera(glm::lookAt(glm::vec3(0,0,3),glm::vec3(0),glm::vec3(0,1,0)),
                        glm::ortho(-2.4f,2.4f,-1.35f,1.35f,.1f,10.f));
            r.SetMaterialBindings({{wall,{}}});
            r.DrawMesh(handle,{0,0,-.1f},{1,0,0,0},{3,2,1},{},{1,1,1});
            r.EndFrame();
            r.CaptureFrame(w,h,pixels);
            std::ofstream cast(prefix.string()+"-cast.ppm",std::ios::binary);
            cast<<"P6\n"<<w<<" "<<h<<"\n255\n";
            cast.write((char*)pixels.data(),pixels.size());
            r.DestroyMaterial(wall);
            auto err=glGetError();
            const int expected=mode==2 && !std::getenv("JUDAS_RELIEF_EXPECT_FLAT")?960:2;
            if(err || triangles!=expected || shadowTriangles!=expected){
                std::fprintf(stderr,"relief pass GL %x, shadow %llu\n",err,(unsigned long long)shadowTriangles);
                return 1;
            }
            r.DestroyMaterial(mat);
        }
    }
    r.DestroyMesh(handle);return 0;
}
