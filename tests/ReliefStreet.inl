// Matched camera route for both backends. No game project dependencies.
static MeshData ReliefGrid(unsigned n,float width,float height){
    MeshData mesh;
    for(unsigned y=0;y<=n;++y)for(unsigned x=0;x<=n;++x){
        const glm::vec2 uv(float(x)/n,float(y)/n);
        mesh.vertices.push_back({{(uv.x-.5f)*width,(uv.y-.5f)*height,0},{0,0,1},uv});
        if(x&&y){
            unsigned d=y*(n+1)+x,a=d-n-2;
            mesh.indices.insert(mesh.indices.end(),{a,a+1,d,a,d,d-1});
        }
    }
    mesh.primitives.emplace_back(0,unsigned(mesh.indices.size()),-1);
    return mesh;
}

static int ReliefStreet(Renderer& r,const std::filesystem::path& out,const char* folder){
    const int h=std::getenv("JUDAS_STREET_1080")?1080:720,w=h*16/9;
    const unsigned n=std::getenv("JUDAS_STREET_DENSE")?16:4;
    const unsigned buildings=std::getenv("JUDAS_STREET_PRESSURE")?48:12;
    MaterialHandle mats[3];
    for(int i=0;i<3;++i){
        MaterialDefinition m;
        if(i<2){
            std::string name=i?"MetalPlates006":"Bricks059";
            for(auto [slot,suffix]:{std::pair{0,"Color"},{2,"NormalGL"},{5,"Displacement"}}){
                std::string error;
                auto path=std::filesystem::path(folder)/(name+"_1K-JPG_"+suffix+".jpg");
                if(!LoadTextureFromFile(path.string(),m.maps[slot].embedded,error)){
                    std::fprintf(stderr,"%s\n",error.c_str());return 1;
                }
            }
            m.heightScale=i?.022f:.035f;
            m.relief=MaterialDefinition::Relief::Displacement;
        }else m.baseColor={.32f,.36f,.41f,1};
        mats[i]=r.CreateMaterial(m);
    }
    std::vector<MeshHandle> panels;
    auto width=[](unsigned i){return 3.72f+.05f*(i%12);};
    auto length=[](unsigned i){return 2.55f+.012f*(i%12);};
    for(unsigned i=0;i<buildings;++i){
        panels.push_back(r.CreateMesh(ReliefGrid(n,width(i)+.025f,3.2f)));
        panels.push_back(r.CreateMesh(ReliefGrid(n,width(i)+.025f,length(i))));
    }
    auto ground=r.CreateMesh(ReliefGrid(1,240,200));
    auto tilt=[](float degrees){return glm::angleAxis(glm::radians(degrees),glm::vec3(1,0,0));};
    // The original two open sheets exposed sky below the roof. Close the
    // overhang with a vertical fascia and an underside for visual checks.
    const bool trim=!std::getenv("JUDAS_STREET_ORIGINAL_EAVES");
    auto draw=[&]{
        r.BeginMeshBatch();
        float left=-4;
        for(unsigned i=0;i<buildings;++i){
            float x=left+width(i)*.5f,top=3.2f;
            left+=width(i);
            r.SetMaterialBindings({{mats[0],{}}});
            r.DrawMesh(panels[2*i],{x,top*.5f,0},{1,0,0,0},{1,1,1},{},{1,1,1});
            r.SetMaterialBindings({{mats[1],{}}});
            r.DrawMesh(panels[2*i+1],{x,top-.06f+length(i)*.25f,.2f-length(i)*.4330127f},tilt(-60),{1,1,1},{},{1,1,1});
        }
        r.SetMaterialBindings({{mats[2],{}}});
        if(trim){
            const float half=(left+4)*.5f;
            r.DrawMesh(ground,{half-4,3.10f,.23f},{1,0,0,0},{half/120,.0015f,1},{},{.45f,.4f,.35f});
            r.DrawMesh(ground,{half-4,2.95f,.10f},tilt(90),{half/120,.0013f,1},{},{.45f,.4f,.35f});
        }
        r.DrawMesh(ground,{80,.01f,0},tilt(-90),{1,1,1},{},{1,1,1});
        r.EndMeshBatch();
    };
    r.SetSceneAppearance(true,1,{},1,{1,0,0,0},false);
    r.SetLighting(glm::normalize(glm::vec3(-3,6,-2)),{1,1,1},{.74f,.74f,.74f});
    auto light=glm::ortho(-26.f,26.f,-14.f,14.f,.1f,110.f)*
        glm::lookAt(glm::vec3(-3,48,-16),glm::vec3(21,0,0),glm::vec3(0,0,-1));
    auto frame=[&](int step){
        auto start=std::chrono::steady_clock::now();
        float t=step/90.f;
        auto eye=glm::vec3(-3-12*t,2.1f+13*t,3.3f+55*t*t);
        r.ResetStats();r.BeginFrame(w,h);
        r.SetCamera(glm::lookAt(eye,glm::vec3(2+18*t,2,0),glm::vec3(0,1,0)),
                    glm::perspective(glm::radians(55.f),float(w)/h,.1f,300.f));
        r.BeginShadowPass(0,light);draw();r.EndShadowPass();
        draw();r.EndFrame();glFinish();
        auto ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
        if(glGetError()!=GL_NO_ERROR||r.Stats().triangles<100)throw std::runtime_error("street draw failed");
        std::printf("frame %d %llu %.4f\n",step,(unsigned long long)r.Stats().triangles,ms);
        std::fflush(stdout);
    };
    frame(0);
    for(int step=0;step<=90;++step)frame(step);
    for(int step=0;step<=90;++step)frame(step);
    for(int step:{0,1,13,14,15,16,24,25,26,27,30,45,60,75,90}){
        frame(step);
        std::vector<unsigned char> rgb;r.CaptureFrame(w,h,rgb);
        std::ofstream f(out/(std::to_string(step)+".ppm"),std::ios::binary);
        f<<"P6\n"<<w<<" "<<h<<"\n255\n";f.write((char*)rgb.data(),rgb.size());
    }
    for(auto mesh:panels)r.DestroyMesh(mesh);
    r.DestroyMesh(ground);
    for(auto m:mats)r.DestroyMaterial(m);
    return 0;
}
