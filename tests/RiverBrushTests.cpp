#include "editor/RiverBrush.h"
#include <cassert>
#include <iostream>
#include "fluid/WaterOutline.h"

static void CheckOutline(const std::vector<LakeBrush::Reach>& reaches,size_t edges){
    using namespace JudasWater;
    Outline loop;
    assert(JoinedOutline(reaches,loop) && loop.size()==edges);
    const auto preview=PreviewPatches(loop);
    auto area=[](const Outline& p){
        double total=0;
        for(size_t i=1;i+1<p.size();++i)total+=Turn(p[0],p[i],p[i+1])*.5;
        return total;
    };
    double expected=0,drawn=0;
    for(const auto& r:reaches)expected+=area(r.water.footprint);
    for(const auto& p:preview){
        for(size_t i=0;i<p.size();++i)assert(Turn(p[i],p[(i+1)%p.size()],p[(i+2)%p.size()])>0);
        drawn+=area(p);
    }
    assert(std::abs(area(loop)-expected)<.001 && std::abs(drawn-expected)<.001);
    auto contains=[](const Outline& p,glm::vec2 q){
        bool inside=false;
        for(size_t i=0;i<p.size();++i){
            auto a=p[i],b=p[(i+1)%p.size()];
            if((a.y>q.y)!=(b.y>q.y) && q.x<a.x+(q.y-a.y)*(b.x-a.x)/(b.y-a.y))inside=!inside;
        }
        return inside;
    };
    for(int x=-32;x<=32;++x)for(int z=-40;z<=40;++z){
        glm::vec2 q{x+.379f,z+.421f};
        int patches=0,faces=0;
        for(const auto& r:reaches)patches+=contains(r.water.footprint,q-glm::vec2(r.center.x,r.center.z));
        for(const auto& p:preview)faces+=contains(p,q);
        assert(patches==int(contains(loop,q)) && faces==patches);
    }
    auto broken=reaches;
    broken.front().center.x+=.5f;
    assert(!JoinedOutline(broken,loop));
}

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
    d.confluence=true;
    d.points={{-20,20},{20,20},{0,0},{0,-24}};
    assert(Ribbon(d,{},r,error) && r.size()==4);
    CheckOutline(r,9);
    Tile fork;
    assert(Channel(d,{},fork,r,error));
    assert(fork.heights[32*65+32]==-3);
    assert(fork.heights[48*65+32]==1);
    waters.clear();
    for(auto& reach:r){
        BasicWaterSettings decoded;
        auto text=EncodeBasicWater(reach.water);
        assert(DecodeBasicWater(text,decoded,error) && EncodeBasicWater(decoded)==text);
        waters.push_back({decoded,reach.center});
    }
    // Probe every internal edge in both orders, including just inside each side.
    for(int k=0;k<3;++k){
        const auto& arm=r[k].water;
        auto n=glm::vec2(arm.EdgePlane(3));
        for(int j=1;j<10;++j){
            auto mid=glm::mix(arm.footprint[0],arm.footprint[3],j*.1f);
            for(float offset:{-.001f,0.f,.001f}){
                auto p=mid+n*offset;
                auto sample=[&]{return SampleBasicWater(waters,{p.x,-1,p.y},{0,1,0},.1f,.01f);};
                auto a=sample();
                std::reverse(waters.begin(),waters.end());
                auto b=sample();
                assert(a.immersion==1 && b.immersion==1 && glm::distance(a.velocity,b.velocity)<.001f);
                assert(glm::distance(a.velocity,glm::vec3(0,0,-3.2f))<.001f);
            }
        }
    }
    for(float sign:{-1.f,1.f}){
        glm::vec3 last{};
        for(int j=1200;j>=0;--j){
            float t=j*.01f;
            auto a=SampleBasicWater(waters,{sign*t,-1,t},{0,1,0},.1f,.01f);
            assert(a.immersion==1 && a.velocity.z<0 && glm::length(a.velocity)<=3.201f);
            if(j<1200)assert(glm::distance(last,a.velocity)<.02f);
            last=a.velocity;
        }
    }
    d.points[1]=d.points[0];assert(!Ribbon(d,{},r,error));
    // The connector is bounded by two open mouths, never an end cap.
    d.linked=true;
    d.points={{-24,22},{-2,32},{-8,14},{0,0},{20,10},{0,-38}};
    d.width=10;d.bank=2;d.current=5;
    assert(Ribbon(d,{},r,error) && r.size()==7 && r[3].internalEnd);
    CheckOutline(r,14);
    waters.clear();
    for(const auto& item:r)waters.push_back({item.water,item.center});
    for(int k:{0,1,3,4,5}){
        const auto& arm=r[k];
        for(int edge:{1,3}){
            if(edge==1 && !arm.internalEnd)continue;
            const auto& poly=arm.water.footprint;
            for(int j=1;j<10;++j){
                auto p=glm::mix(poly[edge],poly[(edge+1)%4],j*.1f);
                auto at=arm.center+glm::vec3(p.x,-1,p.y);
                auto sample=[&]{return SampleBasicWater(waters,at,{0,1,0},.1f,.01f);};
                const auto a=sample();
                std::reverse(waters.begin(),waters.end());
                const auto b=sample();
                assert(a.immersion==1 && b.immersion==1 && glm::distance(a.velocity,b.velocity)<.001f);
                if(j==5)assert(ConfluenceDistance(r,glm::vec2(at.x,at.z)-d.points[2])>d.bank);
            }
        }
    }
    // A change of orientation must preserve semantic slots.
    for(auto& p:d.points)p=-p;
    assert(Ribbon(d,{},r,error));
    assert(r[3].internalEnd && r[0].water.flow.x<0 && r[5].water.flow.z>0);
    d.points[3]=d.points[2];
    assert(!Ribbon(d,{},r,error));
    d.linked=false;
    d.confluence=false;
    d.points={{0,1},{0,1}};
    r.clear();assert(!Ribbon(d,{},r,error));
    d.points={{0,0},{0,10},{0,0}};
    r.clear();assert(!Ribbon(d,{},r,error));
}
