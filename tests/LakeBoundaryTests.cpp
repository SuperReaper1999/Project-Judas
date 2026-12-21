#include "BasicWater.h"
#include <glm/gtc/matrix_transform.hpp>
#include <cassert>

int main(){
    BasicWaterInstance water;
    auto& s=water.settings;
    s.halfExtents={2,2,2};
    s.waveAmplitude=0;
    BasicWaterSettings decoded;
    std::string error;
    auto roundTrip=[&]{
        assert(DecodeBasicWater(EncodeBasicWater(s),decoded,error));
        assert(decoded.footprint==s.footprint);
    };
    auto wet=[&](float x,float z){
        auto view=glm::lookAt(glm::vec3(x,3,z),glm::vec3(x,0,z),glm::vec3(0,0,-1));
        auto projection=glm::perspective(1.f,1.f,.1f,10.f);
        auto path=BasicWaterOpticalPaths({water},view,projection,1,1).at(0);
        auto immersion=SampleBasicWater({water},{x,-1,z},{0,1,0},.02f,.01f).immersion;
        assert(std::abs(path.y-path.x-2*immersion)<.001f);
        return immersion==1;
    };
    roundTrip();
    assert(wet(1.5f,1.5f));
    s.footprint={{-2,0},{0,-2},{2,0},{0,2}};
    roundTrip();
    assert(wet(0,0) && !wet(1.5f,1.5f));
    s.footprint[1]={0,.5f};
    assert(!DecodeBasicWater(EncodeBasicWater(s),decoded,error));
    s.footprint[1]=s.footprint[0];
    assert(!ValidateBasicWater(s,error));
}
