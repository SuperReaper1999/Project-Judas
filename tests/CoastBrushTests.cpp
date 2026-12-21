#include "editor/CoastBrush.h"
#include <cassert>
#include <glm/gtc/matrix_transform.hpp>

int main(){
    using namespace LakeBrush;
    struct Tile {
        unsigned samplesX=49,samplesZ=33;
        float spacing=1;
        std::vector<float> heights=std::vector<float>(49*33,1);
    };
    for(int edge=0;edge<4;++edge){
        Tile tile;
        Draft d;
        d.shape=Draft::Coastline;
        d.edge=edge;
        d.level=2;d.depth=3;d.bank=4;
        glm::vec2 origin(25,-13),sea=SeaDirection(edge),along(sea.y,-sea.x);
        glm::vec3 terrain(origin.x,1,origin.y);
        d.points={origin+along*11.f,origin+sea*2.f,origin-along*11.f};
        std::vector<Reach> reaches;
        std::string error;
        assert(Coast(d,terrain,tile,{},reaches,error) && reaches.size()==2);
        std::vector<BasicWaterInstance> water;
        for(auto& r:reaches)water.push_back({r.water,r.center});
        auto wet=[&](float offset){
            auto point=origin+sea*offset;
            return SampleBasicWater(water,{point.x,1,point.y},{0,1,0},.01f,.01f).immersion;
        };
        int end=edge<2?16:24;
        assert(!wet(1) && wet(3)==1 && wet(end)==1 && !wet(end+1));
        int stride=int(sea.x)+int(sea.y)*49;
        assert(tile.heights[16*49+24+2*stride]==1);
        assert(tile.heights[16*49+24+end*stride]==-2);
        assert(tile.heights[16*49+24-end*stride]==1);
        // A horizontal underwater ray crosses both sections in either order.
        for(float sign:{-1.f,1.f}){
            auto start=origin+sea*6.f+sign*along*30.f;
            auto eye=glm::vec3(start.x,1,start.y);
            auto view=glm::lookAt(eye,eye-sign*glm::vec3(along.x,0,along.y),glm::vec3(0,1,0));
            auto path=BasicWaterOpticalPaths(water,view,glm::perspective(1.f,1.f,.1f,80.f),1,1)[0];
            assert(std::abs(path.y-path.x-(edge<2?48.f:32.f))<.002f);
        }
        d.points[1]=d.points.front();
        assert(!Coast(d,terrain,tile,{},reaches,error));
    }
}
