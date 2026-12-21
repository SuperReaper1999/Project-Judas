#include "CollisionAsset.h"
#include "editor/RoadJunction.h"
#include <cassert>
#include <iostream>
#include <set>

using namespace RoadSpline;

// Require a driving triangle below every movement, including between waypoints.
static bool supported(const MeshData& m,glm::vec3 p){
    auto side=[](glm::vec3 a,glm::vec3 b,glm::vec3 q){
        return glm::cross(b-a,q-a).y;
    };
    for(size_t i=0;i<m.indices.size();i+=3){
        auto a=m.vertices[m.indices[i]].position;
        auto b=m.vertices[m.indices[i+1]].position;
        auto c=m.vertices[m.indices[i+2]].position;
        if(a.y!=p.y || b.y!=p.y || c.y!=p.y)continue;
        if(side(a,b,p)>=-.0001f && side(b,c,p)>=-.0001f && side(c,a,p)>=-.0001f)return true;
    }
    return false;
}

int main(){
    for(int layout=Tee;layout<=Turnout;++layout){
        Draft d;
        d.layout=layout;
        d.kind=layout==Turnout?Profile::Rail:layout>=Merge?Profile::Single:Profile::Two;
        d.width=layout<Turnout && layout>=Merge?3.5f:layout==Turnout?3.f:7.f;
        d.spacing=.6f;
        d.points={{12,2,3},{24,2,-13}};
        Network g;
        Bend b;
        std::string why;
        assert(Junction(d,g,&b,why));
        CollisionAsset shape;
        if(!CookCollision(b.surface,{},shape,why)){std::cerr<<why<<"\n";return 1;}
        assert(g.ports.size()==(layout==Cross || layout==Circle?4:3));
        auto area=[](const MeshData& mesh,size_t start,size_t count){
            double result=0;
            for(size_t i=start;i<start+count;i+=3){
                auto a=mesh.vertices[mesh.indices[i]].position;
                auto b=mesh.vertices[mesh.indices[i+1]].position;
                auto c=mesh.vertices[mesh.indices[i+2]].position;
                if(a.y==2 && b.y==2 && c.y==2)result+=glm::cross(b-a,c-a).y*.5;
            }
            return result;
        };
        double deck=area(b.surface,0,b.surface.indices.size());
        double road=0,paint=0;
        for(auto& part:b.visual.primitives){
            if(part.material==0)road+=area(b.visual,part.first,part.count);
            if(part.material==1)paint+=area(b.visual,part.first,part.count);
        }
        assert(std::abs(deck-road-paint)<deck*1e-5);
        if(layout!=Turnout)assert(paint>0);
        std::set<std::pair<unsigned,unsigned>> pairs;
        for(const auto& m:g.moves){
            assert(pairs.emplace(m.from,m.to).second);
            assert(m.path.front()==g.ports[m.from].position);
            assert(m.path.back()==g.ports[m.to].position);
            for(size_t i=1;i<m.path.size();++i)
                for(int k=0;k<=16;++k)
                    assert(supported(b.surface,glm::mix(m.path[i-1],m.path[i],float(k)/16)));
            if(layout==Merge)assert(m.to==0);
            if(layout==Split)assert(m.from==0);
            if(layout==Turnout)assert(m.from==0 || m.to==0);
        }
        if(layout==Circle)assert(!supported(b.surface,d.points.front()));
        for(auto p:g.ports){
            Port other=p;
            other.outward=-p.outward;
            assert(Connectable(p,other));
            other.width+=1;
            assert(!Connectable(p,other));
            assert(!Connectable(p,p));
        }
        std::cout<<layouts[layout]<<": "<<pairs.size()<<" supported movements\n";
    }
}
