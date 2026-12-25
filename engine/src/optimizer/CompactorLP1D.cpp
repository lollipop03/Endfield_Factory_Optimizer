/** @file CompactorLP1D.cpp - 1D difference-constraint graph builder and solver for CompactorLP. */
#include "optimizer/CompactorLPInternal.h"
#include "core/Debug.h"
#include "core/GameData.h"
#include <algorithm>
#include <cstdlib>
#include <limits>
#include <queue>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace CompactorLPDetail {

namespace {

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

} // namespace

using OptimizerGeometry::AttachmentSide;
using OptimizerGeometry::analyzeWolongAttachments;
using OptimizerGeometry::getNodePowerSupplyReach;
using OptimizerGeometry::isExteriorWaterExtractor;
using OptimizerGeometry::isLoaderAttachedToBus;
using OptimizerGeometry::isNodePoweredByPylon;
using OptimizerGeometry::isValidExteriorWaterDock;
using OptimizerGeometry::isValidNorthValleyAttachment;
using OptimizerGeometry::isValidWestValleyAttachment;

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
            if (isExternalFluidExtractorType(nodes[srcIdx].typeId) &&
                srcPortIdx >= 0 && srcPortIdx < static_cast<int>(srcOuts.size()) &&
                dstPortIdx >= 0 && dstPortIdx < static_cast<int>(dstIns.size())) {
                const Port& po = srcOuts[srcPortIdx];
                const Port& pi = dstIns[dstPortIdx];
                const bool opposing = (po.dx == -pi.dx && po.dy == -pi.dy);
                const bool aligned = (po.dx != 0 && po.y == pi.y) || (po.dy != 0 && po.x == pi.x);
                if (opposing && aligned) {
                    continue;
                }
            }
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

void addWolongSpanCoupling(DifferenceConstraintLP& lp,
                            const std::vector<FacilityNode>& nodes,
                            int anchorIdx,
                            const std::vector<int>& targetIndices,
                            AttachmentSide side,
                            bool isXAxis) {
    if (targetIndices.empty()) return;

    const auto& anchor = nodes[anchorIdx];
    const int aw = anchor.getW();
    const int ah = anchor.getH();

    auto coupleHorizontalEdge = [&]() {
        lp.addMinDiff(targetIndices.front(), anchorIdx, 0);
        int rightmostIdx = targetIndices.front();
        int maxRight = nodes[rightmostIdx].x + nodes[rightmostIdx].getW();
        for (int tIdx : targetIndices) {
            const int r = nodes[tIdx].x + nodes[tIdx].getW();
            if (r > maxRight) {
                maxRight = r;
                rightmostIdx = tIdx;
            }
        }
        lp.addMaxDiff(rightmostIdx, anchorIdx, nodes[rightmostIdx].getW() - aw);
        for (size_t m = 0; m + 1 < targetIndices.size(); ++m) {
            const int u = targetIndices[m];
            const int v = targetIndices[m + 1];
            const int uw = nodes[u].getW();
            if (nodes[u].x + uw == nodes[v].x) {
                lp.addEquality(u, v, uw);
            } else {
                lp.addMaxDiff(u, v, uw);
            }
        }
    };

    auto coupleVerticalEdge = [&]() {
        lp.addMinDiff(targetIndices.front(), anchorIdx, 0);
        int bottommostIdx = targetIndices.front();
        int maxBottom = nodes[bottommostIdx].y + nodes[bottommostIdx].getH();
        for (int tIdx : targetIndices) {
            const int b = nodes[tIdx].y + nodes[tIdx].getH();
            if (b > maxBottom) {
                maxBottom = b;
                bottommostIdx = tIdx;
            }
        }
        lp.addMaxDiff(bottommostIdx, anchorIdx, nodes[bottommostIdx].getH() - ah);
        for (size_t m = 0; m + 1 < targetIndices.size(); ++m) {
            const int u = targetIndices[m];
            const int v = targetIndices[m + 1];
            const int uh = nodes[u].getH();
            if (nodes[u].y + uh == nodes[v].y) {
                lp.addEquality(u, v, uh);
            } else {
                lp.addMaxDiff(u, v, uh);
            }
        }
    };

    switch (side) {
        case AttachmentSide::Top:
            if (isXAxis) {
                coupleHorizontalEdge();
            } else {
                for (int tIdx : targetIndices) {
                    lp.addEquality(tIdx, anchorIdx, nodes[tIdx].getH());
                }
            }
            break;
        case AttachmentSide::Bottom:
            if (isXAxis) {
                coupleHorizontalEdge();
            } else {
                for (int tIdx : targetIndices) {
                    lp.addEquality(anchorIdx, tIdx, ah);
                }
            }
            break;
        case AttachmentSide::Left:
            if (isXAxis) {
                for (int tIdx : targetIndices) {
                    lp.addEquality(tIdx, anchorIdx, nodes[tIdx].getW());
                }
            } else {
                coupleVerticalEdge();
            }
            break;
        case AttachmentSide::Right:
            if (isXAxis) {
                for (int tIdx : targetIndices) {
                    lp.addEquality(anchorIdx, tIdx, aw);
                }
            } else {
                coupleVerticalEdge();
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
        if (n.pinned || !isExternalFluidExtractorType(n.typeId)) continue;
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
            if (nodes[i].pinned) {
                const int coord = isXAxis ? nodes[i].x : nodes[i].y;
                lp.addLowerBound(i, coord);
                lp.addUpperBound(i, coord);
                continue;
            }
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
        if (nodes[i].pinned) {
            lp.addLowerBound(i, coord);
            lp.addUpperBound(i, coord);
        } else {
            lp.addLowerBound(i, 0);
            if (axisMax > 0 && coord >= 0 && coord + dim <= axisMax) {
                lp.addUpperBound(i, axisMax - dim);
            }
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
            int bestAxisPos = std::numeric_limits<int>::max();
            int bestAxisDist = std::numeric_limits<int>::max();
            float bestDist = std::numeric_limits<float>::infinity();
            for (int p : pylonIndices) {
                if (!isNodePoweredByPylon(nodes[i], nodes[p])) continue;
                const int axisPos = isXAxis ? nodes[p].x : nodes[p].y;
                const int axisDist = isXAxis
                    ? std::max(0, std::max(nodes[p].x - (nodes[i].x + nodes[i].getW()),
                                           nodes[i].x - (nodes[p].x + nodes[p].getW())))
                    : std::max(0, std::max(nodes[p].y - (nodes[i].y + nodes[i].getH()),
                                           nodes[i].y - (nodes[p].y + nodes[p].getH())));
                const float dist = std::abs(nodes[i].centerX() - nodes[p].centerX()) +
                                   std::abs(nodes[i].centerY() - nodes[p].centerY());
                if (axisPos < bestAxisPos ||
                    (axisPos == bestAxisPos && axisDist < bestAxisDist) ||
                    (axisPos == bestAxisPos && axisDist == bestAxisDist && dist < bestDist)) {
                    bestAxisPos = axisPos;
                    bestAxisDist = axisDist;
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

                // Preserve Wolong Loader/Unloader attachment across one or more valid Bus nodes.
                std::vector<const FacilityNode*> validTargetPtrs;
                for (int t = 0; t < n; ++t) {
                    if (!isDepotBusType(nodes[t].typeId)) continue;
                    if (isDepotBusPortType(nodes[t].typeId) && !wolong.validPortNodeIds.count(nodes[t].id)) continue;
                    if (isDepotBusSectionType(nodes[t].typeId) && !wolong.validSectionNodeIds.count(nodes[t].id)) continue;
                    validTargetPtrs.push_back(&nodes[t]);
                }

                std::vector<const FacilityNode*> coveringPtrs;
                std::vector<int> coveringIndices;
                for (int i = 0; i < n; ++i) {
                    if (!isLoaderOrUnloaderType(nodes[i].typeId)) continue;
                    AttachmentSide side = AttachmentSide::Top;
                    coveringPtrs.clear();
                    if (isLoaderAttachedToBus(nodes[i], validTargetPtrs, &side, &coveringPtrs)) {
                        coveringIndices.clear();
                        coveringIndices.reserve(coveringPtrs.size());
                        for (const auto* ptr : coveringPtrs) {
                            coveringIndices.push_back(static_cast<int>(ptr - nodes.data()));
                        }
                        const bool horizontalEdge =
                            (side == AttachmentSide::Top || side == AttachmentSide::Bottom);
                        std::sort(coveringIndices.begin(), coveringIndices.end(),
                                  [&](int a, int b) {
                                      return horizontalEdge ? (nodes[a].x < nodes[b].x)
                                                            : (nodes[a].y < nodes[b].y);
                                  });
                        addWolongSpanCoupling(lp, nodes, i, coveringIndices, side, isXAxis);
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

} // namespace CompactorLPDetail
