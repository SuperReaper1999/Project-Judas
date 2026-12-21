#pragma once
#include "RoadProfile.h"
#include <glm/glm.hpp>
#include <string>
#include <vector>

class DebugLineList;
class TerrainV2Editor;
struct EditorContext;
namespace RoadSpline {
struct Draft : Profile {
    bool loop=false;
    int layout=0;
    unsigned long long landscape=0;
    float shoulder=3, clearance=.08f;
    std::vector<Section> sections;
    std::string modelHash;
    char preset[48]={};
    std::vector<glm::vec3> points;
    float elevation = 0;
    int selected = -1;
    bool dragging = false;
    unsigned long long object = 0;
    std::string mesh, scene, message;
};
bool Load(Draft&, EditorContext&);
bool Join(Draft&,EditorContext&,std::string&);
bool ExportGraph(EditorContext&,std::string&);
bool Snap(Draft&, EditorContext&, bool selectedOnly, std::string& error);
bool Apply(Draft&, EditorContext&, std::string& error, bool grade=false);
bool Tool(Draft&, EditorContext&, DebugLineList&, bool, glm::vec3 origin, glm::vec3 direction, TerrainV2Editor*);
}
