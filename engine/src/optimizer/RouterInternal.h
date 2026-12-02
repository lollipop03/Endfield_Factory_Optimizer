/**
 * @file RouterInternal.h
 * @brief Internal shared A* helpers, occupancy utilities, and multi-source/target search for Router TUs.
 */
#pragma once

#include "optimizer/Router.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#if defined(_MSC_VER)
#include <intrin.h>
#endif

namespace RouterDetail {

inline int ctz32(uint32_t mask) noexcept {
#if defined(_MSC_VER)
    unsigned long idx = 0;
    _BitScanForward(&idx, mask);
    return static_cast<int>(idx);
#else
    return __builtin_ctz(mask);
#endif
}
constexpr int kDirDx[4] = {1, -1, 0, 0};
constexpr int kDirDy[4] = {0, 0, 1, -1};
constexpr int kDenseIdLimit = 4096;

struct OpenNodeGreater {
    bool operator()(const AStarOpenNode& a, const AStarOpenNode& b) const noexcept {
        if (a.f != b.f) return a.f > b.f;
        if (a.g != b.g) return a.g < b.g; // Prefer deeper states (lower h) on f-ties
        if (a.y != b.y) return a.y > b.y;
        if (a.x != b.x) return a.x > b.x;
        return a.dir > b.dir;
    }
};

inline int dirFromDelta(int dx, int dy) noexcept {
    if (dx > 0) return 0;
    if (dx < 0) return 1;
    if (dy > 0) return 2;
    return 3;
}

inline int axisOfDir(int dir) noexcept {
    return dir >> 1; // 0 = Horz, 1 = Vert
}

inline int oppositeDir(int dir) noexcept {
    return dir ^ 1;
}

inline bool hasSameAxisLine(const CellState& cell, TransportKind kind, int dir) noexcept {
    return (axisOfDir(dir) == 0) ? cell.hasHorz(kind) : cell.hasVert(kind);
}

/**
 * @brief Exact minimum number of 90-degree bends required from (x, y, dir)
 *        to reach (endX, endY) and enter destination along enterDstDir.
 *        Provably admissible and consistent (monotonic) for 4-direction A*.
 */
inline int calcMinRemainingBends(int x, int y, int dir,
                                 int endX, int endY, int enterDstDir) noexcept {
    const int dx = endX - x;
    const int dy = endY - y;
    if (dir == enterDstDir) {
        const int proj = dx * kDirDx[dir] + dy * kDirDy[dir];
        const int perp = dx * kDirDy[dir] - dy * kDirDx[dir];
        return (perp == 0 && proj >= 0) ? 0 : 2;
    }
    if (dir == oppositeDir(enterDstDir)) {
        return 2;
    }
    const int projCur = dx * kDirDx[dir] + dy * kDirDy[dir];
    const int projDst = dx * kDirDx[enterDstDir] + dy * kDirDy[enterDstDir];
    return (projCur >= 0 && projDst >= 0) ? 1 : 3;
}

inline float calcBendHeuristic(int x, int y, int dir,
                               int endX, int endY, int enterDstDir,
                               float bendWeight) noexcept {
    const float manhattan = static_cast<float>(std::abs(endX - x) + std::abs(endY - y));
    if (bendWeight <= 0.0f) return manhattan;
    return manhattan +
           static_cast<float>(calcMinRemainingBends(x, y, dir, endX, endY, enterDstDir)) * bendWeight;
}

inline int commitPathToGrid(std::vector<CellState>& gridMap,
                            int gridW,
                            const std::vector<Port>& path,
                            TransportKind kind) noexcept {
    if (path.size() <= 2) return 0;
    int intersections = 0;
    for (size_t pathIdx = 1; pathIdx + 1 < path.size(); ++pathIdx) {
        const int curX = path[pathIdx].x;
        const int curY = path[pathIdx].y;
        const int pX = path[pathIdx - 1].x;
        const int nX = path[pathIdx + 1].x;
        const int inAxis = (curX != pX) ? 0 : 1;
        const int outAxis = (nX != curX) ? 0 : 1;
        auto& cell = gridMap[curY * gridW + curX];
        if (inAxis != outAxis) {
            cell.setHorz(kind);
            cell.setVert(kind);
            cell.setTurn(kind);
        } else if (inAxis == 0) {
            if (cell.hasVert(kind)) intersections++;
            cell.setHorz(kind);
        } else {
            if (cell.hasHorz(kind)) intersections++;
            cell.setVert(kind);
        }
    }
    return intersections;
}

struct PairHash {
    std::size_t operator()(const std::pair<int, int>& p) const noexcept {
        std::size_t h1 = std::hash<int>{}(p.first);
        std::size_t h2 = std::hash<int>{}(p.second);
        return h1 ^ (h2 + 0x9e3779b97f4a7c15ULL + (h1 << 6) + (h1 >> 2));
    }
};

struct PortUseKey {
    int nodeId;
    int portIdx;
    bool isOutput;

    bool operator==(const PortUseKey& other) const noexcept {
        return nodeId == other.nodeId && portIdx == other.portIdx && isOutput == other.isOutput;
    }
};

struct PortUseKeyHash {
    std::size_t operator()(const PortUseKey& k) const noexcept {
        std::size_t h1 = std::hash<int>{}(k.nodeId);
        std::size_t h2 = std::hash<int>{}(k.portIdx);
        std::size_t h3 = std::hash<bool>{}(k.isOutput);
        return h1 ^ (h2 << 1) ^ (h3 << 2);
    }
};
struct ActivePort {
    Port port;
    int portIdx = -1;
    int exitX = 0;
    int exitY = 0;
    int dir = 0; // src: startDir, dst: enterDstDir
    bool preferred = false;
};

inline bool pathRevisitsCell(const std::vector<int>& parentState,
                             int endState,
                             int maxW,
                             int checkX,
                             int checkY) noexcept {
    int curr = parentState[endState];
    while (curr >= 0) {
        const int cell = curr >> 2;
        if ((cell % maxW) == checkX && (cell / maxW) == checkY) {
            return true;
        }
        curr = parentState[curr];
    }
    return false;
}

inline int computePathBends(const std::vector<Port>& path) noexcept {
    int bends = 0;
    if (path.size() >= 3) {
        for (size_t i = 1; i + 1 < path.size(); ++i) {
            const int px = path[i - 1].x;
            const int py = path[i - 1].y;
            const int cx = path[i].x;
            const int cy = path[i].y;
            const int nx = path[i + 1].x;
            const int ny = path[i + 1].y;
            if ((cx - px) * (ny - cy) - (cy - py) * (nx - cx) != 0) {
                ++bends;
            }
        }
    }
    return bends;
}

inline bool isCachedPathSafe(const std::vector<CellState>& gridMap,
                             int maxW, int maxH,
                             const FacilityNode& src,
                             const FacilityNode& dst,
                             const Port& bestSrc,
                             const Port& bestDst,
                             TransportKind netKind,
                             const std::vector<Port>& path) noexcept {
    if (path.size() < 2 || !(path.front() == bestSrc) || !(path.back() == bestDst)) {
        return false;
    }
    if (path.size() == 2) {
        return allowsDirectIOAttachment(src.typeId, dst.typeId);
    }
    for (size_t pathIdx = 1; pathIdx + 1 < path.size(); ++pathIdx) {
        const auto& point = path[pathIdx];
        const auto& prev = path[pathIdx - 1];
        const auto& next = path[pathIdx + 1];
        const int inAxis = (point.x != prev.x) ? 0 : 1;
        const int outAxis = (next.x != point.x) ? 0 : 1;
        if (point.x < 0 || point.x >= maxW || point.y < 0 || point.y >= maxH) {
            return false;
        }
        const auto& cell = gridMap[point.y * maxW + point.x];
        if (cell.hasBuilding(netKind) || cell.hasTurn(netKind)) {
            return false;
        }
        if (inAxis != outAxis && (cell.hasHorz(netKind) || cell.hasVert(netKind))) {
            return false;
        }
        if ((inAxis == 0 && cell.hasHorz(netKind)) || (inAxis == 1 && cell.hasVert(netKind))) {
            return false;
        }
    }
    return true;
}

template <typename PortT>
inline bool tryDirectAttachment(const std::vector<PortT>& srcs,
                                const std::vector<PortT>& dsts,
                                const FacilityNode& src,
                                const FacilityNode& dst,
                                int& outSrcPos,
                                int& outDstPos) noexcept {
    if (!allowsDirectIOAttachment(src.typeId, dst.typeId)) return false;
    int bestPref = -1;
    outSrcPos = -1;
    outDstPos = -1;
    for (size_t i = 0; i < srcs.size(); ++i) {
        const auto& s = srcs[i];
        for (size_t j = 0; j < dsts.size(); ++j) {
            const auto& d = dsts[j];
            const bool adj = (s.exitX == d.port.x && s.exitY == d.port.y) ||
                             (d.exitX == s.port.x && d.exitY == s.port.y);
            if (!adj) continue;
            const int pref = (s.preferred ? 1 : 0) + (d.preferred ? 1 : 0);
            if (pref > bestPref) {
                bestPref = pref;
                outSrcPos = static_cast<int>(i);
                outDstPos = static_cast<int>(j);
            }
        }
    }
    return outSrcPos >= 0;
}

inline bool isSourcePortInBounds(const FacilityNode& src,
                                 const Port& po,
                                 int maxW,
                                 int maxH) noexcept {
    if (po.x >= 0 && po.y >= 0 && po.x < maxW && po.y < maxH) {
        return true;
    }
    if (po.kind == TransportKind::Pipe && isExternalFluidExtractorType(src.typeId)) {
        const int exitX = po.x + po.dx;
        const int exitY = po.y + po.dy;
        return exitX >= 0 && exitY >= 0 && exitX < maxW && exitY < maxH;
    }
    return false;
}

inline bool evaluateUndergroundConduitNet(const std::vector<LogicNet>& nets,
                                          int netIdx,
                                          const FacilityNode& src,
                                          const FacilityNode& dst,
                                          RoutedNet& outRoute) {
    outRoute.netIdx = netIdx;
    outRoute.transport = TransportKind::UndergroundConduit;
    outRoute.success = false;
    outRoute.path.clear();
    outRoute.length = 0;
    outRoute.bends = 0;
    outRoute.intersections = 0;
    outRoute.srcPortIdx = -1;
    outRoute.dstPortIdx = -1;

    if (src.id == dst.id || !canPairConduits(src.typeId, dst.typeId)) {
        return false;
    }

    int srcCount = 0;
    int dstCount = 0;
    for (const auto& n : nets) {
        if (n.transport != TransportKind::UndergroundConduit) continue;
        if (n.srcId == src.id || n.dstId == src.id) ++srcCount;
        if (n.srcId == dst.id || n.dstId == dst.id) ++dstCount;
    }
    if (srcCount != 1 || dstCount != 1) {
        return false;
    }

    const float dx = src.centerX() - dst.centerX();
    const float dy = src.centerY() - dst.centerY();
    const float maxDist = static_cast<float>(UDPIPE_MAX_DISTANCE);
    if (dx * dx + dy * dy > maxDist * maxDist + 1e-3f) {
        return false;
    }

    const Port pSrc{static_cast<int>(std::floor(src.centerX())),
                    static_cast<int>(std::floor(src.centerY())),
                    0, 0, TransportKind::UndergroundConduit};
    const Port pDst{static_cast<int>(std::floor(dst.centerX())),
                    static_cast<int>(std::floor(dst.centerY())),
                    0, 0, TransportKind::UndergroundConduit};
    outRoute.path = {pSrc, pDst};
    outRoute.length = 2;
    outRoute.bends = 0;
    outRoute.intersections = 0;
    outRoute.success = true;
    return true;
}

template <typename PortT>
bool runMultiSourceTargetAStar(RouterWorkspace& ws,
                               const std::vector<CellState>& gridMap,
                               int maxW, int maxH,
                               TransportKind netKind,
                               float bendWeight,
                               const std::vector<PortT>& routableSrcs,
                               const std::vector<PortT>& routableDsts,
                               RoutedNet& outRoute) {
    if (routableSrcs.empty() || routableDsts.empty()) return false;

    auto cellIdx = [maxW](int x, int y) noexcept { return y * maxW + x; };
    auto stateIdx = [maxW](int x, int y, int dir) noexcept { return ((y * maxW + x) << 2) | dir; };

    const size_t dstCount = std::min<size_t>(routableDsts.size(), 32);
    const uint32_t gGen = ws.nextGoalGen();

    bool dstAllowsTurn[32] = {};
    for (size_t j = 0; j < dstCount; ++j) {
        const auto& d = routableDsts[j];
        const int cIdx = cellIdx(d.exitX, d.exitY);
        if (ws.goalStamp[cIdx] != gGen) {
            ws.goalStamp[cIdx] = gGen;
            ws.goalMask[cIdx] = 0;
        }
        ws.goalMask[cIdx] |= (1u << j);
        const auto& endCell = gridMap[cIdx];
        dstAllowsTurn[j] = !endCell.hasHorz(netKind) && !endCell.hasVert(netKind);
    }

    auto calcMultiH = [&](int x, int y, int dir) noexcept -> float {
        float bestH = std::numeric_limits<float>::infinity();
        for (size_t j = 0; j < dstCount; ++j) {
            const auto& d = routableDsts[j];
            const float h = calcBendHeuristic(x, y, dir, d.exitX, d.exitY, d.dir, bendWeight);
            if (h < bestH) bestH = h;
        }
        return bestH;
    };

    const uint32_t gen = ws.nextSearchGen();
    auto& openHeap = ws.openHeap;
    openHeap.clear();
    auto& visitGen = ws.visitGen;
    auto& costSoFar = ws.costSoFar;
    auto& parentState = ws.parentState;

    for (size_t i = 0; i < routableSrcs.size(); ++i) {
        const auto& s = routableSrcs[i];
        const int sState = stateIdx(s.exitX, s.exitY, s.dir);
        if (visitGen[sState] == gen) continue;
        visitGen[sState] = gen;
        costSoFar[sState] = 0.0f;
        parentState[sState] = -(static_cast<int>(i) + 2); // Encodes source index i
        const float h = calcMultiH(s.exitX, s.exitY, s.dir);
        openHeap.push_back({s.exitX, s.exitY, s.dir, 0.0f, h});
    }
    constexpr OpenNodeGreater heapCmp{};
    std::make_heap(openHeap.begin(), openHeap.end(), heapCmp);

    bool found = false;
    int bestEndState = -1;
    int bestDstPos = -1;
    float bestGoalCost = std::numeric_limits<float>::infinity();

    while (!openHeap.empty()) {
        std::pop_heap(openHeap.begin(), openHeap.end(), heapCmp);
        const AStarOpenNode current = openHeap.back();
        openHeap.pop_back();

        if (current.f >= bestGoalCost) {
            break;
        }

        const int curState = stateIdx(current.x, current.y, current.dir);
        if (visitGen[curState] == gen && current.g > costSoFar[curState]) continue;
        ws.lastExpandedNodes++;

        const int curCellIdx = cellIdx(current.x, current.y);
        if (ws.goalStamp[curCellIdx] == gGen) {
            uint32_t mask = ws.goalMask[curCellIdx];
            bool straightGoalReached = false;
            while (mask != 0) {
                const int j = ctz32(mask);
                mask &= (mask - 1u);
                const auto& d = routableDsts[j];

                float candCost = std::numeric_limits<float>::infinity();
                bool isStraight = false;
                if (current.dir == d.dir) {
                    candCost = current.g;
                    isStraight = true;
                } else if (current.dir != oppositeDir(d.dir) && dstAllowsTurn[j]) {
                    candCost = current.g + bendWeight;
                }

                if (candCost < bestGoalCost) {
                    if (current.g == 0.0f || !pathRevisitsCell(parentState, curState, maxW, current.x, current.y)) {
                        bestGoalCost = candCost;
                        bestEndState = curState;
                        bestDstPos = j;
                        found = true;
                        if (isStraight) straightGoalReached = true;
                    }
                }
            }
            if (straightGoalReached || dstCount == 1) {
                continue;
            }
        }

        const auto& currentCell = gridMap[curCellIdx];
        const bool canTurnHere = !currentCell.hasHorz(netKind) && !currentCell.hasVert(netKind);

        for (int nextDir = 0; nextDir < 4; ++nextDir) {
            if (nextDir == oppositeDir(current.dir)) continue;

            const int nx = current.x + kDirDx[nextDir];
            const int ny = current.y + kDirDy[nextDir];
            if (nx < 0 || nx >= maxW || ny < 0 || ny >= maxH) continue;

            const bool isTurn = (nextDir != current.dir);
            if (isTurn && !canTurnHere) continue;

            const auto& nextCell = gridMap[cellIdx(nx, ny)];
            if (nextCell.hasBuilding(netKind)) continue;
            if (nextCell.hasTurn(netKind)) continue;
            if (hasSameAxisLine(nextCell, netKind, nextDir)) continue;

            const float addedCost = isTurn ? (1.0f + bendWeight) : 1.0f;
            const float newCost = current.g + addedCost;
            const int nextState = stateIdx(nx, ny, nextDir);
            if (visitGen[nextState] != gen || newCost < costSoFar[nextState]) {
                visitGen[nextState] = gen;
                costSoFar[nextState] = newCost;
                parentState[nextState] = curState;
                const float h = calcMultiH(nx, ny, nextDir);
                const float nextF = newCost + h;
                if (nextF < bestGoalCost) {
                    openHeap.push_back({nx, ny, nextDir, newCost, nextF});
                    std::push_heap(openHeap.begin(), openHeap.end(), heapCmp);
                }
            }
        }
    }

    if (!found || bestDstPos < 0) return false;

    const auto& winDst = routableDsts[bestDstPos];
    std::vector<Port> path;
    path.push_back(winDst.port);
    int curr = bestEndState;
    int winSrcPos = -1;
    while (curr >= 0) {
        const int cell = curr >> 2;
        path.push_back({cell % maxW, cell / maxW, 0, 0, netKind});
        const int next = parentState[curr];
        if (next < -1) {
            winSrcPos = -next - 2;
            break;
        }
        curr = next;
    }
    if (winSrcPos < 0 || winSrcPos >= static_cast<int>(routableSrcs.size())) return false;

    const auto& winSrc = routableSrcs[winSrcPos];
    path.push_back(winSrc.port);
    std::reverse(path.begin(), path.end());

    outRoute.success = true;
    outRoute.transport = netKind;
    outRoute.srcPortIdx = winSrc.portIdx;
    outRoute.dstPortIdx = winDst.portIdx;
    outRoute.path = std::move(path);
    outRoute.length = static_cast<int>(outRoute.path.size());
    outRoute.bends = computePathBends(outRoute.path);
    return true;
}

} // namespace RouterDetail
