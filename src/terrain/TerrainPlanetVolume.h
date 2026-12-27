#pragma once
#include "TerrainSource.h"
#include <map>

namespace TerrainV2::PlanetVolume {
// One journal entry per physical sphere. Only the chart-local broadphase
// point differs between copies of that entry.
using Journals = std::map<PlanetTileKey, std::vector<Edit>>;
bool Shared(const Source &);
bool SameHistory(const Source &,const Source &);
bool ValidCopy(const Source &,const Edit &);
bool Complete(const PlanetSettings &,const Journals &,std::string &);
bool Plan(const PlanetSurface &,const std::vector<glm::dvec3> &path,double radius,double depth,
          Edit::Kind,uint32_t last,Journals &,std::string &);
bool NewPatch(const PlanetSurface &,PlanetTileKey,Source &,std::string &);
unsigned TetFlip(const PlanetChart &);
} // namespace TerrainV2::PlanetVolume
