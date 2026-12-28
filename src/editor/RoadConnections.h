#pragma once
#include "RoadJunction.h"
#include <algorithm>
#include <cmath>

// Pure draft geometry, shared by the hover preview, Apply and qualification.
// No asset writes, document mutation, selection changes or implicit grading.
namespace RoadSpline::Connection {
inline bool Direct(EndLink link) { return link.node && link.layout==Route; }
inline size_t Tip(const Draft& d,unsigned end){return end?d.points.size()-1:0;}
inline size_t Lead(const Draft& d,unsigned end){return end?d.points.size()-2:1;}
inline bool Protected(const Draft& d){
    return std::any_of(d.sections.begin(),d.sections.end(),[](const Section& s){return s.bridge;});
}
inline bool Valid(const Draft& d,std::string& why){
    Bend bend;
    return Generate(d.points,d.width,bend,why,true,&d,d.loop,d.sections);
}
inline bool Fail(std::string& why,const char* text){why=text;return false;}

inline bool PortOf(const Draft& d,unsigned port,Port& result,std::string& why){
    if(d.layout){
        Network n;
        if(!Junction(d,n,nullptr,why) || port>=n.ports.size())return false;
        result=n.ports[port];
        return true;
    }
    if(d.loop || port>1 || d.points.size()<2 || d.sections.size()!=d.points.size())
        return Fail(why,"Choose an open road end.");
    auto i=Tip(d,port), j=Lead(d,port);
    const auto v=d.points[i]-d.points[j];
    if(glm::length(v)<.25f)return Fail(why,"Separate the two end controls.");
    result={d.points[i],glm::normalize(v),d.width*d.sections[i].scale,d.kind};
    return true;
}

inline bool ProfileMatch(const Draft& d,unsigned end,const Draft& other,unsigned port,Port& p,std::string& why){
    if(!PortOf(other,port,p,why))return false;
    if(d.layout || d.loop || end>1 || d.points.empty() || d.sections.size()!=d.points.size())
        return Fail(why,"Choose an end of an open road.");
    if(d.kind!=p.kind || std::abs(d.width*d.sections[Tip(d,end)].scale-p.width)>=.001f ||
       d.walk!=other.walk || (d.walk && d.kerb!=other.kerb))
        return Fail(why,"Match the section, end width and pavement to connect.");
    if((d.points.size()>1 && d.sections[end?Lead(d,end):0].bridge) ||
       (!other.layout && other.sections[port?Lead(other,port):0].bridge))
        return Fail(why,"Keep the connected span outside a bridge.");
    return true;
}
// The same physical bank changes sign if the spline runs in reverse.
inline float Bank(unsigned end,const Draft& other,unsigned port){
    if(other.layout)return 0;
    return (end==port?-1.f:1.f)*other.sections[Tip(other,port)].bank;
}

// Move only the tip. A new lead supplies the matching endpoint derivative.
// Retain every existing control (and its material, width and bridge settings).
inline bool Align(Draft& d,unsigned end,const Port& port,float bank,EndLink link,std::string& why){
    if(end>1 || d.points.size()<2 || d.points.size()>=256 || d.sections.size()!=d.points.size())
        return Fail(why,"Leave room for an alignment handle.");
    const auto tip=Tip(d,end), adjacent=Lead(d,end);
    const float length=glm::dot(d.points[adjacent]-port.position,port.outward);
    if(length<1)return Fail(why,"Approach from outside the end. Add a bend farther back.");
    Draft candidate=d;
    candidate.points[tip]=port.position;
    auto key=candidate.sections[tip];
    key.bank=bank;
    key.bridge=false;
    candidate.sections[tip]=key;
    const auto at=end?tip:1;
    candidate.sections.insert(candidate.sections.begin()+at,key);
    candidate.points.insert(candidate.points.begin()+at,port.position);
    candidate.links[end]=link;
    candidate.selected=int(Tip(candidate,end));
    // A long oblique approach may need more space to turn than a straight one.
    for(float f:{1.f/3,.45f,.6f,.25f}){
        candidate.points[at]=port.position+port.outward*(length*f);
        if(!Valid(candidate,why))continue;
        d=std::move(candidate);
        return true;
    }
    return false;
}
inline bool Connect(Draft& d,unsigned end,const Draft& other,unsigned port,std::string& why){
    Port p;
    if(!ProfileMatch(d,end,other,port,p,why))return false;
    if(d.links[end].node || (!other.layout && other.links[port].node))
        return Fail(why,"This end is connected. Disconnect it first.");
    if(!Align(d,end,p,Bank(end,other,port),{other.object,other.layout,port},why))return false;
    d.expectedPeer[end]=other.mesh;
    return true;
}

struct Split {
    Draft junction,first,last;
    Network mouths;
    unsigned firstPort=0,lastPort=2;
};
// Interpolate the actual sampled centreline, never an unbent control chord.
// A level T consumes a short length of through deck on each side. Preserve
// controls outside that footprint and refuse to swallow authored detail.
inline bool Divide(const Draft& road,const Branch& at,glm::vec3 approach,Split& s,std::string& why){
    if(!road.object || road.object!=at.owner || road.mesh!=at.mesh || !(at.fraction>=0 && at.fraction<=1))
        return Fail(why,"The through-road changed. Undo this join and snap again.");
    if(road.layout || road.loop || road.kind!=Profile::Two || road.walk || !road.model.empty() ||
       road.width<5 || road.width>12 || Protected(road))
        return Fail(why,"A T needs an open, two-lane road without pavement, bridges or repeats.");
    if(road.geographic && road.gradeOnApply)
        return Fail(why,"An independent planet grade owns this ground. Split an ungraded road instead.");
    Bend line;
    if(!Generate(road.points,road.width,line,why,true,&road,false,road.sections))return false;
    if(!at.row || at.row>=line.rows.size())return Fail(why,"Pick a through-road section.");
    const auto& a=line.rows[at.row-1];
    const auto& b=line.rows[at.row];
    const auto centre=glm::mix(a.center,b.center,at.fraction);
    auto along=b.center-a.center;
    along.y=0;
    if(glm::length(along)<.0001f)return Fail(why,"Pick a longer through-road section.");
    along=glm::normalize(along);
    const float reach=1.2f*road.width;
    const float distance=glm::mix(a.distance,b.distance,at.fraction);
    if(std::min(distance,line.rows.back().distance-distance)<reach+1.f)
        return Fail(why,"Move the T farther from the through-road ends.");
    const float side=glm::dot(approach-centre,glm::cross(along,glm::vec3(0,1,0)))<0?-1.f:1.f;
    auto& node=s.junction;
    node=road;
    node.layout=Tee;
    node.points={centre,centre+along*(reach*side)};
    node.sections.assign(2,Section{});
    node.links={};
    node.selected=-1;
    node.object=0;
    node.mesh.clear();
    node.earthwork.clear();
    s.mouths={};
    if(!Junction(node,s.mouths,nullptr,why))return false;
    s.firstPort=side>0?0:2;
    s.lastPort=2-s.firstPort;
    s.first=s.last=road;
    s.last.object=0;
    s.last.mesh.clear();
    s.last.earthwork.clear();
    size_t before=0,after=road.points.size();
    size_t key=0;
    for(const auto& row:line.rows){
        float offset=row.distance-distance;
        if(std::abs(offset)<=reach+1 && (std::abs(row.scale-1)>.001f || std::abs(row.right.y)>.001f ||
           std::abs(row.center.y-centre.y)>.1f || glm::distance(row.center,centre+offset*along)>.15f))
            return Fail(why,"Choose a straight, level stretch with a constant section for this T.");
        if(key<road.points.size() && road.points[key]==row.center){
            if(offset<-reach-.99f)before=key+1;
            if(offset>reach+.99f)after=std::min(after,key);
            if(key>=before && key<after && (road.sections[key].scale!=1 || road.sections[key].bank!=0))
                return Fail(why,"Keep bank and width changes outside the junction.");
            ++key;
        }
    }
    if(key!=road.points.size() || !before || after>=road.points.size())
        return Fail(why,"Leave space for both through-road approaches.");
    if((road.links[0].node && before<2) || (road.links[1].node && road.points.size()-after<2))
        return Fail(why,"Leave each existing connection and its alignment handle outside the T.");
    s.first.points.resize(before);
    s.first.sections.resize(before);
    s.first.points.push_back(s.mouths.ports[s.firstPort].position);
    s.first.sections.emplace_back();
    s.last.points.erase(s.last.points.begin(),s.last.points.begin()+after);
    s.last.sections.erase(s.last.sections.begin(),s.last.sections.begin()+after);
    s.last.points.insert(s.last.points.begin(),s.mouths.ports[s.lastPort].position);
    s.last.sections.insert(s.last.sections.begin(),Section{});
    if(!Align(s.first,1,s.mouths.ports[s.firstPort],0,{},why) ||
       !Align(s.last,0,s.mouths.ports[s.lastPort],0,{},why))return false;
    return true;
}
} // namespace RoadSpline::Connection
