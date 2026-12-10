#pragma once
#include "PhysicsWorld.h"
#include <array>

namespace ChallengerImpact {
inline bool Same(BodyHandle a,BodyHandle b){return a.id==b.id&&a.world==b.world;}
struct History {
    BodyHandle wall;
    std::array<bool,64> crushed{};
};
struct Session {
    History* history=nullptr;
    bool material=false, forceReject=false;
    BodyHandle wall;
    std::array<BodyHandle,64> sections;
    unsigned count=0;
    bool Pair(BodyHandle a,BodyHandle b) const {
        const auto other=Same(a,wall)?b:Same(b,wall)?a:BodyHandle{};
        if(!other.IsValid())return false;
        for(unsigned i=0;i<count;++i)if(Same(sections[i],other))return true;
        return false;
    }
    int Index(BodyHandle body) const {
        for(unsigned i=0;i<count;++i)if(Same(sections[i],body))return int(i);
        return -1;
    }
};
inline thread_local Session* active=nullptr;
}
