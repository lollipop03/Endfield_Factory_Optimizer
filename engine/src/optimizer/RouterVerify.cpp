/** @file RouterVerify.cpp - Physical-validity verification for routed belt, pipe, and conduit layouts. */
#include "optimizer/Router.h"
#include "optimizer/RouterInternal.h"
#include <cstdlib>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>

using namespace RouterDetail;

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
        const bool ignoreSrcItemLock = enableDynamicPorts && isDepotOutputProviderType(src->typeId);
        const bool ignoreDstItemLock = enableDynamicPorts && isDepotInputSinkType(dst->typeId);
        if (!ignoreSrcItemLock) {
            auto itSrcItem = srcPortItem.find({net.srcId, r.srcPortIdx});
            if (itSrcItem != srcPortItem.end() && itSrcItem->second != net.itemId) {
                return fail("Source port item mismatch at net " + std::to_string(i));
            }
        }
        if (!ignoreDstItemLock) {
            auto itDstItem = dstPortItem.find({net.dstId, r.dstPortIdx});
            if (itDstItem != dstPortItem.end() && itDstItem->second != net.itemId) {
                return fail("Destination port item mismatch at net " + std::to_string(i));
            }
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
            if (!portsDirectlyAttached(*src, po, *dst, pi)) {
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
