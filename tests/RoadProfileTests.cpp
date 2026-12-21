#include "editor/RoadGeometry.h"
#include <cassert>
#include <iostream>

int main(){
    using namespace RoadSpline;
    Profile p;
    p.model="cabinet";
    p.trim="stone";
    p.walk=1.7f;
    std::istringstream in(ProfileText(p));
    Profile copy;
    assert(ReadProfile(in,copy) && ProfileText(copy)==ProfileText(p));
    std::istringstream invalid("JudasProfile 1 9");
    assert(!ReadProfile(invalid,copy));
    p=Profile{};
    Bend b;
    std::string error;
    const std::vector<glm::vec3> line={{0,0,0},{0,0,-12}};
    for(int kind=0;kind<5;++kind){
        p.kind=kind;
        p.spacing=.6f;
        assert(Generate(line,p.width,b,error,false,&p));
        assert((b.visual.primitives.size()==std::array<unsigned,5>{7,5,11,1,8}[kind]));
        assert(b.surface.indices.size()==6*(b.rows.size()-1));
        if(kind==Profile::Rail){
            auto primitive=b.visual.primitives.back();
            assert(primitive.count==20*36);
            auto first=b.visual.indices[primitive.first];
            for(int j=0;j<20;++j)
                assert(std::abs(b.visual.vertices[first+24*j].position.z+.6f*j)<.12f);
        }
    }
    p.kind=Profile::Highway;
    p.width=14;
    p.walk=1.5f;
    std::vector<Section> keys(8);
    keys[1]={1.2f,10};
    assert(Generate({{0,0,25},{17.68f,0,17.68f},{25,0,0},{17.68f,0,-17.68f},{0,0,-25},{-17.68f,0,-17.68f},{-25,0,0},{-17.68f,0,17.68f}},14,b,error,false,&p,true,keys));
    size_t n=b.rows.size();
    assert(b.rows.front().center==b.rows.back().center);
    assert(b.rows.front().right==b.rows.back().right);
    assert(b.surface.indices.size()==5*6*(n-1));
    bool banked=false;
    for(auto& row:b.rows)if(row.scale==1.2f && row.right.y>.17f)banked=true;
    assert(banked);
    for(size_t i=0;i<b.surface.vertices.size();i+=2*n)
        assert(b.surface.vertices[i].position==b.surface.vertices[i+2*n-2].position);
    assert(!Generate(line,14,b,error,false,&p,true));
    assert(!Generate({{0,0,0},{0,0,0}},14,b,error,false,&p));
    std::cout<<"Profile geometry passed\n";
}
