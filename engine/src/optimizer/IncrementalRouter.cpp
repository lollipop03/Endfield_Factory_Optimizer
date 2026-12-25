/** @file IncrementalRouter.cpp - 3-stage dependency-based incremental A* routing state for SA workers. */
#include "optimizer/Router.h"
#include "optimizer/RouterInternal.h"
#include "core/Debug.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <unordered_map>
#include <unordered_set>

using namespace RouterDetail;

// ============================================================================
// IncrementalRoutingState (3-stage dependency-based incremental SA router)
// ============================================================================

int IncrementalRoutingState::findNodeIdx(int nodeId) const noexcept {
    if (nodeId >= 0 && nodeId < static_cast<int>(idToNodeIdx_.size())) {
        return idToNodeIdx_[nodeId];
    }
    if (hasFallbackIds_) {
        auto it = fallbackIdToIdx_.find(nodeId);
        if (it != fallbackIdToIdx_.end()) return it->second;
    }
    return -1;
}

void IncrementalRoutingState::refreshNodePortItems(int nodeIdx, const std::vector<LogicNet>& nets) {
    if (nodeIdx < 0 || nodeIdx >= static_cast<int>(nodeIdxToNets_.size())) return;
    const size_t base = static_cast<size_t>(nodeIdx) * RouterWorkspace::kMaxPortMaskBits;
    for (size_t p = 0; p < RouterWorkspace::kMaxPortMaskBits; ++p) {
        srcPortItems_[base + p].clear();
        dstPortItems_[base + p].clear();
    }
    for (int nIdx : nodeIdxToNets_[nodeIdx]) {
        if (nIdx < 0 || nIdx >= static_cast<int>(nets.size())) continue;
        const auto& n = nets[nIdx];
        const auto [sIdx, dIdx] = netNodeIndices_[nIdx];
        if (sIdx == nodeIdx && n.srcPortIdx >= 0 &&
            n.srcPortIdx < static_cast<int>(RouterWorkspace::kMaxPortMaskBits)) {
            srcPortItems_[base + n.srcPortIdx] = n.itemId;
        }
        if (dIdx == nodeIdx && n.dstPortIdx >= 0 &&
            n.dstPortIdx < static_cast<int>(RouterWorkspace::kMaxPortMaskBits)) {
            dstPortItems_[base + n.dstPortIdx] = n.itemId;
        }
    }
}

void IncrementalRoutingState::removeNetFromNodeList(int nodeIdx, int netIdx) {
    if (nodeIdx < 0 || nodeIdx >= static_cast<int>(nodeIdxToNets_.size())) return;
    auto& list = nodeIdxToNets_[nodeIdx];
    auto it = std::find(list.begin(), list.end(), netIdx);
    if (it != list.end()) {
        *it = list.back();
        list.pop_back();
    }
}

void IncrementalRoutingState::addNetToNodeList(int nodeIdx, int netIdx) {
    if (nodeIdx < 0 || nodeIdx >= static_cast<int>(nodeIdxToNets_.size())) return;
    auto& list = nodeIdxToNets_[nodeIdx];
    if (std::find(list.begin(), list.end(), netIdx) == list.end()) {
        list.push_back(netIdx);
    }
}

void IncrementalRoutingState::sortAffectedNetsForRouting(const std::vector<FacilityNode>& nodes,
                                                         const std::vector<LogicNet>& nets) {
    if (affectedNets_.size() < 2) return;
    auto netDistance = [&](int netIdx) -> float {
        const auto [sIdx, dIdx] = netNodeIndices_[netIdx];
        if (sIdx < 0 || dIdx < 0) return 0.0f;
        return std::abs(nodes[sIdx].centerX() - nodes[dIdx].centerX()) +
               std::abs(nodes[sIdx].centerY() - nodes[dIdx].centerY());
    };
    if (!options_.incrementalPortScarcity) {
        std::sort(affectedNets_.begin(), affectedNets_.end(), [&](int a, int b) {
            const float distA = netDistance(a);
            const float distB = netDistance(b);
            if (distA == distB) return a < b;
            return distA < distB;
        });
        return;
    }

    std::vector<int> minOpen(netCount_, 0);
    std::vector<int> totalOpen(netCount_, 0);
    for (int netIdx : affectedNets_) {
        const auto& net = nets[netIdx];
        if (net.transport == TransportKind::UndergroundConduit) {
            minOpen[netIdx] = 1;
            totalOpen[netIdx] = 2;
            continue;
        }
        const auto [sIdx, dIdx] = netNodeIndices_[netIdx];
        if (sIdx < 0 || dIdx < 0) continue;
        const FacilityNode& src = nodes[sIdx];
        const FacilityNode& dst = nodes[dIdx];
        const TransportKind kind = net.transport;
        const bool ignoreSrcLock = options_.enableDynamicPorts && isDepotOutputProviderType(src.typeId);
        const bool ignoreDstLock = options_.enableDynamicPorts && isDepotInputSinkType(dst.typeId);
        int srcFree = 0;
        const auto& srcOuts = src.getWorldOutputs();
        for (size_t i = 0; i < srcOuts.size(); ++i) {
            const auto& po = srcOuts[i];
            if (po.kind != kind) continue;
            if (!options_.enableDynamicPorts && net.srcPortIdx != -1 && net.srcPortIdx != static_cast<int>(i)) continue;
            if (i >= RouterWorkspace::kMaxPortMaskBits) continue;
            if (!ignoreSrcLock) {
                const auto& item = srcPortItems_[static_cast<size_t>(sIdx) * RouterWorkspace::kMaxPortMaskBits + i];
                if (!item.empty() && item != net.itemId) continue;
            }
            if ((usedOutMask_[sIdx] & (1u << i)) != 0u) continue;
            if (!isSourcePortInBounds(src, po, gridW_, gridH_)) continue;
            const int ex = po.x + po.dx;
            const int ey = po.y + po.dy;
            if (ex < 0 || ey < 0 || ex >= gridW_ || ey >= gridH_) continue;
            const auto& cell = gridMap_[ey * gridW_ + ex];
            const int dir = dirFromDelta(po.dx, po.dy);
            if (cell.hasBuilding(kind) || cell.hasTurn(kind) || hasSameAxisLine(cell, kind, dir)) continue;
            ++srcFree;
        }
        int dstFree = 0;
        const auto& dstIns = dst.getWorldInputs();
        for (size_t j = 0; j < dstIns.size(); ++j) {
            const auto& pi = dstIns[j];
            if (pi.kind != kind) continue;
            if (!options_.enableDynamicPorts && net.dstPortIdx != -1 && net.dstPortIdx != static_cast<int>(j)) continue;
            if (j >= RouterWorkspace::kMaxPortMaskBits) continue;
            if (!ignoreDstLock) {
                const auto& item = dstPortItems_[static_cast<size_t>(dIdx) * RouterWorkspace::kMaxPortMaskBits + j];
                if (!item.empty() && item != net.itemId) continue;
            }
            if ((usedInMask_[dIdx] & (1u << j)) != 0u) continue;
            if (pi.x < 0 || pi.y < 0 || pi.x >= gridW_ || pi.y >= gridH_) continue;
            const int ex = pi.x + pi.dx;
            const int ey = pi.y + pi.dy;
            if (ex < 0 || ey < 0 || ex >= gridW_ || ey >= gridH_) continue;
            const auto& cell = gridMap_[ey * gridW_ + ex];
            const int dir = dirFromDelta(-pi.dx, -pi.dy);
            if (cell.hasBuilding(kind) || cell.hasTurn(kind) || hasSameAxisLine(cell, kind, dir)) continue;
            ++dstFree;
        }
        minOpen[netIdx] = std::min(srcFree, dstFree);
        totalOpen[netIdx] = srcFree + dstFree;
    }
    std::sort(affectedNets_.begin(), affectedNets_.end(), [&](int a, int b) {
        if (minOpen[a] != minOpen[b]) return minOpen[a] < minOpen[b];
        if (totalOpen[a] != totalOpen[b]) return totalOpen[a] < totalOpen[b];
        const float distA = netDistance(a);
        const float distB = netDistance(b);
        if (distA != distB) return distA < distB;
        return a < b;
    });
}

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
    pendingNodes_.clear();
    pendingNetChanges_.clear();
    touchedPortItemNodes_.clear();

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

    netNodeIndices_.resize(nets.size());
    nodeIdxToNets_.assign(nodes.size(), {});
    srcPortItems_.assign(nodes.size() * RouterWorkspace::kMaxPortMaskBits, {});
    dstPortItems_.assign(nodes.size() * RouterWorkspace::kMaxPortMaskBits, {});

    for (size_t i = 0; i < nets.size(); ++i) {
        const int sIdx = findNodeIdx(nets[i].srcId);
        const int dIdx = findNodeIdx(nets[i].dstId);
        netNodeIndices_[i] = {sIdx, dIdx};
        if (sIdx >= 0) {
            nodeIdxToNets_[sIdx].push_back(static_cast<int>(i));
            if (nets[i].srcPortIdx >= 0 &&
                nets[i].srcPortIdx < static_cast<int>(RouterWorkspace::kMaxPortMaskBits)) {
                srcPortItems_[static_cast<size_t>(sIdx) * RouterWorkspace::kMaxPortMaskBits + nets[i].srcPortIdx] =
                    nets[i].itemId;
            }
        }
        if (dIdx >= 0) {
            if (dIdx != sIdx) nodeIdxToNets_[dIdx].push_back(static_cast<int>(i));
            if (nets[i].dstPortIdx >= 0 &&
                nets[i].dstPortIdx < static_cast<int>(RouterWorkspace::kMaxPortMaskBits)) {
                dstPortItems_[static_cast<size_t>(dIdx) * RouterWorkspace::kMaxPortMaskBits + nets[i].dstPortIdx] =
                    nets[i].itemId;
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
    nodeTouchedStamp_.assign(nodes.size(), 0);
    affectedGen_ = 0;
    netMeta_.assign(nets.size(), NetMeta{});
    onlineSuccessExpEwma_ = 96.0;
    onlineSuccessRatioEwma_ = 4.0;

    for (const auto& n : nodes) {
        applyBuildingDelta(n, +1, nullptr, nullptr);
    }
    failedNets_.clear();
    failedNetPos_.assign(nets.size(), -1);
}

void IncrementalRoutingState::markFailedNet(int netIdx) noexcept {
    if (netIdx < 0 || netIdx >= static_cast<int>(failedNetPos_.size())) return;
    if (failedNetPos_[netIdx] != -1) return;
    failedNetPos_[netIdx] = static_cast<int>(failedNets_.size());
    failedNets_.push_back(netIdx);
}

void IncrementalRoutingState::unmarkFailedNet(int netIdx) noexcept {
    if (netIdx < 0 || netIdx >= static_cast<int>(failedNetPos_.size())) return;
    const int pos = failedNetPos_[netIdx];
    if (pos == -1) return;
    const int last = failedNets_.back();
    failedNets_[pos] = last;
    failedNetPos_[last] = pos;
    failedNets_.pop_back();
    failedNetPos_[netIdx] = -1;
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
        markFailedNet(netIdx);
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

    unmarkFailedNet(netIdx);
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
    markFailedNet(netIdx);
}

bool IncrementalRoutingState::routeSingleNet(int netIdx,
                                             const std::vector<FacilityNode>& nodes,
                                             const std::vector<LogicNet>& nets,
                                             RouterWorkspace& workspace,
                                             bool* outBlockedByRouteOnly,
                                             bool allowOnlineCap) {
    if (outBlockedByRouteOnly) *outBlockedByRouteOnly = false;
    const auto& net = nets[netIdx];
    const auto [srcNodeIdx, dstNodeIdx] = netNodeIndices_[netIdx];
    auto& r = routes_[netIdx];
    auto& meta = netMeta_[netIdx];
    meta = NetMeta{};
    r.netIdx = netIdx;
    r.transport = net.transport;
    r.success = false;
    r.path.clear();
    r.length = 0;
    r.bends = 0;
    r.intersections = 0;
    r.srcPortIdx = -1;
    r.dstPortIdx = -1;
    r.failReason = RouteFailReason::None;
    auto fail = [&](RouteFailReason reason) {
        meta.failKind = reason;
        r.failReason = reason;
        return false;
    };

    if (srcNodeIdx < 0 || dstNodeIdx < 0 || gridW_ <= 0 || gridH_ <= 0) {
        return fail(RouteFailReason::PortsInvalid);
    }
    const FacilityNode& src = nodes[srcNodeIdx];
    const FacilityNode& dst = nodes[dstNodeIdx];
    const TransportKind netKind = net.transport;
    if (netKind == TransportKind::UndergroundConduit) {
        if (evaluateUndergroundConduitNet(nets, netIdx, src, dst, r)) {
            commitRouteToGrid(netIdx);
            return true;
        }
        return fail(RouteFailReason::PortsInvalid);
    }
    const auto& srcOuts = src.getWorldOutputs();
    const auto& dstIns = dst.getWorldInputs();

    auto& validSrcs = scratchValidSrcs_;
    auto& validDsts = scratchValidDsts_;
    validSrcs.clear();
    validDsts.clear();

    const bool ignoreSrcItemLock = options_.enableDynamicPorts && isDepotOutputProviderType(src.typeId);
    const bool ignoreDstItemLock = options_.enableDynamicPorts && isDepotInputSinkType(dst.typeId);

    for (size_t i = 0; i < srcOuts.size(); ++i) {
        const auto& po = srcOuts[i];
        if (po.kind != netKind) continue;
        if (!options_.enableDynamicPorts && net.srcPortIdx != -1 && net.srcPortIdx != (int)i) continue;
        // Beyond the mask width the port cannot be item-bound or reserved one-to-one, so it is
        // unusable for this net. Refusing keeps routing honest instead of silently skipping the
        // consistency checks (which could commit two nets to the same port).
        if (i >= RouterWorkspace::kMaxPortMaskBits) {
            DEBUG_LOG("ROUTER", "src port " << i << " of node " << src.typeId
                      << " exceeds kMaxPortMaskBits; refusing");
            continue;
        }
        if (!ignoreSrcItemLock) {
            const auto& item = srcPortItems_[static_cast<size_t>(srcNodeIdx) * RouterWorkspace::kMaxPortMaskBits + i];
            if (!item.empty() && item != net.itemId) continue;
        }
        if ((usedOutMask_[srcNodeIdx] & (1u << i)) != 0u) continue;
        if (!isSourcePortInBounds(src, po, gridW_, gridH_)) continue;
        validSrcs.push_back({po, (int)i, po.x + po.dx, po.y + po.dy,
                             dirFromDelta(po.dx, po.dy), net.srcPortIdx == (int)i});
    }
    for (size_t j = 0; j < dstIns.size(); ++j) {
        const auto& pi = dstIns[j];
        if (pi.kind != netKind) continue;
        if (!options_.enableDynamicPorts && net.dstPortIdx != -1 && net.dstPortIdx != (int)j) continue;
        if (j >= RouterWorkspace::kMaxPortMaskBits) {
            DEBUG_LOG("ROUTER", "dst port " << j << " of node " << dst.typeId
                      << " exceeds kMaxPortMaskBits; refusing");
            continue;
        }
        if (!ignoreDstItemLock) {
            const auto& item = dstPortItems_[static_cast<size_t>(dstNodeIdx) * RouterWorkspace::kMaxPortMaskBits + j];
            if (!item.empty() && item != net.itemId) continue;
        }
        if ((usedInMask_[dstNodeIdx] & (1u << j)) != 0u) continue;
        if (pi.x < 0 || pi.y < 0 || pi.x >= gridW_ || pi.y >= gridH_) continue;
        validDsts.push_back({pi, (int)j, pi.x + pi.dx, pi.y + pi.dy,
                             dirFromDelta(-pi.dx, -pi.dy), net.dstPortIdx == (int)j});
    }
    if (validSrcs.empty() || validDsts.empty()) {
        return fail(RouteFailReason::PortsInvalid);
    }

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

    auto recordExitBBox = [&](ExploredBBox& box) {
        for (const auto& s : validSrcs) {
            if (s.exitX >= 0 && s.exitY >= 0 && s.exitX < gridW_ && s.exitY < gridH_) {
                box.expand(s.exitX, s.exitY);
            }
        }
        for (const auto& d : validDsts) {
            if (d.exitX >= 0 && d.exitY >= 0 && d.exitX < gridW_ && d.exitY < gridH_) {
                box.expand(d.exitX, d.exitY);
            }
        }
    };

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
        ExploredBBox exitBox;
        recordExitBBox(exitBox);
        if (exitBox.valid) {
            meta.failMinX = exitBox.minX;
            meta.failMinY = exitBox.minY;
            meta.failMaxX = exitBox.maxX;
            meta.failMaxY = exitBox.maxY;
        }
        return fail((srcHasNonBuildingExit && dstHasNonBuildingExit)
                        ? RouteFailReason::ExitsBlocked
                        : RouteFailReason::ExitsBlockedByPlacement);
    }

    int minManhattan = std::numeric_limits<int>::max();
    for (const auto& s : routableSrcs) {
        for (const auto& d : routableDsts) {
            const int m = std::abs(s.exitX - d.exitX) + std::abs(s.exitY - d.exitY);
            if (m < minManhattan) minManhattan = m;
        }
    }
    minManhattan = std::max(1, minManhattan);

    uint32_t onlineCap = 0;
    if (allowOnlineCap) {
        const double adaptive = std::max(onlineSuccessExpEwma_ * 2.5,
                                         static_cast<double>(minManhattan) * onlineSuccessRatioEwma_ * 3.0);
        onlineCap = static_cast<uint32_t>(std::clamp(adaptive, 64.0, 384.0));
    }

    uint32_t attemptCaps[2] = {onlineCap, 0};
    int attemptCount = 1;
    if (options_.enableAdaptiveExpansion) {
        const uint32_t phase1 = (options_.adaptivePhase1MaxExpansions > 0)
            ? options_.adaptivePhase1MaxExpansions : onlineCap;
        if (phase1 > 0) {
            attemptCaps[0] = phase1;
            attemptCaps[1] = (options_.adaptivePhase2MaxExpansions == 0)
                ? 0
                : std::max(options_.adaptivePhase2MaxExpansions, phase1 * 2);
            attemptCount = 2;
        } else {
            attemptCaps[0] = 0;
        }
    }

    workspace.ensureCapacity(gridW_, gridH_);
    const uint64_t expBefore = workspace.lastExpandedNodes;
    ExploredBBox exploredBox;
    bool hitCap = false;
    bool blockedByRouteOccupancy = false;
    bool routedFound = false;
    for (int attempt = 0; attempt < attemptCount; ++attempt) {
        if (attempt > 0) {
            r.success = false;
            r.path.clear();
            r.length = 0;
            r.bends = 0;
            r.intersections = 0;
            r.srcPortIdx = -1;
            r.dstPortIdx = -1;
            hitCap = false;
            blockedByRouteOccupancy = false;
        }
        ExploredBBox attemptBox;
        const bool ok = runMultiSourceTargetAStar(workspace, gridMap_, gridW_, gridH_, netKind,
                                                  options_.bendWeight, routableSrcs, routableDsts, r,
                                                  attemptCaps[attempt], &attemptBox, &hitCap,
                                                  &blockedByRouteOccupancy);
        if (attemptBox.valid) {
            if (!exploredBox.valid) {
                exploredBox = attemptBox;
            } else {
                exploredBox.expand(attemptBox.minX, attemptBox.minY);
                exploredBox.expand(attemptBox.maxX, attemptBox.maxY);
            }
        }
        if (ok) {
            routedFound = true;
            break;
        }
        if (!hitCap) break;
    }
    if (routedFound) {
        const uint64_t expDelta = workspace.lastExpandedNodes - expBefore;
        if (expDelta > 0) {
            constexpr double kAlpha = 0.05;
            const double dExp = static_cast<double>(expDelta);
            const double dRatio = dExp / static_cast<double>(minManhattan);
            onlineSuccessExpEwma_ = (1.0 - kAlpha) * onlineSuccessExpEwma_ + kAlpha * dExp;
            onlineSuccessRatioEwma_ = (1.0 - kAlpha) * onlineSuccessRatioEwma_ + kAlpha * dRatio;
        }
        commitRouteToGrid(netIdx);
        return true;
    }

    meta.failKind = hitCap ? RouteFailReason::CappedByBudget : RouteFailReason::MidGridBlocked;
    r.failReason = meta.failKind;
    if (exploredBox.valid) {
        exploredBox.minX = std::max(0, exploredBox.minX - 1);
        exploredBox.minY = std::max(0, exploredBox.minY - 1);
        exploredBox.maxX = std::min(gridW_ - 1, exploredBox.maxX + 1);
        exploredBox.maxY = std::min(gridH_ - 1, exploredBox.maxY + 1);
    }
    recordExitBBox(exploredBox);
    if (exploredBox.valid) {
        meta.failMinX = exploredBox.minX;
        meta.failMinY = exploredBox.minY;
        meta.failMaxX = exploredBox.maxX;
        meta.failMaxY = exploredBox.maxY;
    }

    // A* had open exits on both ends; only flag route-block if another route actually blocked search.
    if (!hitCap && blockedByRouteOccupancy && outBlockedByRouteOnly) *outBlockedByRouteOnly = true;
    return false;
}

void IncrementalRoutingState::finalizeSyncedRoutes(const std::vector<LogicNet>& nets) {
    unroutedCount_ = static_cast<int>(nets.size());
    totalBends_ = 0;
    for (size_t i = 0; i < nets.size(); ++i) {
        routes_[i].netIdx = static_cast<int>(i);
        routes_[i].transport = nets[i].transport;
        if (routes_[i].success) {
            commitRouteToGrid(static_cast<int>(i));
        } else {
            markFailedNet(static_cast<int>(i));
            netMeta_[i].failKind = RouteFailReason::Unknown;
            if (routes_[i].failReason == RouteFailReason::None) {
                routes_[i].failReason = RouteFailReason::Unknown;
            }
        }
    }
    initialized_ = true;
}

void IncrementalRoutingState::syncFromRoutes(const std::vector<FacilityNode>& nodes,
                                             const std::vector<LogicNet>& nets,
                                             const std::vector<RoutedNet>& existingRoutes,
                                             int gridW, int gridH,
                                             const RouterOptions& options) {
    initTopology(nodes, nets, gridW, gridH, options);
    routes_.resize(nets.size());
    for (size_t i = 0; i < nets.size(); ++i) {
        routes_[i] = (i < existingRoutes.size()) ? existingRoutes[i] : RoutedNet{};
    }
    finalizeSyncedRoutes(nets);
}

void IncrementalRoutingState::syncFromRoutesMove(const std::vector<FacilityNode>& nodes,
                                                 const std::vector<LogicNet>& nets,
                                                 std::vector<RoutedNet>&& existingRoutes,
                                                 int gridW, int gridH,
                                                 const RouterOptions& options) {
    initTopology(nodes, nets, gridW, gridH, options);
    routes_.resize(nets.size());
    for (size_t i = 0; i < nets.size(); ++i) {
        routes_[i] = (i < existingRoutes.size()) ? std::move(existingRoutes[i]) : RoutedNet{};
    }
    finalizeSyncedRoutes(nets);
}

void IncrementalRoutingState::rebuildFull(const std::vector<FacilityNode>& nodes,
                                          const std::vector<LogicNet>& nets,
                                          int gridW, int gridH,
                                          const RouterOptions& options,
                                          RouterWorkspace& workspace) {
    auto fresh = Router::routeAll(nodes, nets, gridW, gridH, options, nullptr, &workspace);
    syncFromRoutesMove(nodes, nets, std::move(fresh), gridW, gridH, options);
}

IncrementalMoveResult IncrementalRoutingState::evaluateMove(const std::vector<FacilityNode>& nodes,
                                                            const std::vector<LogicNet>& nets,
                                                            const int* changedNodeIndices,
                                                            const FacilityNode* oldNodes,
                                                            int changedCount,
                                                            bool allowFullFallbackIfBlocked,
                                                            RouterWorkspace& workspace,
                                                            int64_t maxAcceptableRoutingEnergy,
                                                            int unroutedPenaltyWeight,
                                                            int bendPenaltyWeight,
                                                            bool allowOnlineAStarCap) {
    IncrementalMoveResult res;
    if (!initialized_ || changedCount <= 0) {
        res.unrouted = unroutedCount_;
        res.bends = totalBends_;
        return res;
    }

    pendingActive_ = true;
    pendingUsedFullFallback_ = false;
    pendingNodes_.clear();
    pendingNetChanges_.clear();
    touchedPortItemNodes_.clear();
    pendingNodes_.reserve(static_cast<size_t>(changedCount));
    vacatedCells_.clear();
    newlyBlockedCells_.clear();
    affectedNets_.clear();
    undoSavedNets_.clear();

    // Update building occupancy refcounts for moved/rotated/swapped nodes.
    for (int k = 0; k < changedCount; ++k) {
        const int idx = changedNodeIndices[k];
        pendingNodes_.push_back({idx, oldNodes[k], nodes[idx]});
        applyBuildingDelta(oldNodes[k], -1, &vacatedCells_, nullptr);
    }
    for (const auto& change : pendingNodes_) {
        applyBuildingDelta(change.newNode, +1, nullptr, &newlyBlockedCells_);
    }

    if (++affectedGen_ == 0) {
        std::fill(netAffectedStamp_.begin(), netAffectedStamp_.end(), 0);
        std::fill(nodeTouchedStamp_.begin(), nodeTouchedStamp_.end(), 0);
        affectedGen_ = 1;
    }
    const uint32_t gen = affectedGen_;
    uncommittedBBoxes_.clear();

    auto markAffected = [&](int netIdx) {
        if (netIdx >= 0 && netIdx < static_cast<int>(netCount_) && netAffectedStamp_[netIdx] != gen) {
            netAffectedStamp_[netIdx] = gen;
            affectedNets_.push_back(netIdx);
            if (routes_[netIdx].success) {
                const auto [sIdx, dIdx] = netNodeIndices_[netIdx];
                if (sIdx >= 0 && sIdx < static_cast<int>(nodeTouchedStamp_.size())) {
                    nodeTouchedStamp_[sIdx] = gen;
                }
                if (dIdx >= 0 && dIdx < static_cast<int>(nodeTouchedStamp_.size())) {
                    nodeTouchedStamp_[dIdx] = gen;
                }
                if (netMeta_[netIdx].maxX >= netMeta_[netIdx].minX) {
                    uncommittedBBoxes_.push_back(netMeta_[netIdx]);
                }
            }
        }
    };

    // Stage 1a: Directly connected endpoint nets.
    for (const auto& change : pendingNodes_) {
        const int idx = change.nodeIdx;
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

    // Stage 2: Dependency-aware vacated-cell refinement for detoured nets on feasible placements.
    if (allowFullFallbackIfBlocked && !vacatedCells_.empty()) {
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

    // Stage 1c: Previously failed nets pruned via exact failure reason + explored cut bounding box.
    if (unroutedCount_ > 0) {
        for (int netIdx : failedNets_) {
            if (netAffectedStamp_[netIdx] == gen) continue;
            const auto& meta = netMeta_[netIdx];
            if (meta.failKind == NetMeta::FailKind::Unknown ||
                meta.failKind == NetMeta::FailKind::None) {
                markAffected(netIdx);
                continue;
            }
            if (meta.failKind == NetMeta::FailKind::CappedByBudget && allowFullFallbackIfBlocked) {
                markAffected(netIdx);
                continue;
            }
            const auto [sIdx, dIdx] = netNodeIndices_[netIdx];
            const bool endpointTouched =
                (sIdx >= 0 && sIdx < static_cast<int>(nodeTouchedStamp_.size()) && nodeTouchedStamp_[sIdx] == gen) ||
                (dIdx >= 0 && dIdx < static_cast<int>(nodeTouchedStamp_.size()) && nodeTouchedStamp_[dIdx] == gen);
            if (endpointTouched) {
                markAffected(netIdx);
                continue;
            }
            if (meta.failKind == NetMeta::FailKind::PortsInvalid) {
                continue;
            }
            if (meta.failMaxX < meta.failMinX) {
                markAffected(netIdx);
                continue;
            }
            bool intersectsCut = false;
            for (int cIdx : vacatedCells_) {
                const int cx = cIdx % gridW_;
                const int cy = cIdx / gridW_;
                if (cx >= meta.failMinX && cx <= meta.failMaxX &&
                    cy >= meta.failMinY && cy <= meta.failMaxY) {
                    intersectsCut = true;
                    break;
                }
            }
            if (!intersectsCut) {
                for (const auto& ub : uncommittedBBoxes_) {
                    if (ub.maxX >= meta.failMinX && ub.minX <= meta.failMaxX &&
                        ub.maxY >= meta.failMinY && ub.minY <= meta.failMaxY) {
                        intersectsCut = true;
                        break;
                    }
                }
            }
            if (intersectsCut) {
                markAffected(netIdx);
            }
        }
    }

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
        routes_[netIdx].failReason = RouteFailReason::Unknown;
        netMeta_[netIdx] = NetMeta{};
        netMeta_[netIdx].failKind = RouteFailReason::Unknown;
    }

    // Order affected nets after uncommitting so free-port/exit scarcity reflects only unaffected routes.
    sortAffectedNetsForRouting(nodes, nets);

    // Re-route only the affected subset (with budget-aware early abort on guaranteed-rejected moves).
    const bool trackRoutingBudget =
        maxAcceptableRoutingEnergy < std::numeric_limits<int64_t>::max() &&
        (unroutedPenaltyWeight > 0 || bendPenaltyWeight > 0);
    const int unaffectedFailed = unroutedCount_ - static_cast<int>(affectedNets_.size());
    const int unaffectedBends = totalBends_;
    int failedInLoop = 0;
    int guaranteedFailedInLoop = 0;
    int bendsInLoop = 0;
    bool budgetAborted = false;

    bool anyBlockedByRoute = false;
    const bool allowOnlineCap = allowOnlineAStarCap;
    for (int netIdx : affectedNets_) {
        if (trackRoutingBudget) {
            const int minUnr = unaffectedFailed +
                (allowFullFallbackIfBlocked ? guaranteedFailedInLoop : failedInLoop);
            const int minBends = allowFullFallbackIfBlocked ? 0 : (unaffectedBends + bendsInLoop);
            const int64_t routingLB =
                static_cast<int64_t>(unroutedPenaltyWeight) * minUnr +
                static_cast<int64_t>(bendPenaltyWeight) * minBends;
            if (routingLB > maxAcceptableRoutingEnergy) {
                budgetAborted = true;
                break;
            }
        }
        bool blockedByRoute = false;
        if (routeSingleNet(netIdx, nodes, nets, workspace, &blockedByRoute, allowOnlineCap)) {
            bendsInLoop += routes_[netIdx].bends;
        } else {
            ++failedInLoop;
            if (blockedByRoute) {
                anyBlockedByRoute = true;
            } else {
                ++guaranteedFailedInLoop;
            }
        }
    }

    totalIncrementalSteps_++;
    totalAffectedNetsRerouted_ += affectedNets_.size();

    // Stage 3: Hybrid full fallback ONLY when a non-overlapping, in-bounds candidate failed
    // due to another route (not building/OOB wall) and fixed unaffected nets exist to reorder.
    const bool hasUnaffectedRouted = (affectedNets_.size() < netCount_) &&
                                     ((static_cast<int>(netCount_) - unroutedCount_) > 0);
    const int64_t minStage3Energy =
        static_cast<int64_t>(unroutedPenaltyWeight) * (unaffectedFailed + guaranteedFailedInLoop);
    if (!budgetAborted && allowFullFallbackIfBlocked && unroutedCount_ > 0 && anyBlockedByRoute &&
        hasUnaffectedRouted && (unroutedCount_ >= preMoveUnrouted) &&
        maxAcceptableRoutingEnergy >= 0 &&
        (!trackRoutingBudget || minStage3Energy <= maxAcceptableRoutingEnergy)) {
        totalFullFallbackAttempts_++;
        auto fullRoutes = Router::routeAll(nodes, nets, gridW_, gridH_, options_, nullptr, &workspace);
        int fullUnrouted = 0;
        int fullBends = 0;
        for (const auto& r : fullRoutes) {
            if (r.success) fullBends += r.bends;
            else fullUnrouted++;
        }
        if (fullUnrouted < unroutedCount_ || (fullUnrouted == unroutedCount_ && fullBends < totalBends_)) {
            // Only accepted fallback needs the full pre-move route snapshot for rollback; move
            // paths instead of deep-copying all nets, then put saved affected routes back.
            fallbackBackupRoutes_ = std::move(routes_);
            for (auto& saved : undoSavedNets_) {
                fallbackBackupRoutes_[saved.netIdx] = std::move(saved.route);
            }
            std::vector<PendingNodeChange> savedChanges = std::move(pendingNodes_);
            syncFromRoutesMove(nodes, nets, std::move(fullRoutes), gridW_, gridH_, options_);
            pendingNodes_ = std::move(savedChanges);
            pendingActive_ = true;
            pendingUsedFullFallback_ = true;
            totalFullFallbacks_++;
            res.usedFullFallback = true;
        } else {
            totalFullFallbackRejections_++;
            fallbackBackupRoutes_.clear();
        }
    }

    res.unrouted = unroutedCount_;
    res.bends = totalBends_;
    res.affectedNetCount = static_cast<int>(affectedNets_.size());
    return res;
}

IncrementalMoveResult IncrementalRoutingState::evaluateNetEndpointMove(
    const std::vector<FacilityNode>& nodes,
    const std::vector<LogicNet>& nets,
    const int* changedNetIndices,
    int changedCount,
    bool allowFullFallbackIfBlocked,
    RouterWorkspace& workspace,
    int64_t maxAcceptableRoutingEnergy,
    int unroutedPenaltyWeight,
    int bendPenaltyWeight,
    bool allowOnlineAStarCap) {
    IncrementalMoveResult res;
    if (!initialized_ || changedCount <= 0) {
        res.unrouted = unroutedCount_;
        res.bends = totalBends_;
        return res;
    }

    pendingActive_ = true;
    pendingUsedFullFallback_ = false;
    pendingNodes_.clear();
    pendingNetChanges_.clear();
    touchedPortItemNodes_.clear();
    affectedNets_.clear();
    undoSavedNets_.clear();
    uncommittedBBoxes_.clear();

    if (++affectedGen_ == 0) {
        std::fill(netAffectedStamp_.begin(), netAffectedStamp_.end(), 0);
        std::fill(nodeTouchedStamp_.begin(), nodeTouchedStamp_.end(), 0);
        affectedGen_ = 1;
    }
    const uint32_t gen = affectedGen_;

    auto markAffected = [&](int netIdx) {
        if (netIdx >= 0 && netIdx < static_cast<int>(netCount_) && netAffectedStamp_[netIdx] != gen) {
            netAffectedStamp_[netIdx] = gen;
            affectedNets_.push_back(netIdx);
            if (routes_[netIdx].success) {
                const auto [sIdx, dIdx] = netNodeIndices_[netIdx];
                if (sIdx >= 0 && sIdx < static_cast<int>(nodeTouchedStamp_.size())) {
                    nodeTouchedStamp_[sIdx] = gen;
                }
                if (dIdx >= 0 && dIdx < static_cast<int>(nodeTouchedStamp_.size())) {
                    nodeTouchedStamp_[dIdx] = gen;
                }
                if (netMeta_[netIdx].maxX >= netMeta_[netIdx].minX) {
                    uncommittedBBoxes_.push_back(netMeta_[netIdx]);
                }
            }
        }
    };

    // Stage 1a: Directly mutated nets (recorded while netNodeIndices_ still holds old endpoints).
    for (int k = 0; k < changedCount; ++k) {
        const int netIdx = changedNetIndices[k];
        markAffected(netIdx);
        if (netIdx >= 0 && netIdx < static_cast<int>(netCount_)) {
            const auto [oldS, oldD] = netNodeIndices_[netIdx];
            if (oldS >= 0 && oldS < static_cast<int>(nodeTouchedStamp_.size())) nodeTouchedStamp_[oldS] = gen;
            if (oldD >= 0 && oldD < static_cast<int>(nodeTouchedStamp_.size())) nodeTouchedStamp_[oldD] = gen;
        }
    }

    // Stage 1c: Previously failed nets whose endpoints or cut bboxes may now be unblocked.
    if (unroutedCount_ > 0) {
        for (int netIdx : failedNets_) {
            if (netAffectedStamp_[netIdx] == gen) continue;
            const auto& meta = netMeta_[netIdx];
            if (meta.failKind == NetMeta::FailKind::Unknown ||
                meta.failKind == NetMeta::FailKind::None) {
                markAffected(netIdx);
                continue;
            }
            if (meta.failKind == NetMeta::FailKind::CappedByBudget && allowFullFallbackIfBlocked) {
                markAffected(netIdx);
                continue;
            }
            const auto [sIdx, dIdx] = netNodeIndices_[netIdx];
            const bool endpointTouched =
                (sIdx >= 0 && sIdx < static_cast<int>(nodeTouchedStamp_.size()) && nodeTouchedStamp_[sIdx] == gen) ||
                (dIdx >= 0 && dIdx < static_cast<int>(nodeTouchedStamp_.size()) && nodeTouchedStamp_[dIdx] == gen);
            if (endpointTouched) {
                markAffected(netIdx);
                continue;
            }
            if (meta.failKind == NetMeta::FailKind::PortsInvalid) continue;
            if (meta.failMaxX < meta.failMinX) {
                markAffected(netIdx);
                continue;
            }
            for (const auto& ub : uncommittedBBoxes_) {
                if (ub.maxX >= meta.failMinX && ub.minX <= meta.failMaxX &&
                    ub.maxY >= meta.failMinY && ub.minY <= meta.failMaxY) {
                    markAffected(netIdx);
                    break;
                }
            }
        }
    }

    // Save & uncommit affected nets BEFORE updating netNodeIndices_ so old port masks clear accurately.
    const int preMoveUnrouted = unroutedCount_;
    undoSavedNets_.reserve(affectedNets_.size());
    for (int netIdx : affectedNets_) {
        const bool wasSuccess = routes_[netIdx].success;
        const NetMeta savedMeta = netMeta_[netIdx];
        uncommitRouteFromGrid(netIdx);
        routes_[netIdx].success = wasSuccess;
        undoSavedNets_.push_back({netIdx, std::move(routes_[netIdx]), savedMeta});
        routes_[netIdx].success = false;
        routes_[netIdx].failReason = RouteFailReason::Unknown;
        netMeta_[netIdx] = NetMeta{};
        netMeta_[netIdx].failKind = RouteFailReason::Unknown;
    }

    // Apply net-endpoint topology changes and refresh port-item tables on touched nodes.
    auto addTouchedNode = [&](int nodeIdx) {
        if (nodeIdx >= 0 &&
            std::find(touchedPortItemNodes_.begin(), touchedPortItemNodes_.end(), nodeIdx) ==
                touchedPortItemNodes_.end()) {
            touchedPortItemNodes_.push_back(nodeIdx);
        }
    };
    pendingNetChanges_.reserve(static_cast<size_t>(changedCount));
    for (int k = 0; k < changedCount; ++k) {
        const int netIdx = changedNetIndices[k];
        if (netIdx < 0 || netIdx >= static_cast<int>(netCount_)) continue;
        const auto [oldS, oldD] = netNodeIndices_[netIdx];
        const int newS = findNodeIdx(nets[netIdx].srcId);
        const int newD = findNodeIdx(nets[netIdx].dstId);
        pendingNetChanges_.push_back({netIdx, oldS, oldD, newS, newD});

        removeNetFromNodeList(oldS, netIdx);
        if (oldD != oldS) removeNetFromNodeList(oldD, netIdx);
        netNodeIndices_[netIdx] = {newS, newD};
        addNetToNodeList(newS, netIdx);
        if (newD != newS) addNetToNodeList(newD, netIdx);

        addTouchedNode(oldS);
        addTouchedNode(oldD);
        addTouchedNode(newS);
        addTouchedNode(newD);
    }
    for (int nodeIdx : touchedPortItemNodes_) {
        refreshNodePortItems(nodeIdx, nets);
    }

    // Order affected nets using updated endpoints and topology.
    sortAffectedNetsForRouting(nodes, nets);

    const bool trackRoutingBudget =
        maxAcceptableRoutingEnergy < std::numeric_limits<int64_t>::max() &&
        (unroutedPenaltyWeight > 0 || bendPenaltyWeight > 0);
    const int unaffectedFailed = unroutedCount_ - static_cast<int>(affectedNets_.size());
    const int unaffectedBends = totalBends_;
    int failedInLoop = 0;
    int guaranteedFailedInLoop = 0;
    int bendsInLoop = 0;
    bool budgetAborted = false;
    bool anyBlockedByRoute = false;

    for (int netIdx : affectedNets_) {
        if (trackRoutingBudget) {
            const int minUnr = unaffectedFailed +
                (allowFullFallbackIfBlocked ? guaranteedFailedInLoop : failedInLoop);
            const int minBends = allowFullFallbackIfBlocked ? 0 : (unaffectedBends + bendsInLoop);
            const int64_t routingLB =
                static_cast<int64_t>(unroutedPenaltyWeight) * minUnr +
                static_cast<int64_t>(bendPenaltyWeight) * minBends;
            if (routingLB > maxAcceptableRoutingEnergy) {
                budgetAborted = true;
                break;
            }
        }
        bool blockedByRoute = false;
        if (routeSingleNet(netIdx, nodes, nets, workspace, &blockedByRoute, allowOnlineAStarCap)) {
            bendsInLoop += routes_[netIdx].bends;
        } else {
            ++failedInLoop;
            if (blockedByRoute) {
                anyBlockedByRoute = true;
            } else {
                ++guaranteedFailedInLoop;
            }
        }
    }

    totalIncrementalSteps_++;
    totalAffectedNetsRerouted_ += affectedNets_.size();

    const bool hasUnaffectedRouted = (affectedNets_.size() < netCount_) &&
                                     ((static_cast<int>(netCount_) - unroutedCount_) > 0);
    const int64_t minStage3Energy =
        static_cast<int64_t>(unroutedPenaltyWeight) * (unaffectedFailed + guaranteedFailedInLoop);
    if (!budgetAborted && allowFullFallbackIfBlocked && unroutedCount_ > 0 && anyBlockedByRoute &&
        hasUnaffectedRouted && (unroutedCount_ >= preMoveUnrouted) &&
        maxAcceptableRoutingEnergy >= 0 &&
        (!trackRoutingBudget || minStage3Energy <= maxAcceptableRoutingEnergy)) {
        totalFullFallbackAttempts_++;
        auto fullRoutes = Router::routeAll(nodes, nets, gridW_, gridH_, options_, nullptr, &workspace);
        int fullUnrouted = 0;
        int fullBends = 0;
        for (const auto& r : fullRoutes) {
            if (r.success) fullBends += r.bends;
            else fullUnrouted++;
        }
        if (fullUnrouted < unroutedCount_ || (fullUnrouted == unroutedCount_ && fullBends < totalBends_)) {
            // Accepted fallback snapshots exact pre-move routes before syncFromRoutesMove rebuilds state.
            fallbackBackupRoutes_ = std::move(routes_);
            for (auto& saved : undoSavedNets_) {
                fallbackBackupRoutes_[saved.netIdx] = std::move(saved.route);
            }
            syncFromRoutesMove(nodes, nets, std::move(fullRoutes), gridW_, gridH_, options_);
            pendingActive_ = true;
            pendingUsedFullFallback_ = true;
            totalFullFallbacks_++;
            res.usedFullFallback = true;
        } else {
            totalFullFallbackRejections_++;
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
    pendingNodes_.clear();
    pendingNetChanges_.clear();
    touchedPortItemNodes_.clear();
    pendingActive_ = false;
    pendingUsedFullFallback_ = false;
}

void IncrementalRoutingState::rollbackPendingMove(const std::vector<FacilityNode>& restoredNodes,
                                                  const std::vector<LogicNet>& nets) {
    if (!pendingActive_) return;

    if (pendingUsedFullFallback_) {
        syncFromRoutesMove(restoredNodes, nets, std::move(fallbackBackupRoutes_), gridW_, gridH_, options_);
        fallbackBackupRoutes_.clear();
        pendingActive_ = false;
        pendingUsedFullFallback_ = false;
        pendingNodes_.clear();
        pendingNetChanges_.clear();
        touchedPortItemNodes_.clear();
        return;
    }

    // 1. Uncommit newly routed affected nets (while new netNodeIndices_ are still active).
    for (int netIdx : affectedNets_) {
        uncommitRouteFromGrid(netIdx);
    }

    // 2. Reverse building occupancy changes (if any).
    for (const auto& change : pendingNodes_) {
        applyBuildingDelta(change.newNode, -1, nullptr, nullptr);
    }
    for (const auto& change : pendingNodes_) {
        applyBuildingDelta(change.oldNode, +1, nullptr, nullptr);
    }

    // 3. Reverse net endpoint topology changes (if any).
    if (!pendingNetChanges_.empty()) {
        for (auto it = pendingNetChanges_.rbegin(); it != pendingNetChanges_.rend(); ++it) {
            removeNetFromNodeList(it->newSrcIdx, it->netIdx);
            if (it->newDstIdx != it->newSrcIdx) removeNetFromNodeList(it->newDstIdx, it->netIdx);
            netNodeIndices_[it->netIdx] = {it->oldSrcIdx, it->oldDstIdx};
            addNetToNodeList(it->oldSrcIdx, it->netIdx);
            if (it->oldDstIdx != it->oldSrcIdx) addNetToNodeList(it->oldDstIdx, it->netIdx);
        }
        for (int nodeIdx : touchedPortItemNodes_) {
            refreshNodePortItems(nodeIdx, nets);
        }
    }

    // 4. Re-commit exact original routes for the affected subset via move (0 copies, 0 A* calls!).
    for (auto& saved : undoSavedNets_) {
        routes_[saved.netIdx] = std::move(saved.route);
        if (routes_[saved.netIdx].success) {
            commitRouteToGrid(saved.netIdx);
        } else {
            netMeta_[saved.netIdx] = saved.meta;
        }
    }

    undoSavedNets_.clear();
    pendingNodes_.clear();
    pendingNetChanges_.clear();
    touchedPortItemNodes_.clear();
    pendingActive_ = false;
}
