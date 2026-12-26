#pragma once
#include <string>
#include <iomanip>
#include <sstream>
#include <vector>
#include <glm/glm.hpp>

namespace RoadSpline {
// Keep authored geometry and filtered runtime paint on the same dimensions.
namespace Markings {
inline constexpr float Margin = .22f, HalfPaint = .06f, MouthGap = .15f;
}
struct Profile {
    enum Kind { Two, Single, Highway, Pavement, Rail };
    int kind=Two;
    float width=7, walk=0, kerb=.15f, spacing=4, offset=0;
    std::string asphalt, paint, trim, model, prop;
};
struct Section {
    float scale=1, bank=0;
    bool bridge=false;
    bool operator==(const Section &other) const {
        return scale == other.scale && bank == other.bank && bridge == other.bridge;
    }
};
inline std::string ProfileText(const Profile& p){
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out<<std::setprecision(9)<<"JudasProfile 1 "<<p.kind<<' '<<p.width<<' '<<p.walk<<' '
       <<p.kerb<<' '<<p.spacing<<' '<<p.offset;
    for(auto id:{p.asphalt,p.paint,p.trim,p.model,p.prop})out<<' '<<std::quoted(id);
    return out.str();
}
inline bool ReadProfile(std::istream& in,Profile& p){
    std::string magic;
    int version;
    if(!(in>>magic>>version>>p.kind>>p.width>>p.walk>>p.kerb>>p.spacing>>p.offset)
       || magic!="JudasProfile" || version!=1 || p.kind<0 || p.kind>4)return false;
    for(auto id:{&p.asphalt,&p.paint,&p.trim,&p.model,&p.prop})
        if(!(in>>std::quoted(*id)))return false;
    return true;
}
}
