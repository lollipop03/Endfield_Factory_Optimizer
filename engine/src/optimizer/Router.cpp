/** @file Router.cpp - Dual-layer A* pathfinding for orthogonal conveyor belts and overhead water pipes. */
#include "optimizer/Router.h"
#include "core/Debug.h"
#include <algorithm>
#include <cmath>
#include <numeric>
#include <unordered_map>
#include <unordered_set>
#include <limits>
#if defined(_MSC_VER)
#include <intrin.h>
#endif

namespace {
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
} // namespace

std::vector<RoutedNet> Router::routeAll(const std::vector<FacilityNode>& nodes,
                                        const std::vector<LogicNet>& nets,
                                        int gridW, int gridH,
                                        float bendWeight,
                                        bool enableDynamicPorts,
                                        RouteCache* cache,
                                        RouterWorkspace* workspace) {
    RouterOptions opts;
    opts.bendWeight = bendWeight;
    opts.enableDynamicPorts = enableDynamicPorts;
    return routeAll(nodes, nets, gridW, gridH, opts, cache, workspace);
}

std::vector<RoutedNet> Router::routeAll(const std::vector<FacilityNode>& nodes,
                                        const std::vector<LogicNet>& nets,
                                        int gridW, int gridH,
                                        const RouterOptions& options,
                                        RouteCache* cache,
                                        RouterWorkspace* workspace) {
    const float bendWeight = options.bendWeight;
    const bool enableDynamicPorts = options.enableDynamicPorts;
    DEBUG_LOG("ROUTER", "Starting routing for " << nets.size() << " nets on " << gridW << "x" << gridH << " grid");

    std::vector<RoutedNet> results(nets.size());
    for (size_t i = 0; i < nets.size(); i++) {
        results[i].netIdx = static_cast<int>(i);
        results[i].success = false;
        results[i].transport = nets[i].transport;
    }
    if (gridW <= 0 || gridH <= 0 || nets.empty()) {
        if (workspace) workspace->lastExpandedNodes = 0;
        return results;
    }

    RouterWorkspace localWorkspace;
    RouterWorkspace& ws = (workspace != nullptr) ? *workspace : localWorkspace;
    ws.ensureCapacity(gridW, gridH);
    ws.lastExpandedNodes = 0;

    const int maxW = gridW;
    const int maxH = gridH;
    const size_t cellCount = static_cast<size_t>(maxW) * static_cast<size_t>(maxH);
    const int bendWeightFixed = static_cast<int>(std::lround(bendWeight * 100.0f));

    auto cellIdx = [maxW](int x, int y) noexcept { return y * maxW + x; };
    auto stateIdx = [maxW](int x, int y, int dir) noexcept { return ((y * maxW + x) << 2) | dir; };

    auto& gridMap = ws.gridMap;
    std::fill_n(gridMap.data(), cellCount, CellState{});

    // Dense ID-to-index lookup (avoids per-call hash map allocation for typical node IDs).
    int maxDenseId = -1;
    bool hasFallbackIds = false;
    for (const auto& n : nodes) {
        if (n.id >= 0 && n.id < kDenseIdLimit) {
            if (n.id > maxDenseId) maxDenseId = n.id;
        } else {
            hasFallbackIds = true;
        }
    }
    if (maxDenseId >= 0) {
        ws.idToNodeIdx.assign(static_cast<size_t>(maxDenseId) + 1, -1);
    } else {
        ws.idToNodeIdx.clear();
    }
    std::unordered_map<int, int> fallbackIdToIdx;
    if (hasFallbackIds) fallbackIdToIdx.reserve(nodes.size());

    for (size_t idx = 0; idx < nodes.size(); ++idx) {
        const auto& n = nodes[idx];
        if (n.id >= 0 && n.id < kDenseIdLimit) {
            ws.idToNodeIdx[n.id] = static_cast<int>(idx);
        } else {
            fallbackIdToIdx[n.id] = static_cast<int>(idx);
        }
        const bool blocksBelt = !isBeltBridgeType(n.typeId);
        const bool blocksPipe = !isPipeBridgeType(n.typeId);
        if (blocksBelt || blocksPipe) {
            const int y0 = std::max(0, n.y);
            const int y1 = std::min(maxH, n.y + n.getH());
            const int x0 = std::max(0, n.x);
            const int x1 = std::min(maxW, n.x + n.getW());
            for (int y = y0; y < y1; y++) {
                const int rowBase = y * maxW;
                for (int x = x0; x < x1; x++) {
                    auto& cell = gridMap[rowBase + x];
                    if (blocksBelt) cell.setBeltBuilding();
                    if (blocksPipe) cell.setPipeBuilding();
                }
            }
        }
    }

    auto findNodeIdx = [&](int nodeId) noexcept -> int {
        if (nodeId >= 0 && nodeId < static_cast<int>(ws.idToNodeIdx.size())) {
            return ws.idToNodeIdx[nodeId];
        }
        if (hasFallbackIds) {
            auto it = fallbackIdToIdx.find(nodeId);
            if (it != fallbackIdToIdx.end()) return it->second;
        }
        return -1;
    };

    auto& netOrder = ws.netOrder;
    netOrder.resize(nets.size());
    std::iota(netOrder.begin(), netOrder.end(), 0);

    auto calcNetCenterDist = [&](int idx) noexcept -> float {
        const int sIdx = findNodeIdx(nets[idx].srcId);
        const int dIdx = findNodeIdx(nets[idx].dstId);
        if (sIdx < 0 || dIdx < 0) return 0.0f;
        return std::abs(nodes[sIdx].centerX() - nodes[dIdx].centerX()) +
               std::abs(nodes[sIdx].centerY() - nodes[dIdx].centerY());
    };

    if (options.netOrderingMode == NetOrderingMode::ConstrainedFirst) {
        std::vector<int> availPortScore(nets.size(), 0);
        for (size_t i = 0; i < nets.size(); ++i) {
            const int sIdx = findNodeIdx(nets[i].srcId);
            const int dIdx = findNodeIdx(nets[i].dstId);
            if (sIdx < 0 || dIdx < 0) continue;
            int sCount = 0, dCount = 0;
            if (!enableDynamicPorts && nets[i].srcPortIdx != -1) {
                sCount = 1;
            } else {
                for (const auto& po : nodes[sIdx].getWorldOutputs()) {
                    if (po.kind == nets[i].transport) ++sCount;
                }
            }
            if (!enableDynamicPorts && nets[i].dstPortIdx != -1) {
                dCount = 1;
            } else {
                for (const auto& pi : nodes[dIdx].getWorldInputs()) {
                    if (pi.kind == nets[i].transport) ++dCount;
                }
            }
            availPortScore[i] = sCount + dCount;
        }
        std::sort(netOrder.begin(), netOrder.end(), [&](int a, int b) {
            if (availPortScore[a] != availPortScore[b]) return availPortScore[a] < availPortScore[b];
            const float distA = calcNetCenterDist(a);
            const float distB = calcNetCenterDist(b);
            if (distA == distB) return a < b;
            return distA < distB;
        });
    } else {
        std::sort(netOrder.begin(), netOrder.end(), [&](int a, int b) {
            const float distA = calcNetCenterDist(a);
            const float distB = calcNetCenterDist(b);
            if (distA == distB) return a < b;
            return distA < distB; // Shortest manhattan distance first, deterministic tie-break
        });
    }

    std::unordered_map<std::pair<int, int>, std::string, PairHash> srcPortItem;
    std::unordered_map<std::pair<int, int>, std::string, PairHash> dstPortItem;
    srcPortItem.reserve(nets.size());
    dstPortItem.reserve(nets.size());

    for (const auto& n : nets) {
        if (n.srcPortIdx != -1) srcPortItem[{n.srcId, n.srcPortIdx}] = n.itemId;
        if (n.dstPortIdx != -1) dstPortItem[{n.dstId, n.dstPortIdx}] = n.itemId;
    }

    std::unordered_set<PortUseKey, PortUseKeyHash> usedPortsOverflow;

    auto isPortUsed = [&](int nodeIdx, int nodeId, int portIdx, bool isOutput) -> bool {
        if (portIdx >= 0 && portIdx < 32) {
            const uint32_t mask = isOutput ? ws.usedOutMask[nodeIdx] : ws.usedInMask[nodeIdx];
            return (mask & (1u << portIdx)) != 0u;
        }
        return usedPortsOverflow.count(PortUseKey{nodeId, portIdx, isOutput}) != 0;
    };
    auto markPortUsed = [&](int nodeIdx, int nodeId, int portIdx, bool isOutput) {
        if (portIdx >= 0 && portIdx < 32) {
            if (isOutput) ws.usedOutMask[nodeIdx] |= (1u << portIdx);
            else ws.usedInMask[nodeIdx] |= (1u << portIdx);
        } else {
            usedPortsOverflow.insert(PortUseKey{nodeId, portIdx, isOutput});
        }
    };

    struct PortCandidate {
        Port src;
        Port dst;
        int srcIdx;
        int dstIdx;
        float score;
    };
    std::vector<PortCandidate> candidates;
    std::vector<ActivePort> validSrcs;
    std::vector<ActivePort> validDsts;
    std::vector<ActivePort> routableSrcs;
    std::vector<ActivePort> routableDsts;

    const int maxPasses = (options.netOrderingMode == NetOrderingMode::AdaptiveFailFirst)
        ? (1 + std::max(0, options.maxFailFirstRetries))
        : 1;
    std::vector<CellState> buildingOnlyGrid;
    if (maxPasses > 1) {
        buildingOnlyGrid.assign(gridMap.begin(), gridMap.begin() + static_cast<ptrdiff_t>(cellCount));
    }

    std::vector<RoutedNet> bestResults;
    int bestFailed = static_cast<int>(nets.size()) + 1;
    int bestBends = std::numeric_limits<int>::max();

    for (int pass = 0; pass < maxPasses; ++pass) {
        if (pass > 0) {
            std::copy(buildingOnlyGrid.begin(), buildingOnlyGrid.end(), gridMap.begin());
            for (size_t i = 0; i < nets.size(); ++i) {
                results[i] = RoutedNet{};
                results[i].netIdx = static_cast<int>(i);
                results[i].success = false;
                results[i].transport = nets[i].transport;
            }
        }
        ws.usedOutMask.assign(nodes.size(), 0u);
        ws.usedInMask.assign(nodes.size(), 0u);
        usedPortsOverflow.clear();

    for (int netIdx : netOrder) {
        const auto& net = nets[netIdx];
        const TransportKind netKind = net.transport;
        const int srcNodeIdx = findNodeIdx(net.srcId);
        const int dstNodeIdx = findNodeIdx(net.dstId);
        if (srcNodeIdx < 0 || dstNodeIdx < 0) continue;
        const FacilityNode* src = &nodes[srcNodeIdx];
        const FacilityNode* dst = &nodes[dstNodeIdx];

        const auto& srcOuts = src->getWorldOutputs();
        const auto& dstIns = dst->getWorldInputs();

        auto& currentRoute = results[netIdx];
        currentRoute.success = false;
        currentRoute.transport = netKind;

        if (netKind == TransportKind::UndergroundConduit) {
            evaluateUndergroundConduitNet(nets, netIdx, *src, *dst, currentRoute);
            continue;
        }

        if (options.portSearchMode == PortSearchMode::MultiSourceTarget) {
            validSrcs.clear();
            validDsts.clear();
            for (size_t i = 0; i < srcOuts.size(); ++i) {
                const auto& po = srcOuts[i];
                if (po.kind != netKind) continue;
                if (!enableDynamicPorts && net.srcPortIdx != -1 && net.srcPortIdx != (int)i) continue;
                auto itSrc = srcPortItem.find({net.srcId, (int)i});
                if (itSrc != srcPortItem.end() && itSrc->second != net.itemId) continue;
                if (isPortUsed(srcNodeIdx, net.srcId, (int)i, true)) continue;
                if (!isSourcePortInBounds(*src, po, maxW, maxH)) continue;
                validSrcs.push_back({po, (int)i, po.x + po.dx, po.y + po.dy,
                                     dirFromDelta(po.dx, po.dy), net.srcPortIdx == (int)i});
            }
            for (size_t j = 0; j < dstIns.size(); ++j) {
                const auto& pi = dstIns[j];
                if (pi.kind != netKind) continue;
                if (!enableDynamicPorts && net.dstPortIdx != -1 && net.dstPortIdx != (int)j) continue;
                auto itDst = dstPortItem.find({net.dstId, (int)j});
                if (itDst != dstPortItem.end() && itDst->second != net.itemId) continue;
                if (isPortUsed(dstNodeIdx, net.dstId, (int)j, false)) continue;
                if (pi.x < 0 || pi.y < 0 || pi.x >= maxW || pi.y >= maxH) continue;
                validDsts.push_back({pi, (int)j, pi.x + pi.dx, pi.y + pi.dy,
                                     dirFromDelta(-pi.dx, -pi.dy), net.dstPortIdx == (int)j});
            }
            if (validSrcs.empty() || validDsts.empty()) continue;

            // Preferred ports first for deterministic tie-breaking.
            std::stable_partition(validSrcs.begin(), validSrcs.end(), [](const ActivePort& p) { return p.preferred; });
            std::stable_partition(validDsts.begin(), validDsts.end(), [](const ActivePort& p) { return p.preferred; });

            currentRoute.srcPortIdx = validSrcs.front().portIdx;
            currentRoute.dstPortIdx = validDsts.front().portIdx;

            // Check direct IO attachment first.
            int directSrcPos = -1, directDstPos = -1;
            if (tryDirectAttachment(validSrcs, validDsts, *src, *dst, directSrcPos, directDstPos)) {
                const auto& ds = validSrcs[directSrcPos];
                const auto& dd = validDsts[directDstPos];
                currentRoute.success = true;
                currentRoute.srcPortIdx = ds.portIdx;
                currentRoute.dstPortIdx = dd.portIdx;
                currentRoute.path = {ds.port, dd.port};
                currentRoute.length = 2;
                currentRoute.bends = 0;
                currentRoute.intersections = 0;
                markPortUsed(srcNodeIdx, net.srcId, ds.portIdx, true);
                markPortUsed(dstNodeIdx, net.dstId, dd.portIdx, false);
                if (cache != nullptr) {
                    const RouteCacheKey key{netIdx, src->x, src->y, src->rotation,
                                            dst->x, dst->y, dst->rotation,
                                            ds.portIdx, dd.portIdx, maxW, maxH,
                                            static_cast<uint8_t>(netKind), bendWeightFixed};
                    cache->put(key, currentRoute);
                }
                continue;
            }

            // Optional RouteCache check for the preferred / primary port pair.
            if (cache != nullptr) {
                const auto& ps = validSrcs.front();
                const auto& pd = validDsts.front();
                const RouteCacheKey key{netIdx, src->x, src->y, src->rotation,
                                        dst->x, dst->y, dst->rotation,
                                        ps.portIdx, pd.portIdx, maxW, maxH,
                                        static_cast<uint8_t>(netKind), bendWeightFixed};
                auto cachedResult = cache->get(key);
                if (cachedResult.has_value() && cachedResult.value().success &&
                    isCachedPathSafe(gridMap, maxW, maxH, *src, *dst, ps.port, pd.port,
                                     netKind, cachedResult.value().path)) {
                    currentRoute = cachedResult.value();
                    currentRoute.netIdx = netIdx;
                    currentRoute.srcPortIdx = ps.portIdx;
                    currentRoute.dstPortIdx = pd.portIdx;
                    currentRoute.transport = netKind;
                    currentRoute.intersections = commitPathToGrid(gridMap, maxW, currentRoute.path, netKind);
                    markPortUsed(srcNodeIdx, net.srcId, ps.portIdx, true);
                    markPortUsed(dstNodeIdx, net.dstId, pd.portIdx, false);
                    continue;
                }
            }

            // Filter to ports whose exit/entry cells are open on the current grid.
            routableSrcs.clear();
            for (const auto& s : validSrcs) {
                if (s.exitX < 0 || s.exitY < 0 || s.exitX >= maxW || s.exitY >= maxH) continue;
                const auto& cell = gridMap[cellIdx(s.exitX, s.exitY)];
                if (cell.hasBuilding(netKind) || cell.hasTurn(netKind) ||
                    hasSameAxisLine(cell, netKind, s.dir)) continue;
                routableSrcs.push_back(s);
            }
            routableDsts.clear();
            for (const auto& d : validDsts) {
                if (d.exitX < 0 || d.exitY < 0 || d.exitX >= maxW || d.exitY >= maxH) continue;
                const auto& cell = gridMap[cellIdx(d.exitX, d.exitY)];
                if (cell.hasBuilding(netKind) || cell.hasTurn(netKind) ||
                    hasSameAxisLine(cell, netKind, d.dir)) continue;
                routableDsts.push_back(d);
            }

            if (runMultiSourceTargetAStar(ws, gridMap, maxW, maxH, netKind, bendWeight,
                                          routableSrcs, routableDsts, currentRoute)) {
                currentRoute.intersections = commitPathToGrid(gridMap, maxW, currentRoute.path, netKind);
                markPortUsed(srcNodeIdx, net.srcId, currentRoute.srcPortIdx, true);
                markPortUsed(dstNodeIdx, net.dstId, currentRoute.dstPortIdx, false);
                if (cache != nullptr) {
                    const RouteCacheKey key{netIdx, src->x, src->y, src->rotation,
                                            dst->x, dst->y, dst->rotation,
                                            currentRoute.srcPortIdx, currentRoute.dstPortIdx, maxW, maxH,
                                            static_cast<uint8_t>(netKind), bendWeightFixed};
                    cache->put(key, currentRoute);
                }
            }
            continue;
        }

        // PairwiseBounded / PairwiseAdaptiveExpand modes
        candidates.clear();
        candidates.reserve(srcOuts.size() * dstIns.size());

        for (size_t i = 0; i < srcOuts.size(); i++) {
            const auto& po = srcOuts[i];
            if (po.kind != netKind) continue;
            if (!enableDynamicPorts && net.srcPortIdx != -1 && net.srcPortIdx != (int)i) continue;
            auto itSrc = srcPortItem.find({net.srcId, (int)i});
            if (itSrc != srcPortItem.end() && itSrc->second != net.itemId) continue;
            if (isPortUsed(srcNodeIdx, net.srcId, (int)i, true)) continue;

            for (size_t j = 0; j < dstIns.size(); j++) {
                const auto& pi = dstIns[j];
                if (pi.kind != netKind) continue;
                if (!enableDynamicPorts && net.dstPortIdx != -1 && net.dstPortIdx != (int)j) continue;
                auto itDst = dstPortItem.find({net.dstId, (int)j});
                if (itDst != dstPortItem.end() && itDst->second != net.itemId) continue;
                if (isPortUsed(dstNodeIdx, net.dstId, (int)j, false)) continue;

                float score = static_cast<float>(std::abs(po.x - pi.x) + std::abs(po.y - pi.y));
                if (net.srcPortIdx == (int)i) score -= 0.1f;
                if (net.dstPortIdx == (int)j) score -= 0.1f;

                const int startX = po.x + po.dx;
                const int startY = po.y + po.dy;
                const int endX = pi.x + pi.dx;
                const int endY = pi.y + pi.dy;
                const bool endpointOutOfBounds =
                    startX < 0 || startY < 0 || startX >= maxW || startY >= maxH ||
                    endX < 0 || endY < 0 || endX >= maxW || endY >= maxH;
                if (endpointOutOfBounds) score += 1000.0f;

                candidates.push_back({po, pi, (int)i, (int)j, score});
            }
        }
        if (candidates.empty()) continue;

        std::sort(candidates.begin(), candidates.end(), [](const PortCandidate& a, const PortCandidate& b) {
            if (a.score == b.score) {
                if (a.srcIdx == b.srcIdx) return a.dstIdx < b.dstIdx;
                return a.srcIdx < b.srcIdx;
            }
            return a.score < b.score;
        });

        const size_t maxPortAttempts =
            (options.portSearchMode == PortSearchMode::PairwiseAdaptiveExpand)
                ? candidates.size()
                : std::min<size_t>(std::max<size_t>(1, options.maxPairwiseAttempts), candidates.size());
        bool routed = false;

        for (size_t attempt = 0; attempt < maxPortAttempts; ++attempt) {
            const auto& candidate = candidates[attempt];
            const Port bestSrc = candidate.src;
            const Port bestDst = candidate.dst;
            const int bestSrcIdx = candidate.srcIdx;
            const int bestDstIdx = candidate.dstIdx;

            currentRoute.srcPortIdx = bestSrcIdx;
            currentRoute.dstPortIdx = bestDstIdx;

            auto reserveSelectedPorts = [&]() {
                markPortUsed(srcNodeIdx, net.srcId, bestSrcIdx, true);
                markPortUsed(dstNodeIdx, net.dstId, bestDstIdx, false);
            };

            const RouteCacheKey key{netIdx, src->x, src->y, src->rotation,
                                    dst->x, dst->y, dst->rotation,
                                    bestSrcIdx, bestDstIdx, maxW, maxH,
                                    static_cast<uint8_t>(netKind), bendWeightFixed};

            if (cache != nullptr) {
                auto cachedResult = cache->get(key);
                if (cachedResult.has_value()) {
                    if (!cachedResult.value().success) {
                        continue;
                    }

                    bool pathSafe = true;
                    const auto& path = cachedResult.value().path;
                    if (path.size() < 2 || !(path.front() == bestSrc) || !(path.back() == bestDst)) {
                        pathSafe = false;
                    } else if (path.size() == 2 && !allowsDirectIOAttachment(src->typeId, dst->typeId)) {
                        pathSafe = false;
                    }
                    for (size_t pathIdx = 1; pathSafe && pathIdx + 1 < path.size(); ++pathIdx) {
                        const auto& point = path[pathIdx];
                        const auto& prev = path[pathIdx - 1];
                        const auto& next = path[pathIdx + 1];
                        const int inAxis = (point.x != prev.x) ? 0 : 1;
                        const int outAxis = (next.x != point.x) ? 0 : 1;
                        if (point.x < 0 || point.x >= maxW || point.y < 0 || point.y >= maxH) {
                            pathSafe = false;
                            break;
                        }
                        const auto& cell = gridMap[cellIdx(point.x, point.y)];
                        if (cell.hasBuilding(netKind)) {
                            pathSafe = false;
                            break;
                        }
                        if (cell.hasTurn(netKind)) {
                            pathSafe = false;
                            break;
                        }
                        if (inAxis != outAxis && (cell.hasHorz(netKind) || cell.hasVert(netKind))) {
                            pathSafe = false;
                            break;
                        }
                        if ((inAxis == 0 && cell.hasHorz(netKind)) || (inAxis == 1 && cell.hasVert(netKind))) {
                            pathSafe = false;
                            break;
                        }
                    }

                    if (pathSafe) {
                        auto& rNet = results[netIdx];
                        rNet = cachedResult.value();
                        rNet.netIdx = netIdx;
                        rNet.srcPortIdx = bestSrcIdx;
                        rNet.dstPortIdx = bestDstIdx;
                        rNet.transport = netKind;
                        rNet.intersections = commitPathToGrid(gridMap, maxW, rNet.path, netKind);
                        reserveSelectedPorts();
                        routed = true;
                        break;
                    }
                }
            }

            if (!isSourcePortInBounds(*src, bestSrc, maxW, maxH) ||
                bestDst.x < 0 || bestDst.y < 0 || bestDst.x >= maxW || bestDst.y >= maxH) {
                continue;
            }

            auto commitDirectAttachmentRoute = [&](RoutedNet& routeOut) {
                routeOut.success = true;
                routeOut.transport = netKind;
                routeOut.path.clear();
                routeOut.path.push_back(bestSrc);
                routeOut.path.push_back(bestDst);
                routeOut.length = (int)routeOut.path.size();
                routeOut.bends = 0;
                routeOut.intersections = 0;
                reserveSelectedPorts();
            };

            if (bestSrc.x + bestSrc.dx == bestDst.x && bestSrc.y + bestSrc.dy == bestDst.y) {
                if (allowsDirectIOAttachment(src->typeId, dst->typeId)) {
                    commitDirectAttachmentRoute(results[netIdx]);
                    if (cache != nullptr) cache->put(key, results[netIdx]);
                    routed = true;
                    break;
                }
                continue;
            }

            int startX = bestSrc.x + bestSrc.dx;
            int startY = bestSrc.y + bestSrc.dy;
            int endX = bestDst.x + bestDst.dx;
            int endY = bestDst.y + bestDst.dy;

            if ((startX == bestDst.x && startY == bestDst.y) || (endX == bestSrc.x && endY == bestSrc.y)) {
                if (allowsDirectIOAttachment(src->typeId, dst->typeId)) {
                    commitDirectAttachmentRoute(results[netIdx]);
                    if (cache != nullptr) cache->put(key, results[netIdx]);
                    routed = true;
                    break;
                }
                continue;
            }

            if (startX < 0 || startY < 0 || startX >= maxW || startY >= maxH) continue;
            if (endX < 0 || endY < 0 || endX >= maxW || endY >= maxH) continue;
            if (gridMap[cellIdx(startX, startY)].hasBuilding(netKind) ||
                gridMap[cellIdx(endX, endY)].hasBuilding(netKind)) continue;
            if (gridMap[cellIdx(startX, startY)].hasTurn(netKind) ||
                gridMap[cellIdx(endX, endY)].hasTurn(netKind)) continue;

            const int startDir = dirFromDelta(bestSrc.dx, bestSrc.dy);
            const int enterDstDir = dirFromDelta(-bestDst.dx, -bestDst.dy);
            if (hasSameAxisLine(gridMap[cellIdx(startX, startY)], netKind, startDir) ||
                hasSameAxisLine(gridMap[cellIdx(endX, endY)], netKind, enterDstDir)) {
                continue;
            }

            const uint32_t gen = ws.nextSearchGen();
            auto& openHeap = ws.openHeap;
            openHeap.clear();
            auto& visitGen = ws.visitGen;
            auto& costSoFar = ws.costSoFar;
            auto& parentState = ws.parentState;

            const int startState = stateIdx(startX, startY, startDir);
            const float startH = calcBendHeuristic(startX, startY, startDir, endX, endY, enterDstDir, bendWeight);
            visitGen[startState] = gen;
            costSoFar[startState] = 0.0f;
            parentState[startState] = -2; // Root sentinel
            openHeap.push_back({startX, startY, startDir, 0.0f, startH});

            const auto& endCell = gridMap[cellIdx(endX, endY)];
            const bool endCellAllowsTurn = !endCell.hasHorz(netKind) && !endCell.hasVert(netKind);

            bool found = false;
            int bestEndState = -1;
            float bestGoalCost = std::numeric_limits<float>::infinity();
            constexpr OpenNodeGreater heapCmp{};

            while (!openHeap.empty()) {
                std::pop_heap(openHeap.begin(), openHeap.end(), heapCmp);
                const AStarOpenNode current = openHeap.back();
                openHeap.pop_back();

                // Admissible lower bound: no remaining state can beat bestGoalCost.
                if (current.f >= bestGoalCost) {
                    break;
                }

                const int curState = stateIdx(current.x, current.y, current.dir);
                if (visitGen[curState] == gen && current.g > costSoFar[curState]) continue;
                ws.lastExpandedNodes++;

                if (current.x == endX && current.y == endY) {
                    if (current.dir == enterDstDir) {
                        if (current.g < bestGoalCost) {
                            bestGoalCost = current.g;
                            bestEndState = curState;
                            found = true;
                        }
                    } else if (current.dir != oppositeDir(enterDstDir) && endCellAllowsTurn) {
                        // Allow a clean 90-degree turn on empty (endX, endY) into bestDst.
                        const float turnGoalCost = current.g + bendWeight;
                        if (turnGoalCost < bestGoalCost) {
                            bestGoalCost = turnGoalCost;
                            bestEndState = curState;
                            found = true;
                        }
                    }
                    // Never expand out of the single target cell: any return would self-collide on endCell.
                    continue;
                }

                const auto& currentCell = gridMap[cellIdx(current.x, current.y)];
                const bool canTurnHere = !currentCell.hasHorz(netKind) && !currentCell.hasVert(netKind);

                for (int nextDir = 0; nextDir < 4; ++nextDir) {
                    if (nextDir == oppositeDir(current.dir)) continue; // No 180-degree U-turn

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
                        const float h = calcBendHeuristic(nx, ny, nextDir, endX, endY, enterDstDir, bendWeight);
                        const float nextF = newCost + h;
                        if (nextF < bestGoalCost) {
                            openHeap.push_back({nx, ny, nextDir, newCost, nextF});
                            std::push_heap(openHeap.begin(), openHeap.end(), heapCmp);
                        }
                    }
                }
            }

            auto& rNet = results[netIdx];
            rNet.success = found;
            rNet.transport = netKind;
            if (!found) {
                continue;
            }

            std::vector<Port> path;
            int curr = bestEndState;

            path.push_back(bestDst);
            while (curr >= 0) {
                const int cell = curr >> 2;
                const int cx = cell % maxW;
                const int cy = cell / maxW;
                path.push_back({cx, cy, 0, 0, netKind});
                curr = parentState[curr];
            }
            path.push_back(bestSrc);
            std::reverse(path.begin(), path.end());
            rNet.path = path;
            rNet.length = (int)path.size();

            int bends = 0;
            if (path.size() >= 3) {
                for (size_t pathIdx = 1; pathIdx < path.size() - 1; pathIdx++) {
                    int px = path[pathIdx - 1].x;
                    int py = path[pathIdx - 1].y;
                    int cx = path[pathIdx].x;
                    int cy = path[pathIdx].y;
                    int nx = path[pathIdx + 1].x;
                    int ny = path[pathIdx + 1].y;
                    if ((cx - px) * (ny - cy) - (cy - py) * (nx - cx) != 0) {
                        bends++;
                    }
                }
            }
            rNet.bends = bends;

            DEBUG_LOG("ROUTER", "Net " << netIdx << " (" << transportKindToString(netKind) << ") SUCCESS | Src("
                      << bestSrc.x << "," << bestSrc.y << ") -> Dst(" << bestDst.x << "," << bestDst.y
                      << ") | Length: " << rNet.length << " | Bends: " << bends);

            rNet.intersections = commitPathToGrid(gridMap, maxW, path, netKind);
            if (cache != nullptr) {
                cache->put(key, rNet);
            }
            reserveSelectedPorts();
            routed = true;
            break;
        }

        if (!routed) {
            const auto& firstCandidate = candidates.front();
            currentRoute.srcPortIdx = firstCandidate.srcIdx;
            currentRoute.dstPortIdx = firstCandidate.dstIdx;
            DEBUG_LOG("ROUTER", "Net " << netIdx << " (" << transportKindToString(netKind)
                      << ") FAILED | No path found after " << maxPortAttempts << " candidate port attempts");
        }
    }

        int passFailed = 0;
        int passBends = 0;
        for (const auto& r : results) {
            if (r.success) passBends += r.bends;
            else ++passFailed;
        }
        if (passFailed < bestFailed || (passFailed == bestFailed && passBends < bestBends)) {
            bestFailed = passFailed;
            bestBends = passBends;
            if (maxPasses > 1) {
                bestResults = results;
            }
        }
        if (passFailed == 0 || pass + 1 >= maxPasses) {
            break;
        }
        // Promote failed nets to front while preserving relative order for next retry pass.
        std::stable_partition(netOrder.begin(), netOrder.end(), [&](int idx) {
            return !results[idx].success;
        });
    } // end ordering pass loop

    if (maxPasses > 1 && !bestResults.empty()) {
        results = std::move(bestResults);
    }

#ifdef DEBUG_OUTPUT
    // Summary
    int successful = 0, failed = 0;
    for (const auto& r : results) {
        if (r.success) successful++;
        else failed++;
    }
    DEBUG_LOG("ROUTER", "Routing complete | Success: " << successful << " | Failed: " << failed
              << " | Total: " << nets.size());
#endif

    return results;
}

RouteVerificationResult Router::verifyRouting(const std::vector<FacilityNode>& nodes,
                                              const std::vector<LogicNet>& nets,
                                              const std::vector<RoutedNet>& routes,
                                              int gridW, int gridH,
                                              bool enableDynamicPorts) {
    RouteVerificationResult res;
    auto fail = [&res](const std::string& msg) {
        res.valid = false;
        res.error = msg;
        return res;
    };

    if (gridW <= 0 || gridH <= 0) {
        return fail("Invalid grid dimensions");
    }
    if (routes.size() != nets.size()) {
        return fail("Route count does not match net count");
    }

    std::vector<CellState> gridMap(static_cast<size_t>(gridW) * gridH);
    std::unordered_map<int, const FacilityNode*> nodeById;
    nodeById.reserve(nodes.size());
    for (const auto& n : nodes) {
        nodeById[n.id] = &n;
        const bool blocksBelt = !isBeltBridgeType(n.typeId);
        const bool blocksPipe = !isPipeBridgeType(n.typeId);
        if (blocksBelt || blocksPipe) {
            for (int y = n.y; y < n.y + n.getH(); ++y) {
                for (int x = n.x; x < n.x + n.getW(); ++x) {
                    if (y >= 0 && y < gridH && x >= 0 && x < gridW) {
                        auto& cell = gridMap[static_cast<size_t>(y) * gridW + x];
                        if (blocksBelt) cell.setBeltBuilding();
                        if (blocksPipe) cell.setPipeBuilding();
                    }
                }
            }
        }
    }

    std::unordered_map<std::pair<int, int>, std::string, PairHash> srcPortItem;
    std::unordered_map<std::pair<int, int>, std::string, PairHash> dstPortItem;
    for (const auto& n : nets) {
        if (n.srcPortIdx != -1) srcPortItem[{n.srcId, n.srcPortIdx}] = n.itemId;
        if (n.dstPortIdx != -1) dstPortItem[{n.dstId, n.dstPortIdx}] = n.itemId;
    }

    std::unordered_set<PortUseKey, PortUseKeyHash> usedPorts;
    usedPorts.reserve(nets.size() * 4 + 1);

    int reportedIntersections = 0;

    for (size_t i = 0; i < nets.size(); ++i) {
        const auto& net = nets[i];
        const auto& r = routes[i];
        if (r.netIdx != static_cast<int>(i)) {
            return fail("Route netIdx mismatch at index " + std::to_string(i));
        }
        if (r.transport != net.transport) {
            return fail("Route transport mismatch at net " + std::to_string(i));
        }
        if (!r.success) continue;

        auto itSrc = nodeById.find(net.srcId);
        auto itDst = nodeById.find(net.dstId);
        if (itSrc == nodeById.end() || itDst == nodeById.end()) {
            return fail("Route references missing node at net " + std::to_string(i));
        }
        const FacilityNode* src = itSrc->second;
        const FacilityNode* dst = itDst->second;
        if (net.transport == TransportKind::UndergroundConduit) {
            RoutedNet expected;
            if (!evaluateUndergroundConduitNet(nets, static_cast<int>(i), *src, *dst, expected)) {
                return fail("Invalid underground conduit link at net " + std::to_string(i));
            }
            if (r.srcPortIdx != -1 || r.dstPortIdx != -1 || r.path.size() != 2 ||
                r.length != 2 || r.bends != 0 || r.intersections != 0 ||
                !(r.path[0] == expected.path[0]) || !(r.path[1] == expected.path[1])) {
                return fail("Malformed underground conduit route at net " + std::to_string(i));
            }
            res.verifiedSuccessCount++;
            continue;
        }
        const auto& srcOuts = src->getWorldOutputs();
        const auto& dstIns = dst->getWorldInputs();

        if (r.srcPortIdx < 0 || r.srcPortIdx >= static_cast<int>(srcOuts.size()) ||
            r.dstPortIdx < 0 || r.dstPortIdx >= static_cast<int>(dstIns.size())) {
            return fail("Out-of-range port index at net " + std::to_string(i));
        }
        if (!enableDynamicPorts) {
            if (net.srcPortIdx != -1 && r.srcPortIdx != net.srcPortIdx) {
                return fail("Dynamic src port used when disabled at net " + std::to_string(i));
            }
            if (net.dstPortIdx != -1 && r.dstPortIdx != net.dstPortIdx) {
                return fail("Dynamic dst port used when disabled at net " + std::to_string(i));
            }
        }

        const Port& po = srcOuts[r.srcPortIdx];
        const Port& pi = dstIns[r.dstPortIdx];
        if (po.kind != net.transport || pi.kind != net.transport) {
            return fail("Port transport kind mismatch at net " + std::to_string(i));
        }
        auto itSrcItem = srcPortItem.find({net.srcId, r.srcPortIdx});
        if (itSrcItem != srcPortItem.end() && itSrcItem->second != net.itemId) {
            return fail("Source port item mismatch at net " + std::to_string(i));
        }
        auto itDstItem = dstPortItem.find({net.dstId, r.dstPortIdx});
        if (itDstItem != dstPortItem.end() && itDstItem->second != net.itemId) {
            return fail("Destination port item mismatch at net " + std::to_string(i));
        }
        if (!usedPorts.insert(PortUseKey{net.srcId, r.srcPortIdx, true}).second) {
            return fail("Duplicate source port usage at net " + std::to_string(i));
        }
        if (!usedPorts.insert(PortUseKey{net.dstId, r.dstPortIdx, false}).second) {
            return fail("Duplicate destination port usage at net " + std::to_string(i));
        }

        if (r.path.size() < 2 || static_cast<int>(r.path.size()) != r.length) {
            return fail("Invalid path length metadata at net " + std::to_string(i));
        }
        if (!(r.path.front() == po) || !(r.path.back() == pi)) {
            return fail("Path endpoints do not match selected ports at net " + std::to_string(i));
        }
        if (!isSourcePortInBounds(*src, po, gridW, gridH) ||
            pi.x < 0 || pi.x >= gridW || pi.y < 0 || pi.y >= gridH) {
            return fail("Endpoint port out of grid bounds at net " + std::to_string(i));
        }

        if (r.path.size() == 2) {
            const bool adj = (po.x + po.dx == pi.x && po.y + po.dy == pi.y) ||
                             (pi.x + pi.dx == po.x && pi.y + pi.dy == po.y);
            if (!adj || !allowsDirectIOAttachment(src->typeId, dst->typeId)) {
                return fail("Illegal direct IO attachment at net " + std::to_string(i));
            }
            if (r.bends != 0 || r.intersections != 0) {
                return fail("Non-zero bends/intersections on direct attachment at net " + std::to_string(i));
            }
            res.verifiedSuccessCount++;
            continue;
        }

        // Verify start exit and end entry cells match port normals.
        const int startX = po.x + po.dx;
        const int startY = po.y + po.dy;
        const int endX = pi.x + pi.dx;
        const int endY = pi.y + pi.dy;
        if (r.path[1].x != startX || r.path[1].y != startY) {
            return fail("Path first cell does not match src port exit at net " + std::to_string(i));
        }
        if (r.path[r.path.size() - 2].x != endX || r.path[r.path.size() - 2].y != endY) {
            return fail("Path last cell does not match dst port entry at net " + std::to_string(i));
        }

        int bends = 0;
        for (size_t p = 1; p + 1 < r.path.size(); ++p) {
            const auto& prev = r.path[p - 1];
            const auto& cur = r.path[p];
            const auto& next = r.path[p + 1];

            if (cur.x < 0 || cur.x >= gridW || cur.y < 0 || cur.y >= gridH) {
                return fail("Path cell out of bounds at net " + std::to_string(i));
            }
            const int inDx = cur.x - prev.x;
            const int inDy = cur.y - prev.y;
            const int outDx = next.x - cur.x;
            const int outDy = next.y - cur.y;
            if (std::abs(inDx) + std::abs(inDy) != 1 || std::abs(outDx) + std::abs(outDy) != 1) {
                return fail("Non-orthogonal or non-unit step at net " + std::to_string(i));
            }
            if (inDx + outDx == 0 && inDy + outDy == 0) {
                return fail("180-degree U-turn detected at net " + std::to_string(i));
            }

            const int inAxis = (inDx != 0) ? 0 : 1;
            const int outAxis = (outDx != 0) ? 0 : 1;
            const bool isTurn = (inAxis != outAxis);
            if (isTurn) bends++;

            auto& cell = gridMap[static_cast<size_t>(cur.y) * gridW + cur.x];
            if (cell.hasBuilding(net.transport)) {
                return fail("Path collides with building at net " + std::to_string(i));
            }
            if (cell.hasTurn(net.transport)) {
                return fail("Path collides with existing turn cell at net " + std::to_string(i));
            }
            if (isTurn) {
                if (cell.hasHorz(net.transport) || cell.hasVert(net.transport)) {
                    return fail("Turn placed on occupied belt/pipe cell at net " + std::to_string(i));
                }
                cell.setHorz(net.transport);
                cell.setVert(net.transport);
                cell.setTurn(net.transport);
            } else if (inAxis == 0) {
                if (cell.hasHorz(net.transport)) {
                    return fail("Parallel horizontal collision at net " + std::to_string(i));
                }
                cell.setHorz(net.transport);
            } else {
                if (cell.hasVert(net.transport)) {
                    return fail("Parallel vertical collision at net " + std::to_string(i));
                }
                cell.setVert(net.transport);
            }
        }

        if (bends != r.bends) {
            return fail("Bend count metadata mismatch at net " + std::to_string(i));
        }

        res.verifiedSuccessCount++;
        res.verifiedBends += bends;
        reportedIntersections += r.intersections;
    }

    // Count exact total orthogonal crossings on both layers.
    int actualIntersections = 0;
    for (const auto& cell : gridMap) {
        if (cell.hasHorz(TransportKind::Conveyor) && cell.hasVert(TransportKind::Conveyor) &&
            !cell.hasTurn(TransportKind::Conveyor)) {
            actualIntersections++;
        }
        if (cell.hasHorz(TransportKind::Pipe) && cell.hasVert(TransportKind::Pipe) &&
            !cell.hasTurn(TransportKind::Pipe)) {
            actualIntersections++;
        }
    }
    res.verifiedIntersections = actualIntersections;
    if (reportedIntersections != actualIntersections) {
        return fail("Total intersection count mismatch (reported=" + std::to_string(reportedIntersections) +
                    ", actual=" + std::to_string(actualIntersections) + ")");
    }

    return res;
}

// ============================================================================
// IncrementalRoutingState (3-stage dependency-based incremental SA router)
// ============================================================================

void IncrementalRoutingState::initTopology(const std::vector<FacilityNode>& nodes,
                                           const std::vector<LogicNet>& nets,
                                           int gridW, int gridH,
                                           const RouterOptions& options) {
    gridW_ = gridW;
    gridH_ = gridH;
    nodeCount_ = nodes.size();
    netCount_ = nets.size();
    options_ = options;
    pendingActive_ = false;
    pendingUsedFullFallback_ = false;
    pendingNodeCount_ = 0;

    int maxDenseId = -1;
    hasFallbackIds_ = false;
    for (const auto& n : nodes) {
        if (n.id >= 0 && n.id < kDenseIdLimit) {
            if (n.id > maxDenseId) maxDenseId = n.id;
        } else {
            hasFallbackIds_ = true;
        }
    }
    idToNodeIdx_.assign((maxDenseId >= 0) ? (static_cast<size_t>(maxDenseId) + 1) : 0, -1);
    fallbackIdToIdx_.clear();
    for (size_t idx = 0; idx < nodes.size(); ++idx) {
        if (nodes[idx].id >= 0 && nodes[idx].id < kDenseIdLimit) {
            idToNodeIdx_[nodes[idx].id] = static_cast<int>(idx);
        } else {
            fallbackIdToIdx_[nodes[idx].id] = static_cast<int>(idx);
        }
    }

    auto findNodeIdx = [&](int nodeId) noexcept -> int {
        if (nodeId >= 0 && nodeId < static_cast<int>(idToNodeIdx_.size())) {
            return idToNodeIdx_[nodeId];
        }
        if (hasFallbackIds_) {
            auto it = fallbackIdToIdx_.find(nodeId);
            if (it != fallbackIdToIdx_.end()) return it->second;
        }
        return -1;
    };

    netNodeIndices_.resize(nets.size());
    nodeIdxToNets_.assign(nodes.size(), {});
    srcPortItems_.assign(nodes.size() * 32, {});
    dstPortItems_.assign(nodes.size() * 32, {});

    for (size_t i = 0; i < nets.size(); ++i) {
        const int sIdx = findNodeIdx(nets[i].srcId);
        const int dIdx = findNodeIdx(nets[i].dstId);
        netNodeIndices_[i] = {sIdx, dIdx};
        if (sIdx >= 0) {
            nodeIdxToNets_[sIdx].push_back(static_cast<int>(i));
            if (nets[i].srcPortIdx >= 0 && nets[i].srcPortIdx < 32) {
                srcPortItems_[static_cast<size_t>(sIdx) * 32 + nets[i].srcPortIdx] = nets[i].itemId;
            }
        }
        if (dIdx >= 0) {
            if (dIdx != sIdx) nodeIdxToNets_[dIdx].push_back(static_cast<int>(i));
            if (nets[i].dstPortIdx >= 0 && nets[i].dstPortIdx < 32) {
                dstPortItems_[static_cast<size_t>(dIdx) * 32 + nets[i].dstPortIdx] = nets[i].itemId;
            }
        }
    }

    const size_t cells = (gridW > 0 && gridH > 0)
        ? static_cast<size_t>(gridW) * static_cast<size_t>(gridH)
        : 0;
    buildingBeltCount_.assign(cells, 0);
    buildingPipeCount_.assign(cells, 0);
    gridMap_.assign(cells, CellState{});
    owners_.assign(cells, CellNetOwners{});
    usedOutMask_.assign(nodes.size(), 0u);
    usedInMask_.assign(nodes.size(), 0u);
    netAffectedStamp_.assign(nets.size(), 0);
    affectedGen_ = 0;
    netMeta_.assign(nets.size(), NetMeta{});

    for (const auto& n : nodes) {
        applyBuildingDelta(n, +1, nullptr, nullptr);
    }
}

void IncrementalRoutingState::applyBuildingDelta(const FacilityNode& node, int delta,
                                                 std::vector<int>* outVacatedCells,
                                                 std::vector<int>* outNewlyBlockedCells) {
    if (gridW_ <= 0 || gridH_ <= 0) return;
    const bool blocksBelt = !isBeltBridgeType(node.typeId);
    const bool blocksPipe = !isPipeBridgeType(node.typeId);
    if (!blocksBelt && !blocksPipe) return;

    const int y0 = std::max(0, node.y);
    const int y1 = std::min(gridH_, node.y + node.getH());
    const int x0 = std::max(0, node.x);
    const int x1 = std::min(gridW_, node.x + node.getW());

    for (int y = y0; y < y1; ++y) {
        const int rowBase = y * gridW_;
        for (int x = x0; x < x1; ++x) {
            const int cIdx = rowBase + x;
            bool becameBlocked = false;
            bool becameVacated = false;

            if (blocksBelt) {
                const uint16_t prev = buildingBeltCount_[cIdx];
                const uint16_t next = static_cast<uint16_t>(static_cast<int>(prev) + delta);
                buildingBeltCount_[cIdx] = next;
                if (prev == 0 && next > 0) {
                    gridMap_[cIdx].flags |= CellState::BELT_BUILDING;
                    becameBlocked = true;
                } else if (prev > 0 && next == 0) {
                    gridMap_[cIdx].flags &= ~CellState::BELT_BUILDING;
                    becameVacated = true;
                }
            }
            if (blocksPipe) {
                const uint16_t prev = buildingPipeCount_[cIdx];
                const uint16_t next = static_cast<uint16_t>(static_cast<int>(prev) + delta);
                buildingPipeCount_[cIdx] = next;
                if (prev == 0 && next > 0) {
                    gridMap_[cIdx].flags |= CellState::PIPE_BUILDING;
                    becameBlocked = true;
                } else if (prev > 0 && next == 0) {
                    gridMap_[cIdx].flags &= ~CellState::PIPE_BUILDING;
                    becameVacated = true;
                }
            }

            if (becameBlocked && outNewlyBlockedCells) {
                outNewlyBlockedCells->push_back(cIdx);
            }
            if (becameVacated && outVacatedCells) {
                outVacatedCells->push_back(cIdx);
            }
        }
    }
}

void IncrementalRoutingState::commitRouteToGrid(int netIdx) {
    auto& r = routes_[netIdx];
    auto& meta = netMeta_[netIdx];
    meta = NetMeta{};

    if (!r.success) {
        r.intersections = 0;
        return;
    }

    const auto [srcNodeIdx, dstNodeIdx] = netNodeIndices_[netIdx];
    if (srcNodeIdx >= 0 && r.srcPortIdx >= 0 && r.srcPortIdx < 32) {
        usedOutMask_[srcNodeIdx] |= (1u << r.srcPortIdx);
    }
    if (dstNodeIdx >= 0 && r.dstPortIdx >= 0 && r.dstPortIdx < 32) {
        usedInMask_[dstNodeIdx] |= (1u << r.dstPortIdx);
    }

    r.intersections = 0;
    const TransportKind kind = r.transport;
    const bool isPipe = (kind == TransportKind::Pipe);

    if (!r.path.empty()) {
        if (kind == TransportKind::UndergroundConduit) {
            meta.isDetoured = false;
        } else {
            meta.minX = meta.maxX = r.path.front().x;
            meta.minY = meta.maxY = r.path.front().y;
            for (const auto& pt : r.path) {
                if (pt.x < meta.minX) meta.minX = pt.x;
                if (pt.x > meta.maxX) meta.maxX = pt.x;
                if (pt.y < meta.minY) meta.minY = pt.y;
                if (pt.y > meta.maxY) meta.maxY = pt.y;
            }
            const int manhattan = std::abs(r.path.front().x - r.path.back().x) +
                                  std::abs(r.path.front().y - r.path.back().y);
            meta.isDetoured = (r.bends > 1) || (r.length > manhattan + 3);
        }
    }

    if (r.path.size() > 2) {
        for (size_t i = 1; i + 1 < r.path.size(); ++i) {
            const int curX = r.path[i].x;
            const int curY = r.path[i].y;
            const int pX = r.path[i - 1].x;
            const int nX = r.path[i + 1].x;
            const int inAxis = (curX != pX) ? 0 : 1;
            const int outAxis = (nX != curX) ? 0 : 1;
            const int cIdx = curY * gridW_ + curX;
            auto& cell = gridMap_[cIdx];
            auto& own = owners_[cIdx];

            if (inAxis != outAxis) {
                cell.setHorz(kind);
                cell.setVert(kind);
                cell.setTurn(kind);
                if (isPipe) {
                    own.pipeHorz = netIdx;
                    own.pipeVert = netIdx;
                } else {
                    own.beltHorz = netIdx;
                    own.beltVert = netIdx;
                }
            } else if (inAxis == 0) {
                cell.setHorz(kind);
                if (isPipe) {
                    own.pipeHorz = netIdx;
                    if (own.pipeVert >= 0) {
                        own.pipeCrossOwner = 0;
                        r.intersections++;
                    }
                } else {
                    own.beltHorz = netIdx;
                    if (own.beltVert >= 0) {
                        own.beltCrossOwner = 0;
                        r.intersections++;
                    }
                }
            } else {
                cell.setVert(kind);
                if (isPipe) {
                    own.pipeVert = netIdx;
                    if (own.pipeHorz >= 0) {
                        own.pipeCrossOwner = 1;
                        r.intersections++;
                    }
                } else {
                    own.beltVert = netIdx;
                    if (own.beltHorz >= 0) {
                        own.beltCrossOwner = 1;
                        r.intersections++;
                    }
                }
            }
        }
    }

    unroutedCount_--;
    totalBends_ += r.bends;
}

void IncrementalRoutingState::uncommitRouteFromGrid(int netIdx) {
    auto& r = routes_[netIdx];
    if (!r.success) return;

    const auto [srcNodeIdx, dstNodeIdx] = netNodeIndices_[netIdx];
    if (srcNodeIdx >= 0 && r.srcPortIdx >= 0 && r.srcPortIdx < 32) {
        usedOutMask_[srcNodeIdx] &= ~(1u << r.srcPortIdx);
    }
    if (dstNodeIdx >= 0 && r.dstPortIdx >= 0 && r.dstPortIdx < 32) {
        usedInMask_[dstNodeIdx] &= ~(1u << r.dstPortIdx);
    }

    const TransportKind kind = r.transport;
    const bool isPipe = (kind == TransportKind::Pipe);

    if (r.path.size() > 2) {
        for (size_t i = 1; i + 1 < r.path.size(); ++i) {
            const int curX = r.path[i].x;
            const int curY = r.path[i].y;
            const int pX = r.path[i - 1].x;
            const int nX = r.path[i + 1].x;
            const int inAxis = (curX != pX) ? 0 : 1;
            const int outAxis = (nX != curX) ? 0 : 1;
            const int cIdx = curY * gridW_ + curX;
            auto& cell = gridMap_[cIdx];
            auto& own = owners_[cIdx];

            if (inAxis != outAxis) {
                if (isPipe) {
                    cell.flags &= ~(CellState::HORZ_PIPE | CellState::VERT_PIPE | CellState::TURN_PIPE);
                    own.pipeHorz = -1;
                    own.pipeVert = -1;
                } else {
                    cell.flags &= ~(CellState::HORZ_BELT | CellState::VERT_BELT | CellState::TURN_BELT);
                    own.beltHorz = -1;
                    own.beltVert = -1;
                }
            } else if (inAxis == 0) {
                if (isPipe) {
                    if (own.pipeVert >= 0) {
                        const int creditNet = (own.pipeCrossOwner == 0) ? netIdx : own.pipeVert;
                        if (routes_[creditNet].intersections > 0) routes_[creditNet].intersections--;
                    }
                    own.pipeHorz = -1;
                    cell.flags &= ~CellState::HORZ_PIPE;
                } else {
                    if (own.beltVert >= 0) {
                        const int creditNet = (own.beltCrossOwner == 0) ? netIdx : own.beltVert;
                        if (routes_[creditNet].intersections > 0) routes_[creditNet].intersections--;
                    }
                    own.beltHorz = -1;
                    cell.flags &= ~CellState::HORZ_BELT;
                }
            } else {
                if (isPipe) {
                    if (own.pipeHorz >= 0) {
                        const int creditNet = (own.pipeCrossOwner == 1) ? netIdx : own.pipeHorz;
                        if (routes_[creditNet].intersections > 0) routes_[creditNet].intersections--;
                    }
                    own.pipeVert = -1;
                    cell.flags &= ~CellState::VERT_PIPE;
                } else {
                    if (own.beltHorz >= 0) {
                        const int creditNet = (own.beltCrossOwner == 1) ? netIdx : own.beltHorz;
                        if (routes_[creditNet].intersections > 0) routes_[creditNet].intersections--;
                    }
                    own.beltVert = -1;
                    cell.flags &= ~CellState::VERT_BELT;
                }
            }
        }
    }

    unroutedCount_++;
    totalBends_ -= r.bends;
    r.success = false;
    r.intersections = 0;
    netMeta_[netIdx] = NetMeta{};
}

bool IncrementalRoutingState::routeSingleNet(int netIdx,
                                             const std::vector<FacilityNode>& nodes,
                                             const std::vector<LogicNet>& nets,
                                             RouterWorkspace& workspace,
                                             bool* outBlockedByRouteOnly) {
    if (outBlockedByRouteOnly) *outBlockedByRouteOnly = false;
    const auto& net = nets[netIdx];
    const auto [srcNodeIdx, dstNodeIdx] = netNodeIndices_[netIdx];
    auto& r = routes_[netIdx];
    r.netIdx = netIdx;
    r.transport = net.transport;
    r.success = false;
    r.path.clear();
    r.length = 0;
    r.bends = 0;
    r.intersections = 0;
    r.srcPortIdx = -1;
    r.dstPortIdx = -1;

    if (srcNodeIdx < 0 || dstNodeIdx < 0 || gridW_ <= 0 || gridH_ <= 0) return false;
    const FacilityNode& src = nodes[srcNodeIdx];
    const FacilityNode& dst = nodes[dstNodeIdx];
    const TransportKind netKind = net.transport;
    if (netKind == TransportKind::UndergroundConduit) {
        if (evaluateUndergroundConduitNet(nets, netIdx, src, dst, r)) {
            commitRouteToGrid(netIdx);
            return true;
        }
        return false;
    }
    const auto& srcOuts = src.getWorldOutputs();
    const auto& dstIns = dst.getWorldInputs();

    auto& validSrcs = scratchValidSrcs_;
    auto& validDsts = scratchValidDsts_;
    validSrcs.clear();
    validDsts.clear();

    for (size_t i = 0; i < srcOuts.size(); ++i) {
        const auto& po = srcOuts[i];
        if (po.kind != netKind) continue;
        if (!options_.enableDynamicPorts && net.srcPortIdx != -1 && net.srcPortIdx != (int)i) continue;
        if (i < 32) {
            const auto& item = srcPortItems_[static_cast<size_t>(srcNodeIdx) * 32 + i];
            if (!item.empty() && item != net.itemId) continue;
            if ((usedOutMask_[srcNodeIdx] & (1u << i)) != 0u) continue;
        }
        if (!isSourcePortInBounds(src, po, gridW_, gridH_)) continue;
        validSrcs.push_back({po, (int)i, po.x + po.dx, po.y + po.dy,
                             dirFromDelta(po.dx, po.dy), net.srcPortIdx == (int)i});
    }
    for (size_t j = 0; j < dstIns.size(); ++j) {
        const auto& pi = dstIns[j];
        if (pi.kind != netKind) continue;
        if (!options_.enableDynamicPorts && net.dstPortIdx != -1 && net.dstPortIdx != (int)j) continue;
        if (j < 32) {
            const auto& item = dstPortItems_[static_cast<size_t>(dstNodeIdx) * 32 + j];
            if (!item.empty() && item != net.itemId) continue;
            if ((usedInMask_[dstNodeIdx] & (1u << j)) != 0u) continue;
        }
        if (pi.x < 0 || pi.y < 0 || pi.x >= gridW_ || pi.y >= gridH_) continue;
        validDsts.push_back({pi, (int)j, pi.x + pi.dx, pi.y + pi.dy,
                             dirFromDelta(-pi.dx, -pi.dy), net.dstPortIdx == (int)j});
    }
    if (validSrcs.empty() || validDsts.empty()) return false;

    std::stable_partition(validSrcs.begin(), validSrcs.end(),
                          [](const ScratchActivePort& p) { return p.preferred; });
    std::stable_partition(validDsts.begin(), validDsts.end(),
                          [](const ScratchActivePort& p) { return p.preferred; });
    r.srcPortIdx = validSrcs.front().portIdx;
    r.dstPortIdx = validDsts.front().portIdx;

    int directSrcPos = -1, directDstPos = -1;
    if (tryDirectAttachment(validSrcs, validDsts, src, dst, directSrcPos, directDstPos)) {
        const auto& ds = validSrcs[directSrcPos];
        const auto& dd = validDsts[directDstPos];
        r.success = true;
        r.srcPortIdx = ds.portIdx;
        r.dstPortIdx = dd.portIdx;
        r.path.push_back(ds.port);
        r.path.push_back(dd.port);
        r.length = 2;
        r.bends = 0;
        r.intersections = 0;
        commitRouteToGrid(netIdx);
        return true;
    }

    auto& routableSrcs = scratchRoutableSrcs_;
    auto& routableDsts = scratchRoutableDsts_;
    routableSrcs.clear();
    routableDsts.clear();

    bool srcHasNonBuildingExit = false;
    bool dstHasNonBuildingExit = false;
    for (const auto& s : validSrcs) {
        if (s.exitX < 0 || s.exitY < 0 || s.exitX >= gridW_ || s.exitY >= gridH_) continue;
        const auto& cell = gridMap_[s.exitY * gridW_ + s.exitX];
        if (cell.hasBuilding(netKind)) continue;
        srcHasNonBuildingExit = true;
        if (cell.hasTurn(netKind) || hasSameAxisLine(cell, netKind, s.dir)) continue;
        routableSrcs.push_back(s);
    }
    for (const auto& d : validDsts) {
        if (d.exitX < 0 || d.exitY < 0 || d.exitX >= gridW_ || d.exitY >= gridH_) continue;
        const auto& cell = gridMap_[d.exitY * gridW_ + d.exitX];
        if (cell.hasBuilding(netKind)) continue;
        dstHasNonBuildingExit = true;
        if (cell.hasTurn(netKind) || hasSameAxisLine(cell, netKind, d.dir)) continue;
        routableDsts.push_back(d);
    }
    if (routableSrcs.empty() || routableDsts.empty()) {
        // Only plausible for reordering fallback if both sides have building-free exits blocked by routes.
        if (outBlockedByRouteOnly && srcHasNonBuildingExit && dstHasNonBuildingExit) {
            *outBlockedByRouteOnly = true;
        }
        return false;
    }

    workspace.ensureCapacity(gridW_, gridH_);
    if (runMultiSourceTargetAStar(workspace, gridMap_, gridW_, gridH_, netKind,
                                  options_.bendWeight, routableSrcs, routableDsts, r)) {
        commitRouteToGrid(netIdx);
        return true;
    }
    // A* had open exits on both ends but was blocked mid-grid (could be fixed by reordering routes).
    if (outBlockedByRouteOnly) *outBlockedByRouteOnly = true;
    return false;
}

void IncrementalRoutingState::syncFromRoutes(const std::vector<FacilityNode>& nodes,
                                             const std::vector<LogicNet>& nets,
                                             const std::vector<RoutedNet>& existingRoutes,
                                             int gridW, int gridH,
                                             const RouterOptions& options) {
    initTopology(nodes, nets, gridW, gridH, options);
    routes_.resize(nets.size());
    unroutedCount_ = static_cast<int>(nets.size());
    totalBends_ = 0;

    for (size_t i = 0; i < nets.size(); ++i) {
        if (i < existingRoutes.size()) {
            routes_[i] = existingRoutes[i];
            routes_[i].netIdx = static_cast<int>(i);
            routes_[i].transport = nets[i].transport;
            if (routes_[i].success) {
                commitRouteToGrid(static_cast<int>(i));
            }
        } else {
            routes_[i] = RoutedNet{};
            routes_[i].netIdx = static_cast<int>(i);
            routes_[i].transport = nets[i].transport;
        }
    }
    initialized_ = true;
}

void IncrementalRoutingState::rebuildFull(const std::vector<FacilityNode>& nodes,
                                          const std::vector<LogicNet>& nets,
                                          int gridW, int gridH,
                                          const RouterOptions& options,
                                          RouterWorkspace& workspace) {
    auto fresh = Router::routeAll(nodes, nets, gridW, gridH, options, nullptr, &workspace);
    syncFromRoutes(nodes, nets, fresh, gridW, gridH, options);
}

IncrementalMoveResult IncrementalRoutingState::evaluateMove(const std::vector<FacilityNode>& nodes,
                                                            const std::vector<LogicNet>& nets,
                                                            const int* changedNodeIndices,
                                                            const FacilityNode* oldNodes,
                                                            int changedCount,
                                                            bool allowFullFallbackIfBlocked,
                                                            RouterWorkspace& workspace) {
    IncrementalMoveResult res;
    if (!initialized_ || changedCount <= 0) {
        res.unrouted = unroutedCount_;
        res.bends = totalBends_;
        return res;
    }

    pendingActive_ = true;
    pendingUsedFullFallback_ = false;
    pendingNodeCount_ = std::min(changedCount, 2);
    vacatedCells_.clear();
    newlyBlockedCells_.clear();
    affectedNets_.clear();
    undoSavedNets_.clear();

    // Update building occupancy refcounts for moved/rotated/swapped nodes.
    for (int k = 0; k < pendingNodeCount_; ++k) {
        const int idx = changedNodeIndices[k];
        pendingNodes_[k] = {idx, oldNodes[k], nodes[idx]};
        applyBuildingDelta(oldNodes[k], -1, &vacatedCells_, nullptr);
    }
    for (int k = 0; k < pendingNodeCount_; ++k) {
        applyBuildingDelta(pendingNodes_[k].newNode, +1, nullptr, &newlyBlockedCells_);
    }

    if (++affectedGen_ == 0) {
        std::fill(netAffectedStamp_.begin(), netAffectedStamp_.end(), 0);
        affectedGen_ = 1;
    }
    const uint32_t gen = affectedGen_;
    auto markAffected = [&](int netIdx) {
        if (netIdx >= 0 && netIdx < static_cast<int>(netCount_) && netAffectedStamp_[netIdx] != gen) {
            netAffectedStamp_[netIdx] = gen;
            affectedNets_.push_back(netIdx);
        }
    };

    // Stage 1a: Directly connected endpoint nets.
    for (int k = 0; k < pendingNodeCount_; ++k) {
        const int idx = pendingNodes_[k].nodeIdx;
        if (idx >= 0 && idx < static_cast<int>(nodeIdxToNets_.size())) {
            for (int netIdx : nodeIdxToNets_[idx]) {
                markAffected(netIdx);
            }
        }
    }

    // Stage 1b: Existing routes intersecting newly blocked building cells.
    for (int cIdx : newlyBlockedCells_) {
        const auto& cell = gridMap_[cIdx];
        const auto& own = owners_[cIdx];
        if (cell.hasBuilding(TransportKind::Conveyor)) {
            if (own.beltHorz >= 0) markAffected(own.beltHorz);
            if (own.beltVert >= 0) markAffected(own.beltVert);
        }
        if (cell.hasBuilding(TransportKind::Pipe)) {
            if (own.pipeHorz >= 0) markAffected(own.pipeHorz);
            if (own.pipeVert >= 0) markAffected(own.pipeVert);
        }
    }

    // Stage 1c: Previously failed nets (freed space/ports may allow routing now).
    if (unroutedCount_ > 0) {
        for (size_t i = 0; i < netCount_; ++i) {
            if (!routes_[i].success) markAffected(static_cast<int>(i));
        }
    }

    // Stage 2: Dependency-aware vacated-cell refinement for detoured nets (bounded budget).
    if (!vacatedCells_.empty()) {
        constexpr int kMaxVacatedRefinements = 8;
        int refined = 0;
        for (size_t i = 0; i < netCount_ && refined < kMaxVacatedRefinements; ++i) {
            if (netAffectedStamp_[i] == gen || !routes_[i].success || !netMeta_[i].isDetoured) continue;
            const auto& meta = netMeta_[i];
            for (int cIdx : vacatedCells_) {
                if (buildingBeltCount_[cIdx] > 0 && buildingPipeCount_[cIdx] > 0) continue;
                const int cx = cIdx % gridW_;
                const int cy = cIdx / gridW_;
                if (cx >= meta.minX && cx <= meta.maxX && cy >= meta.minY && cy <= meta.maxY) {
                    markAffected(static_cast<int>(i));
                    ++refined;
                    break;
                }
            }
        }
    }

    // Order affected nets shortest-first with deterministic netIdx tie-break.
    std::sort(affectedNets_.begin(), affectedNets_.end(), [&](int a, int b) {
        const auto [aS, aD] = netNodeIndices_[a];
        const auto [bS, bD] = netNodeIndices_[b];
        const float distA = (aS >= 0 && aD >= 0)
            ? std::abs(nodes[aS].centerX() - nodes[aD].centerX()) + std::abs(nodes[aS].centerY() - nodes[aD].centerY())
            : 0.0f;
        const float distB = (bS >= 0 && bD >= 0)
            ? std::abs(nodes[bS].centerX() - nodes[bD].centerX()) + std::abs(nodes[bS].centerY() - nodes[bD].centerY())
            : 0.0f;
        if (distA == distB) return a < b;
        return distA < distB;
    });

    // Save (via move, zero path copies) & uncommit only the affected subset.
    const int preMoveUnrouted = unroutedCount_;
    undoSavedNets_.reserve(affectedNets_.size());
    for (int netIdx : affectedNets_) {
        const bool wasSuccess = routes_[netIdx].success;
        const NetMeta savedMeta = netMeta_[netIdx];
        uncommitRouteFromGrid(netIdx);
        routes_[netIdx].success = wasSuccess;
        undoSavedNets_.push_back({netIdx, std::move(routes_[netIdx]), savedMeta});
        routes_[netIdx].success = false;
    }

    // Re-route only the affected subset.
    bool anyBlockedByRoute = false;
    for (int netIdx : affectedNets_) {
        bool blockedByRoute = false;
        if (!routeSingleNet(netIdx, nodes, nets, workspace, &blockedByRoute) && blockedByRoute) {
            anyBlockedByRoute = true;
        }
    }

    totalIncrementalSteps_++;
    totalAffectedNetsRerouted_ += affectedNets_.size();

    // Stage 3: Hybrid full fallback ONLY when a non-overlapping, in-bounds candidate failed
    // due to another route (not building/OOB wall) and fixed unaffected nets exist to reorder.
    const bool hasUnaffectedRouted = (affectedNets_.size() < netCount_) &&
                                     ((static_cast<int>(netCount_) - unroutedCount_) > 0);
    if (allowFullFallbackIfBlocked && unroutedCount_ > 0 && anyBlockedByRoute &&
        hasUnaffectedRouted && (unroutedCount_ >= preMoveUnrouted)) {
        fallbackBackupRoutes_ = routes_;
        for (const auto& saved : undoSavedNets_) {
            fallbackBackupRoutes_[saved.netIdx] = saved.route;
        }
        RouterOptions fallbackOpts = options_;
        fallbackOpts.netOrderingMode = NetOrderingMode::ShortestFirst;
        auto fullRoutes = Router::routeAll(nodes, nets, gridW_, gridH_, fallbackOpts, nullptr, &workspace);
        int fullUnrouted = 0;
        int fullBends = 0;
        for (const auto& r : fullRoutes) {
            if (r.success) fullBends += r.bends;
            else fullUnrouted++;
        }
        if (fullUnrouted < unroutedCount_ || (fullUnrouted == unroutedCount_ && fullBends < totalBends_)) {
            const PendingNodeChange savedChanges[2] = {pendingNodes_[0], pendingNodes_[1]};
            const int savedCount = pendingNodeCount_;
            syncFromRoutes(nodes, nets, fullRoutes, gridW_, gridH_, options_);
            pendingNodes_[0] = savedChanges[0];
            pendingNodes_[1] = savedChanges[1];
            pendingNodeCount_ = savedCount;
            pendingActive_ = true;
            pendingUsedFullFallback_ = true;
            totalFullFallbacks_++;
            res.usedFullFallback = true;
        } else {
            fallbackBackupRoutes_.clear();
        }
    }

    res.unrouted = unroutedCount_;
    res.bends = totalBends_;
    res.affectedNetCount = static_cast<int>(affectedNets_.size());
    return res;
}

void IncrementalRoutingState::commitPendingMove() {
    if (!pendingActive_) return;
    undoSavedNets_.clear();
    fallbackBackupRoutes_.clear();
    pendingActive_ = false;
    pendingUsedFullFallback_ = false;
    pendingNodeCount_ = 0;
}

void IncrementalRoutingState::rollbackPendingMove(const std::vector<FacilityNode>& restoredNodes,
                                                  const std::vector<LogicNet>& nets) {
    if (!pendingActive_) return;

    if (pendingUsedFullFallback_) {
        syncFromRoutes(restoredNodes, nets, fallbackBackupRoutes_, gridW_, gridH_, options_);
        fallbackBackupRoutes_.clear();
        pendingActive_ = false;
        pendingUsedFullFallback_ = false;
        pendingNodeCount_ = 0;
        return;
    }

    // 1. Uncommit newly routed affected nets.
    for (int netIdx : affectedNets_) {
        uncommitRouteFromGrid(netIdx);
    }

    // 2. Reverse building occupancy changes.
    for (int k = 0; k < pendingNodeCount_; ++k) {
        applyBuildingDelta(pendingNodes_[k].newNode, -1, nullptr, nullptr);
    }
    for (int k = 0; k < pendingNodeCount_; ++k) {
        applyBuildingDelta(pendingNodes_[k].oldNode, +1, nullptr, nullptr);
    }

    // 3. Re-commit exact original routes for the affected subset via move (0 copies, 0 A* calls!).
    for (auto& saved : undoSavedNets_) {
        routes_[saved.netIdx] = std::move(saved.route);
        if (routes_[saved.netIdx].success) {
            commitRouteToGrid(saved.netIdx);
        } else {
            netMeta_[saved.netIdx] = NetMeta{};
        }
    }

    undoSavedNets_.clear();
    pendingActive_ = false;
    pendingNodeCount_ = 0;
}
