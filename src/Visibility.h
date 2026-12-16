#pragma once
#include <array>
#include <limits>
#include <glm/glm.hpp>

// Counts candidate selection before object sampling. A leaf test is only
// a bounds test. Visited owners go on to the ordinary presentation path.
struct StaticTraversalStats {
    unsigned inputs=0, visited=0, leafTests=0, branchesRejected=0;
    // Geometry pass totals include dynamic owners alongside the statics.
    unsigned visible=0, draws=0, triangles=0;
};

// Presentation bounds only. Invalid/unknown bounds fail open.
struct VisualBounds {
    glm::vec3 min{std::numeric_limits<float>::infinity()};
    glm::vec3 max{-std::numeric_limits<float>::infinity()};
    void Include(glm::vec3 p) { min=glm::min(min,p); max=glm::max(max,p); }
    bool Valid() const { return min.x<=max.x && min.y<=max.y && min.z<=max.z; }
};
inline VisualBounds TransformBounds(const VisualBounds& b,const glm::mat4& m) {
    if(!b.Valid())return {};
    // The extrema of an affine row are the sum of each axis' extrema.
    // Keep the same expression grouping as GLM's corner transform.
    const auto x0=glm::vec3(m[0])*b.min.x, x1=glm::vec3(m[0])*b.max.x;
    const auto y0=glm::vec3(m[1])*b.min.y, y1=glm::vec3(m[1])*b.max.y;
    const auto z0=glm::vec3(m[2])*b.min.z, z1=glm::vec3(m[2])*b.max.z;
    const auto translation=glm::vec3(m[3]);
    return {
        (glm::min(x0,x1)+glm::min(y0,y1))+(glm::min(z0,z1)+translation),
        (glm::max(x0,x1)+glm::max(y0,y1))+(glm::max(z0,z1)+translation)
    };
}
class Frustum {
public:
    explicit Frustum(const glm::mat4& clip=glm::mat4(1)) {
        const auto t=glm::transpose(clip);
        for(int i=0;i<3;++i){planes[2*i]=t[3]+t[i];planes[2*i+1]=t[3]-t[i];}
        for(auto& p:planes){float n=glm::length(glm::vec3(p));if(n>0)p/=n;}
    }
    bool IsVisible(const VisualBounds& b)const {
        if(!b.Valid())return true;
        for(auto p:planes){glm::vec3 v(p.x>=0?b.max.x:b.min.x,p.y>=0?b.max.y:b.min.y,p.z>=0?b.max.z:b.min.z);
            // Conservative float margin; not a scene-dependent threshold.
            float margin=32*std::numeric_limits<float>::epsilon()*(1+glm::dot(glm::abs(glm::vec3(p)),glm::abs(v))+std::abs(p.w));
            if(glm::dot(glm::vec3(p),v)+p.w < -margin)return false;}
        return true;
    }
private: std::array<glm::vec4,6> planes;
};
