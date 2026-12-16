/**
 * @file ConstraintGeometry.cpp
 * @brief Spatial bounds, overlap, electrical power coverage, Valley IV IO, regional legality, and conduit penalties.
 */

#include "optimizer/ConstraintGeometry.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <unordered_map>

namespace OptimizerGeometry {

LayoutBounds calcInteriorLayoutBounds(const std::vector<FacilityNode>& nodes,
                                      const IOLineConfig* ioCfg) {
    LayoutBounds bounds;
    bool initialized = false;
    for (const auto& n : nodes) {
        if (isExteriorWaterExtractor(n, ioCfg)) continue;
        if (!initialized) {
            bounds.minX = n.x;
            bounds.minY = n.y;
            bounds.maxX = n.x + n.getW();
            bounds.maxY = n.y + n.getH();
            initialized = true;
        } else {
            bounds.minX = std::min(bounds.minX, n.x);
            bounds.minY = std::min(bounds.minY, n.y);
            bounds.maxX = std::max(bounds.maxX, n.x + n.getW());
            bounds.maxY = std::max(bounds.maxY, n.y + n.getH());
        }
    }
    return bounds;
}

int calcOverlapArea(const std::vector<FacilityNode>& nodes) {
    int total = 0;
    for (size_t i = 0; i < nodes.size(); ++i) {
        for (size_t j = i + 1; j < nodes.size(); ++j) {
            total += nodes[i].overlapArea(nodes[j]);
        }
    }
    return total;
}

int getNodePowerSupplyReach(const FacilityNode& node) {
    if (const auto* ft = GameData::instance().getFacilityType(node.typeId)) {
        if (ft->powerSupplyReach > 0) return ft->powerSupplyReach;
    }
    return isPowerPylonType(node.typeId) ? getPylonReach() : 0;
}

bool isNodePoweredByPylon(const FacilityNode& node, const FacilityNode& pylon) {
    const int reach = getNodePowerSupplyReach(pylon);
    if (reach <= 0) return false;
    FacilityNode rangeNode;
    rangeNode.x = pylon.x - reach;
    rangeNode.y = pylon.y - reach;
    rangeNode.baseW = pylon.getW() + 2 * reach;
    rangeNode.baseH = pylon.getH() + 2 * reach;
    rangeNode.rotation = 0;
    return node.overlapArea(rangeNode) > 0;
}

bool isLoaderPortFacingDir(const FacilityNode& node, int wantDx, int wantDy) {
    const auto& outs = node.getWorldOutputs();
    const auto& ins = node.getWorldInputs();
    if (outs.empty() && ins.empty()) return true;
    for (const auto& p : outs) {
        if (p.dx != wantDx || p.dy != wantDy) return false;
    }
    for (const auto& p : ins) {
        if (p.dx != wantDx || p.dy != wantDy) return false;
    }
    return true;
}

int preferredLoaderRotationForDir(const FacilityNode& node, int wantDx, int wantDy) {
    const bool wantHorizontalLong = (wantDy != 0);
    for (int rot : {0, 90, 180, 270}) {
        FacilityNode probe = node;
        probe.rotation = rot;
        probe.invalidatePortCache();
        const bool longAligned = wantHorizontalLong ? (probe.getW() >= probe.getH()) : (probe.getH() >= probe.getW());
        if (longAligned && isLoaderPortFacingDir(probe, wantDx, wantDy)) {
            return rot;
        }
    }
    return node.rotation;
}

int preferredValleyRotation(const FacilityNode& node, bool isNorth) {
    return preferredLoaderRotationForDir(node, isNorth ? 0 : 1, isNorth ? 1 : 0);
}

bool isValidNorthValleyAttachment(const FacilityNode& node, const IOLineConfig& ioCfg) {
    if (ioCfg.isWolong() || ioCfg.northLength() <= 0 || !isLoaderOrUnloaderType(node.typeId)) return false;
    const int longSide = std::max(node.baseW, node.baseH);
    const int maxX = ioCfg.northLength() - std::max(node.getW(), longSide);
    return node.y == 0 &&
           node.getW() >= node.getH() &&
           isLoaderPortFacingDir(node, 0, 1) &&
           node.x >= 0 &&
           node.x <= maxX;
}

bool isValidWestValleyAttachment(const FacilityNode& node, const IOLineConfig& ioCfg) {
    if (ioCfg.isWolong() || ioCfg.westLength() <= 0 || !isLoaderOrUnloaderType(node.typeId)) return false;
    const int longSide = std::max(node.baseW, node.baseH);
    const int maxY = ioCfg.westLength() - std::max(node.getH(), longSide);
    return node.x == 0 &&
           node.getH() >= node.getW() &&
           isLoaderPortFacingDir(node, 1, 0) &&
           node.y >= 0 &&
           node.y <= maxY;
}

int calcRegionFacilityPenalty(const std::vector<FacilityNode>& nodes,
                              const IOLineConfig* ioCfg) {
    if (!ioCfg || ioCfg->isWolong()) return 0;
    const auto& gd = GameData::instance();
    int total = 0;
    for (const auto& n : nodes) {
        if (!gd.isAllowedInRegion(n.typeId, ioCfg->region)) {
            total += kIllegalRegionFacilityPenalty;
        }
    }
    return total;
}

int calcConduitPenalty(const std::vector<FacilityNode>& nodes,
                       const std::vector<LogicNet>* nets,
                       const IOLineConfig* ioCfg) {
    if (!nets || nets->empty()) return 0;

    bool hasConduitNet = false;
    for (const auto& net : *nets) {
        if (net.transport == TransportKind::UndergroundConduit) {
            hasConduitNet = true;
            break;
        }
    }
    if (!hasConduitNet) return 0;

    std::unordered_map<int, const FacilityNode*> nodeById;
    nodeById.reserve(nodes.size() * 2 + 1);
    for (const auto& n : nodes) nodeById[n.id] = &n;

    std::unordered_map<int, int> inletOutDeg;
    std::unordered_map<int, int> outletInDeg;
    for (const auto& net : *nets) {
        if (net.transport != TransportKind::UndergroundConduit) continue;
        inletOutDeg[net.srcId]++;
        outletInDeg[net.dstId]++;
    }

    int total = 0;
    for (const auto& net : *nets) {
        if (net.transport != TransportKind::UndergroundConduit) continue;
        if (ioCfg && !ioCfg->isWolong()) {
            total += kInvalidConduitLinkPenalty;
            continue;
        }
        auto itSrc = nodeById.find(net.srcId);
        auto itDst = nodeById.find(net.dstId);
        if (itSrc == nodeById.end() || itDst == nodeById.end()) {
            total += kInvalidConduitLinkPenalty;
            continue;
        }
        const FacilityNode& src = *itSrc->second;
        const FacilityNode& dst = *itDst->second;
        if (!canPairConduits(src.typeId, dst.typeId)) {
            total += kInvalidConduitLinkPenalty;
            continue;
        }
        if (inletOutDeg[net.srcId] > 1 || outletInDeg[net.dstId] > 1) {
            total += kInvalidConduitLinkPenalty;
        }
        const double dist = std::hypot(static_cast<double>(src.centerX() - dst.centerX()),
                                       static_cast<double>(src.centerY() - dst.centerY()));
        if (dist > static_cast<double>(UDPIPE_MAX_DISTANCE) + 1e-6) {
            total += kInvalidConduitLinkPenalty +
                     static_cast<int>(std::ceil(dist - static_cast<double>(UDPIPE_MAX_DISTANCE)));
        }
    }
    return total;
}

int calcPowerPenalty(const std::vector<FacilityNode>& nodes,
                     const IOLineConfig* ioCfg) {
    struct PylonSpan {
        int x0, y0, x1, y1;
    };
    std::vector<PylonSpan> pylons;
    pylons.reserve(16);

    int maxReach = getPylonReach();
    for (const auto& n : nodes) {
        const int reach = getNodePowerSupplyReach(n);
        if (reach <= 0) continue;
        maxReach = std::max(maxReach, reach);
        pylons.push_back({
            n.x - reach,
            n.y - reach,
            n.x + n.getW() + reach,
            n.y + n.getH() + reach
        });
    }

    const auto& gd = GameData::instance();
    if (pylons.size() <= 32) {
        int violations = 0;
        for (const auto& n : nodes) {
            if (getNodePowerSupplyReach(n) > 0) continue;
            if (isExteriorWaterExtractor(n, ioCfg)) continue;
            const auto* ft = gd.getFacilityType(n.typeId);
            if (!ft || ft->powerConsumption <= 0) continue;

            const int nx0 = n.x;
            const int ny0 = n.y;
            const int nx1 = n.x + n.getW();
            const int ny1 = n.y + n.getH();
            bool powered = false;
            for (const auto& p : pylons) {
                if (nx0 < p.x1 && nx1 > p.x0 && ny0 < p.y1 && ny1 > p.y0) {
                    powered = true;
                    break;
                }
            }
            if (!powered) violations += 1;
        }
        return violations;
    }

    auto floorDiv = [](int value, int divisor) {
        if (value >= 0) return value / divisor;
        return -(((-value) + divisor - 1) / divisor);
    };

    constexpr int kCellSize = 12;
    int violations = 0;
    std::unordered_map<uint64_t, std::vector<const FacilityNode*>> pylonBuckets;
    auto key = [](int bx, int by) -> uint64_t {
        return (static_cast<uint64_t>(static_cast<uint32_t>(bx)) << 32) |
               static_cast<uint64_t>(static_cast<uint32_t>(by));
    };

    for (const auto& n : nodes) {
        const int reach = getNodePowerSupplyReach(n);
        if (reach <= 0) continue;
        const int cx = n.x + n.getW() / 2;
        const int cy = n.y + n.getH() / 2;
        pylonBuckets[key(floorDiv(cx, kCellSize), floorDiv(cy, kCellSize))].push_back(&n);
    }

    const int queryExpand = maxReach + 1;
    for (const auto& n : nodes) {
        if (getNodePowerSupplyReach(n) > 0) continue;
        // Exterior-docked Wolong Fluid Pumps are powered outside the Core AIC grid.
        if (isExteriorWaterExtractor(n, ioCfg)) continue;
        const auto* ft = gd.getFacilityType(n.typeId);
        if (!ft || ft->powerConsumption <= 0) continue;

        bool powered = false;
        const int queryMinX = floorDiv(n.x - queryExpand, kCellSize);
        const int queryMaxX = floorDiv(n.x + n.getW() + queryExpand, kCellSize);
        const int queryMinY = floorDiv(n.y - queryExpand, kCellSize);
        const int queryMaxY = floorDiv(n.y + n.getH() + queryExpand, kCellSize);

        for (int by = queryMinY; by <= queryMaxY && !powered; ++by) {
            for (int bx = queryMinX; bx <= queryMaxX && !powered; ++bx) {
                auto it = pylonBuckets.find(key(bx, by));
                if (it == pylonBuckets.end()) continue;
                for (const auto* p : it->second) {
                    if (isNodePoweredByPylon(n, *p)) {
                        powered = true;
                        break;
                    }
                }
            }
        }

        if (!powered) violations += 1;
    }
    return violations;
}

int calcIOLinePenalty(const std::vector<FacilityNode>& nodes,
                      const IOLineConfig* ioLineConfig,
                      const std::vector<LogicNet>* nets,
                      int gridW,
                      int gridH) {
    if (!ioLineConfig) return 0;

    int totalPenalty = calcRegionFacilityPenalty(nodes, ioLineConfig);
    totalPenalty += calcConduitPenalty(nodes, nets, ioLineConfig);

    if (ioLineConfig->isWolong()) {
        totalPenalty += calcWolongBusPenalty(nodes, ioLineConfig);
        totalPenalty += calcWaterEntryPenalty(nodes, gridW, gridH, ioLineConfig);
        return totalPenalty;
    }

    // Valley IV mode: perimeter N/W IO lines only.
    const bool hasValleyLines = (ioLineConfig->northLength() > 0 || ioLineConfig->westLength() > 0);
    if (!hasValleyLines) return totalPenalty;

    for (const auto& n : nodes) {
        if (!isLoaderOrUnloaderType(n.typeId)) continue;

        int minNodePenalty = std::numeric_limits<int>::max();

        if (ioLineConfig->northLength() > 0) {
            int p = std::abs(n.y);
            const int longSide = std::max(n.baseW, n.baseH);
            if (n.getW() < n.getH() || !isLoaderPortFacingDir(n, 0, 1)) {
                p += kInvalidValleyIOOrientationPenalty;
            }
            const int maxX = ioLineConfig->northLength() - std::max(n.getW(), longSide);
            if (n.x < 0) p += -n.x;
            else if (n.x > maxX) p += (n.x - maxX);
            minNodePenalty = std::min(minNodePenalty, p);
        }

        if (ioLineConfig->westLength() > 0) {
            int p = std::abs(n.x);
            const int longSide = std::max(n.baseW, n.baseH);
            if (n.getH() < n.getW() || !isLoaderPortFacingDir(n, 1, 0)) {
                p += kInvalidValleyIOOrientationPenalty;
            }
            const int maxY = ioLineConfig->westLength() - std::max(n.getH(), longSide);
            if (n.y < 0) p += -n.y;
            else if (n.y > maxY) p += (n.y - maxY);
            minNodePenalty = std::min(minNodePenalty, p);
        }

        if (minNodePenalty != std::numeric_limits<int>::max()) {
            totalPenalty += minNodePenalty;
        }
    }
    return totalPenalty;
}

LayoutDiagnostics analyzeLayoutDiagnostics(const std::vector<FacilityNode>& nodes,
                                           int gridW,
                                           int gridH,
                                           const IOLineConfig* ioCfg,
                                           const std::vector<LogicNet>* nets) {
    LayoutDiagnostics diag;
    const auto& gd = GameData::instance();

    // 1. Pairwise AABB overlaps
    std::vector<uint8_t> hasOverlap(nodes.size(), 0);
    for (size_t i = 0; i < nodes.size(); ++i) {
        for (size_t j = i + 1; j < nodes.size(); ++j) {
            if (nodes[i].overlapArea(nodes[j]) > 0) {
                hasOverlap[i] = 1;
                hasOverlap[j] = 1;
            }
        }
    }
    for (size_t i = 0; i < nodes.size(); ++i) {
        if (hasOverlap[i]) diag.overlappingNodeIds.push_back(nodes[i].id);
    }

    // 2. Interior out-of-bounds (matches FixedOutlineGrid::calcOutOfBoundsPenalty)
    if (gridW > 0 && gridH > 0) {
        for (const auto& n : nodes) {
            if (isExteriorWaterExtractor(n, ioCfg)) continue;
            if (n.x < 0 || n.y < 0 || n.x + n.getW() > gridW || n.y + n.getH() > gridH) {
                diag.oobNodeIds.push_back(n.id);
            }
        }
    }

    // 3. Unpowered facilities (matches calcPowerPenalty)
    std::vector<const FacilityNode*> pylons;
    pylons.reserve(nodes.size());
    for (const auto& n : nodes) {
        if (getNodePowerSupplyReach(n) > 0) pylons.push_back(&n);
    }
    for (const auto& n : nodes) {
        if (getNodePowerSupplyReach(n) > 0) continue;
        if (isExteriorWaterExtractor(n, ioCfg)) continue;
        const auto* ft = gd.getFacilityType(n.typeId);
        if (!ft || ft->powerConsumption <= 0) continue;
        bool powered = false;
        for (const auto* pylon : pylons) {
            if (isNodePoweredByPylon(n, *pylon)) {
                powered = true;
                break;
            }
        }
        if (!powered) diag.unpoweredNodeIds.push_back(n.id);
    }

    // 4. Region legality, Valley IV IO, Wolong Depot Bus & Exterior Water Docking
    if (ioCfg != nullptr) {
        if (!ioCfg->isWolong()) {
            const bool hasValleyLines = (ioCfg->northLength() > 0 || ioCfg->westLength() > 0);
            for (const auto& n : nodes) {
                if (!gd.isAllowedInRegion(n.typeId, ioCfg->region)) {
                    diag.illegalRegionNodeIds.push_back(n.id);
                }
                if (hasValleyLines && isLoaderOrUnloaderType(n.typeId) &&
                    !isValidNorthValleyAttachment(n, *ioCfg) &&
                    !isValidWestValleyAttachment(n, *ioCfg)) {
                    diag.invalidValleyIONodeIds.push_back(n.id);
                }
            }
        } else {
            const auto wolong = analyzeWolongAttachments(nodes, ioCfg);
            std::vector<const FacilityNode*> validBusTargets;
            validBusTargets.reserve(nodes.size());
            for (const auto& n : nodes) {
                if (isDepotBusPortType(n.typeId) && wolong.validPortNodeIds.count(n.id)) {
                    diag.activeBusNodeIds.push_back(n.id);
                    validBusTargets.push_back(&n);
                } else if (isDepotBusSectionType(n.typeId) && wolong.validSectionNodeIds.count(n.id)) {
                    diag.activeBusNodeIds.push_back(n.id);
                    validBusTargets.push_back(&n);
                }
            }

            int seenPorts = 0;
            int seenSections = 0;
            for (const auto& n : nodes) {
                if (isDepotBusPortType(n.typeId)) {
                    ++seenPorts;
                    if (!wolong.validPortNodeIds.count(n.id) ||
                        (ioCfg->maxBusPorts > 0 && seenPorts > ioCfg->maxBusPorts)) {
                        diag.invalidBusNodeIds.push_back(n.id);
                    }
                } else if (isDepotBusSectionType(n.typeId)) {
                    ++seenSections;
                    if (!wolong.validSectionNodeIds.count(n.id) ||
                        (ioCfg->maxBusSections > 0 && seenSections > ioCfg->maxBusSections)) {
                        diag.invalidBusNodeIds.push_back(n.id);
                    }
                } else if (isLoaderOrUnloaderType(n.typeId)) {
                    if (!isLoaderAttachedToBus(n, validBusTargets)) {
                        diag.invalidBusNodeIds.push_back(n.id);
                    }
                }

                if (gridW > 0 && gridH > 0 && isExternalFluidExtractorType(n.typeId)) {
                    if (!ioCfg->hasAnyWaterSide() ||
                        !isValidExteriorWaterDock(n, gridW, gridH, *ioCfg)) {
                        diag.invalidWaterNodeIds.push_back(n.id);
                    }
                }
            }
        }
    }

    // 5. Underground Conduit links (matches calcConduitPenalty)
    if (nets != nullptr && !nets->empty()) {
        std::unordered_map<int, const FacilityNode*> nodeById;
        nodeById.reserve(nodes.size() * 2 + 1);
        for (const auto& n : nodes) nodeById[n.id] = &n;

        std::unordered_map<int, int> inletOutDeg;
        std::unordered_map<int, int> outletInDeg;
        for (const auto& net : *nets) {
            if (net.transport != TransportKind::UndergroundConduit) continue;
            inletOutDeg[net.srcId]++;
            outletInDeg[net.dstId]++;
        }

        for (size_t i = 0; i < nets->size(); ++i) {
            const auto& net = (*nets)[i];
            if (net.transport != TransportKind::UndergroundConduit) continue;
            bool valid = true;
            if (ioCfg && !ioCfg->isWolong()) {
                valid = false;
            } else {
                auto itSrc = nodeById.find(net.srcId);
                auto itDst = nodeById.find(net.dstId);
                if (itSrc == nodeById.end() || itDst == nodeById.end()) {
                    valid = false;
                } else {
                    const FacilityNode& src = *itSrc->second;
                    const FacilityNode& dst = *itDst->second;
                    const double dist = std::hypot(
                        static_cast<double>(src.centerX() - dst.centerX()),
                        static_cast<double>(src.centerY() - dst.centerY()));
                    if (!canPairConduits(src.typeId, dst.typeId) ||
                        inletOutDeg[net.srcId] > 1 ||
                        outletInDeg[net.dstId] > 1 ||
                        dist > static_cast<double>(UDPIPE_MAX_DISTANCE) + 1e-6) {
                        valid = false;
                    }
                }
            }
            if (!valid) diag.invalidConduitNetIndices.push_back(static_cast<int>(i));
        }
    }

    return diag;
}

} // namespace OptimizerGeometry
