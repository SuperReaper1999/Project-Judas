#include "CollisionAsset.h"
#include "editor/RoadConnections.h"
#include "road/RoadMarkings.h"
#include "road/AuthoredMarkings.h"
#include <cassert>
#include <iostream>
#include <set>

using namespace RoadSpline;

// Require a driving triangle below every movement, including between waypoints.
static bool supported(const MeshData& m,glm::vec3 p){
    auto side=[](glm::vec3 a,glm::vec3 b,glm::vec3 q){
        return glm::cross(b-a,q-a).y;
    };
    for(size_t i=0;i<m.indices.size();i+=3){
        auto a=m.vertices[m.indices[i]].position;
        auto b=m.vertices[m.indices[i+1]].position;
        auto c=m.vertices[m.indices[i+2]].position;
        const auto n=glm::cross(b-a,c-a);
        if(n.y<=1e-8f || std::abs(glm::dot(n,p-a))>.0001f*n.y)continue;
        if(side(a,b,p)>=-.0001f && side(b,c,p)>=-.0001f && side(c,a,p)>=-.0001f)return true;
    }
    return false;
}

// Runtime paint must shade the same pieces of the deck as the geometry
// generator, including the centre-line gaps and the outer edge across a T.
static void checkMarkings(const Bend& road, float width, Layout layout) {
    const auto& deck = road.visual;
    auto display = Markings::DisplayMesh(deck, width, road.junctionVertices, layout == Cross);
    assert(display.indices == deck.indices && display.vertices.size() == deck.vertices.size());
    for (size_t i = 0; i < deck.vertices.size(); ++i)
        assert(display.vertices[i].position == deck.vertices[i].position);
    assert(display.primitives.size() == 1 && display.primitives[0].count == deck.indices.size());
    for (bool linear : {false, true}) {
        auto image = Markings::ProfileImage(width, glm::vec3(deck.materials[0].baseColor),
                                            glm::vec3(deck.materials[1].baseColor), linear);
        assert(image.levels.front().width == image.width && image.levels.back().width == 1);
        for (const auto& level : image.levels)
            assert(level.height == 1 && level.bytes.size() == 4u * level.width);
        for (const auto& part : deck.primitives) {
            for (unsigned i = part.first; i < part.first + part.count; i += 3) {
                float u = 0;
                for (int j = 0; j < 3; ++j)
                    u += display.vertices[deck.indices[i+j]].uv.x / 3.f;
                assert(u > 0 && u < 1);
                const auto red = image.levels.front().bytes[4 * int(u * image.width)];
                assert((red > 160) == (part.material == 1));
            }
        }
    }
}

static void connectedRoads(){
    using namespace RoadSpline::Connection;
    std::string why;
    Draft road;
    road.object=11;
    road.mesh="through";
    road.points={{0,0,40},{0,0,0},{0,0,-40}};
    road.sections.resize(3);
    road.asphalt="local-asset";
    Bend bend;
    assert(Generate(road.points,road.width,bend,why,true,&road,false,road.sections));
    unsigned middle=0;
    for(size_t i=0;i<bend.rows.size();++i)if(bend.rows[i].center.z==0)middle=unsigned(i);
    assert(middle);
    const Branch at{road.object,middle,road.mesh,1,1};
    for(float x:{-30.f,30.f}){
        Connection::Split result;
        assert(Divide(road,at,{x,0,0},result,why));
        assert(result.first.object==road.object && !result.last.object && !result.junction.object);
        assert(result.last.asphalt==road.asphalt && result.junction.asphalt==road.asphalt);
        assert(result.first.points.front()==road.points.front() && result.last.points.back()==road.points.back());
        assert(result.mouths.ports[1].position.x*x>0);
        for(auto* half:{&result.first,&result.last}){
            const bool first=half==&result.first;
            Port p;
            assert(PortOf(*half,first,p,why) &&
                   Connectable(p,result.mouths.ports[first?result.firstPort:result.lastPort]));
        }
    }
    for(unsigned attempt=0;attempt<6;++attempt){
        auto invalid=road;
        if(attempt==0)invalid.sections.front().bridge=true;
        if(attempt==1)invalid.sections[1].bank=10;
        if(attempt==2)invalid.loop=true;
        if(attempt==3)invalid.mesh="changed";
        if(attempt==4)invalid.points[1].x+=10;
        if(attempt==5)invalid.sections[1].scale=1.1f;
        Connection::Split rejected;
        assert(!Divide(invalid,at,{30,0,0},rejected,why) && !why.empty());
    }
    // Join from either direction to a banked sloping route with an
    // off-axis lead-in. Sample both edges and the actual triangle surface.
    for(unsigned end=0;end<2;++end){
        Draft peer;
        peer.object=12;
        peer.points={{0,2,30},{0,0,0}};
        peer.sections={{1,0},{1,7}};
        Draft approach;
        approach.points={{0,0,-.1f},{3,-1.8f,-25},{6,-2,-40}};
        approach.sections.resize(3);
        if(end)std::reverse(approach.points.begin(),approach.points.end());
        auto unchanged=approach;
        for(unsigned k=0;k<4;++k){
            auto bad=peer;
            if(k==0)bad.walk=1;
            if(k==1)bad.sections[1].scale=1.2f;
            if(k==2)bad.links[1]={19,Cross,1};
            if(k==3)bad.sections[0].bridge=true;
            assert(!Connect(approach,end,bad,1,why));
            assert(unchanged.points==approach.points && unchanged.sections==approach.sections && !approach.links[end].node);
        }
        assert(Connect(approach,end,peer,1,why));
        assert(approach.links[end].node==12 && approach.points.size()==4);
        Port a,b;
        assert(PortOf(approach,end,a,why) && PortOf(peer,1,b,why) && Connectable(a,b));
        Bend left,right;
        assert(Generate(peer.points,peer.width,left,why,false,&peer,false,peer.sections));
        assert(Generate(approach.points,approach.width,right,why,false,&approach,false,approach.sections));
        auto& r=end?right.rows.back():right.rows.front();
        for(float f:{-3.5f,0.f,3.5f}){
            auto p=left.rows.back().center+f*left.rows.back().right;
            auto q=r.center+(end?-f:f)*r.right;
            assert(glm::distance(p,q)<1e-5f);
            assert(supported(left.surface,p) && supported(right.surface,q));
        }
    }
    std::cout<<"Connected roads: branch from either side, banked seams, assets and rejection controls\n";
}

int main(){
    connectedRoads();
    // Exercise a rotated assembly with a fixed outer anchor on each arm.
    for(float move:{0.f,2.f})for(float slope:{0.f,.04f}){
        glm::vec3 f(.6f,0,-.8f),r(.8f,0,.6f),origin(7,2,-9);
        auto c=origin+move*f;
        Profile profile;
        Bend assembly;
        std::string why;
        std::vector<glm::vec3> points{c,c+9.f*f,origin-40.f*f,origin+40.f*r,origin+40.f*f};
        auto lift=[&](glm::vec3 p){p.y+=slope*(p.x-p.z);return p;};
        for(auto& p:points)p=lift(p);
        assert(GenerateTee(points,profile,assembly,why));
        checkMarkings(assembly,profile.width,Tee);
        CollisionAsset shape;
        assert(CookCollision(assembly.surface,{},shape,why));
        for(auto axis:{-f,r,f}){
            auto right=glm::cross(axis,glm::vec3(0,1,0));
            for(float lateral:{-3.4f,-1.f,0.f,1.f,3.4f})
                for(int k=-50;k<=50;++k){
                    auto sample=lift(c+axis*(9.f+.01f*k)+right*lateral);
                    assert(supported(assembly.visual,sample));
                    assert(supported(assembly.surface,sample));
                }
        }
        for(auto& prim:assembly.visual.primitives)
            assert(prim.first+prim.count<=assembly.visual.indices.size() &&
                   unsigned(prim.material)<assembly.visual.materials.size());
        auto count=assembly.surface.indices.size();
        auto uneven=points;
        uneven[4].y+=.1f;
        assert(!GenerateTee(uneven,profile,assembly,why) && why.find("one plane")!=std::string::npos);
        auto boundary=points;
        for(auto& p:boundary)p.y=.08f*p.x;
        assert(GenerateTee(boundary,profile,assembly,why));
        for(auto& p:boundary)p.y=.1f*p.x;
        assert(!GenerateTee(boundary,profile,assembly,why) && why.find("8 percent")!=std::string::npos);
        points[3]=points[2];
        assert(!GenerateTee(points,profile,assembly,why) && count==assembly.surface.indices.size());
    }
    for(int layout=Tee;layout<=Turnout;++layout){
        Draft d;
        d.layout=layout;
        d.kind=layout==Turnout?Profile::Rail:layout>=Merge?Profile::Single:Profile::Two;
        d.width=layout<Turnout && layout>=Merge?3.5f:layout==Turnout?3.f:7.f;
        d.spacing=.6f;
        d.points={{12,2,3},{24,2,-13}};
        Network g;
        Bend b;
        std::string why;
        assert(Junction(d,g,&b,why));
        MeshData filtered;
        assert(Markings::FilteredJunction(b.visual,filtered)==(layout<=Circle));
        if(layout<=Circle){
            assert(filtered.indices.size()==b.visual.indices.size());
            assert(filtered.primitives.size()==(layout==Circle?2:1));
            for(size_t i=0;i<filtered.indices.size();++i){
                const auto& v=filtered.vertices[filtered.indices[i]];
                const auto& source=b.visual.vertices[b.visual.indices[i]];
                assert(v.position==source.position && v.normal==source.normal);
                if(i>=filtered.primitives[0].count)assert(v.uv==source.uv);
                else assert(v.uv.x>0 && v.uv.x<1 && v.uv.y==.5f);
            }
            const auto& profile=filtered.materials[0].maps[0].embedded;
            assert(profile.levels.size()==13 && profile.levels.back().width==1);
            for(float width:{5.f,7.5f,12.f}){
                Draft variant=d;
                variant.points={{0,0,0},{0,0,-32}};
                variant.width=width;
                Network graph;
                Bend other;
                assert(Junction(variant,graph,&other,why));
                assert(Markings::FilteredJunction(other.visual,filtered));
            }
            auto altered=b.visual;
            altered.materials[1].roughness=.3f;
            assert(!Markings::FilteredJunction(altered,filtered));
            altered=b.visual;
            altered.primitives.front().part="unrelated";
            assert(!Markings::FilteredJunction(altered,filtered));
        }
        CollisionAsset shape;
        if(!CookCollision(b.surface,{},shape,why)){std::cerr<<why<<"\n";return 1;}
        assert(g.ports.size()==(layout==Cross || layout==Circle?4:3));
        auto area=[](const MeshData& mesh,size_t start,size_t count){
            double result=0;
            for(size_t i=start;i<start+count;i+=3){
                auto a=mesh.vertices[mesh.indices[i]].position;
                auto b=mesh.vertices[mesh.indices[i+1]].position;
                auto c=mesh.vertices[mesh.indices[i+2]].position;
                if(a.y==2 && b.y==2 && c.y==2)result+=glm::cross(b-a,c-a).y*.5;
            }
            return result;
        };
        double deck=area(b.surface,0,b.surface.indices.size());
        double road=0,paint=0;
        for(auto& part:b.visual.primitives){
            if(part.material==0)road+=area(b.visual,part.first,part.count);
            if(part.material==1)paint+=area(b.visual,part.first,part.count);
        }
        assert(std::abs(deck-road-paint)<deck*1e-5);
        if(layout!=Turnout)assert(paint>0);
        std::set<std::pair<unsigned,unsigned>> pairs;
        for(const auto& m:g.moves){
            assert(pairs.emplace(m.from,m.to).second);
            assert(m.path.front()==g.ports[m.from].position);
            assert(m.path.back()==g.ports[m.to].position);
            for(size_t i=1;i<m.path.size();++i)
                for(int k=0;k<=16;++k)
                    assert(supported(b.surface,glm::mix(m.path[i-1],m.path[i],float(k)/16)));
            if(layout==Merge)assert(m.to==0);
            if(layout==Split)assert(m.from==0);
            if(layout==Turnout)assert(m.from==0 || m.to==0);
        }
        if(layout==Circle)assert(!supported(b.surface,d.points.front()));
        for(auto p:g.ports){
            Port other=p;
            other.outward=-p.outward;
            assert(Connectable(p,other));
            other.width+=1;
            assert(!Connectable(p,other));
            assert(!Connectable(p,p));
        }
        std::cout<<layouts[layout]<<": "<<pairs.size()<<" supported movements\n";
    }
    // Keep four fixed crossroad ends while relocating a rotated junction.
    const glm::vec3 forward(.6f,0,-.8f),right(.8f,0,.6f),origin(7,2,-9);
    const Profile profile;
    for(float move:{0.f,2.f})for(float slope:{0.f,.025f}){
        auto centre=origin+move*forward;
        auto lift=[&](glm::vec3 p){p.y+=slope*(p.x-p.z);return p;};
        std::vector<glm::vec3> points{centre,centre+9.f*forward,origin-40.f*forward,
                                    origin+40.f*right,origin+40.f*forward,origin-40.f*right};
        for(auto& p:points)p=lift(p);
        Bend assembly;
        std::string why;
        assert(GenerateRuntimeJunction(Cross,points,profile,assembly,why));
        checkMarkings(assembly,profile.width,Cross);
        CollisionAsset shape;
        assert(CookCollision(assembly.surface,{},shape,why));
        for(auto axis:{-forward,right,forward,-right}){
            auto across=glm::cross(axis,glm::vec3(0,1,0));
            for(float lane:{-3.4f,0.f,3.4f})for(int k=-50;k<=50;++k){
                auto p=lift(centre+axis*(9.f+.01f*k)+across*lane);
                assert(supported(assembly.surface,p) && supported(assembly.visual,p));
            }
        }
        auto invalid=points;
        invalid.back()=lift(origin-142.f*right);
        assert(!GenerateRuntimeJunction(Cross,invalid,profile,assembly,why) &&
               why.find("256 metres")!=std::string::npos);
        invalid=points;
        invalid.back().y+=.01f;
        assert(!GenerateRuntimeJunction(Cross,invalid,profile,assembly,why) &&
               why.find("one plane")!=std::string::npos);
        for(auto& p:invalid)p.y=.1f*p.x;
        assert(!GenerateRuntimeJunction(Cross,invalid,profile,assembly,why) &&
               why.find("8 percent")!=std::string::npos);
    }
    // A grade at the limit is valid. Moving the fourth endpoint just
    // outside the plane tolerance must preserve the previously built deck.
    {
        Bend deck;
        std::string error;
        std::vector<glm::vec3> ends{{0,0,0},{0,0,-9},{0,0,40},{40,0,0},{0,0,-40},{-40,0,0}};
        for(auto& p:ends)p.y=.08f*p.x;
        ends.back().y+=.0009f;
        assert(GenerateRuntimeJunction(Cross,ends,profile,deck,error));
        const auto before=deck.surface.vertices.size();
        auto unchanged=[&]{
            return deck.surface.vertices.size()==before && supported(deck.surface,{-20,-1.6f,0}) &&
                   supported(deck.visual,{20,1.6f,0});
        };
        assert(unchanged());
        ends.back().y+=.0002f;
        assert(!GenerateRuntimeJunction(Cross,ends,profile,deck,error) &&
               error.find("one plane")!=std::string::npos && unchanged());
        for(auto& p:ends)p.y=.0801f*p.x;
        assert(!GenerateRuntimeJunction(Cross,ends,profile,deck,error) &&
               error.find("8 percent")!=std::string::npos && unchanged());
    }
    std::cout<<"Runtime crossroads: four connected mouths and bounded controls\n";
}
