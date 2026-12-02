/**
 * @file CompactorLPInternal.h
 * @brief Internal difference-constraint solver, corridor/port types, and 1D compaction helpers for CompactorLP.
 */
#pragma once

#include "optimizer/CompactorLP.h"
#include "optimizer/ConstraintGeometry.h"
#include <cstdint>
#include <limits>
#include <queue>
#include <utility>
#include <vector>

namespace CompactorLPDetail {

constexpr uint8_t kBeltHorz = 1u << 0;
constexpr uint8_t kBeltVert = 1u << 1;
constexpr uint8_t kBeltTurn = 1u << 2;
constexpr uint8_t kPipeHorz = 1u << 3;
constexpr uint8_t kPipeVert = 1u << 4;
constexpr uint8_t kPipeTurn = 1u << 5;
constexpr int kMaxFoldRouterChecks = 16;

/**
 * @brief Exact integer solver for 1D mixed difference-constraint systems:
 *        minimize sum_i x_i  s.t.  x_v >= x_u + w(u, v),  x_0 = 0.
 *
 * Uses queue-based SPFA longest-path from virtual origin vertex 0.
 * Relaxing strictly (`>`) handles 0-weight equality cycles cleanly and aborts
 * immediately on positive cycles (infeasible systems).
 */
class DifferenceConstraintLP {
public:
    explicit DifferenceConstraintLP(int numNodes)
        : n_(numNodes), adj_(static_cast<size_t>(numNodes) + 1) {}

    void addLowerBound(int i, int lb) {
        addEdge(0, i + 1, lb);
    }

    void addUpperBound(int i, int ub) {
        addEdge(i + 1, 0, -ub);
    }

    // x_v - x_u >= minDelta
    void addMinDiff(int u, int v, int minDelta) {
        addEdge(u + 1, v + 1, minDelta);
    }

    // x_v - x_u <= maxDelta  <=>  x_u >= x_v - maxDelta
    void addMaxDiff(int u, int v, int maxDelta) {
        addEdge(v + 1, u + 1, -maxDelta);
    }

    // x_v - x_u == delta
    void addEquality(int u, int v, int delta) {
        addMinDiff(u, v, delta);
        addMaxDiff(u, v, delta);
    }

    bool solve(std::vector<int>& outPos) const {
        if (infeasible_) return false;

        const int vertexCount = n_ + 1;
        constexpr int kNegInf = std::numeric_limits<int>::min() / 4;

        std::vector<int> pos(vertexCount, kNegInf);
        std::vector<uint8_t> inQueue(vertexCount, 0);
        std::vector<int> relaxCount(vertexCount, 0);
        std::queue<int> q;

        pos[0] = 0;
        q.push(0);
        inQueue[0] = 1;

        while (!q.empty()) {
            const int u = q.front();
            q.pop();
            inQueue[u] = 0;

            for (const auto& [v, w] : adj_[u]) {
                const int cand = pos[u] + w;
                if (cand > pos[v]) {
                    pos[v] = cand;
                    if (v == 0 && pos[0] > 0) return false;
                    if (++relaxCount[v] > vertexCount) return false;
                    if (!inQueue[v]) {
                        q.push(v);
                        inQueue[v] = 1;
                    }
                }
            }
        }

        outPos.resize(n_);
        for (int i = 0; i < n_; ++i) {
            if (pos[i + 1] <= kNegInf / 2) return false;
            outPos[i] = pos[i + 1];
        }
        return true;
    }

private:
    void addEdge(int u, int v, int w) {
        if (u == v) {
            if (w > 0) infeasible_ = true;
            return;
        }
        for (auto& edge : adj_[u]) {
            if (edge.first == v) {
                if (w > edge.second) edge.second = w;
                return;
            }
        }
        adj_[u].emplace_back(v, w);
    }

    int n_ = 0;
    bool infeasible_ = false;
    std::vector<std::vector<std::pair<int, int>>> adj_;
};

struct ActivePortExit {
    int nodeIdx = -1;
    int dxOff = 0; ///< Exit cell X relative to node.x
    int dyOff = 0; ///< Exit cell Y relative to node.y
};


inline bool areAllRoutesValid(const std::vector<RoutedNet>& routes, size_t netCount) {
    if (routes.size() != netCount) return false;
    for (const auto& r : routes) {
        if (!r.success) return false;
    }
    return true;
}

std::vector<uint8_t> buildCorridorGrid(const std::vector<RoutedNet>& routes, int gridW, int gridH);

std::vector<ActivePortExit> extractActivePortExits(const std::vector<FacilityNode>& nodes,
                                                   const std::vector<LogicNet>& nets,
                                                   const std::vector<RoutedNet>* routes);

void redockExteriorPumps(std::vector<FacilityNode>& nodes,
                         int oldW, int oldH,
                         int newW, int newH,
                         const IOLineConfig* ioCfg);

bool compact1D(std::vector<FacilityNode>& nodes,
               const std::vector<ActivePortExit>& activeExits,
               const std::vector<RoutedNet>* routes,
               const IOLineConfig* ioCfg,
               int gridW,
               int gridH,
               bool isXAxis,
               bool reserveCorridors,
               bool reservePortKeepouts);

} // namespace CompactorLPDetail
