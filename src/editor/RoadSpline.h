#pragma once
#include "RoadProfile.h"
#include <glm/glm.hpp>
#include <string>
#include <vector>

class DebugLineList;
struct EditorContext;
namespace RoadSpline {
struct Draft : Profile {
    bool loop=false;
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
bool Apply(Draft&, EditorContext&, std::string& error);
bool Tool(Draft&, EditorContext&, DebugLineList&, bool, glm::vec3 origin, glm::vec3 direction);
}
