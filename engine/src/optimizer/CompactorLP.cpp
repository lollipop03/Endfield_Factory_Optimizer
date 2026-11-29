/** @file CompactorLP.cpp - Mixed difference-constraint LP compaction and bounded line folding. */
#include "optimizer/CompactorLP.h"
#include "core/Debug.h"
#include "core/GameData.h"
#include "optimizer/ConstraintGeometry.h"
#include "optimizer/FixedOutlineGrid.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <queue>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace {

using OptimizerGeometry::AttachmentSide;
using OptimizerGeometry::LayoutBounds;
using OptimizerGeometry::analyzeWolongAttachments;
using OptimizerGeometry::calcInteriorLayoutBounds;
using OptimizerGeometry::calcIOLinePenalty;
using OptimizerGeometry::calcOverlapArea;
using OptimizerGeometry::calcPowerPenalty;
using OptimizerGeometry::getNodePowerSupplyReach;
using OptimizerGeometry::isExteriorWaterExtractor;
using OptimizerGeometry::isLoaderAttachedToTarget;
using OptimizerGeometry::isNodePoweredByPylon;
using OptimizerGeometry::isValidExteriorWaterDock;
using OptimizerGeometry::isValidNorthValleyAttachment;
using OptimizerGeometry::isValidWestValleyAttachment;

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

bool areAllRoutesValid(const std::vector<RoutedNet>& routes, size_t netCount) {
    if (routes.size() != netCount) return false;
    for (const auto& r : routes) {
        if (!r.success) return false;
    }
    return true;
}

std::vector<uint8_t> buildCorridorGrid(const std::vector<RoutedNet>& routes, int gridW, int gridH) {
    std::vector<uint8_t> grid(static_cast<size_t>(std::max(0, gridW)) * std::max(0, gridH), 0);
    if (gridW <= 0 || gridH <= 0) return grid;

    for (const auto& r : routes) {
        if (!r.success || r.transport == TransportKind::UndergroundConduit || r.path.size() <= 2) continue;
        const bool isPipe = (r.transport == TransportKind::Pipe);
        const uint8_t horzBit = isPipe ? kPipeHorz : kBeltHorz;
        const uint8_t vertBit = isPipe ? kPipeVert : kBeltVert;
        const uint8_t turnBit = isPipe ? kPipeTurn : kBeltTurn;
        for (size_t i = 1; i + 1 < r.path.size(); ++i) {
            const auto& prev = r.path[i - 1];
            const auto& cur = r.path[i];
            const auto& next = r.path[i + 1];
            if (cur.x < 0 || cur.x >= gridW || cur.y < 0 || cur.y >= gridH) continue;

            const int inDir = (cur.x != prev.x) ? 1 : 2;
            const int outDir = (next.x != cur.x) ? 1 : 2;
            uint8_t& cell = grid[static_cast<size_t>(cur.y) * gridW + cur.x];
            if (inDir == 1 || outDir == 1) cell |= horzBit;
            if (inDir == 2 || outDir == 2) cell |= vertBit;
            if (inDir != outDir) cell |= turnBit;
        }
    }
    return grid;
}

std::vector<ActivePortExit> extractActivePortExits(const std::vector<FacilityNode>& nodes,
                                                   const std::vector<LogicNet>& nets,
                                                   const std::vector<RoutedNet>* routes) {
    std::vector<ActivePortExit> exits;
    if (nodes.empty() || nets.empty()) return exits;

    std::unordered_map<int, int> idToIdx;
    idToIdx.reserve(nodes.size() * 2 + 1);
    for (int i = 0; i < static_cast<int>(nodes.size()); ++i) {
        idToIdx[nodes[i].id] = i;
    }

    std::unordered_set<int64_t> seen;
    seen.reserve(nets.size() * 2 + 1);
    auto addExit = [&](int nodeIdx, const Port& port) {
        const int dxOff = (port.x + port.dx) - nodes[nodeIdx].x;
        const int dyOff = (port.y + port.dy) - nodes[nodeIdx].y;
        const int64_t key = (static_cast<int64_t>(nodeIdx) << 32) ^
                            ((static_cast<int64_t>(dxOff & 0xFFFF)) << 16) ^
                            static_cast<int64_t>(dyOff & 0xFFFF);
        if (seen.insert(key).second) {
            exits.push_back({nodeIdx, dxOff, dyOff});
        }
    };

    const bool hasValidRoutes = (routes != nullptr && areAllRoutesValid(*routes, nets.size()));
    for (size_t e = 0; e < nets.size(); ++e) {
        const auto& net = nets[e];
        if (net.transport == TransportKind::UndergroundConduit) continue;
        auto itSrc = idToIdx.find(net.srcId);
        auto itDst = idToIdx.find(net.dstId);
        if (itSrc == idToIdx.end() || itDst == idToIdx.end()) continue;

        const int srcIdx = itSrc->second;
        const int dstIdx = itDst->second;

        if (hasValidRoutes) {
            const auto& r = (*routes)[e];
            if (r.path.size() <= 2) continue; // Direct IO attachment needs no external belt cell

            const auto& srcOuts = nodes[srcIdx].getWorldOutputs();
            const auto& dstIns = nodes[dstIdx].getWorldInputs();
            const int srcPortIdx = (r.srcPortIdx >= 0) ? r.srcPortIdx : net.srcPortIdx;
            const int dstPortIdx = (r.dstPortIdx >= 0) ? r.dstPortIdx : net.dstPortIdx;
            if (srcPortIdx >= 0 && srcPortIdx < static_cast<int>(srcOuts.size())) {
                addExit(srcIdx, srcOuts[srcPortIdx]);
            }
            if (dstPortIdx >= 0 && dstPortIdx < static_cast<int>(dstIns.size())) {
                addExit(dstIdx, dstIns[dstPortIdx]);
            }
        } else {
            if (allowsDirectIOAttachment(nodes[srcIdx].typeId, nodes[dstIdx].typeId)) continue;
            const auto& srcOuts = nodes[srcIdx].getWorldOutputs();
            const auto& dstIns = nodes[dstIdx].getWorldInputs();
            if (net.srcPortIdx >= 0 && net.srcPortIdx < static_cast<int>(srcOuts.size())) {
                addExit(srcIdx, srcOuts[net.srcPortIdx]);
            }
            if (net.dstPortIdx >= 0 && net.dstPortIdx < static_cast<int>(dstIns.size())) {
                addExit(dstIdx, dstIns[net.dstPortIdx]);
            }
        }
    }
    return exits;
}

void addWolongCoupling(DifferenceConstraintLP& lp,
                       const std::vector<FacilityNode>& nodes,
                       int anchorIdx,
                       int neighborIdx,
                       AttachmentSide side,
                       bool isXAxis) {
    const auto& anchor = nodes[anchorIdx];
    const auto& neighbor = nodes[neighborIdx];
    const int aw = anchor.getW();
    const int ah = anchor.getH();
    const int nw = neighbor.getW();
    const int nh = neighbor.getH();

    switch (side) {
        case AttachmentSide::Top:
            if (isXAxis) {
                lp.addMinDiff(neighborIdx, anchorIdx, 0);
                lp.addMaxDiff(neighborIdx, anchorIdx, nw - aw);
            } else {
                lp.addEquality(neighborIdx, anchorIdx, nh);
            }
            break;
        case AttachmentSide::Bottom:
            if (isXAxis) {
                lp.addMinDiff(neighborIdx, anchorIdx, 0);
                lp.addMaxDiff(neighborIdx, anchorIdx, nw - aw);
            } else {
                lp.addEquality(anchorIdx, neighborIdx, ah);
            }
            break;
        case AttachmentSide::Left:
            if (isXAxis) {
                lp.addEquality(neighborIdx, anchorIdx, nw);
            } else {
                lp.addMinDiff(neighborIdx, anchorIdx, 0);
                lp.addMaxDiff(neighborIdx, anchorIdx, nh - ah);
            }
            break;
        case AttachmentSide::Right:
            if (isXAxis) {
                lp.addEquality(anchorIdx, neighborIdx, aw);
            } else {
                lp.addMinDiff(neighborIdx, anchorIdx, 0);
                lp.addMaxDiff(neighborIdx, anchorIdx, nh - ah);
            }
            break;
    }
}

void addBusTreeCoupling(DifferenceConstraintLP& lp,
                        const std::vector<FacilityNode>& nodes,
                        int parentIdx,
                        int childIdx,
                        AttachmentSide sideOnParent,
                        bool isXAxis) {
    const auto& parent = nodes[parentIdx];
    const auto& child = nodes[childIdx];
    const int pw = parent.getW();
    const int ph = parent.getH();
    const int cw = child.getW();
    const int ch = child.getH();

    switch (sideOnParent) {
        case AttachmentSide::Top:
            if (isXAxis) {
                lp.addMinDiff(parentIdx, childIdx, 1 - cw);
                lp.addMaxDiff(parentIdx, childIdx, pw - 1);
            } else {
                lp.addEquality(childIdx, parentIdx, ch);
            }
            break;
        case AttachmentSide::Bottom:
            if (isXAxis) {
                lp.addMinDiff(parentIdx, childIdx, 1 - cw);
                lp.addMaxDiff(parentIdx, childIdx, pw - 1);
            } else {
                lp.addEquality(parentIdx, childIdx, ph);
            }
            break;
        case AttachmentSide::Left:
            if (isXAxis) {
                lp.addEquality(childIdx, parentIdx, cw);
            } else {
                lp.addMinDiff(parentIdx, childIdx, 1 - ch);
                lp.addMaxDiff(parentIdx, childIdx, ph - 1);
            }
            break;
        case AttachmentSide::Right:
            if (isXAxis) {
                lp.addEquality(parentIdx, childIdx, pw);
            } else {
                lp.addMinDiff(parentIdx, childIdx, 1 - ch);
                lp.addMaxDiff(parentIdx, childIdx, ph - 1);
            }
            break;
    }
}

void redockExteriorPumps(std::vector<FacilityNode>& nodes,
                         int oldW, int oldH,
                         int newW, int newH,
                         const IOLineConfig* ioCfg) {
    if (!ioCfg || !ioCfg->isWolong() || (oldW == newW && oldH == newH)) return;
    for (auto& n : nodes) {
        if (!isExternalFluidExtractorType(n.typeId)) continue;
        if (n.x == oldW && newW != oldW) {
            n.x = newW;
            n.invalidatePortCache();
        }
        if (n.y == oldH && newH != oldH) {
            n.y = newH;
            n.invalidatePortCache();
        }
    }
}

bool compact1D(std::vector<FacilityNode>& nodes,
               const std::vector<ActivePortExit>& activeExits,
               const std::vector<RoutedNet>* routes,
               const IOLineConfig* ioCfg,
               int gridW,
               int gridH,
               bool isXAxis,
               bool reserveCorridors,
               bool reservePortKeepouts) {
    const int n = static_cast<int>(nodes.size());
    if (n == 0) return false;

    DifferenceConstraintLP lp(n);
    const int axisMax = isXAxis ? gridW : gridH;

    // 1. Default origin lower bounds and active grid upper bounds.
    std::vector<int> exteriorDockSide(n, -1);
    bool allInGrid = (gridW > 0 && gridH > 0);
    for (int i = 0; i < n; ++i) {
        const int w = nodes[i].getW();
        const int h = nodes[i].getH();
        int dockSide = -1;
        if (isExteriorWaterExtractor(nodes[i], ioCfg) &&
            isValidExteriorWaterDock(nodes[i], gridW, gridH, *ioCfg, &dockSide)) {
            exteriorDockSide[i] = dockSide;
            if (dockSide == IOLineConfig::WATER_W) {
                if (isXAxis) { lp.addLowerBound(i, -w); lp.addUpperBound(i, -w); }
                else { lp.addLowerBound(i, 0); if (gridH - h >= 0) lp.addUpperBound(i, gridH - h); }
            } else if (dockSide == IOLineConfig::WATER_E) {
                if (isXAxis) { lp.addLowerBound(i, gridW); lp.addUpperBound(i, gridW); }
                else { lp.addLowerBound(i, 0); if (gridH - h >= 0) lp.addUpperBound(i, gridH - h); }
            } else if (dockSide == IOLineConfig::WATER_N) {
                if (isXAxis) { lp.addLowerBound(i, 0); if (gridW - w >= 0) lp.addUpperBound(i, gridW - w); }
                else { lp.addLowerBound(i, -h); lp.addUpperBound(i, -h); }
            } else { // WATER_S
                if (isXAxis) { lp.addLowerBound(i, 0); if (gridW - w >= 0) lp.addUpperBound(i, gridW - w); }
                else { lp.addLowerBound(i, gridH); lp.addUpperBound(i, gridH); }
            }
            continue;
        }

        const int dim = isXAxis ? w : h;
        const int coord = isXAxis ? nodes[i].x : nodes[i].y;
        lp.addLowerBound(i, 0);
        if (axisMax > 0 && coord >= 0 && coord + dim <= axisMax) {
            lp.addUpperBound(i, axisMax - dim);
        }
        if (nodes[i].x < 0 || nodes[i].y < 0 ||
            nodes[i].x + w > gridW ||
            nodes[i].y + h > gridH) {
            allInGrid = false;
        }
    }

    // 2. AABB non-overlap + belt-corridor separation constraints.
    if (allInGrid) {
        std::vector<int> owner(static_cast<size_t>(gridW) * gridH, -1);
        bool hasOverlap = false;
        for (int i = 0; i < n && !hasOverlap; ++i) {
            if (exteriorDockSide[i] >= 0) continue;
            const int w = nodes[i].getW();
            const int h = nodes[i].getH();
            for (int y = nodes[i].y; y < nodes[i].y + h; ++y) {
                for (int x = nodes[i].x; x < nodes[i].x + w; ++x) {
                    int& slot = owner[static_cast<size_t>(y) * gridW + x];
                    if (slot != -1) {
                        hasOverlap = true;
                        break;
                    }
                    slot = i;
                }
            }
        }
        // Preserve non-overlap among exterior pumps docked along the same boundary side.
        for (int i = 0; i < n && !hasOverlap; ++i) {
            if (exteriorDockSide[i] < 0) continue;
            for (int j = 0; j < n; ++j) {
                if (i == j || exteriorDockSide[j] != exteriorDockSide[i]) continue;
                if (nodes[i].overlaps(nodes[j])) {
                    hasOverlap = true;
                    break;
                }
                const bool sideIsHorizontal =
                    (exteriorDockSide[i] == IOLineConfig::WATER_N || exteriorDockSide[i] == IOLineConfig::WATER_S);
                if (isXAxis && sideIsHorizontal && nodes[i].x + nodes[i].getW() <= nodes[j].x) {
                    lp.addMinDiff(i, j, nodes[i].getW());
                } else if (!isXAxis && !sideIsHorizontal && nodes[i].y + nodes[i].getH() <= nodes[j].y) {
                    lp.addMinDiff(i, j, nodes[i].getH());
                }
            }
        }

        if (!hasOverlap) {
            const std::vector<uint8_t> corridorGrid =
                (reserveCorridors && routes) ? buildCorridorGrid(*routes, gridW, gridH) : std::vector<uint8_t>{};
            const bool useCorridors = !corridorGrid.empty();

            if (isXAxis) {
                for (int y = 0; y < gridH; ++y) {
                    int prevNode = -1;
                    int beltNonComp = 0;
                    bool hasAxisBelt = false;
                    int pipeNonComp = 0;
                    bool hasAxisPipe = false;
                    const size_t rowBase = static_cast<size_t>(y) * gridW;

                    for (int x = 0; x < gridW; ++x) {
                        const int curr = owner[rowBase + x];
                        if (curr == -1) {
                            if (prevNode != -1 && useCorridors) {
                                const uint8_t b = corridorGrid[rowBase + x];
                                if ((b & (kBeltVert | kBeltTurn)) != 0) ++beltNonComp;
                                if ((b & kBeltHorz) != 0) hasAxisBelt = true;
                                if ((b & (kPipeVert | kPipeTurn)) != 0) ++pipeNonComp;
                                if ((b & kPipeHorz) != 0) hasAxisPipe = true;
                            }
                        } else {
                            if (prevNode != -1 && curr != prevNode) {
                                const int curGap = nodes[curr].x - (nodes[prevNode].x + nodes[prevNode].getW());
                                const int beltReq = std::max(beltNonComp, hasAxisBelt ? 1 : 0);
                                const int pipeReq = std::max(pipeNonComp, hasAxisPipe ? 1 : 0);
                                int reqGap = useCorridors ? std::max(beltReq, pipeReq) : 0;
                                reqGap = std::clamp(reqGap, 0, std::max(0, curGap));
                                lp.addMinDiff(prevNode, curr, nodes[prevNode].getW() + reqGap);
                            }
                            prevNode = curr;
                            beltNonComp = 0;
                            hasAxisBelt = false;
                            pipeNonComp = 0;
                            hasAxisPipe = false;
                        }
                    }
                }
            } else {
                for (int x = 0; x < gridW; ++x) {
                    int prevNode = -1;
                    int beltNonComp = 0;
                    bool hasAxisBelt = false;
                    int pipeNonComp = 0;
                    bool hasAxisPipe = false;

                    for (int y = 0; y < gridH; ++y) {
                        const size_t idx = static_cast<size_t>(y) * gridW + x;
                        const int curr = owner[idx];
                        if (curr == -1) {
                            if (prevNode != -1 && useCorridors) {
                                const uint8_t b = corridorGrid[idx];
                                if ((b & (kBeltHorz | kBeltTurn)) != 0) ++beltNonComp;
                                if ((b & kBeltVert) != 0) hasAxisBelt = true;
                                if ((b & (kPipeHorz | kPipeTurn)) != 0) ++pipeNonComp;
                                if ((b & kPipeVert) != 0) hasAxisPipe = true;
                            }
                        } else {
                            if (prevNode != -1 && curr != prevNode) {
                                const int curGap = nodes[curr].y - (nodes[prevNode].y + nodes[prevNode].getH());
                                const int beltReq = std::max(beltNonComp, hasAxisBelt ? 1 : 0);
                                const int pipeReq = std::max(pipeNonComp, hasAxisPipe ? 1 : 0);
                                int reqGap = useCorridors ? std::max(beltReq, pipeReq) : 0;
                                reqGap = std::clamp(reqGap, 0, std::max(0, curGap));
                                lp.addMinDiff(prevNode, curr, nodes[prevNode].getH() + reqGap);
                            }
                            prevNode = curr;
                            beltNonComp = 0;
                            hasAxisBelt = false;
                            pipeNonComp = 0;
                            hasAxisPipe = false;
                        }
                    }
                }
            }
        } else {
            return false; // Do not compact overlapping layouts
        }
    } else {
        // Fallback O(N^2) AABB ordering when any node sits outside the active grid.
        for (int i = 0; i < n; ++i) {
            for (int j = 0; j < n; ++j) {
                if (i == j) continue;
                if (isXAxis) {
                    const int ay1 = nodes[i].y, ay2 = nodes[i].y + nodes[i].getH();
                    const int by1 = nodes[j].y, by2 = nodes[j].y + nodes[j].getH();
                    if (std::max(ay1, by1) < std::min(ay2, by2) &&
                        nodes[i].x + nodes[i].getW() <= nodes[j].x) {
                        lp.addMinDiff(i, j, nodes[i].getW());
                    }
                } else {
                    const int ax1 = nodes[i].x, ax2 = nodes[i].x + nodes[i].getW();
                    const int bx1 = nodes[j].x, bx2 = nodes[j].x + nodes[j].getW();
                    if (std::max(ax1, bx1) < std::min(ax2, bx2) &&
                        nodes[i].y + nodes[i].getH() <= nodes[j].y) {
                        lp.addMinDiff(i, j, nodes[i].getH());
                    }
                }
            }
        }
    }

    // 3. Active port-exit keep-out constraints (prevents facing, corner, and West/North OOB crushing).
    if (reservePortKeepouts) {
        for (const auto& ex : activeExits) {
            const int i = ex.nodeIdx;
            const int exitX = nodes[i].x + ex.dxOff;
            const int exitY = nodes[i].y + ex.dyOff;

            if (isXAxis) {
                if (exteriorDockSide[i] < 0 && ex.dxOff < 0 && exitX >= 0) {
                    lp.addLowerBound(i, -ex.dxOff);
                }
                for (int j = 0; j < n; ++j) {
                    if (j == i || exteriorDockSide[j] >= 0) continue;
                    if (exitY < nodes[j].y || exitY >= nodes[j].y + nodes[j].getH()) continue;
                    if (exitX + 1 <= nodes[j].x) {
                        lp.addMinDiff(i, j, ex.dxOff + 1);
                    } else if (nodes[j].x + nodes[j].getW() <= exitX) {
                        lp.addMinDiff(j, i, nodes[j].getW() - ex.dxOff);
                    }
                }
            } else {
                if (exteriorDockSide[i] < 0 && ex.dyOff < 0 && exitY >= 0) {
                    lp.addLowerBound(i, -ex.dyOff);
                }
                for (int j = 0; j < n; ++j) {
                    if (j == i || exteriorDockSide[j] >= 0) continue;
                    if (exitX < nodes[j].x || exitX >= nodes[j].x + nodes[j].getW()) continue;
                    if (exitY + 1 <= nodes[j].y) {
                        lp.addMinDiff(i, j, ex.dyOff + 1);
                    } else if (nodes[j].y + nodes[j].getH() <= exitY) {
                        lp.addMinDiff(j, i, nodes[j].getH() - ex.dyOff);
                    }
                }
            }
        }
    }

    // 4. Electric / Xiranite Pylon Chebyshev coverage constraints (exact 12x12 field).
    std::vector<int> pylonIndices;
    for (int i = 0; i < n; ++i) {
        if (getNodePowerSupplyReach(nodes[i]) > 0) pylonIndices.push_back(i);
    }
    if (!pylonIndices.empty()) {
        for (int i = 0; i < n; ++i) {
            if (getNodePowerSupplyReach(nodes[i]) > 0) continue;
            if (isExteriorWaterExtractor(nodes[i], ioCfg)) continue;
            const auto* ft = GameData::instance().getFacilityType(nodes[i].typeId);
            if (!ft || ft->powerConsumption <= 0) continue;

            int bestPylon = -1;
            float bestDist = std::numeric_limits<float>::infinity();
            for (int p : pylonIndices) {
                if (!isNodePoweredByPylon(nodes[i], nodes[p])) continue;
                const float dist = std::abs(nodes[i].centerX() - nodes[p].centerX()) +
                                   std::abs(nodes[i].centerY() - nodes[p].centerY());
                if (dist < bestDist) {
                    bestDist = dist;
                    bestPylon = p;
                }
            }
            if (bestPylon >= 0) {
                const int reach = getNodePowerSupplyReach(nodes[bestPylon]);
                const int pDim = isXAxis ? nodes[bestPylon].getW() : nodes[bestPylon].getH();
                const int iDim = isXAxis ? nodes[i].getW() : nodes[i].getH();
                lp.addMaxDiff(bestPylon, i, pDim + reach - 1);
                lp.addMaxDiff(i, bestPylon, iDim + reach - 1);
            }
        }
    }

    // 5. Valley IV perimeter IO & Wolong Depot Bus coupling constraints.
    if (ioCfg != nullptr) {
        if (!ioCfg->isWolong()) {
            for (int i = 0; i < n; ++i) {
                if (!isLoaderOrUnloaderType(nodes[i].typeId)) continue;

                if (isValidNorthValleyAttachment(nodes[i], *ioCfg)) {
                    if (isXAxis) {
                        const int maxX = ioCfg->northLength() - nodes[i].getW();
                        if (maxX >= 0) lp.addUpperBound(i, maxX);
                    } else {
                        lp.addUpperBound(i, 0); // Lock flush to y == 0
                    }
                } else if (isValidWestValleyAttachment(nodes[i], *ioCfg)) {
                    if (isXAxis) {
                        lp.addUpperBound(i, 0); // Lock flush to x == 0
                    } else {
                        const int maxY = ioCfg->westLength() - nodes[i].getH();
                        if (maxY >= 0) lp.addUpperBound(i, maxY);
                    }
                }
            }
        } else {
            const auto wolong = analyzeWolongAttachments(nodes, ioCfg);
            if (wolong.hasBusEntities) {
                // Preserve multi-hop Depot Bus BFS spanning tree (orthogonal >=1-tile touch).
                for (const auto& link : wolong.busTreeLinks) {
                    addBusTreeCoupling(lp, nodes, link.parentIdx, link.childIdx, link.side, isXAxis);
                }

                // Preserve Wolong Loader/Unloader attachment to its valid Bus Port or Bus Section.
                std::vector<int> validTargets;
                for (int t = 0; t < n; ++t) {
                    if (!isDepotBusType(nodes[t].typeId)) continue;
                    if (isDepotBusPortType(nodes[t].typeId) && !wolong.validPortNodeIds.count(nodes[t].id)) continue;
                    if (isDepotBusSectionType(nodes[t].typeId) && !wolong.validSectionNodeIds.count(nodes[t].id)) continue;
                    validTargets.push_back(t);
                }

                for (int i = 0; i < n; ++i) {
                    if (!isLoaderOrUnloaderType(nodes[i].typeId)) continue;
                    for (int targetIdx : validTargets) {
                        AttachmentSide side = AttachmentSide::Top;
                        if (isLoaderAttachedToTarget(nodes[i], nodes[targetIdx], &side)) {
                            addWolongCoupling(lp, nodes, i, targetIdx, side, isXAxis);
                            break;
                        }
                    }
                }
            }
        }
    }

    std::vector<int> solvedPos;
    if (!lp.solve(solvedPos)) {
        DEBUG_LOG("LP", "1D LP solve infeasible on " << (isXAxis ? "X" : "Y") << "-axis; keeping layout");
        return false;
    }

    bool changed = false;
    for (int i = 0; i < n; ++i) {
        int& coord = isXAxis ? nodes[i].x : nodes[i].y;
        if (coord != solvedPos[i]) {
            coord = solvedPos[i];
            nodes[i].invalidatePortCache();
            changed = true;
        }
    }
    return changed;
}

int64_t calcValidEnergy(const std::vector<FacilityNode>& nodes,
                        const std::vector<LogicNet>& nets,
                        const std::vector<RoutedNet>& routes,
                        int alpha,
                        int zeta) {
    std::unordered_map<int, int> idToIdx;
    idToIdx.reserve(nodes.size() * 2 + 1);
    for (int i = 0; i < static_cast<int>(nodes.size()); ++i) {
        idToIdx[nodes[i].id] = i;
    }

    int wireLen = 0;
    int bends = 0;
    for (size_t e = 0; e < nets.size(); ++e) {
        const auto& net = nets[e];
        if (net.transport == TransportKind::UndergroundConduit) continue;
        auto itS = idToIdx.find(net.srcId);
        auto itD = idToIdx.find(net.dstId);
        if (itS == idToIdx.end() || itD == idToIdx.end()) continue;

        const auto& src = nodes[itS->second];
        const auto& dst = nodes[itD->second];
        int dist = std::abs(src.x - dst.x) + std::abs(src.y - dst.y);

        if (e < routes.size() && routes[e].success) {
            bends += routes[e].bends;
            const auto& srcOuts = src.getWorldOutputs();
            const auto& dstIns = dst.getWorldInputs();
            if (routes[e].srcPortIdx >= 0 && routes[e].srcPortIdx < static_cast<int>(srcOuts.size()) &&
                routes[e].dstPortIdx >= 0 && routes[e].dstPortIdx < static_cast<int>(dstIns.size())) {
                const auto& po = srcOuts[routes[e].srcPortIdx];
                const auto& pi = dstIns[routes[e].dstPortIdx];
                dist = std::abs(po.x - pi.x) + std::abs(po.y - pi.y);
            }
        }
        wireLen += dist;
    }

    return static_cast<int64_t>(alpha) * wireLen + static_cast<int64_t>(zeta) * bends;
}

struct BestSnapshot {
    std::vector<FacilityNode> nodes;
    std::vector<RoutedNet> routes;
    int gridW = 0;
    int gridH = 0;
    int64_t energy = std::numeric_limits<int64_t>::max();
    bool valid = false;

    int area() const noexcept { return gridW * gridH; }
};

bool isStrictlyBetter(int candW, int candH, int64_t candEnergy, const BestSnapshot& best) {
    if (!best.valid) return true;
    const int candArea = candW * candH;
    const int bestArea = best.area();
    return candArea < bestArea || (candArea == bestArea && candEnergy < best.energy);
}

bool haveNodesMoved(const std::vector<FacilityNode>& a, const std::vector<FacilityNode>& b) {
    if (a.size() != b.size()) return true;
    for (size_t i = 0; i < a.size(); ++i) {
        if (a[i].x != b[i].x || a[i].y != b[i].y) return true;
    }
    return false;
}

bool evaluateAndAccept(const std::vector<FacilityNode>& candNodes,
                       const std::vector<LogicNet>& nets,
                       const CompactorLP::Options& opts,
                       const std::vector<ActivePortExit>& refExits,
                       BestSnapshot& best,
                       int& routerCalls,
                       RouterWorkspace& workspace) {
    if (candNodes.empty()) return false;

    // Fast O(N) feasibility pre-checks before touching A* routing.
    if (calcOverlapArea(candNodes) > 0) return false;
    if (best.valid && calcPowerPenalty(candNodes, opts.ioLineConfig) > 0) return false;
    if (best.valid && calcIOLinePenalty(candNodes, opts.ioLineConfig, &nets, best.gridW, best.gridH) > 0) return false;

    const LayoutBounds bounds = calcInteriorLayoutBounds(candNodes, opts.ioLineConfig);
    if (bounds.minX < 0 || bounds.minY < 0) return false;

    int extMinW = bounds.maxX;
    int extMinH = bounds.maxY;
    if (opts.ioLineConfig && opts.ioLineConfig->isWolong()) {
        for (const auto& n : candNodes) {
            if (!isExternalFluidExtractorType(n.typeId)) continue;
            if (n.y == -n.getH() || n.y == best.gridH) {
                extMinW = std::max(extMinW, n.x + n.getW());
            }
            if (n.x == -n.getW() || n.x == best.gridW) {
                extMinH = std::max(extMinH, n.y + n.getH());
            }
            // Reserve 1 inward pipe-entry cell if an East/South pump would redock flush onto a building.
            const auto& outs = n.getWorldOutputs();
            for (const auto& po : outs) {
                if (po.kind != TransportKind::Pipe) continue;
                if (n.x == best.gridW && po.dx == -1) {
                    const int entryY = po.y;
                    for (const auto& other : candNodes) {
                        if (other.id == n.id || isExteriorWaterExtractor(other, opts.ioLineConfig)) continue;
                        if (other.x + other.getW() == bounds.maxX &&
                            entryY >= other.y && entryY < other.y + other.getH()) {
                            extMinW = std::max(extMinW, bounds.maxX + 1);
                            break;
                        }
                    }
                }
                if (n.y == best.gridH && po.dy == -1) {
                    const int entryX = po.x;
                    for (const auto& other : candNodes) {
                        if (other.id == n.id || isExteriorWaterExtractor(other, opts.ioLineConfig)) continue;
                        if (other.y + other.getH() == bounds.maxY &&
                            entryX >= other.x && entryX < other.x + other.getW()) {
                            extMinH = std::max(extMinH, bounds.maxY + 1);
                            break;
                        }
                    }
                }
            }
        }
    }

    const int minW = std::max(FixedOutlineGrid::MIN_DIMENSION, std::min(opts.minGridSize, best.gridW));
    const int minH = std::max(FixedOutlineGrid::MIN_DIMENSION, std::min(opts.minGridSize, best.gridH));

    // Include East/South active port exit extents so tight probe doesn't clip perimeter ports.
    int portMaxX = extMinW;
    int portMaxY = extMinH;
    for (const auto& ex : refExits) {
        if (ex.nodeIdx < 0 || ex.nodeIdx >= static_cast<int>(candNodes.size())) continue;
        if (isExteriorWaterExtractor(candNodes[ex.nodeIdx], opts.ioLineConfig)) continue;
        portMaxX = std::max(portMaxX, candNodes[ex.nodeIdx].x + ex.dxOff + 1);
        portMaxY = std::max(portMaxY, candNodes[ex.nodeIdx].y + ex.dyOff + 1);
    }

    const int tightW = opts.allowShrinkGrid
        ? std::clamp(std::max(extMinW, portMaxX), minW, best.gridW)
        : best.gridW;
    const int tightH = opts.allowShrinkGrid
        ? std::clamp(std::max(extMinH, portMaxY), minH, best.gridH)
        : best.gridH;

    if (extMinW > best.gridW || extMinH > best.gridH) return false;

    auto tryRouteAt = [&](int w, int h,
                          std::vector<FacilityNode>& outNodes,
                          std::vector<RoutedNet>& outRoutes) -> bool {
        if (extMinW > w || extMinH > h) return false;
        outNodes = candNodes;
        redockExteriorPumps(outNodes, best.gridW, best.gridH, w, h, opts.ioLineConfig);
        if (calcOverlapArea(outNodes) > 0) return false;
        if (calcPowerPenalty(outNodes, opts.ioLineConfig) > 0) return false;
        if (calcIOLinePenalty(outNodes, opts.ioLineConfig, &nets, w, h) > 0) return false;
        ++routerCalls;
        outRoutes = Router::routeAll(outNodes, nets, w, h, opts.bendWeight, opts.enableDynamicPorts, nullptr, &workspace);
        return areAllRoutesValid(outRoutes, nets.size());
    };

    int chosenW = tightW;
    int chosenH = tightH;
    std::vector<FacilityNode> chosenNodes;
    std::vector<RoutedNet> candRoutes;

    bool routed = tryRouteAt(tightW, tightH, chosenNodes, candRoutes);
    if (!routed && opts.allowShrinkGrid && (tightW < best.gridW || tightH < best.gridH)) {
        // Fallback: allow perimeter belt detour inside current best box, then tighten to actual belt bounds.
        if (tryRouteAt(best.gridW, best.gridH, chosenNodes, candRoutes)) {
            int reqW = extMinW;
            int reqH = extMinH;
            for (const auto& r : candRoutes) {
                if (r.transport == TransportKind::UndergroundConduit) continue;
                for (size_t pi = 0; pi < r.path.size(); ++pi) {
                    const auto& pt = r.path[pi];
                    if (pi == 0 && (pt.x < 0 || pt.y < 0 || pt.x >= best.gridW || pt.y >= best.gridH)) {
                        continue; // Exterior water extractor source port sits outside the grid border
                    }
                    reqW = std::max(reqW, pt.x + 1);
                    reqH = std::max(reqH, pt.y + 1);
                }
            }
            reqW = std::clamp(reqW, minW, best.gridW);
            reqH = std::clamp(reqH, minH, best.gridH);

            if (reqW < best.gridW || reqH < best.gridH) {
                std::vector<FacilityNode> verifiedNodes;
                std::vector<RoutedNet> verifiedRoutes;
                if (tryRouteAt(reqW, reqH, verifiedNodes, verifiedRoutes)) {
                    chosenW = reqW;
                    chosenH = reqH;
                    chosenNodes = std::move(verifiedNodes);
                    candRoutes = std::move(verifiedRoutes);
                    routed = true;
                } else {
                    chosenW = best.gridW;
                    chosenH = best.gridH;
                    routed = true;
                }
            } else {
                chosenW = best.gridW;
                chosenH = best.gridH;
                routed = true;
            }
        }
    }

    if (!routed) return false;

    const int64_t candEnergy = calcValidEnergy(chosenNodes, nets, candRoutes, opts.alpha, opts.zeta);
    if (!isStrictlyBetter(chosenW, chosenH, candEnergy, best)) {
        return false;
    }

    best.nodes = std::move(chosenNodes);
    best.routes = std::move(candRoutes);
    best.gridW = chosenW;
    best.gridH = chosenH;
    best.energy = candEnergy;
    best.valid = true;
    return true;
}

bool runLPStage(const std::vector<LogicNet>& nets,
                const CompactorLP::Options& opts,
                bool reserveCorridors,
                bool reservePortKeepouts,
                int maxPassesPerBranch,
                BestSnapshot& best,
                int& lpPassesRun,
                int& routerCalls,
                RouterWorkspace& workspace) {
    bool stageImproved = false;
    const auto baseNodes = best.nodes;
    const auto baseRoutes = best.routes;
    const auto baseExits = extractActivePortExits(baseNodes, nets, best.valid ? &baseRoutes : nullptr);

    auto runBranch = [&](bool firstX) {
        std::vector<FacilityNode> cand = baseNodes;
        bool movedAny = false;
        bool firstPassDone = false;

        for (int iter = 0; iter < maxPassesPerBranch; ++iter) {
            const std::vector<RoutedNet>* routesForFirst = (!firstPassDone && best.valid) ? &baseRoutes : nullptr;
            const bool c1 = compact1D(cand, baseExits, routesForFirst, opts.ioLineConfig,
                                      best.gridW, best.gridH, firstX,
                                      reserveCorridors && (routesForFirst != nullptr),
                                      reservePortKeepouts);
            ++lpPassesRun;
            firstPassDone = true;

            const bool c2 = compact1D(cand, baseExits, nullptr, opts.ioLineConfig,
                                      best.gridW, best.gridH, !firstX,
                                      false,
                                      reservePortKeepouts);
            ++lpPassesRun;
            if (!c1 && !c2) break;
            movedAny = true;
        }

        if (movedAny && haveNodesMoved(cand, best.nodes)) {
            static const std::vector<ActivePortExit> kNoExits;
            const auto& evalExits = reservePortKeepouts ? baseExits : kNoExits;
            if (evaluateAndAccept(cand, nets, opts, evalExits, best, routerCalls, workspace)) {
                stageImproved = true;
                return true;
            }
        }
        return false;
    };

    const bool xyAccepted = runBranch(opts.startWithX);
    if (opts.mode == CompactorLP::Mode::FullFinal) {
        const bool yxAccepted = runBranch(!opts.startWithX);

        // If neither combined 2-axis branch succeeded on Stage 1, probe single axes independently.
        if (!xyAccepted && !yxAccepted && reserveCorridors) {
            for (bool axisX : {opts.startWithX, !opts.startWithX}) {
                std::vector<FacilityNode> cand = baseNodes;
                const bool moved = compact1D(cand, baseExits, best.valid ? &baseRoutes : nullptr,
                                             opts.ioLineConfig, best.gridW, best.gridH, axisX,
                                             true, reservePortKeepouts);
                ++lpPassesRun;
                if (moved && haveNodesMoved(cand, best.nodes)) {
                    if (evaluateAndAccept(cand, nets, opts, baseExits, best, routerCalls, workspace)) {
                        stageImproved = true;
                    }
                }
            }
        }
    }

    return stageImproved;
}

int foldEmptyLines(const std::vector<LogicNet>& nets,
                   const CompactorLP::Options& opts,
                   BestSnapshot& best,
                   int& routerCalls,
                   RouterWorkspace& workspace) {
    if (!best.valid || best.nodes.empty()) return 0;

    int totalFolded = 0;
    int budget = kMaxFoldRouterChecks;

    for (bool isXAxis : {true, false}) {
        if (budget <= 0) break;

        const LayoutBounds bounds = calcInteriorLayoutBounds(best.nodes, opts.ioLineConfig);
        const int lineEnd = (isXAxis ? bounds.maxX : bounds.maxY) - 1;
        if (lineEnd < 0) continue;

        auto isExteriorLockedOnAxis = [&](const FacilityNode& n) {
            if (!isExteriorWaterExtractor(n, opts.ioLineConfig)) return false;
            return isXAxis
                ? (n.x < 0 || n.x >= best.gridW)
                : (n.y < 0 || n.y >= best.gridH);
        };

        const auto corridorGrid = buildCorridorGrid(best.routes, best.gridW, best.gridH);
        const auto activeExits = extractActivePortExits(best.nodes, nets, &best.routes);

        std::vector<int> safeLines;
        std::vector<int> beltLines;
        for (int line = 0; line <= lineEnd; ++line) {
            bool occupied = false;
            for (const auto& n : best.nodes) {
                if (isExteriorLockedOnAxis(n)) continue;
                const int start = isXAxis ? n.x : n.y;
                const int size = isXAxis ? n.getW() : n.getH();
                if (start <= line && line < start + size) {
                    occupied = true;
                    break;
                }
            }
            if (occupied) continue;

            // Check if any parallel or turn belt/pipe occupies this empty line.
            bool hasBlockingLine = false;
            if (!corridorGrid.empty()) {
                if (isXAxis && line < best.gridW) {
                    constexpr uint8_t kVertBlock = kBeltVert | kBeltTurn | kPipeVert | kPipeTurn;
                    for (int y = 0; y < best.gridH; ++y) {
                        if ((corridorGrid[static_cast<size_t>(y) * best.gridW + line] & kVertBlock) != 0) {
                            hasBlockingLine = true;
                            break;
                        }
                    }
                } else if (!isXAxis && line < best.gridH) {
                    constexpr uint8_t kHorzBlock = kBeltHorz | kBeltTurn | kPipeHorz | kPipeTurn;
                    const size_t rowBase = static_cast<size_t>(line) * best.gridW;
                    for (int x = 0; x < best.gridW; ++x) {
                        if ((corridorGrid[rowBase + x] & kHorzBlock) != 0) {
                            hasBlockingLine = true;
                            break;
                        }
                    }
                }
            }

            // Avoid batch-folding line 0 if an active port exits onto line 0.
            if (line == 0 && !hasBlockingLine) {
                for (const auto& ex : activeExits) {
                    const int coord = isXAxis
                        ? (best.nodes[ex.nodeIdx].x + ex.dxOff)
                        : (best.nodes[ex.nodeIdx].y + ex.dyOff);
                    if (coord == 0) {
                        hasBlockingLine = true;
                        break;
                    }
                }
            }

            if (hasBlockingLine) {
                beltLines.push_back(line);
            } else {
                safeLines.push_back(line);
            }
        }

        // Group A: batch-fold all belt-free / crossing-only empty lines with 1 router check.
        if (!safeLines.empty() && budget > 0) {
            std::vector<FacilityNode> cand = best.nodes;
            bool moved = false;
            for (auto& n : cand) {
                if (isExteriorLockedOnAxis(n)) continue;
                int& axis = isXAxis ? n.x : n.y;
                int shift = 0;
                for (int sl : safeLines) {
                    if (sl < axis) ++shift;
                }
                if (shift > 0) {
                    axis -= shift;
                    n.invalidatePortCache();
                    moved = true;
                }
            }
            if (moved) {
                --budget;
                if (evaluateAndAccept(cand, nets, opts, activeExits, best, routerCalls, workspace)) {
                    totalFolded += static_cast<int>(safeLines.size());
                    // Shift remaining beltLine coordinates down by the number of folded safeLines below them.
                    for (int& bl : beltLines) {
                        int shift = 0;
                        for (int sl : safeLines) {
                            if (sl < bl) ++shift;
                        }
                        bl -= shift;
                    }
                    safeLines.clear();
                } else {
                    // Fallback: probe individually in Group B.
                    beltLines.insert(beltLines.end(), safeLines.begin(), safeLines.end());
                    std::sort(beltLines.begin(), beltLines.end());
                }
            }
        }

        // Group B: monotonic high-to-low single pass (folding high index never shifts lower indices).
        for (auto it = beltLines.rbegin(); it != beltLines.rend() && budget > 0; ++it) {
            const int line = *it;
            std::vector<FacilityNode> cand = best.nodes;
            bool moved = false;
            for (auto& n : cand) {
                if (isExteriorLockedOnAxis(n)) continue;
                int& axis = isXAxis ? n.x : n.y;
                if (axis > line) {
                    axis -= 1;
                    n.invalidatePortCache();
                    moved = true;
                }
            }
            if (!moved) continue;

            // Fast O(N) pre-checks do not consume router budget.
            if (calcOverlapArea(cand) > 0 ||
                calcPowerPenalty(cand, opts.ioLineConfig) > 0 ||
                calcIOLinePenalty(cand, opts.ioLineConfig, &nets, best.gridW, best.gridH) > 0) {
                continue;
            }

            --budget;
            const auto curExits = extractActivePortExits(best.nodes, nets, &best.routes);
            if (evaluateAndAccept(cand, nets, opts, curExits, best, routerCalls, workspace)) {
                ++totalFolded;
                DEBUG_LOG("LP", "Folded " << (isXAxis ? "column" : "row")
                          << " " << line << " -> grid " << best.gridW << "x" << best.gridH);
            }
        }
    }

    return totalFolded;
}

} // namespace

CompactorLP::Result CompactorLP::compact(std::vector<FacilityNode>& nodes,
                                         const std::vector<LogicNet>& nets,
                                         const Options& options) {
    Result res;
    if (nodes.empty()) {
        res.valid = true;
        res.gridW = options.gridW;
        res.gridH = options.gridH;
        return res;
    }

    const LayoutBounds initBounds = calcInteriorLayoutBounds(nodes, options.ioLineConfig);
    const int initW = (options.gridW > 0) ? options.gridW : std::max(1, initBounds.maxX);
    const int initH = (options.gridH > 0) ? options.gridH : std::max(1, initBounds.maxY);

    BestSnapshot best;
    best.nodes = nodes;
    best.gridW = initW;
    best.gridH = initH;

    // Establish baseline validity and routes.
    const bool geomValid = (initBounds.minX >= 0 && initBounds.minY >= 0 &&
                            initBounds.maxX <= initW && initBounds.maxY <= initH &&
                            calcOverlapArea(nodes) == 0 &&
                            calcPowerPenalty(nodes, options.ioLineConfig) == 0 &&
                            calcIOLinePenalty(nodes, options.ioLineConfig, &nets, initW, initH) == 0);

    RouterWorkspace lpWorkspace;

    if (nets.empty()) {
        best.valid = geomValid;
    } else if (options.initialRoutes != nullptr && areAllRoutesValid(*options.initialRoutes, nets.size())) {
        best.routes = *options.initialRoutes;
        best.valid = geomValid;
    } else if (geomValid && options.mode == Mode::FullFinal) {
        ++res.routerCalls;
        best.routes = Router::routeAll(nodes, nets, initW, initH,
                                       options.bendWeight, options.enableDynamicPorts, nullptr, &lpWorkspace);
        best.valid = areAllRoutesValid(best.routes, nets.size());
    }

    if (best.valid) {
        best.energy = calcValidEnergy(best.nodes, nets, best.routes, options.alpha, options.zeta);
    }

    const int startArea = best.area();
    const int64_t startEnergy = best.energy;
    const bool startValid = best.valid;

    DEBUG_LOG("LP", "Starting LP compaction (" << (options.mode == Mode::FastInProgress ? "Fast" : "Final")
              << ") | nodes=" << nodes.size() << " | grid=" << initW << "x" << initH
              << " | valid=" << (startValid ? "yes" : "no"));

    if (options.mode == Mode::FastInProgress) {
        // Ultra-fast Stage 1: 1 alternating pass; 0 router calls if unchanged, <=1 if moved.
        runLPStage(nets, options, /*reserveCorridors=*/true, /*reservePortKeepouts=*/true,
                   /*maxPassesPerBranch=*/1, best, res.lpPassesRun, res.routerCalls, lpWorkspace);
    } else {
        // FullFinal multi-stage pipeline with monotone acceptance.
        // Snap any trailing unused grid margin first when allowShrinkGrid is enabled.
        if (options.allowShrinkGrid && best.valid &&
            (initBounds.maxX < best.gridW || initBounds.maxY < best.gridH)) {
            const auto initExits = extractActivePortExits(best.nodes, nets, &best.routes);
            evaluateAndAccept(best.nodes, nets, options, initExits, best, res.routerCalls, lpWorkspace);
        }

        // Stage 1: Corridor + Port-Keepout LP (up to 2 outer rounds refreshing routes).
        for (int round = 0; round < 2; ++round) {
            if (!runLPStage(nets, options, /*reserveCorridors=*/true, /*reservePortKeepouts=*/true,
                            /*maxPassesPerBranch=*/6, best, res.lpPassesRun, res.routerCalls, lpWorkspace)) {
                break;
            }
        }

        // Stage 2a: Relaxed-corridor LP (keeps active port-exit keepouts, power, IO, Wolong).
        runLPStage(nets, options, /*reserveCorridors=*/false, /*reservePortKeepouts=*/true,
                   /*maxPassesPerBranch=*/6, best, res.lpPassesRun, res.routerCalls, lpWorkspace);

        // Stage 2b: Dynamic-port LP probe (allows router to rebind ports to free sides).
        if (options.enableDynamicPorts) {
            runLPStage(nets, options, /*reserveCorridors=*/false, /*reservePortKeepouts=*/false,
                       /*maxPassesPerBranch=*/6, best, res.lpPassesRun, res.routerCalls, lpWorkspace);
        }

        // Stage 3: Smart bounded empty-line folding (evolved from feat/28-LPc).
        const int folded = foldEmptyLines(nets, options, best, res.routerCalls, lpWorkspace);
        res.linesFolded += folded;

        // Stage 4: Follow-up LP if folding opened new cross-axis alignment.
        if (folded > 0) {
            runLPStage(nets, options, /*reserveCorridors=*/true, /*reservePortKeepouts=*/true,
                       /*maxPassesPerBranch=*/4, best, res.lpPassesRun, res.routerCalls, lpWorkspace);
            runLPStage(nets, options, /*reserveCorridors=*/false, /*reservePortKeepouts=*/true,
                       /*maxPassesPerBranch=*/4, best, res.lpPassesRun, res.routerCalls, lpWorkspace);
        }
    }

    res.valid = best.valid;
    res.gridW = best.gridW;
    res.gridH = best.gridH;
    res.energy = best.energy;
    res.routes = std::move(best.routes);
    res.moved = haveNodesMoved(nodes, best.nodes);
    res.improved = best.valid && (!startValid ||
                                  best.area() < startArea ||
                                  (best.area() == startArea && best.energy < startEnergy));

    if (res.improved) {
        nodes = std::move(best.nodes);
    }

    DEBUG_LOG("LP", "LP complete | improved=" << (res.improved ? "yes" : "no")
              << " | grid=" << res.gridW << "x" << res.gridH
              << " | folded=" << res.linesFolded
              << " | routerCalls=" << res.routerCalls);
    return res;
}

void CompactorLP::compact(std::vector<FacilityNode>& nodes, const std::vector<LogicNet>& nets) {
    Options opts;
    opts.mode = Mode::FullFinal;
    opts.allowShrinkGrid = true;
    opts.minGridSize = FixedOutlineGrid::MIN_DIMENSION;
    (void)compact(nodes, nets, opts);
}
