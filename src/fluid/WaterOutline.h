#pragma once
#include <glm/glm.hpp>
#include <algorithm>
#include <vector>

namespace JudasWater {
using Outline=std::vector<glm::vec2>;

inline float Turn(glm::vec2 a,glm::vec2 b,glm::vec2 c){
    auto u=b-a,v=c-a;
    return u.x*v.y-u.y*v.x;
}

// Authored preview only. Keep existing convex fans and bank strips when
// valid. A concave fork cannot be filled by either rule in general.
inline std::vector<Outline> PreviewPatches(const Outline& loop){
    std::vector<Outline> result;
    auto convex=[](const Outline& ring){
        const auto n=ring.size();
        for(size_t i=0;i<n;++i)
            if(Turn(ring[i],ring[(i+1)%n],ring[(i+2)%n])<=0)return false;
        return true;
    };
    const auto n=loop.size();
    if(n<3 || n>64)return {};
    if(n%2 && convex(loop))return {loop};
    if(n%2==0){
        for(size_t i=0;i+1<n/2;++i){
            result.push_back({loop[i],loop[i+1],loop[n-2-i],loop[n-1-i]});
            if(!convex(result.back()))break;
        }
        if(result.size()==n/2-1 && convex(result.back()))return result;
        result.clear();
    }
    auto ring=loop;
    while(ring.size()>3){
        const auto count=ring.size();
        for(size_t i=0;i<count;++i){
            auto a=ring[(i+count-1)%count],b=ring[i],c=ring[(i+1)%count];
            if(Turn(a,b,c)<=0)continue;
            if(std::any_of(ring.begin(),ring.end(),[&](glm::vec2 p){
                return p!=a && p!=b && p!=c && Turn(a,b,p)>=0 && Turn(b,c,p)>=0 && Turn(c,a,p)>=0;
            }))continue;
            result.push_back({a,b,c});
            ring.erase(ring.begin()+i);
            break;
        }
        if(ring.size()==count)return {};
    }
    if(!convex(ring))return {};
    result.push_back(ring);
    return result;
}
}
