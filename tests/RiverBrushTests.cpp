#include "editor/RiverBrush.h"
#include <cassert>
#include <iostream>
int main(){
    using namespace LakeBrush;
    Draft d;
    d.points={{-4,24},{2,12},{2,-12},{8,-24}};
    d.bank=3;d.depth=3;d.current=3.2f;
    std::string error;
    std::vector<Reach> r;
    assert(Ribbon(d,{},r,error));
    std::vector<BasicWaterInstance> waters;
    for(auto& item:r)waters.push_back({item.water,item.center});
    struct Tile {
        unsigned samplesX=65,samplesZ=65;
        float spacing=1;
        std::vector<float> heights=std::vector<float>(65*65,1);
    } source;
    assert(Channel(d,{},source,r,error));
    for(int z=-15;z<=15;++z)assert(source.heights[(32+z)*65+34]<-2.9f);
    assert(source.heights[32*65+48]==1);
    for(auto p:Curve(d)){
        auto s=SampleBasicWater(waters,{p.x,-1,p.y},{0,1,0},.1f,.01f);
        if(!s.immersion)std::cerr<<"gap at "<<p.x<<","<<p.y<<"\n";
        assert(s.immersion==1 && std::abs(glm::length(s.velocity)-3.2f)<.001f);
    }
    d.points={{0,1},{0,1}};
    r.clear();assert(!Ribbon(d,{},r,error));
    d.points={{0,0},{0,10},{0,0}};
    r.clear();assert(!Ribbon(d,{},r,error));
}
