#pragma once
#include "planet/PlanetGeography.h"
#include "RoadProfile.h"
#include <glm/glm.hpp>
#include <string>
#include <memory>
#include <array>
namespace TerrainV2 { struct Source; }
#include <vector>

class DebugLineList;
struct WorldSketch;
class TerrainV2Editor;
struct EditorContext;
namespace RoadSpline {
struct EndLink {
    unsigned long long node=0;
    int layout=0;
    unsigned port=0;
    bool operator==(const EndLink& b) const {return node==b.node && layout==b.layout && port==b.port;}
    bool operator!=(const EndLink& b) const {return !(*this==b);}
};
// A temporary request against a particular through-road revision. Applied
// roads store only ordinary, independently editable junction port links.
struct Branch {
    unsigned long long owner=0;
    unsigned row=0;
    std::string mesh;
    float fraction=0;
    unsigned end=0;
    bool operator==(const Branch& b) const {
        return owner==b.owner && row==b.row && mesh==b.mesh && fraction==b.fraction && end==b.end;
    }
};
struct SnapIndex;
struct Draft : Profile {
    std::array<EndLink,2> links{};
    bool loop=false, explicitEnds=false;
    int layout=0;
    unsigned long long landscape=0, gradeNeighbour=0;
    float shoulder=3, clearance=.08f;
    std::vector<Section> sections;
    std::string modelHash;
    char preset[48]={};
    std::vector<glm::vec3> points;
    float elevation = 0;
    PlanetFrame frame;
    glm::vec3 arcStart{0}; // local datum used to bake the projection into immutable meshes
    bool geographic=false;
    std::string earthwork;
    int selected = -1;
    bool dragging = false;
    bool magnets = true, extendStart = false, closeClick = false;
    Branch branch;
    // Pairing is deliberate. Recheck the other mesh and position on Apply.
    std::array<std::string,2> expectedPeer{};
    // Session only. Applied and reloaded roads never opt into placement implicitly.
    bool followTerrain = true;
    std::string groundWarning; // Inspector preview only, outside the recipe
    bool gradeOnApply = false; // Explicit for this apply only. Never part of the recipe.
    std::shared_ptr<const TerrainV2::Source> dragSurface;
    glm::vec3 dragOrigin{}; // Same frame as the cached grid, never serialized.
    unsigned long long object = 0;
    std::string mesh, scene, message;
};
bool Load(Draft&, EditorContext&, unsigned long long owner=0);
bool Join(Draft&,EditorContext&,std::string&);
bool CheckPlanetRoads(EditorContext &,const PlanetSettings &,const PlanetFeature &,std::string &);
bool ExportGraph(EditorContext&,std::string&);
bool PlacePoint(Draft&, EditorContext&, glm::vec3 origin, glm::vec3 ray, bool moving,
                TerrainV2Editor* terrain = nullptr);
bool Snap(Draft&, EditorContext&, bool selectedOnly, std::string& error);
void CheckGround(Draft&,EditorContext&);
bool Lift(Draft&,EditorContext&,std::string&);
bool Apply(Draft&, EditorContext&, std::string& error, bool grade=false,bool preview=false);
void Controls(Draft&, EditorContext&, TerrainV2Editor*);
void Footer(Draft&, EditorContext&, TerrainV2Editor*);
bool Tool(Draft&, EditorContext&, DebugLineList&, bool, glm::vec3 origin, glm::vec3 direction, TerrainV2Editor*, WorldSketch&, std::shared_ptr<const SnapIndex>&);
}
