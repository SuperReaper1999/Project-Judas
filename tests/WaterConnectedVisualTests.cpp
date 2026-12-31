#include "WaterVisualGpuControls.h"
#include "Project.h"
#include "Renderer.h"
#include "RuntimeWorld.h"
#include "ScreenshotWriter.h"
#include "fluid/GameWaterRuntime.h"
#include "fluid/GameWaterSurface.h"
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <memory>
#include <sstream>
#include <stdexcept>

namespace {
constexpr int width = 640, height = 360;
using Image = std::vector<unsigned char>;
enum class Tank { Single, Linked, Separate, Dry, Wall, Tinted, Mixed };

Image Capture(Renderer& renderer) {
    Image result;
    renderer.CaptureFrame(width,height,result);
    if (result.size()!=width*height*3) throw std::runtime_error("incomplete water control frame");
    return result;
}

Scene Tanks(int axis, Tank kind) {
    Scene scene;
    auto& gravity = scene.CreateObject("Gravity").gravity.emplace();
    gravity.kind = SceneGravityKind::Uniform;
    gravity.regionRadius = 10000;
    const bool pair = kind != Tank::Single && kind != Tank::Tinted;
    for (int i = 0; i < (pair ? 2 : 1); ++i) {
        auto& object = scene.CreateObject(i ? "Far" : "Near");
        object.transform.position[axis] = pair ? (i ? 2.f : -2.f) : 0;
        auto& f = object.fluidVolume.emplace();
        f.countX = !pair && axis == 0 ? 20 : 10;
        f.countY = 10;
        f.countZ = !pair && axis == 2 ? 20 : 10;
        f.spacing = .4f;
        f.fillHeight = i && kind == Tank::Dry ? 0.f : 2.f;
        if (kind==Tank::Tinted || (i && kind==Tank::Mixed)) {
            f.color = {.93f,.06f,.14f};
            f.opacity = .48f;
        }
        if (pair && kind != Tank::Separate) f.finiteFaces = (i ? 2 : 1) << axis;
    }
    if (kind == Tank::Wall) {
        auto& wall = scene.CreateObject("Divider");
        wall.transform.position.y = 1.5f;
        auto& body = wall.body.emplace();
        body.halfExtents = {2,1.5f,2};
        body.halfExtents[axis] = .2f;
    }
    return scene;
}

// The centre patch looks through the shared face at submerged opaque targets.
// Edges of the image also include the real lateral walls and the air interface.
double Difference(const Image& a, const Image& b) {
    double sum = 0;
    for (int y = height/2-36; y < height/2+36; ++y)
        for (int x = width/2-96; x < width/2+96; ++x)
            for (int c = 0; c < 3; ++c) {
                int i = (y*width+x)*3+c;
                sum += std::abs(int(a[i])-int(b[i]));
            }
    return sum / (72*192*3);
}

// A shallow yellow bed is visible *through* the water. It cannot also be a
// reflection in the upper face. Compare with the identical sky-only view,
// then add a real above-water reflector so disabling the trace cannot pass.
bool ShallowBed(Renderer& renderer,const std::filesystem::path& out,std::ostringstream& report) {
    if (!renderer.SupportsGraphicsQuality()) return true;
    JudasWater::Settings settings;
    settings.cells={15,3,20};settings.cellSize=.4f;settings.origin={-4,0,-4};
    JudasWater::Grid grid;
    std::string error;
    if (!grid.Initialize(settings,error)) {report<<error;return false;}
    grid.FillBox({-4,0,-4},{2,.8f,4});
    const auto field=JudasWater::BuildSurfaceField(grid);
    const auto surface=renderer.CreateMesh(JudasWater::BuildPoolSurface(field));
    const auto original=renderer.Quality();
    bool ok=true;
    auto render=[&](unsigned steps,bool post,bool wet,glm::vec3 bed,const char* label) {
        auto quality=original;
        quality.waterReflectionSteps=steps;
        ok &= renderer.SetGraphicsQuality(quality,error);
        renderer.BeginFrame(width,height);
        const glm::vec3 eye(-3.8f,1.35f,1.1f);
        renderer.SetCamera(glm::lookAt(eye,eye+glm::vec3(1,-.082f,0),{0,1,0}),
                           glm::perspective(glm::radians(50.f),float(width)/height,.1f,500.f));
        renderer.SetLighting({0,1,0},{0,0,0},{1,1,1});
        renderer.SetMaterialBindings({});
        // Even the lowest visual ripple clears this floor by over 4 cm.
        renderer.DrawBox({-1,.64f,0},{1,0,0,0},{3,.1f,4},bed);
        if (post) renderer.DrawBox({1,.9f,1.1f},{1,0,0,0},{.15f,.85f,.55f},{1,.01f,.01f});
        if (wet) renderer.DrawGridWater(surface,field,BasicWaterSettings{},.5,1);
        renderer.EndFrame();
        auto image=Capture(renderer);
        ok &= WriteRgbPng((out/(std::string("shallow-")+label+".png")).string(),width,height,image);
        return image;
    };
    const glm::vec3 sand(.9f,.75f,.42f);
    auto wet=render(10,false,true,sand,"bed"), sky=render(0,false,true,sand,"sky");
    auto dry=render(10,false,false,sand,"dry"), dark=render(10,false,true,{.05f,.1f,.15f},"dark");
    auto post=render(10,true,true,sand,"post"), postSky=render(0,true,true,sand,"post-sky");
    int falseHits=0, reflected=0, transmitted=0, covered=0;
    // These rays enter through the surface, well inside every finite side.
    for (int y=205;y<275;++y) for (int x=240;x<400;++x) {
        int i=(y*width+x)*3;
        falseHits+=std::abs(int(wet[i])-int(sky[i]))>2;
        reflected+=int(post[i])-int(postSky[i])>10;
        transmitted+=int(wet[i])-int(dark[i])>10;
        covered+=std::abs(int(wet[i])-int(dry[i]))>5;
    }
    report<<" submerged bed reflections="<<falseHits<<" post="<<reflected
          <<" transmitted="<<transmitted<<" wet="<<covered;
    ok &= renderer.SetGraphicsQuality(original,error);
    renderer.DestroyMesh(surface);
    if (!ok) report<<" "<<error;
    return ok && falseHits==0 && reflected>100 && transmitted>9000 && covered>7000;
}

// Use the Workshop geometry and fixed views near the swimmer's final positions.
// A real outside corner and the two dry notches of the T must survive joining.
bool Workshop(Renderer& renderer,const std::filesystem::path& out,std::ostringstream& report) {
    bool ok = true;
    std::array<Image,2> single;
    for (int layout=0;layout<3;++layout) {
        Scene scene;
        auto& g = scene.CreateObject("Gravity").gravity.emplace();
        g.kind=SceneGravityKind::Uniform;
        g.regionRadius=10000;
        auto add = [&](float x,float z,int count,int faces) {
            auto& object = scene.CreateObject("Pool");
            object.transform.position = {x,0,z};
            auto& f=object.fluidVolume.emplace();
            f.countX=count;
            f.countY=f.countZ=10;
            f.finiteFaces=faces;
            f.fillHeight=2.4f;
            f.color={.025f,.26f,.32f};
            f.opacity=.84f;
        };
        if (!layout) add(0,-2,30,0);
        else {
            // First owner is deliberately in the middle.
            add(0,-2,10,layout==2?7:3);
            add(-4,-2,10,1);
            add(4,-2,10,2);
            if(layout==2)add(0,2,10,8);
        }
        ProjectSettings settings;
        settings.advancedFluidDynamics=true;
        auto world=std::make_unique<RuntimeWorld>();
        world->ConfigureProject(settings);
        std::string error;
        if(!world->Build(scene,nullptr,error) || !world->GridWater()){report << error;return false;}
        auto& water=*world->GridWater();
        auto render=[&](glm::vec3 eye,glm::vec3 forward,const std::string& name,bool expanded=false) {
            renderer.BeginFrame(width,height);
            renderer.SetCamera(glm::lookAt(eye,eye+forward,{0,1,0}),
                glm::perspective(glm::radians(70.f),float(width)/height,.05f,150.f));
            renderer.SetLighting({-.3f,.8f,.5f},{1,.94f,.82f},{.35f,.4f,.43f});
            renderer.SetMaterialBindings({});
            const glm::quat q(1,0,0,0);
            renderer.DrawBox({0,-.2f,0},q,{6.4f,.2f,4.4f},{.2f,.3f,.3f});
            for(float sign : {-1.f,1.f}) {
                renderer.DrawBox({sign*6.2f,1.6f,0},q,{.2f,1.6f,4.4f},{.55f,.62f,.6f});
                renderer.DrawBox({0,1.6f,sign*4.2f},q,{6,1.6f,.2f},{.55f,.62f,.6f});
            }
            MeshHandle oracle;
            if(expanded) {
                const auto owner=water.Owners().front();
                auto field=JudasWater::BuildSurfaceField(*water.Find(owner));
                field.PrepareMotion(nullptr,0);
                oracle=renderer.CreateMesh(JudasWater::BuildPoolSurface(field));
                BasicWaterSettings style;
                style.color=scene.Find(owner)->fluidVolume->color;
                style.opacity=scene.Find(owner)->fluidVolume->opacity;
                renderer.DrawGridWater(oracle,field,style,world->SimulationTimeSeconds(),1);
            } else water.Draw(renderer);
            renderer.EndFrame();
            auto image=Capture(renderer);
            if(oracle.IsValid())renderer.DestroyMesh(oracle);
            ok &= WriteRgbPng((out/(name+".png")).string(),width,height,image);
            return image;
        };
        const glm::vec3 forward(0,-std::sin(.24f),-std::cos(.24f));
        const std::string prefix=layout==0?"single":layout==1?"chain":"branch";
        auto east=render({5.43f,2.06f,-2},forward,prefix+"-east");
        auto seam=render({-2.f,1.8f,-2},forward,prefix+"-seam");
        if (!layout) {
            single={east,seam};
            const glm::vec3 above(0,6,3),down(0,-1,-.75f);
            const auto indexed=render(above,down,"single-indexed");
            const auto expanded=render(above,down,"single-expanded",true);
            report << " identical indexed/expanded=" << (indexed==expanded);
            ok &= indexed==expanded;
        }
        if (layout==1) {
            report << " east/seam=" << Difference(single[0],east) << "/" << Difference(single[1],seam);
            ok &= Difference(single[0],east)<1. && Difference(single[1],seam)<1.;
        }
        if(layout==2) {
            glm::vec3 eye(.026f,1.77f,3.4f);
            auto join=render(eye,forward,"branch-join");
            // These rays see the same flat floor reflected in the exposed
            // side of the branch. A coarse miss every few rows makes stripes.
            int jumps=0;
            for (int x=102;x<130;++x) for (int y=200;y<263;++y) {
                int i=(y*width+x)*3+2;
                jumps+=std::abs(int(join[i])-int(join[i+width*3]))>12;
            }
            report << " bank discontinuities=" << jumps;
            ok &= jumps<28;
            auto original=renderer.Quality(), sky=original;
            sky.waterReflectionSteps=0;
            if(renderer.SupportsGraphicsQuality()) {
                ok &= renderer.SetGraphicsQuality(sky,error);
                auto other=render(eye,forward,"branch-sky");
                ok &= renderer.SetGraphicsQuality(original,error);
                int reflected=0;
                for (int x=102;x<130;++x) for (int y=200;y<263;++y) {
                    int i=(y*width+x)*3+2;
                    reflected+=std::abs(int(join[i])-int(other[i]))>12;
                }
                report << " reflected floor=" << reflected;
                ok &= reflected>1400;
            }
            render({0,6,3},{0,-1,-.5f},"branch-above");
        }
        water.ReleaseGraphics(renderer);
    }
    return ok;
}
}

// Keep the camera, time, lighting and water material fixed. A mesh-only fix
// cannot pass: the independent underwater intervals still stop at the join.
WaterGpuControls RunConnectedWaterControls(Renderer& renderer, const std::string& directory) {
    namespace fs = std::filesystem;
    bool ok = true;
    std::ostringstream report;
    report << "connected water, mean absolute RGB error in 8-bit levels";
    renderer.SetSceneAppearance(false,1,{},1,{1,0,0,0},false,{.5f,.6f,.7f});
    for (int axis : {0,2}) {
        glm::vec3 dir(0), side(0);
        dir[axis] = 1;
        side[2-axis] = 1;
        const std::string prefix = axis == 0 ? "x-" : "z-";
        std::array<Image,3> reference;
        Image separate, linked, wall, dry, hidden, drained, openOnly, tintedNear, tintedFar;
        for (auto kind : {Tank::Single,Tank::Linked,Tank::Separate,Tank::Dry,Tank::Wall,Tank::Tinted,Tank::Mixed}) {
            auto world = std::make_unique<RuntimeWorld>();
            ProjectSettings project;
            project.advancedFluidDynamics = true;
            world->ConfigureProject(project);
            auto scene = Tanks(axis,kind);
            std::string error;
            if (!world->Build(scene,nullptr,error) || !world->GridWater()) return {false,"water setup: "+error};
            auto& water = *world->GridWater();
            const auto owners = water.Owners();
            auto render = [&](float eyeOffset, const std::string& name, bool cut = false) {
                renderer.BeginFrame(width,height);
                const glm::vec3 eye = glm::vec3(0,1,0)+dir*eyeOffset;
                renderer.SetCamera(glm::lookAt(eye,eye+dir,{0,1,0}),
                                   glm::perspective(glm::radians(65.f),float(width)/height,.05f,50.f));
                renderer.SetLighting({0,1,0},{0,0,0},{1,1,1});
                renderer.SetMaterialBindings({});
                for (int i=-2; i<=2; ++i)
                    renderer.DrawBox(dir*3.f+side*(float(i)*.7f)+glm::vec3(0,1,0),{1,0,0,0},
                        dir*.05f+side*.35f+glm::vec3(0,1,0), i%2 ? glm::vec3(.85f,.19f,.08f) : glm::vec3(1));
                if (kind==Tank::Wall)
                    renderer.DrawBox({0,1.5f,0},{1,0,0,0},dir*.2f+side*2.f+glm::vec3(0,1.5f,0),{.14f,.7f,.1f});
                std::vector<MeshHandle> temporary;
                if (!cut) {
                    const auto revision=renderer.ShadowResourceRevision();
                    water.Draw(renderer);
                    ok &= revision==renderer.ShadowResourceRevision();
                } else for (auto owner : owners) {
                    // Diagnostic control: remove ONLY the two seam walls while
                    // retaining the original separate optical fields and passes.
                    auto field = JudasWater::BuildSurfaceField(*water.Find(owner));
                    auto mesh = JudasWater::BuildPoolSurface(field);
                    auto& v = mesh.vertices;
                    std::size_t count = 0;
                    for (std::size_t i=0; i<v.size(); i+=3) {
                        if (v[i].tangent.z>.5f && std::abs(v[i].position[axis])<1e-5f &&
                            std::abs(v[i+1].position[axis])<1e-5f && std::abs(v[i+2].position[axis])<1e-5f) continue;
                        for(int k=0; k<3; ++k) v[count++] = v[i+k];
                    }
                    v.resize(count);
                    temporary.push_back(renderer.CreateMesh(mesh));
                    BasicWaterSettings style;
                    style.color = scene.Find(owner)->fluidVolume->color;
                    style.opacity = scene.Find(owner)->fluidVolume->opacity;
                    renderer.DrawGridWater(temporary.back(),field,style,0,1);
                }
                renderer.EndFrame();
                auto result=Capture(renderer);
                for (auto mesh : temporary) renderer.DestroyMesh(mesh);
                if (!name.empty()) ok &= WriteRgbPng((fs::path(directory)/(prefix+name+".png")).string(),width,height,result);
                return result;
            };
            if (kind==Tank::Single || kind==Tank::Linked) {
                int i = 0;
                for (float offset : {-1.1f,-.05f,.05f}) {
                    auto image = render(offset,(kind==Tank::Single ? "single-" : "linked-")+std::to_string(i));
                    if (kind==Tank::Single) reference[i] = image;
                    else {
                        double delta = Difference(reference[i],image);
                        report << " " << prefix << i << "=" << delta;
                        ok &= delta < 1.;
                        if (!i) linked = image;
                    }
                    ++i;
                }
                if (kind==Tank::Linked) {
                    ok &= world->SetRenderVisible(owners.back(),true,false);
                    hidden = render(-1.1f,"hidden");
                    ok &= world->SetRenderVisible(owners.back(),true,true);
                    ok &= Difference(render(-1.1f,""),linked)<1.;
                    // Only the non-owner changes. A cache keyed by the first
                    // tank's revision would keep the old interface and tint.
                    const auto q=water.Find(owners.front())->Quantity();
                    ok &= water.ChangeWater(owners.back(),dir*2.f+glm::vec3(0,1,0),6.f,-100.) < -31.99;
                    drained=render(-1.1f,"drained");
                    ok &= water.Find(owners.front())->Quantity()==q;
                }
            } else if (kind==Tank::Tinted) {
                tintedNear = render(-1.1f,"");
                tintedFar = render(.4f,"");
            } else if (kind==Tank::Mixed) {
                auto across = render(-1.1f,"mixed");
                auto far = render(.4f,"mixed-far");
                const auto left = render(-.06f,""), right = render(-.04f,"");
                report << " mixed vs each=" << Difference(across,tintedNear) << "/" << Difference(across,linked)
                       << " inside far=" << Difference(far,tintedFar) << " seam step=" << Difference(left,right);
                ok &= Difference(across,tintedNear)>2. && Difference(across,linked)>2. &&
                      Difference(far,tintedFar)<1. && Difference(left,right)<2.;
            } else if (kind==Tank::Separate) {
                separate = render(-1.1f,"separate");
                openOnly = render(-1.1f,"open-only",true);
            } else if (kind==Tank::Wall) wall = render(-1.1f,"divider");
            else dry = render(-1.1f,"dry");
            const auto revision=renderer.ShadowResourceRevision();
            water.ReleaseGraphics(renderer);
            ok &= revision==renderer.ShadowResourceRevision();
        }
        const auto& target = reference.front();
        report << " separate=" << Difference(target,separate) << " open-only=" << Difference(target,openOnly)
               << " divider=" << Difference(target,wall) << " dry=" << Difference(target,dry)
               << " hidden=" << Difference(target,hidden) << " drained vs dry=" << Difference(drained,dry);
        ok &= Difference(separate,openOnly)>2. && Difference(target,openOnly)>5. &&
              Difference(target,separate)>5. && Difference(target,wall)>15. &&
              Difference(target,dry)>5. && Difference(target,hidden)>5. && Difference(drained,dry)<1.;
    }
    ok &= Workshop(renderer,directory,report);
    ok &= ShallowBed(renderer,directory,report);
    // Exercise both insertion and eviction in the 32-entry Basic water cache.
    renderer.BeginFrame(width,height);
    renderer.SetCamera(glm::lookAt(glm::vec3{0,4,6},glm::vec3{0},glm::vec3{0,1,0}),
                       glm::perspective(glm::radians(65.f),float(width)/height,.05f,50.f));
    const auto revision=renderer.ShadowResourceRevision();
    BasicWaterSettings reach;
    for(int i=0;i<33;++i) {
        reach.footprint={{-1,-1},{1,-1},{1,1.f+i*.01f},{-1,1}};
        renderer.DrawBasicWater(reach,{float(i*3),0,0},{1,0,0,0},0.);
    }
    renderer.EndFrame();
    const bool preserved=revision==renderer.ShadowResourceRevision();
    report << " private water eviction preserves caster revision=" << preserved;
    ok &= preserved;
    return {ok,report.str()};
}
