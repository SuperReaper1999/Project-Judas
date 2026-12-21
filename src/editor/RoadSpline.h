#pragma once
#include <glm/glm.hpp>
#include <string>
#include <vector>

class DebugLineList;
struct EditorContext;
namespace RoadSpline {
struct Draft {
    std::vector<glm::vec3> points;
    float width = 7, elevation = 0;
    int selected = -1;
    bool dragging = false;
    unsigned long long object = 0;
    std::string mesh, scene, message, asphalt, paint;
};
bool Load(Draft&, EditorContext&);
bool Apply(Draft&, EditorContext&, std::string& error);
bool Tool(Draft&, EditorContext&, DebugLineList&, bool, glm::vec3 origin, glm::vec3 direction);
}
