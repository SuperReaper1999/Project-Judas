#pragma once

#include <algorithm>
#include <array>
#include <cmath>

// Motion-limited, irreversible crush of two authored front zones. Geometry
// stores retained stroke. The load increment is evaluated during contact
// advance and accounted for by the native response before it can publish.
struct Mk2PlasticMaterial {
    std::array<double,2> restHalfDepth{};
    std::array<double,2> yieldLoad{450000.,450000.};
    double rearFraction=.25;
    double densificationStart=.40;
    double densificationGain=5.;
    double initialApproach=12.;
    double minimumApproach=2.;
    double maximumApproach=36.;
    bool slowArrival=false;
    static constexpr double clearance=.00010;

    // Soft buffer on the experimental parcel cart. Keep the cooked depths
    // and the normal densification, stroke and clearance checks.
    void UseParkingBuffer() {
        slowArrival=true;
        yieldLoad={32000.,32000.};
        minimumApproach=1.;
        initialApproach=2.;
        maximumApproach=5.;
    }

    bool Valid() const {
        for (unsigned i=0;i<restHalfDepth.size();++i)
            if (!std::isfinite(restHalfDepth[i]) || !(restHalfDepth[i]>0.) ||
                !std::isfinite(yieldLoad[i]) || !(yieldLoad[i]>0.)) return false;
        return rearFraction>0. && rearFraction<1. &&
            densificationStart>=0. && densificationStart<1. &&
            std::isfinite(densificationGain) && densificationGain>=0. &&
            minimumApproach>=0. && initialApproach>=minimumApproach &&
            std::isfinite(maximumApproach) && maximumApproach>=initialApproach;
    }

    double RemainingStroke(unsigned index,double halfDepth) const {
        return 2*(halfDepth-rearFraction*restHalfDepth[index]);
    }
    double CrushLoad(unsigned index,double halfDepth,double additionalStroke=0) const {
        const double capacity=2*(1-rearFraction)*restHalfDepth[index];
        const double strain=(capacity-RemainingStroke(index,halfDepth)+additionalStroke)/capacity;
        const double compacted=std::clamp((strain-densificationStart)/(1-densificationStart),0.,1.);
        return yieldLoad[index]*(1.+densificationGain*compacted*compacted);
    }
    bool HasCrushed(unsigned index,double halfDepth) const {
        return restHalfDepth[index]-halfDepth>1e-6;
    }
};
