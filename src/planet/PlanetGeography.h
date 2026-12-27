#pragma once
#include "PlanetTerrain.h"
#include <cstdint>
#include <set>

// A frame is model-relative. Never reconstruct its anchor from a float transform
// after an origin change. Basis columns are local right, radial up and back.
struct PlanetFrame {
    glm::dvec3 axis{0};
    double altitude = 0;
    explicit operator bool() const { return axis != glm::dvec3(0); }
    glm::dmat3 Basis() const;
    glm::dmat3 Rotation(const PlanetSettings &) const;
    glm::dvec3 Origin(const PlanetSettings &, glm::dvec3 worldOrigin) const;
    bool operator==(const PlanetFrame &b) const {return axis==b.axis && altitude==b.altitude;}
    bool operator!=(const PlanetFrame &b) const {return !(*this==b);}
};

struct PlanetFeature {
    uint64_t id = 0; // persistent object on the owning scene
    PlanetFrame frame;
    glm::vec3 local{0};
    glm::vec3 Position(const PlanetSettings &s, glm::dvec3 origin) const {
        return glm::vec3(frame.Origin(s,origin)+frame.Rotation(s)*glm::dvec3(local));
    }
    std::string mesh; // immutable road recipe id, empty for a pond
    std::string collider;
    float bank = 0;
    glm::vec3 halfExtents{0};
    std::vector<glm::vec2> footprint;
    // Exactly one source value per shared geographic node. A zero value
    // reserves an unchanged part of a deck or bed against a conflicting edit.
    struct Node { unsigned face,x,y; float delta; };
    std::vector<Node> nodes;
    std::string source, revision;
};

class Scene;
class PlanetTiles;
struct SceneObject;
class PlanetGeography {
public:
    using Entries = std::map<uint64_t,std::shared_ptr<const PlanetFeature>>;
    static const PlanetFeature *Find(const PlanetSettings &, uint64_t id);
    static const PlanetFeature *Find(const Scene &, uint64_t id, const SceneObject *&planet);
    using Active = std::map<uint64_t,std::unique_ptr<PlanetTiles>>;
    static const PlanetFeature *Find(const Active &,uint64_t id);
    static bool ValidateOwners(const Scene &, std::string &error);
    static bool Replace(PlanetSettings &, PlanetFeature, const std::string &expected, std::string &error);
    static bool Remove(PlanetSettings &, uint64_t id, std::string &error);
    static bool Decode(PlanetSettings &, const std::string &, std::string &error);
    std::string Encode() const;
    bool Matches(const PlanetSettings &) const;
    // Enumerate only a conservative cap, including canonical seam/corner nodes.
    using Sample = std::function<bool(glm::dvec3, float &)>;
    static bool Raster(const PlanetSettings &, PlanetFeature &, double reach, const Sample &, std::string &error);
    const Entries &Features() const { return m_features; }
    size_t EncodedSize() const { return m_base.size()+m_bytes; }
    size_t Pages() const { return m_pages.size(); }
    double Maximum() const;
    double Bound(PlanetTileKey) const;
    double Delta(glm::dvec3 unitDirection) const;
    unsigned Level() const { return m_level; }
    bool Intersects(PlanetTileKey) const;
    static std::set<PlanetTileKey> Changes(const PlanetSettings &,const PlanetSettings &);
private:
    struct Page;
    unsigned m_level = 0;
    std::string m_base;
    Entries m_features;
    std::map<PlanetTileKey,std::shared_ptr<const Page>> m_pages;
    std::map<PlanetTileKey,float> m_bounds;
    size_t m_nodes = 0, m_bytes = 0;
    bool Update(const PlanetFeature *old, PlanetFeature *next, std::string &error);
};
