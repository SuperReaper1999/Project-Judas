#pragma once
#include "planet/PlanetGeography.h"
#include <glm/glm.hpp>
#include <string>
#include <vector>
class DebugLineList;
struct WorldSketch;
class TerrainV2Editor;
struct EditorContext;
namespace TerrainV2 { struct Source; }
namespace LakeBrush {
struct Draft {
    enum Shape { Lake, River, Coastline } shape=Lake;
    float cell=1;
    enum class Mode { Basic, Advanced } mode=Mode::Basic;
    int edge=0;
    float width=12,current=2;
    std::vector<unsigned long long> reaches;
    std::vector<glm::vec2> points;
    unsigned long long terrain=0,water=0,second=0;
    float level=0,depth=3,bank=4;
    float windResponse=0;
    float runup=0; // dry metres inland available for Advanced coastal waves
    float shelf=0; // optional shore-to-drop distance, within the coastal bank
    bool headwater=false; // finite head at the start of one Advanced spline
    float fall=.5f; // descent after the head pool, in metres
    bool Release() const { return shape==River && !confluence && headwater && mode==Mode::Advanced; }
    std::string scene,original,revision,message;
    std::string secondOriginal,secondRevision;
    bool confluence=false, linked=false;
    bool dragging=false, creatingPond=false, movingPond=false;
    glm::vec2 start{};
    PlanetFrame frame;
    bool geographic=false;
    int selected=-1;
    // Read only the index when the immutable terrain asset changes. This
    // preview is never part of a recipe, history comparison or validation.
    struct {
        std::string asset;
        glm::vec2 half{};
        float inset=0;
        bool outside=false;
    } edgeGuide;
};
bool ReadFreshBed(unsigned long long,EditorContext&,TerrainV2::Source&,std::string&);
bool Load(Draft&,EditorContext&,std::string&,unsigned long long owner=0);
bool Apply(Draft&,EditorContext&,std::string&,bool preview=false);
void Controls(Draft&, EditorContext&);
void Footer(Draft&, EditorContext&, TerrainV2Editor*);
bool Tool(Draft&,EditorContext&,DebugLineList&,bool,glm::vec3,glm::vec3,TerrainV2Editor*,WorldSketch&);
}
