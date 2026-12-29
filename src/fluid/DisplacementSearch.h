#pragma once
#include "GameWater.h"

namespace JudasWater::Detail {
// Valid for one displacement pass on the ordinary open-face graph. Capacity
// and edges are fixed, and recipients can only lose free space. Therefore
// distance[i] <= 1 + distance[neighbour] remains a lower bound after a fill.
// Owner-specific escape edges must always use the original search.
class DisplacementSearch {
    std::vector<int> distance;
    std::size_t credit = 0;

  public:
    void RecordWalk(std::size_t visited) { credit += visited; }

    int Nearest(int root, const std::vector<Cell> &cells, const std::vector<Face> &faces,
                const std::vector<float> &openings, const std::vector<std::vector<int>> &incident,
                std::vector<int> &path) {
        // Sparse passes avoid the extra grid. Charge speculative work against
        // previous walks so repeated misses in sealed pockets stay bounded.
        if (distance.empty()) {
            if (credit < cells.size())
                return -1;
            distance.assign(cells.size(), 0);
        }
        path.clear();
        path.push_back(root);
        for (unsigned work = 0; work < 512 && credit; ++work) {
            --credit;
            const int i = path.back();
            if (cells[i].water < cells[i].capacity)
                return i;
            int next = -1, best = int(cells.size());
            for (int f : incident[i]) {
                const auto &face = faces[f];
                const int other = face.a == i ? face.b : face.a;
                if (distance[other] < best && openings[f] > 0 &&
                    cells[other].staticCapacity > 0 && face.open > 0) {
                    best = distance[other];
                    next = other;
                    if (best < distance[i])
                        break;
                }
            }
            if (next < 0)
                return -1;
            if (best < distance[i]) {
                // Each descending edge drops exactly one hop. Reaching space
                // proves a shortest path. First edge in incident order gives
                // the same tie break as FIFO breadth-first traversal.
                path.push_back(next);
            } else {
                // No descending edge. Raise the lower bound and retry the
                // parent, which may still have a different shortest path.
                distance[i] = best + 1;
                if (i != root)
                    path.pop_back();
            }
        }
        return -1;
    }
};
} // namespace JudasWater::Detail
