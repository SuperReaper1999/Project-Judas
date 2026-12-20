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
in Control { vec3 p,n; vec2 uv,secondary; vec4 tangent; } v[];
out PatchData { vec3 p,n; vec2 uv,secondary; vec4 tangent; } c[];
void main(){
    c[gl_InvocationID].p=v[gl_InvocationID].p;
    c[gl_InvocationID].n=v[gl_InvocationID].n;
    c[gl_InvocationID].uv=v[gl_InvocationID].uv;
    c[gl_InvocationID].secondary=v[gl_InvocationID].secondary;
    c[gl_InvocationID].tangent=v[gl_InvocationID].tangent;
    if(gl_InvocationID==0){
        gl_TessLevelInner[0]=detail;
        gl_TessLevelOuter[0]=gl_TessLevelOuter[1]=gl_TessLevelOuter[2]=detail;
    }
}
)";
    const char* evaluation=R"(#version 450 core
layout(triangles,equal_spacing,ccw) in;
in PatchData { vec3 p,n; vec2 uv,secondary; vec4 tangent; } c[];
uniform sampler2D heights;
uniform vec4 transformUV;
uniform float amplitude;
out vec3 position,normal;
out vec2 uv,secondary;
out vec4 tangent;
#define INTERP(f) (c[0].f*gl_TessCoord.x+c[1].f*gl_TessCoord.y+c[2].f*gl_TessCoord.z)
void main(){
    uv=INTERP(uv); secondary=INTERP(secondary);
    tangent=INTERP(tangent); normal=normalize(INTERP(n));
    float h=textureLod(heights,uv*transformUV.xy+transformUV.zw,0.0).r;
    position=INTERP(p)+normal*(amplitude*h);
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
                      GLuint firstIndex,GLint base,bool indexed,unsigned level,std::size_t bytes){
    static_assert(sizeof(MeshVertex)==14*sizeof(float));
    GLint previous=0,patch=0,oldTexture=0,oldSampler=0;
    glGetIntegerv(GL_CURRENT_PROGRAM,&previous);
    if(!JudasVulkan::Active())glGetIntegerv(GL_PATCH_VERTICES,&patch);
    glActiveTexture(GL_TEXTURE0);
    glGetIntegerv(GL_TEXTURE_BINDING_2D,&oldTexture);
    glGetIntegerv(GL_SAMPLER_BINDING,&oldSampler);
    glBindTexture(GL_TEXTURE_2D,texture);glBindSampler(0,sampler);
    glUseProgram(program);
    glUniform4fv(glGetUniformLocation(program,"transformUV"),1,glm::value_ptr(uv));
    glUniform1f(glGetUniformLocation(program,"amplitude"),scale);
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
        glDisable(GL_RASTERIZER_DISCARD);
        glPatchParameteri(GL_PATCH_VERTICES,patch);
        glGetQueryObjectuiv(query,GL_QUERY_RESULT,&written);
        glDeleteQueries(1,&query);
    }
    glBindBufferBase(GL_TRANSFORM_FEEDBACK_BUFFER,0,0);
    glUseProgram(previous);
    glBindTexture(GL_TEXTURE_2D,oldTexture);glBindSampler(0,oldSampler);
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
    const auto limit=bytes>ReliefBytes(ReliefMaxTriangles*3,2)?14u*1024*1024:ReliefBudget;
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
