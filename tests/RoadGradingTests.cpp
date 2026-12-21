#include "editor/RoadGrading.h"
#include <cassert>
#include <iostream>

int main(){
    using namespace RoadSpline;
    Profile p;
    p.width=6;
    std::string error;
    TerrainV2::Source source;
    source.samplesX=source.samplesZ=65;
    source.spacing=1;
    source.heights.resize(65*65);
    auto at=[](int x,int z){return (z+32)*65+(x+32);};
    for(int x=-32;x<=32;++x)for(int z=-32;z<=32;++z)
        source.heights[at(x,z)]=x*.1f;
    TerrainV2::Edit culvert;
    culvert.point={0,-1,17};
    culvert.radius=1;
    source.edits.push_back(culvert);
    auto before=source.heights;
    Bend bend;
    std::vector<Section> keys(4);
    keys[1].bridge=true;
    assert(Generate({{0,0,24},{0,0,8},{0,0,-8},{0,0,-24}},6,bend,error,true,&p,false,keys));
    Earthworks stats;
    assert(Grade(source,bend,p,4,.1f,stats,error));
    assert(stats.cut && stats.fill);
    for(int x=-32;x<=32;++x)
        assert(source.heights[at(x,0)]==before[at(x,0)]);
    assert(source.heights[at(0,17)]==before[at(0,17)]);
    assert(source.heights[at(0,-16)]==-.1f);
    assert(source.heights[at(9,-16)]==before[at(9,-16)]);
    assert(std::abs(source.heights[at(6,-16)]-.25f)<1e-5f);
    for(auto& k:keys){k.bank=10;k.bridge=false;}
    assert(Generate({{0,0,24},{0,0,8},{0,0,-8},{0,0,-24}},6,bend,error,true,&p,false,keys));
    assert(Grade(source,bend,p,0,.1f,stats,error));
    assert(std::abs(source.heights[at(2,0)]-(2*std::tan(glm::radians(10.f))-.1f))<1e-5f);
    std::cout<<"Cut, fill, shoulder, bridge, culvert and bank checks passed\n";
}
