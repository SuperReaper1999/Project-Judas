#pragma once
#include "planet/PlanetGeography.h"
#include "terrain/TerrainSource.h"

struct SceneObject;
struct EditorContext;
class EditorCamera;
class DebugLineList;
struct WorldSketch;

namespace PlanetConstruction {
// Draft points, grade and water recipes are all in local, metre coordinates.
// Convert only input rays, overlays and the final authored pose.
struct Space {
    PlanetFrame frame;
    glm::dmat3 rotation{1};
    glm::dvec3 origin{0};
    Space(const PlanetSettings &s, const PlanetFrame &site, glm::dvec3 chart)
        : frame(site),rotation(site.Rotation(s)), origin(site.Origin(s,chart)) {}
    void Ray(glm::vec3 &eye,glm::vec3 &direction) const;
    void Overlay(const DebugLineList &local,DebugLineList &world,WorldSketch &sketch) const;
    glm::vec3 Point(glm::vec3 p) const { return glm::vec3(origin+rotation*frame.Embed(p)); }
};
// Reuse the local construction frame on scene open and selection focus.
bool FrameSite(EditorContext &, EditorCamera &, uint64_t object, bool opening=false);
bool Pick(const PlanetSettings &, glm::dvec3 eye, glm::dvec3 direction, PlanetFrame &, std::string &error);
bool Grid(const PlanetSettings &,const PlanetFrame &, double extent, TerrainV2::Source &, std::string &error,glm::vec3 offset={});
bool Prepare(EditorContext &,const SceneObject &,PlanetFeature, const std::string &expected,
             const TerrainV2::Source &shaped,const std::vector<unsigned char> &covered,
             PlanetSettings &result,std::string &error,glm::vec3 offset={});
bool Foundation(EditorContext &,uint64_t owner, uint64_t object,const PlanetFrame &,glm::vec3 half,
                bool level,std::string &error);
}
