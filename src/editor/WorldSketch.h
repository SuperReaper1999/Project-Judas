#pragma once
#include <array>
#include <glm/glm.hpp>
#include <vector>

// Temporary Scene overlay. The actual authoring owners supply the same deck
// or water patches that they draw outlines around. Never pick or bake this.
struct WorldSketch {
    using Face = std::array<glm::vec3, 3>;
    std::vector<Face> faces;
    std::vector<glm::vec3> handles;
    struct Magnet {glm::vec3 point;bool available;bool focused=false;};
    std::vector<Magnet> magnets;
    std::array<glm::vec3,4> limit{};
    int selected = -1;
    bool water = false, ghost = false, warning = false;

    void Clear() {
        faces.clear();
        handles.clear();
        magnets.clear();
        selected = -1;
        water = ghost = warning = false;
    }
    void Quad(glm::vec3 a, glm::vec3 b, glm::vec3 c, glm::vec3 d) {
        faces.push_back({a,b,c});
        faces.push_back({a,c,d});
    }

    void Draw(const glm::mat4 &matrix, glm::vec2 position, glm::vec2 size) const;
};
