#include "road/RoadDeckClearance.h"
#include "road/RoadJunction.h"
#include "editor/RoadGradePair.h"
#include <cassert>
#include <iostream>

// Sample against the heightfield's a-c-b / b-c-d split.
static float MinimumGap(const TerrainV2::Source& grid,const MeshData& mesh){
    auto surface=[&](glm::vec3 v){
        const float fx=v.x/grid.spacing+(grid.samplesX-1)*.5f;
        const float fz=v.z/grid.spacing+(grid.samplesZ-1)*.5f;
        const int x=int(std::floor(fx)),z=int(std::floor(fz));
        const size_t i=size_t(z)*grid.samplesX+x;
        const auto& h=grid.heights;
        const float a=h[i],b=h[i+1],c=h[i+grid.samplesX],d=h[i+grid.samplesX+1];
        const float u=fx-x,w=fz-z;
        return u+w<=1?a+(b-a)*u+(c-a)*w:d+(c-d)*(1-u)+(b-d)*(1-w);
    };
    float gap=1000;
    for(size_t i=0;i<mesh.indices.size();i+=3){
        const auto a=mesh.vertices[mesh.indices[i]].position;
        const auto b=mesh.vertices[mesh.indices[i+1]].position;
        const auto c=mesh.vertices[mesh.indices[i+2]].position;
        for(int j=0;j<=8;++j)for(int k=0;k<=8-j;++k){
            auto point=a+(b-a)*(j/8.f)+(c-a)*(k/8.f);
            gap=std::min(gap,point.y-surface(point));
        }
    }
    return gap;
}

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
    // A changing bank twists the strips. Verify the actual render and cook triangles.
    {
        auto ground=source;
        ground.edits.clear();
        ground.heights.assign(65*65,0);
        keys[0].bank=-6;keys[1].bank=8;keys[2].bank=-4;keys[3].bank=2;
        Bend twist;
        assert(Generate({{0,0,24},{1,2,8},{4,1,-8},{2,-1,-24}},6,twist,error,false,&p,false,keys));
        assert(Grade(ground,twist,p,2,.15f,stats,error));
        const auto before=MinimumGap(ground,twist.surface);
        assert(before<.149f);
        assert(ClearDeck(ground,twist,{},.15f,error));
        const auto contact=MinimumGap(ground,twist.surface),visual=MinimumGap(ground,twist.visual);
        std::cout<<"Minimum sampled clearance before "<<before<<" after "<<contact
                 <<" visual "<<visual<<" m\n";
        assert(contact>=.14999f && visual>=.14999f);
        ground.bottom=1;
        assert(!ClearDeck(ground,twist,{},.15f,error));
    }
    {
        auto ground=source;
        ground.edits.clear();
        ground.bottom=-1;
        ground.weights.resize(65*65);
        for(int z=-32;z<=32;++z)for(int x=-32;x<=32;++x){
            ground.heights[at(x,z)]=z<-5?-.5f:.65f;
            ground.weights[at(x,z)]=x<0?glm::vec4(.7f,.3f,0,0):glm::vec4(.1f,.2f,.6f,.1f);
        }
        const auto heights=ground.heights;
        const auto paint=ground.weights;
        Profile teeProfile;
        Bend tee;
        assert(GenerateTee({{0,.5f,0},{0,.5f,-9},{0,.5f,25},{24,.5f,1.5f},{0,.5f,-25}},
                           teeProfile,tee,error));
        assert(!GradePlanarDeck(ground,tee.surface,{6,0,0},3,.15f,error));
        assert(error.find("entire road and shoulder")!=std::string::npos);
        assert(!GradePlanarDeck(ground,tee.surface,{0,-2,0},3,.15f,error));
        assert(ground.heights==heights && ground.weights==paint);
        assert(GradePlanarDeck(ground,tee.surface,{},3,.15f,error));
        assert(std::abs(ground.heights[at(0,-16)]-.35f)<1e-5f); // fill
        assert(std::abs(ground.heights[at(15,0)]-.35f)<1e-5f); // cut
        assert(std::abs(ground.heights[at(-6,12)]-.5f)<1e-5f); // shoulder
        assert(ground.heights[at(15,16)]==heights[at(15,16)]); // inside the AABB, outside the T
        assert(ground.weights==paint);
        assert(MinimumGap(ground,tee.surface)>=.14999f && MinimumGap(ground,tee.visual)>=.14999f);
        const auto graded=ground.heights;
        assert(!GradePlanarDeck(ground,tee.surface,{},0,.15f,error));
        assert(error.find("No terrain changes")!=std::string::npos && ground.heights==graded);
        std::cout<<"Level T footprint, clearance, cut, fill, paint and rejection checks passed\n";
    }
    // Cross a shared edge in each axis and in both ownership orders.
    for(bool alongX:{false,true})for(float sign:{-1.f,1.f}){
        auto a=source,b=source;
        a.edits.clear();
        b.edits.clear();
        a.heights.assign(65*65,0);
        b.heights=a.heights;
        glm::vec3 offset=alongX?glm::vec3(sign*64,0,0):glm::vec3(0,0,sign*64);
        Bend route;
        assert(Generate({{0,1,0},offset+glm::vec3(0,1,0)},6,route,error,true,&p));
        auto original=a.heights;
        assert(!GradePair(a,b,offset*.99f,route,p,4,.1f,stats,error));
        b.spacing=2;
        assert(!GradePair(a,b,offset,route,p,4,.1f,stats,error));
        b.spacing=1;
        unsigned edgeA=sign>0?64:0,edgeB=64-edgeA;
        auto index=[&](unsigned edge,unsigned j){return alongX?j*65+edge:edge*65+j;};
        b.heights[index(edgeB,32)]=1;
        assert(!GradePair(a,b,offset,route,p,4,.1f,stats,error));
        b.heights=original;
        b.top=.5f;
        assert(!GradePair(a,b,offset,route,p,4,.1f,stats,error));
        assert(a.heights==original && b.heights==original);
        b.top=10;
        Bend shortRoute;
        assert(Generate({{0,1,0},offset*.2f+glm::vec3(0,1,0)},6,shortRoute,error,true,&p));
        assert(!GradePair(a,b,offset,shortRoute,p,4,.1f,stats,error));
        assert(a.heights==original && b.heights==original);
        std::vector<Section> spans(4);
        spans[1].bridge=true;
        Bend bridge;
        const glm::vec3 up(0,1,0);
        assert(Generate({up,up+offset*.3f,up+offset*.7f,up+offset},6,bridge,error,true,&p,false,spans));
        auto bridgeA=a,bridgeB=b;
        assert(GradePair(bridgeA,bridgeB,offset,bridge,p,4,.1f,stats,error));
        assert(bridgeA.heights[index(edgeA,32)]==0 && bridgeB.heights[index(edgeB,32)]==0);
        auto protectedA=a,protectedB=b;
        culvert.point=-offset*.5f;
        protectedB.edits.push_back(culvert);
        assert(GradePair(protectedA,protectedB,offset,route,p,4,.1f,stats,error));
        assert(protectedA.heights[index(edgeA,32)]==0 && protectedB.heights[index(edgeB,32)]==0);
        assert(GradePair(a,b,offset,route,p,4,.1f,stats,error));
        for(unsigned j=0;j<65;++j)
            assert(a.heights[index(edgeA,j)]==b.heights[index(edgeB,j)]);
        assert(a.heights[index(edgeA,32)]==.9f && b.heights[index(edgeB,0)]==0);
    }
    // A level T grades one painted lattice in both axes and ownership orders.
    for(bool alongX:{false,true})for(float sign:{-1.f,1.f}){
        auto a=source;
        a.edits.clear();
        a.heights.assign(65*65,.5f);
        a.weights.assign(65*65,glm::vec4(.2f,.8f,0,0));
        auto b=a;
        const glm::vec3 offset=alongX?glm::vec3(64*sign,0,0):glm::vec3(0,0,64*sign);
        const glm::vec3 centre=offset*.5f,axis=glm::normalize(offset),side=glm::cross(axis,glm::vec3(0,1,0));
        const unsigned edgeA=sign>0?64:0,edgeB=64-edgeA;
        auto index=[&](unsigned edge,unsigned j){return alongX?j*65+edge:edge*65+j;};
        TerrainV2::Source merged;
        b.weights[index(edgeB,32)]=glm::vec4(.1f,.9f,0,0);
        assert(!PairGrid(a,b,offset,merged,error,true));
        assert(error.find("paint differs")!=std::string::npos);
        b.weights=a.weights;
        b.layerSurfaces[1]="gravel";
        assert(!PairGrid(a,b,offset,merged,error,true));
        assert(error.find("matching paint layers")!=std::string::npos);
        b.layerSurfaces=a.layerSurfaces;
        assert(PairGrid(a,b,offset,merged,error,true));
        Bend tee;
        Profile profile;
        assert(GenerateTee({centre,centre+9.f*axis,centre-24.f*axis,centre+24.f*side,centre+24.f*axis},
                           profile,tee,error));
        assert(GradePlanarDeck(merged,tee.surface,-centre,3,.15f,error));
        assert(TerrainPair::Split(a,b,offset,merged,error));
        for(unsigned j=0;j<65;++j){
            assert(a.heights[index(edgeA,j)]==b.heights[index(edgeB,j)]);
            assert(a.weights[index(edgeA,j)]==b.weights[index(edgeB,j)]);
        }
        assert(a.heights[index(edgeA,32)]==-.15f && a.weights[index(edgeA,32)]==glm::vec4(.2f,.8f,0,0));
    }
    {
        auto ground=source;
        ground.edits.clear();
        ground.heights.assign(65*65,.2f);
        ground.weights.assign(65*65,glm::vec4(.6f,.2f,.1f,.1f));
        const auto paint=ground.weights;
        Profile profile;
        Bend tee;
        std::vector<glm::vec3> points{{0,0,0},{0,0,-9},{0,0,25},{24,0,1.5f},{0,0,-25}};
        auto height=[](glm::vec3 p){return .025f*(p.x-p.z);};
        for(auto& p:points)p.y=height(p);
        assert(GenerateTee(points,profile,tee,error));
        assert(GradePlanarDeck(ground,tee.surface,{},3,.15f,error));
        assert(MinimumGap(ground,tee.surface)>=.14999f && MinimumGap(ground,tee.visual)>=.14999f);
        assert(std::abs(ground.heights[at(14,0)]-(height({14,0,0})-.15f))<.00001f);
        assert(std::abs(ground.heights[at(0,20)]-(height({0,0,20})-.15f))<.00001f);
        assert(ground.heights[at(14,16)]==.2f && ground.weights==paint);
        std::cout<<"Sloping T clearance, cut, fill, and paint checks passed\n";
    }
    auto large=source,other=source;
    large.edits.assign(2000,culvert);
    for(auto& edit:large.edits)edit.radius=180;
    const auto untouched=large.heights;
    assert(!GradePair(large,other,{0,0,64},bend,p,4,.1f,stats,error));
    assert(error.find("too many samples")!=std::string::npos);
    assert(large.heights==untouched && other.heights==untouched);
    std::cout<<"Cut, fill, shoulder, bridge, culvert, bank, shared seam and budget checks passed\n";
}
