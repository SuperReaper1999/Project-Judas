// Immutable local geometry only. Capture hardware tessellation once so the
// depth, shadow and colour passes consume exactly the same triangle stream.
#if !defined(__ANDROID__) && !defined(__EMSCRIPTEN__)
namespace {
GLuint BuildReliefProgram(){
    const char* vertex=R"(#version 450 core
layout(location=0) in vec3 p;
layout(location=1) in vec3 n;
layout(location=2) in vec2 uv;
layout(location=5) in vec4 tangent;
layout(location=8) in vec2 secondary;
out Control { vec3 p,n; vec2 uv,secondary; vec4 tangent; } v;
void main(){v.p=p;v.n=n;v.uv=uv;v.secondary=secondary;v.tangent=tangent;}
)";
    const char* control=R"(#version 450 core
layout(vertices=3) out;
uniform float detail;
uniform vec4 boundary[128];
in Control { vec3 p,n; vec2 uv,secondary; vec4 tangent; } v[];
out PatchData { vec3 p,n; vec2 uv,secondary; vec4 tangent; } c[];
layout(location=6) patch out int openMask;
void main(){
    c[gl_InvocationID].p=v[gl_InvocationID].p;
    c[gl_InvocationID].n=v[gl_InvocationID].n;
    c[gl_InvocationID].uv=v[gl_InvocationID].uv;
    c[gl_InvocationID].secondary=v[gl_InvocationID].secondary;
    c[gl_InvocationID].tangent=v[gl_InvocationID].tangent;
    if(gl_InvocationID==0){
        int mask=int(boundary[gl_PrimitiveID/4][gl_PrimitiveID%4]);
        openMask=mask;
        gl_TessLevelInner[0]=detail+(mask==0?0.0:2.0);
        gl_TessLevelOuter[0]=gl_TessLevelOuter[1]=gl_TessLevelOuter[2]=detail;
    }
}
)";
    const char* evaluation=R"(#version 450 core
layout(triangles,equal_spacing,ccw) in;
in PatchData { vec3 p,n; vec2 uv,secondary; vec4 tangent; } c[];
layout(location=6) patch in int openMask;
uniform sampler2D heights;
uniform vec4 transformUV;
uniform float amplitude;
out vec3 position,normal;
out vec2 uv,secondary;
out vec4 tangent;
#define INTERP(f) (c[0].f*bary.x+c[1].f*bary.y+c[2].f*bary.z)
void main(){
    vec3 bary=gl_TessCoord;
    // Extra ring on open patches. Map the inner surface back to the
    // original domain and drop only unpaired outer edges to the base.
    bool rim=false;
    if(openMask!=0){
        float n=gl_TessLevelOuter[0];
        if(min(min(bary.x,bary.y),bary.z)>0.0){
            bary=round((bary*(n+2.0)*3.0-2.0))/(3.0*n);
        }else{
            rim=((openMask&1)!=0 && bary.x==0.0) ||
                ((openMask&2)!=0 && bary.y==0.0) ||
                ((openMask&4)!=0 && bary.z==0.0);
        }
    }
    uv=INTERP(uv); secondary=INTERP(secondary);
    tangent=INTERP(tangent); normal=normalize(INTERP(n));
    vec2 st=uv*transformUV.xy+transformUV.zw;
    float h=textureLod(heights,st,0.0).r;
    position=INTERP(p)+normal*(amplitude*(rim?-0.03:h));
    // Evaluate the macro slope once in the capture, in local mesh units.
    // Project the UV gradients onto the shading plane. This is independent
    // of the chosen tessellation level and handles mirrored islands.
    vec3 a=c[1].p-c[0].p,b=c[2].p-c[0].p;
    float area=dot(normal,cross(a,b));
    if(rim){
        vec3 side=vec3(0);
        for(int i=0;i<3;i++){
            if((openMask&(1<<i))!=0 && bary[i]==0.0){
                vec3 edge=c[(i+2)%3].p-c[(i+1)%3].p;
                side+=cross(edge,normal)*sign(area);
            }
        }
        if(dot(side,side)>1e-12)normal=normalize(side);
    }else if(abs(area)>1e-10){
        vec2 da=(c[1].uv-c[0].uv)*transformUV.xy;
        vec2 db=(c[2].uv-c[0].uv)*transformUV.xy;
        vec3 ga=cross(b,normal)/area,gb=cross(normal,a)/area;
        vec3 gu=ga*da.x+gb*db.x,gv=ga*da.y+gb*db.y;
        vec2 stepUV=max(1.0/vec2(textureSize(heights,0)),
                        0.25*amplitude*vec2(length(gu),length(gv)));
        vec2 du=vec2(stepUV.x,0),dv=vec2(0,stepUV.y);
        vec2 slope=vec2(textureLod(heights,st+du,0).r-textureLod(heights,st-du,0).r,
                        textureLod(heights,st+dv,0).r-textureLod(heights,st-dv,0).r)
                   *(0.5*amplitude)/stepUV;
        vec3 gradient=gu*slope.x+gv*slope.y;
        // Leave fine relief to the normal map and limit outliers at UV seams.
        normal=normalize(normal-gradient*inversesqrt(1.0+dot(gradient,gradient)));
    }
    gl_Position=vec4(position,1);
}
)";
    GLuint program=glCreateProgram();
    for(auto [stage,source]:{std::pair<GLenum,const char*>{GL_VERTEX_SHADER,vertex},
                             {GL_TESS_CONTROL_SHADER,control},{GL_TESS_EVALUATION_SHADER,evaluation}}){
        GLuint shader=glCreateShader(stage);
        glShaderSource(shader,1,&source,nullptr);
        glCompileShader(shader);
        GLint ok=0;glGetShaderiv(shader,GL_COMPILE_STATUS,&ok);
        if(!ok){
            char log[2048]={};glGetShaderInfoLog(shader,sizeof log,nullptr,log);
            std::fprintf(stderr,"Relief shader: %s\n",log);
            glDeleteShader(shader);glDeleteProgram(program);return 0;
        }
        glAttachShader(program,shader);glDeleteShader(shader);
    }
    const char* fields[]={"position","normal","uv","secondary","tangent"};
    glTransformFeedbackVaryings(program,5,fields,GL_INTERLEAVED_ATTRIBS);
    glLinkProgram(program);
    GLint ok=0;glGetProgramiv(program,GL_LINK_STATUS,&ok);
    if(!ok){
        char log[2048]={};glGetProgramInfoLog(program,sizeof log,nullptr,log);
        std::fprintf(stderr,"Relief link: %s\n",log);
        glDeleteProgram(program);return 0;
    }
    return program;
}

GLsizei CaptureRelief(GLuint program,GLuint& buffer,GLuint texture,GLuint sampler,
                      glm::vec4 uv,float scale,GLuint first,GLuint count,
                      GLuint firstIndex,GLint base,bool indexed,unsigned level,std::size_t bytes,const float* edges){
    static_assert(sizeof(MeshVertex)==14*sizeof(float));
    GLint previous=0,patch=0,oldTexture=0,oldSampler=0;
    glGetIntegerv(GL_CURRENT_PROGRAM,&previous);
    const bool nativeGL=!JudasVulkan::Active();
    GLint unit=0,previousTarget=0,previousFeedback=0,previousBuffer=0;
    GLuint target=0,feedback=0;
    bool discard=false;
    if(nativeGL){
        // A transform feedback draw still requires a complete framebuffer,
        // even under rasterizer discard. The startup drawable may not exist
        // yet, or a caller may be assembling an offscreen target.
        GLint active=0,query=0;
        glGetIntegerv(GL_TRANSFORM_FEEDBACK_ACTIVE,&active);
        glGetQueryiv(GL_TRANSFORM_FEEDBACK_PRIMITIVES_WRITTEN,GL_CURRENT_QUERY,&query);
        if(active || query)return 0;
        glGetIntegerv(GL_PATCH_VERTICES,&patch);
        glGetIntegerv(GL_ACTIVE_TEXTURE,&unit);
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&previousTarget);
        glGetIntegerv(GL_TRANSFORM_FEEDBACK_BINDING,&previousFeedback);
        glGetIntegerv(GL_TRANSFORM_FEEDBACK_BUFFER_BINDING,&previousBuffer);
        discard=glIsEnabled(GL_RASTERIZER_DISCARD);
        glGenFramebuffers(1,&target);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER,target);
        glFramebufferParameteri(GL_DRAW_FRAMEBUFFER,GL_FRAMEBUFFER_DEFAULT_WIDTH,1);
        glFramebufferParameteri(GL_DRAW_FRAMEBUFFER,GL_FRAMEBUFFER_DEFAULT_HEIGHT,1);
        glDrawBuffer(GL_NONE);
        glGenTransformFeedbacks(1,&feedback);
        glBindTransformFeedback(GL_TRANSFORM_FEEDBACK,feedback);
    }
    glActiveTexture(GL_TEXTURE0);
    glGetIntegerv(GL_TEXTURE_BINDING_2D,&oldTexture);
    glGetIntegerv(GL_SAMPLER_BINDING,&oldSampler);
    glBindTexture(GL_TEXTURE_2D,texture);glBindSampler(0,sampler);
    glUseProgram(program);
    glUniform4fv(glGetUniformLocation(program,"transformUV"),1,glm::value_ptr(uv));
    glUniform1f(glGetUniformLocation(program,"amplitude"),scale);
    glUniform4fv(glGetUniformLocation(program,"boundary[0]"),128,edges);
    glUniform1f(glGetUniformLocation(program,"detail"),float(level));
    glGenBuffers(1,&buffer);
    glBindBuffer(GL_TRANSFORM_FEEDBACK_BUFFER,buffer);
    glBufferData(GL_TRANSFORM_FEEDBACK_BUFFER,GLsizeiptr(bytes),nullptr,GL_STATIC_COPY);
    glBindBufferBase(GL_TRANSFORM_FEEDBACK_BUFFER,0,buffer);
    GLuint query=0,written=0;
    if(JudasVulkan::Active()){
        glEnable(GL_RASTERIZER_DISCARD);
        written=JudasVulkan::CapturePatches(indexed?first+firstIndex:first,count,base,indexed);
        glDisable(GL_RASTERIZER_DISCARD);
    }else{
        glGenQueries(1,&query);
        glPatchParameteri(GL_PATCH_VERTICES,3);
        glEnable(GL_RASTERIZER_DISCARD);
        glBeginQuery(GL_TRANSFORM_FEEDBACK_PRIMITIVES_WRITTEN,query);
        glBeginTransformFeedback(GL_TRIANGLES);
        if(indexed)glDrawElementsBaseVertex(GL_PATCHES,count,GL_UNSIGNED_INT,
            reinterpret_cast<void*>((size_t(first)+firstIndex)*sizeof(GLuint)),base);
        else glDrawArrays(GL_PATCHES,first,count);
        glEndTransformFeedback();
        glEndQuery(GL_TRANSFORM_FEEDBACK_PRIMITIVES_WRITTEN);
        if(!discard)glDisable(GL_RASTERIZER_DISCARD);
        glPatchParameteri(GL_PATCH_VERTICES,patch);
        glGetQueryObjectuiv(query,GL_QUERY_RESULT,&written);
        glDeleteQueries(1,&query);
    }
    glBindBufferBase(GL_TRANSFORM_FEEDBACK_BUFFER,0,0);
    glUseProgram(previous);
    glBindTexture(GL_TEXTURE_2D,oldTexture);glBindSampler(0,oldSampler);
    if(nativeGL){
        glActiveTexture(unit);
        glBindTransformFeedback(GL_TRANSFORM_FEEDBACK,previousFeedback);
        glBindBuffer(GL_TRANSFORM_FEEDBACK_BUFFER,previousBuffer);
        glDeleteTransformFeedbacks(1,&feedback);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER,previousTarget);
        glDeleteFramebuffers(1,&target);
    }
    std::fprintf(stderr,"Relief GPU patches %u -> %u triangles\n",count/3,written);
    return written*3*sizeof(MeshVertex)==bytes ? GLsizei(written*3) : 0;
}
}
#endif

// The cache owns only the interleaved generated streams. Limit the total
// independently of source mesh count and the number of material variants.
namespace {
constexpr std::size_t ReliefBudget = 24u*1024*1024;
constexpr unsigned ReliefMaxTriangles = 512;
constexpr std::size_t ReliefBytes(unsigned vertices,unsigned level){
    // Equal even outer and inner factors give 3*level^2/2 triangles per patch.
    return std::size_t(vertices)*(3*level*level/2)*sizeof(MeshVertex);
}
constexpr auto ReliefMaxStream=ReliefBytes(32*3,16);
static_assert(ReliefBytes(ReliefMaxTriangles*3,4)==ReliefMaxStream);
}
void Renderer::ReleaseRelief(const ReliefPatch& item){
    glDeleteBuffers(1,&item.buffer);
    m_reliefBytes-=item.bytes;
}
bool Renderer::ReserveRelief(std::size_t bytes){
    // Large streams cannot consume the tail reserved for coarse patches.
    const auto limit=bytes>1024u*1024?11u*1024*1024:ReliefBudget;
    if(m_reliefBytes+bytes<=limit)return true;
    // Reclaim stale levels in one sweep, keeping current and previous frames
    // pinned. A shadow draw cannot evict geometry required by its colour draw.
    if(m_render->reliefSweep!=m_reliefFrame){
        m_render->reliefSweep=m_reliefFrame;
        for(auto& mesh:m_meshes){
            auto& entries=mesh.relief;
            entries.erase(std::remove_if(entries.begin(),entries.end(),[&](const ReliefPatch& entry){
                if(entry.lastFrame+1>=m_reliefFrame)return false;
                ReleaseRelief(entry);
                return true;
            }),entries.end());
        }
    }
    return m_reliefBytes+bytes<=limit;
}

#if defined(JUDAS_VULKAN)
#include "vulkan/StaticTextureUpload.h"
#endif
void Renderer::PrepareMeshRelief(MeshHandle handle,const std::vector<MaterialBinding>& bindings){
#if !defined(__ANDROID__) && !defined(__EMSCRIPTEN__)
#if defined(JUDAS_VULKAN)
    // The non-streaming startup walk already resolves the resident mesh
    // and its material slots. Include ordinary materials before relief filters.
    if(JudasVulkan::Active()){
        auto* mesh=GetMesh(handle);
        if(!mesh)return;
        const MaterialBinding empty{};
        const size_t slots=std::max(size_t(1),mesh->primitives.size());
        for(size_t i=0;i<slots;++i){
            const auto& binding=i<bindings.size()?bindings[i]:empty;
            auto material=binding.handle;
            if(!material.IsValid() && !binding.explicitAsset && i<mesh->primitives.size()){
                const auto index=size_t(mesh->primitives[i].material);
                if(index<mesh->materials.size())material=mesh->materials[index];
            }
            const auto* gpu=ValidMaterial(material)?&m_materials[material.id]:nullptr;
            for(size_t map=0;map<6;++map){
                const bool replaced=map<binding.textureOverrides.size() && binding.textureOverrides[map];
                const auto t=replaced?binding.textures[map]:(gpu?gpu->textures[map]:TextureHandle{});
                if(ValidTexture(t))JudasVulkan::PrepareStaticTexture(m_textures[t.id].textureId);
            }
        }
    }
#endif
    // Bound speculative work. Preserve space for visible objects and
    // avoid loading additional levels into a busy cache.
    if(!m_reliefProgram || m_reliefBytes>=ReliefBudget/3)return;
    auto* g=GetMesh(handle);
    if(!g || g->mutableVertices || !g->restSkin.empty() || g->lods.size()>1 ||
       g->primitives.size()>1)return;
    // A splash discovery draw can already have cached one level. ResolveRelief
    // reuses exact matches and fills any missing retreat levels under budget.
    const auto binding=bindings.empty()?MaterialBinding{}:bindings.front();
    auto material=binding.handle;
    unsigned first=0,count=g->ebo?g->indexCount:g->vertexCount;
    if(!g->primitives.empty()){
        const auto& part=g->primitives.front();
        first=part.first;count=part.count;
        if(!binding.explicitAsset && !material.IsValid() && size_t(part.material)<g->materials.size())
            material=g->materials[part.material];
    }
    if(!ValidMaterial(material)||!count||count%3||count>3*ReliefMaxTriangles)return;
    const auto* m=&m_materials[material.id];
    if(m->definition.relief!=MaterialDefinition::Relief::Displacement ||
       m->definition.heightScale<=0 || m->definition.model!=MaterialModel::PBR || !ValidTexture(m->textures[5]))return;
    GLint previous=0;
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING,&previous);
    glBindVertexArray(g->vao);
    // The first retreat can stall just as much as the reveal, especially
    // when the backend has to flush for the primitive-count query.
    for(unsigned level=16;level>=2 && m_reliefBytes<ReliefBudget/3;){
        auto* patch=ResolveRelief(handle,g,m,binding.overrides,first,count,level);
        if(!patch)break;
        level=patch->level/2;
    }
    glBindVertexArray(previous);
#endif
}
#if !defined(__ANDROID__) && !defined(__EMSCRIPTEN__)
namespace {
using ReliefClock=std::chrono::steady_clock;
void ReliefTime(const char* stage,ReliefClock::time_point start){
    if(std::getenv("JUDAS_RELIEF_STATS"))
        std::fprintf(stderr,"Relief %s %.3f ms\n",stage,
            std::chrono::duration<double,std::milli>(ReliefClock::now()-start).count());
}
}
void Renderer::PrepareReliefProgram(const MaterialDefinition& def){
    if(m_reliefProgram || def.relief!=MaterialDefinition::Relief::Displacement ||
       def.heightScale<=0 || !m_capabilities.modernTier ||
       (JudasVulkan::Active() && !JudasVulkan::CanCapturePatches()))return;
    auto start=ReliefClock::now();
    m_reliefProgram=BuildReliefProgram();
    ReliefTime("shader",start);
}

Renderer::ReliefPatch* Renderer::ResolveRelief(MeshHandle mesh,GpuMesh* gpuMesh,const GpuMaterial* m,
        const MaterialOverride& o,unsigned first,unsigned count,unsigned level){
    ReliefPatch* patch=nullptr;
    const auto& def=m->definition;
    glm::vec4 uv(o.uvScale.value_or(def.uvScale),o.uvOffset.value_or(def.uvOffset));
    if(def.flipV){uv.y=-uv.y;uv.w=1-uv.w;}
    const GLuint tex=ResolveTexture(m->textures[5]);
    auto& cache=gpuMesh->relief;
    // A denser source already supplies some of the needed detail.
    while(level && ReliefBytes(count,level)>ReliefMaxStream)level/=2;
    auto compatible=[&](const ReliefPatch& item){
        return item.texture==tex && item.sampler==m->samplers[5] && item.scale==def.heightScale &&
               item.uv==uv && item.first==first && item.inputCount==count;
    };
    for(;level>=2;level/=2){
        for(auto& item:cache){
            if(item.level==level && compatible(item)){
                item.lastFrame=m_reliefFrame;
                patch=&item;
                break;
            }
        }
        if(patch)break;
        if(!gpuMesh->boundary){
            // Weld by position so duplicated indices at UV seams do not
            // create internal walls. A bit identifies the opposite vertex.
            MeshData data;
            if(gpuMesh->vertexCount>65536 || !ReadMeshForDiagnostics(mesh,data))break;
            const bool indexed=!data.indices.empty();
            if(size_t(first)+count>(indexed?data.indices.size():data.vertices.size()))break;
            auto boundary=std::make_shared<GpuMesh::Boundary>();
            using Point=std::array<float,3>;
            using Edge=std::pair<Point,Point>;
            std::map<Edge,unsigned> uses;
            std::vector<Edge> edges(count);
            for(unsigned i=0;i<count;i+=3){
                Point points[3];
                for(unsigned j=0;j<3;++j){
                    auto index=indexed?data.indices[first+i+j]:first+i+j;
                    if(index>=data.vertices.size())return nullptr;
                    auto v=data.vertices[index].position;
                    points[j]={v.x,v.y,v.z};
                }
                for(unsigned j=0;j<3;++j){
                    edges[i+j]=std::minmax(points[(j+1)%3],points[(j+2)%3]);
                    ++uses[edges[i+j]];
                }
            }
            for(unsigned i=0;i<count;i+=3){
                unsigned mask=0;
                for(unsigned j=0;j<3;++j)if(uses[edges[i+j]]==1)mask|=1u<<j;
                boundary->edges[i/3]=float(mask);
                if(mask)++boundary->faces;
            }
            gpuMesh->boundary=std::move(boundary);
        }
        // Three strips of two triangles per segment on each rim patch.
        const auto bytes=ReliefBytes(count,level)+gpuMesh->boundary->faces*18u*level*sizeof(MeshVertex);
        if(!ReserveRelief(bytes))continue;
        PrepareReliefProgram(def);
        if(!m_reliefProgram)break;
        auto start=ReliefClock::now();
        ReliefPatch entry;
        entry.texture=tex;entry.sampler=m->samplers[5];entry.uv=uv;
        entry.first=first;entry.inputCount=count;entry.scale=def.heightScale;
        entry.level=level;entry.bytes=bytes;entry.lastFrame=m_reliefFrame;
        entry.count=CaptureRelief(m_reliefProgram,entry.buffer,tex,entry.sampler,uv,
            def.heightScale,first,count,gpuMesh->firstIndex,gpuMesh->baseVertex,gpuMesh->ebo!=0,level,bytes,gpuMesh->boundary->edges.data());
        ReliefTime("capture",start);
        if(!entry.count){glDeleteBuffers(1,&entry.buffer);break;}
        m_reliefBytes+=bytes;
        m_reliefPeak=std::max(m_reliefPeak,m_reliefBytes);
        if(std::getenv("JUDAS_RELIEF_STATS"))
            std::fprintf(stderr,"Relief level %u bytes %zu peak %zu\n",level,m_reliefBytes,m_reliefPeak);
        patch=&cache.emplace_back(entry);
        break;
    }
    // Under pressure reuse an existing finer stream instead of
    // flattening the surface just because its coarse level is absent.
    if(!patch){
        for(auto& item:cache)
            if(compatible(item) && (!patch || item.level<patch->level))patch=&item;
        if(patch)patch->lastFrame=m_reliefFrame;
        else if(std::getenv("JUDAS_RELIEF_STATS"))std::fprintf(stderr,"Relief flat fallback\n");
    }
    return patch;
}
#endif
