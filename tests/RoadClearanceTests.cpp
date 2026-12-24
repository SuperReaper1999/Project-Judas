#include "editor/RoadClearance.h"
#include <cassert>
#include <iostream>

int main(){
    using namespace RoadSpline;
    TerrainV2::Source tile;
    tile.samplesX=tile.samplesZ=65;
    tile.spacing=1;
    tile.heights.assign(65*65,0);
    Profile profile;
    profile.width=10;
    std::vector<Section> keys(2);
    std::string error;
    double gap;
    const glm::quat identity(1,0,0,0);
    auto check=[&](float y){
        Bend route;
        assert(Generate({{0,y,15},{0,y,-15}},profile.width,route,error,false,&profile,false,keys));
        return MinimumGap(tile,route.surface,{},identity,gap,error);
    };
    // The centreline and both endpoints miss this one-sample peak.
    tile.heights[32*65+28]=2;
    assert(check(1) && std::abs(gap+1)<1e-6);
    for(auto& k:keys)k.bank=15;
    assert(check(1) && std::abs(gap+1+4*std::tan(glm::radians(15.f)))<1e-5);
    assert(check(float(1.08-gap)) && std::abs(gap-.08)<1e-5);
    for(auto& k:keys)k.bank=0;
    profile.width=6;
    profile.walk=2;
    assert(check(1) && std::abs(gap+.85)<1e-5);
    profile.walk=0;
    for(auto kind:{Profile::Pavement,Profile::Rail}){
        profile.kind=kind;
        assert(check(1) && std::abs(gap-1)<1e-6);
    }
    // Crossing a terrain diagonal: maximum is between all triangle vertices.
    tile.heights.assign(65*65,0);
    tile.heights[32*65+33]=tile.heights[33*65+32]=1;
    MeshData mesh;
    mesh.vertices.resize(3);
    mesh.vertices[0].position={0,1,0};
    mesh.vertices[1].position={1,1,1};
    mesh.vertices[2].position={.1f,1,.2f};
    mesh.indices={0,1,2};
    assert(MinimumGap(tile,mesh,{},identity,gap,error) && std::abs(gap)<1e-6);
    assert(!MinimumGap(tile,mesh,{32,0,0},identity,gap,error));
    tile.edits.emplace_back();
    assert(!check(1));
    tile.edits.clear();
    mesh.vertices[0].position={-32,1,-32};
    mesh.vertices[1].position={32,1,32};
    for(int i=0;i<250;++i)mesh.indices.insert(mesh.indices.end(),{0,1,2});
    assert(!MinimumGap(tile,mesh,{},identity,gap,error));
    assert(error.find("one million")!=std::string::npos);
    std::cout<<"Road hill, bank, sidewalk, pavement, rail, diagonal and refusal checks passed\n";
}
