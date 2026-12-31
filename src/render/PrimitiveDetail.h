#pragma once
#include "../MeshData.h"
#include <algorithm>
#include <cmath>

// Only the upload copy gets lower-detail indices. Collision cooking, asset
// fingerprints, CPU picking and full-detail meshes retain the source surface.
namespace JudasRender::PrimitiveDetail {
constexpr float pi=3.14159265358979323846f;

// The original twelve triangles in face-local UV order. Each hard edge
// splits normal and tangent frames, each diagonal shares both corners.
inline MeshData cube() {
    struct Face { glm::vec3 normal, tangent; unsigned order[6]; };
    const Face faces[]={
        {{0,0,-1},{-1,0,0},{1,3,0,3,1,2}},
        {{0,0, 1},{ 1,0,0},{0,1,2,2,3,0}},
        {{-1,0,0},{0,0, 1},{2,3,0,0,1,2}},
        {{ 1,0,0},{0,0,-1},{3,1,2,1,3,0}},
        {{0,-1,0},{1,0,0},{0,1,2,2,3,0}},
        {{0, 1,0},{1,0,0},{3,1,2,1,3,0}}
    };
    const glm::vec2 corners[]={{0,0},{1,0},{1,1},{0,1}};
    MeshData m;
    for(const auto& face:faces){
        const auto start=uint32_t(m.vertices.size());
        const auto up=glm::cross(face.normal,face.tangent);
        for(auto uv:corners){
            MeshVertex v;
            v.normal=face.normal;
            v.uv=uv;
            v.tangent={face.tangent,1};
            v.position=.5f*face.normal+(uv.x-.5f)*face.tangent+(uv.y-.5f)*up;
            m.vertices.push_back(v);
        }
        for(auto i:face.order)m.indices.push_back(start+i);
    }
    return m;
}

inline void level(MeshData& m,float error,std::vector<uint32_t> indices) {
    const unsigned first=unsigned(m.indices.size()+m.lodIndices.size());
    const unsigned count=unsigned(indices.size());
    MeshLod lod{error,first,count,{{first,count,-1}}};
    m.lods.push_back(lod);
    if(first==0) {
        m.primitives=lod.primitives;
        m.indices=std::move(indices);
    } else m.lodIndices.insert(m.lodIndices.end(),indices.begin(),indices.end());
}

// Latitude and longitude strides divide the full grid. Retain a separate
// seam and one pole tangent per wedge, but never emit a collapsed triangle.
inline MeshData sphere(bool upper=false) {
    const unsigned n=upper?16:24;
    const unsigned rows=upper?8:16;
    MeshData m;
    for(unsigned y=0;y<=rows;++y) {
        const float theta=pi*y/16.f;
        const float r=(y==0||y==16)?0.f:std::sin(theta);
        for(unsigned x=0;x<=n;++x) {
            const float phi=(x%n)*2.f*pi/n;
            const float c=std::cos(phi),s=std::sin(phi);
            MeshVertex v;
            v.position=v.normal={r*c,y==8?0.f:std::cos(theta),r*s};
            v.uv={float(x)/n,1.f-y/16.f};
            v.tangent={-s,0,c,-1};
            m.vertices.push_back(v);
        }
    }
    for(auto [dy,dx]:{std::pair{1u,1u},{2u,1u},{2u,2u},{4u,3u}}) {
        if(upper && dx==3)break;
        std::vector<uint32_t> idx;
        for(unsigned y=0;y<rows;y+=dy)for(unsigned x=0;x<n;x+=dx){
            const unsigned a=y*(n+1)+x,b=a+dy*(n+1);
            if(y+dy!=16)idx.insert(idx.end(),{a,b+dx,b});
            if(y!=0)idx.insert(idx.end(),{a,a+dx,b+dx});
        }
        // Sagitta along each of the two circular parameters bounds the
        // radial deficit, including the diagonal of each spherical cell.
        const float error=dx==1&&dy==1?0.f:1.f-std::cos(pi*dy/32)*std::cos(pi*dx/n);
        level(m,error,std::move(idx));
    }
    return m;
}

// Unit tube for compound visuals. Split cap vertices preserve the hard rim.
inline MeshData tube(bool capped) {
    MeshData m;
    for(int row=0;row<(capped?4:2);++row)for(unsigned j=0;j<=16;++j){
        const float phi=(j%16)*pi/8,c=std::cos(phi),s=std::sin(phi);
        const float y=(row%2)?1.f:-1.f;
        MeshVertex v;
        v.position={c,y,s};
        v.normal=row<2?glm::vec3(c,0,s):glm::vec3(0,y,0);
        v.uv=row<2?glm::vec2(j/16.f,(y+1)*.5f):glm::vec2(c+1,1-y*s)*.5f;
        v.tangent=row<2?glm::vec4(-s,0,c,-1):glm::vec4(1,0,0,1);
        m.vertices.push_back(v);
    }
    if(capped)for(float y:{-1.f,1.f}){
        MeshVertex v;
        v.position={0,y,0};v.normal=v.position;v.uv={.5f,.5f};
        m.vertices.push_back(v);
    }
    for(unsigned step:{1u,2u,4u}) {
        std::vector<uint32_t> idx;
        for(unsigned i=0;i<16;i+=step) {
            const unsigned j=i+step;
            idx.insert(idx.end(),{i,i+17,j+17,i,j+17,j});
            if(capped)idx.insert(idx.end(),{68,34+i,34+j,69,51+j,51+i});
        }
        level(m,step==1?0.f:1-std::cos(step*pi/16),std::move(idx));
    }
    return m;
}

// Preserve the exact ordering and source IDs of the v1 editor generator.
inline std::vector<uint32_t> rings(unsigned count,unsigned step) {
    std::vector<uint32_t> idx;
    for(unsigned row=0;row<=count;++row)for(unsigned x=0;x<16;x+=step) {
        const unsigned k=(x+step)%16,hi=1+16*row,lo=hi-16;
        if(row==0)idx.insert(idx.end(),{0,hi+x,hi+k});
        else if(row==count)idx.insert(idx.end(),{lo+x,hi,lo+k});
        else idx.insert(idx.end(),{lo+x,hi+x,hi+k,lo+x,hi+k,lo+k});
    }
    return idx;
}

// Only the original, single-finish, untextured radial topology is eligible.
// Reject even a single edited rim, split attribute or remapped triangle.
inline bool generated(const MeshData& src,MeshData& out) {
    if((src.indices.size()!=192 && src.indices.size()!=576) ||
       src.vertices.size()!=src.sourceVertexIds.size() || !src.primitives.empty() ||
       !src.materials.empty() || src.skeletal || !src.lods.empty() || !src.lodIndices.empty())return false;
    const unsigned rows=src.indices.size()==192?2:6;
    auto base=rings(rows,1);
    std::vector<MeshVertex> vertices(rows*16+2);
    std::vector<bool> seen(vertices.size());
    for(unsigned i=0;i<base.size();++i) {
        const unsigned v=src.indices[i],j=base[i];
        if(v>=src.vertices.size()||src.sourceVertexIds[v]!=j)return false;
        const auto& a=src.vertices[v];
        auto& b=vertices[j];
        if(seen[j]&&(a.position!=b.position||a.normal!=b.normal||a.uv!=b.uv||
                     a.uv1!=b.uv1||a.tangent!=b.tangent))return false;
        if(a.uv!=glm::vec2(0)||a.uv1!=glm::vec2(0)||a.normal!=glm::vec3(0,1,0))return false;
        b=a;seen[j]=true;
    }
    const float h=vertices.back().position.y;
    if(!(h>0)||vertices.front().position!=glm::vec3(0,-h,0)||
       vertices.back().position!=glm::vec3(0,h,0))return false;
    float radius=0;
    for(unsigned i=0;i<rows;++i) {
        const auto a=vertices[1+i*16].position;
        if(!(a.x>0)||a.y < -h || a.y>h || (i&&a.y<=vertices[1+(i-1)*16].position.y))return false;
        radius=std::max(radius,a.x);
        for(unsigned j=0;j<16;++j) {
            const float angle=j*pi/8;
            const glm::vec3 expected(a.x*std::cos(angle),a.y,a.x*std::sin(angle));
            if(glm::length(vertices[1+i*16+j].position-expected)>a.x*1e-6f)return false;
        }
    }
    if(rows==6){
        if(h!=1.f)return false;
        for(unsigned j=0;j<6;++j){
            const float theta=(int(j)-(j<3?2:3))*pi/6;
            const auto& p=vertices[1+16*j].position;
            if(std::abs(p.x-.5f*std::cos(theta))>1e-6f||
               std::abs(p.y-(j<3?-.5f:.5f)-.5f*std::sin(theta))>1e-6f)return false;
        }
    }
    if(rows==2 && (vertices[1].position.y!=-h||vertices[17].position.y!=h||
                   vertices[1].position.x!=vertices[17].position.x))return false;
    // The v1 OBJ has no vn records. Only after verifying its exact topology
    // replace the loader's +Y fallback, without touching picking or cooked data.
    vertices.front().normal={0,-1,0};
    for(unsigned i=0;i<rows;++i)for(unsigned j=0;j<16;++j) {
        auto& v=vertices[1+16*i+j];
        const float centre=rows==2?v.position.y:(i<3?-.5f:.5f);
        v.normal=glm::normalize(v.position-glm::vec3(0,centre,0));
        v.tangent={glm::normalize(glm::vec3(-v.position.z,0,v.position.x)),-1};
    }
    // A cylinder needs two normals at each rim. Keep the original sleeve
    // indices and remap only the bottom and top fans at every detail level.
    constexpr unsigned sides=16, capOffset=1+2*sides;
    if(rows==2)for(unsigned i=1;i<=2*sides;++i) {
        auto cap=vertices[i];
        cap.normal={0,i<=sides?-1.f:1.f,0};
        cap.tangent={1,0,0,1};
        vertices.push_back(cap);
    }
    out.vertices=std::move(vertices);
    for(unsigned step:{1u,2u,4u}) {
        auto indices=step==1?std::move(base):rings(rows,step);
        if(rows==2) {
            const unsigned fan=3*(sides/step);
            for(unsigned i=0;i<fan;i+=3) {
                indices[i+1]+=capOffset;
                indices[i+2]+=capOffset;
                const auto top=indices.size()-fan+i;
                indices[top]+=capOffset;
                indices[top+2]+=capOffset;
            }
        }
        level(out,step==1?0.f:radius*(1-std::cos(step*pi/16)),std::move(indices));
    }
    return true;
}

// Bound homogeneous projection over the entire transformed local bounding
// ball. Any possible eye-plane crossing or invalid extent keeps base detail.
inline float pixelsPerUnit(const glm::mat4& clip,glm::vec3 center,float radius,
                           float scale,float width,float height) {
    const auto rows=glm::transpose(clip);
    const auto p=clip*glm::vec4(center,1);
    const float dw=glm::length(glm::vec3(rows[3]));
    const float w=p.w-radius*dw;
    if(!(w>1e-5f && width>0 && height>0))return INFINITY;
    auto bound=[&](int axis,float extent){
        const float d=glm::length(glm::vec3(rows[axis]));
        return .5f*extent*(d+dw*(std::abs(p[axis])+radius*d)/w)/w;
    };
    return scale*std::max(bound(0,width),bound(1,height));
}

inline unsigned choose(const std::vector<MeshLod>& levels,float pixels,float tolerance,unsigned last){
    unsigned best=0;
    if(tolerance>0 && pixels>0 && std::isfinite(pixels))
        for(unsigned i=1;i<levels.size();++i)
            if(levels[i].error*pixels<=tolerance*(last>=i?1.f:.82f))best=i;
    return best;
}
} // namespace JudasRender::PrimitiveDetail
