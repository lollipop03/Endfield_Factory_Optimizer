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

inline bool portsDirectlyAttached(const FacilityNode& src,
                                  const Port& po,
                                  const FacilityNode& dst,
                                  const Port& pi) noexcept {
    if (!allowsDirectIOAttachment(src.typeId, dst.typeId)) return false;
    const bool srcToDst = (po.x + po.dx == pi.x && po.y + po.dy == pi.y);
    const bool dstToSrc = (pi.x + pi.dx == po.x && pi.y + pi.dy == po.y);
    if ((isExternalFluidExtractorType(src.typeId) && !isPipeLogisticsJunctionType(dst.typeId)) ||
        (isExternalFluidExtractorType(dst.typeId) && !isPipeLogisticsJunctionType(src.typeId))) {
        return srcToDst && dstToSrc;
    }
    return srcToDst || dstToSrc;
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
            if (!portsDirectlyAttached(src, s.port, dst, d.port)) continue;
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

struct ExploredBBox {
    int minX = 0;
    int minY = 0;
    int maxX = -1;
    int maxY = -1;
    bool valid = false;

    void expand(int x, int y) noexcept {
        if (!valid) {
            minX = maxX = x;
            minY = maxY = y;
            valid = true;
        } else {
            if (x < minX) minX = x;
            if (x > maxX) maxX = x;
            if (y < minY) minY = y;
            if (y > maxY) maxY = y;
        }
    }
};

template <typename PortT>
bool tryPatternRouteMultiSourceTarget(const std::vector<CellState>& gridMap,
                                      int maxW,
                                      TransportKind netKind,
                                      float bendWeight,
                                      const std::vector<PortT>& routableSrcs,
                                      const std::vector<PortT>& routableDsts,
                                      RoutedNet& outRoute) {
    const size_t srcCount = routableSrcs.size();
    // Goal masks are uint32 bitfields (RouterWorkspace::kMaxPortMaskBits): candidate destination
    // ports beyond that are not representable and would be silently ignored, so the limit is
    // named here and asserted by check:data instead of being an anonymous literal.
    const size_t dstCount = std::min<size_t>(routableDsts.size(), RouterWorkspace::kMaxPortMaskBits);
    if (srcCount == 0 || dstCount == 0) return false;

    auto cellIdx = [maxW](int x, int y) noexcept { return y * maxW + x; };
    auto isStraightCellClear = [&](int x, int y, int dir) noexcept {
        const auto& cell = gridMap[cellIdx(x, y)];
        return !cell.hasBuilding(netKind) && !cell.hasTurn(netKind) && !hasSameAxisLine(cell, netKind, dir);
    };
    auto isTurnCellClear = [&](int x, int y) noexcept {
        const auto& cell = gridMap[cellIdx(x, y)];
        return !cell.hasBuilding(netKind) && !cell.hasHorz(netKind) && !cell.hasVert(netKind);
    };

    int minAnyManhattan = std::numeric_limits<int>::max();
    bool found0 = false;
    int best0Dist = std::numeric_limits<int>::max();
    size_t best0SrcIdx = 0;
    size_t best0DstIdx = 0;

    bool found1 = false;
    int best1Dist = std::numeric_limits<int>::max();
    size_t best1SrcIdx = 0;
    size_t best1DstIdx = 0;
    int best1CornerX = 0;
    int best1CornerY = 0;

    for (size_t i = 0; i < srcCount; ++i) {
        const auto& s = routableSrcs[i];
        for (size_t j = 0; j < dstCount; ++j) {
            const auto& d = routableDsts[j];
            const int dx = d.exitX - s.exitX;
            const int dy = d.exitY - s.exitY;
            const int manhattan = std::abs(dx) + std::abs(dy);
            if (manhattan < minAnyManhattan) minAnyManhattan = manhattan;

            if (s.dir == d.dir) {
                const int perp = dx * kDirDy[s.dir] - dy * kDirDx[s.dir];
                const int proj = dx * kDirDx[s.dir] + dy * kDirDy[s.dir];
                if (perp == 0 && proj >= 0 && manhattan < best0Dist) {
                    bool clear = true;
                    const int stepX = kDirDx[s.dir];
                    const int stepY = kDirDy[s.dir];
                    for (int step = 1; step < manhattan; ++step) {
                        if (!isStraightCellClear(s.exitX + step * stepX, s.exitY + step * stepY, s.dir)) {
                            clear = false;
                            break;
                        }
                    }
                    if (clear) {
                        found0 = true;
                        best0Dist = manhattan;
                        best0SrcIdx = i;
                        best0DstIdx = j;
                    }
                }
            } else if (s.dir != oppositeDir(d.dir)) {
                const int projSrc = dx * kDirDx[s.dir] + dy * kDirDy[s.dir];
                const int projDst = dx * kDirDx[d.dir] + dy * kDirDy[d.dir];
                if (projSrc >= 0 && projDst >= 0 && manhattan < best1Dist) {
                    const int cornerX = (axisOfDir(s.dir) == 0) ? d.exitX : s.exitX;
                    const int cornerY = (axisOfDir(s.dir) == 0) ? s.exitY : d.exitY;
                    if (isTurnCellClear(cornerX, cornerY)) {
                        bool clear = true;
                        const int leg1Steps = std::abs(cornerX - s.exitX) + std::abs(cornerY - s.exitY);
                        const int sxStep = kDirDx[s.dir];
                        const int syStep = kDirDy[s.dir];
                        for (int step = 1; step < leg1Steps; ++step) {
                            if (!isStraightCellClear(s.exitX + step * sxStep, s.exitY + step * syStep, s.dir)) {
                                clear = false;
                                break;
                            }
                        }
                        if (clear) {
                            const int leg2Steps = std::abs(d.exitX - cornerX) + std::abs(d.exitY - cornerY);
                            const int dxStep = kDirDx[d.dir];
                            const int dyStep = kDirDy[d.dir];
                            for (int step = 1; step < leg2Steps; ++step) {
                                if (!isStraightCellClear(cornerX + step * dxStep, cornerY + step * dyStep, d.dir)) {
                                    clear = false;
                                    break;
                                }
                            }
                        }
                        if (clear) {
                            found1 = true;
                            best1Dist = manhattan;
                            best1SrcIdx = i;
                            best1DstIdx = j;
                            best1CornerX = cornerX;
                            best1CornerY = cornerY;
                        }
                    }
                }
            }
        }
    }

    if (!found0 && !found1) return false;

    const float cost0 = found0 ? static_cast<float>(best0Dist) : std::numeric_limits<float>::infinity();
    const float cost1 = found1 ? (static_cast<float>(best1Dist) + bendWeight) : std::numeric_limits<float>::infinity();
    const float twoBendFloor = static_cast<float>(minAnyManhattan) + 2.0f * bendWeight;
    if (std::min(cost0, cost1) > twoBendFloor) {
        return false;
    }

    if (cost0 <= cost1) {
        const auto& s = routableSrcs[best0SrcIdx];
        const auto& d = routableDsts[best0DstIdx];
        outRoute.path.clear();
        outRoute.path.reserve(static_cast<size_t>(best0Dist) + 3);
        outRoute.path.push_back(s.port);
        const int stepX = kDirDx[s.dir];
        const int stepY = kDirDy[s.dir];
        for (int step = 0; step <= best0Dist; ++step) {
            outRoute.path.push_back({s.exitX + step * stepX, s.exitY + step * stepY, 0, 0, netKind});
        }
        outRoute.path.push_back(d.port);
        outRoute.success = true;
        outRoute.transport = netKind;
        outRoute.srcPortIdx = s.portIdx;
        outRoute.dstPortIdx = d.portIdx;
        outRoute.length = static_cast<int>(outRoute.path.size());
        outRoute.bends = 0;
        return true;
    }

    const auto& s = routableSrcs[best1SrcIdx];
    const auto& d = routableDsts[best1DstIdx];
    outRoute.path.clear();
    outRoute.path.reserve(static_cast<size_t>(best1Dist) + 3);
    outRoute.path.push_back(s.port);
    const int leg1Steps = std::abs(best1CornerX - s.exitX) + std::abs(best1CornerY - s.exitY);
    const int sxStep = kDirDx[s.dir];
    const int syStep = kDirDy[s.dir];
    for (int step = 0; step <= leg1Steps; ++step) {
        outRoute.path.push_back({s.exitX + step * sxStep, s.exitY + step * syStep, 0, 0, netKind});
    }
    const int leg2Steps = std::abs(d.exitX - best1CornerX) + std::abs(d.exitY - best1CornerY);
    const int dxStep = kDirDx[d.dir];
    const int dyStep = kDirDy[d.dir];
    for (int step = 1; step <= leg2Steps; ++step) {
        outRoute.path.push_back({best1CornerX + step * dxStep, best1CornerY + step * dyStep, 0, 0, netKind});
    }
    outRoute.path.push_back(d.port);
    outRoute.success = true;
    outRoute.transport = netKind;
    outRoute.srcPortIdx = s.portIdx;
    outRoute.dstPortIdx = d.portIdx;
    outRoute.length = static_cast<int>(outRoute.path.size());
    outRoute.bends = 1;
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
                               RoutedNet& outRoute,
                               uint32_t maxExpansions = 0,
                               ExploredBBox* outExploredBBox = nullptr,
                               bool* outHitCap = nullptr,
                               bool* outBlockedByRouteOccupancy = nullptr) {
    if (outHitCap) *outHitCap = false;
    if (outExploredBBox) *outExploredBBox = ExploredBBox{};
    if (outBlockedByRouteOccupancy) *outBlockedByRouteOccupancy = false;
    if (routableSrcs.empty() || routableDsts.empty()) return false;

    if (tryPatternRouteMultiSourceTarget(gridMap, maxW, netKind, bendWeight, routableSrcs, routableDsts, outRoute)) {
        return true;
    }

    auto cellIdx = [maxW](int x, int y) noexcept { return y * maxW + x; };
    auto stateIdx = [maxW](int x, int y, int dir) noexcept { return ((y * maxW + x) << 2) | dir; };

    const size_t dstCount = std::min<size_t>(routableDsts.size(), RouterWorkspace::kMaxPortMaskBits);
    const uint32_t gGen = ws.nextGoalGen();

    bool dstAllowsTurn[RouterWorkspace::kMaxPortMaskBits] = {};
    int grpMinX[4] = {0, 0, 0, 0};
    int grpMaxX[4] = {0, 0, 0, 0};
    int grpMinY[4] = {0, 0, 0, 0};
    int grpMaxY[4] = {0, 0, 0, 0};
    bool grpHas[4] = {false, false, false, false};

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

        const int gd = d.dir & 3;
        if (!grpHas[gd]) {
            grpHas[gd] = true;
            grpMinX[gd] = grpMaxX[gd] = d.exitX;
            grpMinY[gd] = grpMaxY[gd] = d.exitY;
        } else {
            if (d.exitX < grpMinX[gd]) grpMinX[gd] = d.exitX;
            if (d.exitX > grpMaxX[gd]) grpMaxX[gd] = d.exitX;
            if (d.exitY < grpMinY[gd]) grpMinY[gd] = d.exitY;
            if (d.exitY > grpMaxY[gd]) grpMaxY[gd] = d.exitY;
        }
    }

    const bool useGroupedH = (dstCount > 2);
    auto calcGroupMinBends = [&](int x, int y, int dir, int ddir) noexcept -> int {
        if (dir == ddir) {
            if (dir == 0) return (y >= grpMinY[ddir] && y <= grpMaxY[ddir] && grpMaxX[ddir] >= x) ? 0 : 2;
            if (dir == 1) return (y >= grpMinY[ddir] && y <= grpMaxY[ddir] && grpMinX[ddir] <= x) ? 0 : 2;
            if (dir == 2) return (x >= grpMinX[ddir] && x <= grpMaxX[ddir] && grpMaxY[ddir] >= y) ? 0 : 2;
            return (x >= grpMinX[ddir] && x <= grpMaxX[ddir] && grpMinY[ddir] <= y) ? 0 : 2;
        }
        if (dir == oppositeDir(ddir)) return 2;
        const int maxProjCur = (dir == 0) ? (grpMaxX[ddir] - x)
                             : (dir == 1) ? (x - grpMinX[ddir])
                             : (dir == 2) ? (grpMaxY[ddir] - y)
                                          : (y - grpMinY[ddir]);
        const int maxProjDst = (ddir == 0) ? (grpMaxX[ddir] - x)
                             : (ddir == 1) ? (x - grpMinX[ddir])
                             : (ddir == 2) ? (grpMaxY[ddir] - y)
                                           : (y - grpMinY[ddir]);
        return (maxProjCur >= 0 && maxProjDst >= 0) ? 1 : 3;
    };

    auto calcMultiHInt = [&](int x, int y, int dir, int32_t bw) noexcept -> int32_t {
        int32_t bestH = std::numeric_limits<int32_t>::max();
        if (!useGroupedH) {
            for (size_t j = 0; j < dstCount; ++j) {
                const auto& d = routableDsts[j];
                const int32_t manhattan = std::abs(d.exitX - x) + std::abs(d.exitY - y);
                const int32_t h = (bw <= 0)
                    ? manhattan
                    : (manhattan + static_cast<int32_t>(calcMinRemainingBends(x, y, dir, d.exitX, d.exitY, d.dir)) * bw);
                if (h < bestH) bestH = h;
            }
            return bestH;
        }
        for (int ddir = 0; ddir < 4; ++ddir) {
            if (!grpHas[ddir]) continue;
            const int dxBox = (x < grpMinX[ddir]) ? (grpMinX[ddir] - x) : (x > grpMaxX[ddir] ? (x - grpMaxX[ddir]) : 0);
            const int dyBox = (y < grpMinY[ddir]) ? (grpMinY[ddir] - y) : (y > grpMaxY[ddir] ? (y - grpMaxY[ddir]) : 0);
            const int32_t manhattan = dxBox + dyBox;
            const int32_t h = (bw <= 0) ? manhattan : (manhattan + calcGroupMinBends(x, y, dir, ddir) * bw);
            if (h < bestH) bestH = h;
        }
        return bestH;
    };

    auto calcMultiH = [&](int x, int y, int dir) noexcept -> float {
        if (!useGroupedH) {
            float bestH = std::numeric_limits<float>::infinity();
            for (size_t j = 0; j < dstCount; ++j) {
                const auto& d = routableDsts[j];
                const float h = calcBendHeuristic(x, y, dir, d.exitX, d.exitY, d.dir, bendWeight);
                if (h < bestH) bestH = h;
            }
            return bestH;
        }
        float bestH = std::numeric_limits<float>::infinity();
        for (int ddir = 0; ddir < 4; ++ddir) {
            if (!grpHas[ddir]) continue;
            const int dxBox = (x < grpMinX[ddir]) ? (grpMinX[ddir] - x) : (x > grpMaxX[ddir] ? (x - grpMaxX[ddir]) : 0);
            const int dyBox = (y < grpMinY[ddir]) ? (grpMinY[ddir] - y) : (y > grpMaxY[ddir] ? (y - grpMaxY[ddir]) : 0);
            const float manhattan = static_cast<float>(dxBox + dyBox);
            const float h = (bendWeight <= 0.0f)
                ? manhattan
                : (manhattan + static_cast<float>(calcGroupMinBends(x, y, dir, ddir)) * bendWeight);
            if (h < bestH) bestH = h;
        }
        return bestH;
    };

    const uint32_t gen = ws.nextSearchGen();
    auto& visitGen = ws.visitGen;
    auto& parentState = ws.parentState;

    bool found = false;
    bool sawRouteBlock = false;
    int bestEndState = -1;
    int bestDstPos = -1;

    const bool useIntBuckets = (bendWeight >= 0.0f && bendWeight <= 1000.0f && bendWeight == std::floor(bendWeight));
    if (useIntBuckets) {
        const int32_t bw = static_cast<int32_t>(bendWeight);
        int32_t ringSize = 16;
        const int32_t minRing = 4 * bw + 8;
        while (ringSize < minRing) ringSize <<= 1;
        const int32_t ringMask = ringSize - 1;

        if (static_cast<int32_t>(ws.fBuckets.size()) < ringSize) {
            ws.fBuckets.resize(static_cast<size_t>(ringSize));
        }
        for (int32_t b = 0; b < ringSize; ++b) {
            ws.fBuckets[b].clear();
        }

        auto& costSoFarInt = ws.costSoFarInt;
        int32_t curF = std::numeric_limits<int32_t>::max();
        int32_t nonEmpty = 0;

        for (size_t i = 0; i < routableSrcs.size(); ++i) {
            const auto& s = routableSrcs[i];
            const int sState = stateIdx(s.exitX, s.exitY, s.dir);
            if (visitGen[sState] == gen) continue;
            visitGen[sState] = gen;
            costSoFarInt[sState] = 0;
            parentState[sState] = -(static_cast<int>(i) + 2);
            const int32_t f = calcMultiHInt(s.exitX, s.exitY, s.dir, bw);
            ws.fBuckets[f & ringMask].push_back({sState, 0});
            ++nonEmpty;
            if (f < curF) curF = f;
        }

        int32_t bestGoalCostInt = std::numeric_limits<int32_t>::max();
        const int cellDelta[4] = {1, -1, maxW, -maxW};
        uint32_t localExpanded = 0;

        while (nonEmpty > 0) {
            auto& bucket = ws.fBuckets[curF & ringMask];
            if (bucket.empty()) {
                ++curF;
                continue;
            }
            if (curF >= bestGoalCostInt) {
                break;
            }
            const auto entry = bucket.back();
            bucket.pop_back();
            --nonEmpty;

            const int curState = entry.first;
            const int32_t curG = entry.second;
            if (curG > costSoFarInt[curState]) continue;

            if (maxExpansions > 0 && localExpanded >= maxExpansions) {
                if (outHitCap) *outHitCap = true;
                if (outBlockedByRouteOccupancy) *outBlockedByRouteOccupancy = sawRouteBlock;
                return false;
            }
            ++localExpanded;
            ws.lastExpandedNodes++;

            const int curCellIdx = curState >> 2;
            const int curDir = curState & 3;
            const int curX = curCellIdx % maxW;
            const int curY = curCellIdx / maxW;
            if (outExploredBBox) outExploredBBox->expand(curX, curY);

            if (ws.goalStamp[curCellIdx] == gGen) {
                uint32_t mask = ws.goalMask[curCellIdx];
                bool straightGoalReached = false;
                while (mask != 0) {
                    const int j = ctz32(mask);
                    mask &= (mask - 1u);
                    const auto& d = routableDsts[j];

                    int32_t candCost = std::numeric_limits<int32_t>::max();
                    bool isStraight = false;
                    if (curDir == d.dir) {
                        candCost = curG;
                        isStraight = true;
                    } else if (curDir != oppositeDir(d.dir)) {
                        if (dstAllowsTurn[j]) {
                            candCost = curG + bw;
                        } else {
                            sawRouteBlock = true;
                        }
                    }

                    if (candCost < bestGoalCostInt) {
                        if (curG == 0 || !pathRevisitsCell(parentState, curState, maxW, curX, curY)) {
                            bestGoalCostInt = candCost;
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
            const int oppDir = oppositeDir(curDir);

            for (int nextDir = 0; nextDir < 4; ++nextDir) {
                if (nextDir == oppDir) continue;
                const int nx = curX + kDirDx[nextDir];
                const int ny = curY + kDirDy[nextDir];
                if (nx < 0 || nx >= maxW || ny < 0 || ny >= maxH) continue;

                const bool isTurn = (nextDir != curDir);
                if (isTurn && !canTurnHere) continue;

                const int nextCellIdx = curCellIdx + cellDelta[nextDir];
                const auto& nextCell = gridMap[nextCellIdx];
                if (nextCell.hasBuilding(netKind)) {
                    continue;
                }
                if (nextCell.hasTurn(netKind) || hasSameAxisLine(nextCell, netKind, nextDir)) {
                    sawRouteBlock = true;
                    continue;
                }

                const int32_t newCost = curG + (isTurn ? (1 + bw) : 1);
                const int nextState = (nextCellIdx << 2) | nextDir;
                if (visitGen[nextState] != gen || newCost < costSoFarInt[nextState]) {
                    visitGen[nextState] = gen;
                    costSoFarInt[nextState] = newCost;
                    parentState[nextState] = curState;
                    const int32_t nextF = newCost + calcMultiHInt(nx, ny, nextDir, bw);
                    if (nextF < bestGoalCostInt) {
                        ws.fBuckets[nextF & ringMask].push_back({nextState, newCost});
                        ++nonEmpty;
                    }
                }
            }
        }
    } else {
        auto& openHeap = ws.openHeap;
        openHeap.clear();
        auto& costSoFar = ws.costSoFar;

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

        float bestGoalCost = std::numeric_limits<float>::infinity();
        uint32_t localExpanded = 0;

        while (!openHeap.empty()) {
            std::pop_heap(openHeap.begin(), openHeap.end(), heapCmp);
            const AStarOpenNode current = openHeap.back();
            openHeap.pop_back();

            if (current.f >= bestGoalCost) {
                break;
            }

            const int curState = stateIdx(current.x, current.y, current.dir);
            if (visitGen[curState] == gen && current.g > costSoFar[curState]) continue;
            if (maxExpansions > 0 && localExpanded >= maxExpansions) {
                if (outHitCap) *outHitCap = true;
                if (outBlockedByRouteOccupancy) *outBlockedByRouteOccupancy = sawRouteBlock;
                return false;
            }
            ++localExpanded;
            ws.lastExpandedNodes++;
            if (outExploredBBox) outExploredBBox->expand(current.x, current.y);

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
                    } else if (current.dir != oppositeDir(d.dir)) {
                        if (dstAllowsTurn[j]) {
                            candCost = current.g + bendWeight;
                        } else {
                            sawRouteBlock = true;
                        }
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
                if (nextCell.hasTurn(netKind) || hasSameAxisLine(nextCell, netKind, nextDir)) {
                    sawRouteBlock = true;
                    continue;
                }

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
    }

    if (!found || bestDstPos < 0) {
        if (outBlockedByRouteOccupancy) *outBlockedByRouteOccupancy = sawRouteBlock;
        return false;
    }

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
