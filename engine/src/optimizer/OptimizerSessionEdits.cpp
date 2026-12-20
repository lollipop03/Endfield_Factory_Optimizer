/**
 * @file OptimizerSessionEdits.cpp
 * @brief Interactive facility, net, conduit, IO-line, region, grid, and routing edit methods for OptimizerSession.
 */

#include "optimizer/StateHelpers.h"
#include "core/GameData.h"
#include "optimizer/Router.h"
#include <algorithm>

namespace OptimizerHelpers {

int OptimizerSession::addFacility(const std::string& typeId, int gx, int gy) {
    stopAndJoin();

    FacilityNode newNode;
    int maxId = -1;
    for (const auto& n : nodes) {
        if (n.id > maxId) maxId = n.id;
    }
    newNode.id = maxId + 1;
    newNode.typeId = typeId;
    newNode.x = gx;
    newNode.y = gy;
    if (const auto* ft = GameData::instance().getFacilityType(typeId)) {
        newNode.baseW = ft->gridW;
        newNode.baseH = ft->gridH;
    }
    nodes.push_back(newNode);
    refreshOptimizer(/*clearBestStates=*/true);
    return newNode.id;
}

bool OptimizerSession::moveFacility(int nodeId, int gx, int gy) {
    if (isOptimizing()) return false;
    for (auto& n : nodes) {
        if (n.id == nodeId) {
            if (n.x == gx && n.y == gy) return false;
            n.x = gx;
            n.y = gy;
            n.invalidatePortCache();
            sa.syncState(nodes);
            routingDirty = true;
            return true;
        }
    }
    return false;
}

bool OptimizerSession::rotateFacility(int nodeId) {
    for (auto& n : nodes) {
        if (n.id == nodeId) {
            stopAndJoin();
            n.rotation = (n.rotation + 90) % 360;
            n.invalidatePortCache();
            refreshOptimizer(/*clearBestStates=*/false);
            return true;
        }
    }
    return false;
}

bool OptimizerSession::setFacilityPinned(int nodeId, bool pinned) {
    for (auto& n : nodes) {
        if (n.id == nodeId) {
            if (n.pinned == pinned) return true;
            stopAndJoin();
            n.pinned = pinned;
            refreshOptimizer(/*clearBestStates=*/true);
            return true;
        }
    }
    return false;
}

bool OptimizerSession::removeFacility(int nodeId) {
    auto it = std::find_if(nodes.begin(), nodes.end(),
                           [nodeId](const FacilityNode& n) { return n.id == nodeId; });
    if (it == nodes.end()) return false;

    stopAndJoin();
    nets.erase(std::remove_if(nets.begin(), nets.end(),
        [nodeId](const LogicNet& net) { return net.srcId == nodeId || net.dstId == nodeId; }
    ), nets.end());
    nodes.erase(it);

    for (auto& n : nodes) {
        n.connectedNodeIds.erase(
            std::remove(n.connectedNodeIds.begin(), n.connectedNodeIds.end(), nodeId),
            n.connectedNodeIds.end());
    }

    refreshOptimizer(/*clearBestStates=*/true);
    return true;
}

bool OptimizerSession::addConnection(int srcNodeId, int srcPortIdx, int dstNodeId, int dstPortIdx) {
    if (srcNodeId == dstNodeId || srcPortIdx < 0 || dstPortIdx < 0) return false;

    FacilityNode* srcNode = nullptr;
    FacilityNode* dstNode = nullptr;
    for (auto& n : nodes) {
        if (n.id == srcNodeId) srcNode = &n;
        if (n.id == dstNodeId) dstNode = &n;
    }
    if (!srcNode || !dstNode) return false;

    const auto srcOutputs = srcNode->getWorldOutputs();
    const auto dstInputs = dstNode->getWorldInputs();
    if (srcPortIdx >= static_cast<int>(srcOutputs.size()) ||
        dstPortIdx >= static_cast<int>(dstInputs.size())) {
        return false;
    }

    const TransportKind srcKind = srcOutputs[srcPortIdx].kind;
    const TransportKind dstKind = dstInputs[dstPortIdx].kind;
    if (srcKind != dstKind) {
        return false;
    }

    for (const auto& net : nets) {
        if ((net.srcId == srcNodeId && net.srcPortIdx == srcPortIdx) ||
            (net.dstId == dstNodeId && net.dstPortIdx == dstPortIdx)) {
            return false;
        }
    }

    stopAndJoin();
    LogicNet newNet;
    newNet.srcId = srcNodeId;
    newNet.dstId = dstNodeId;
    newNet.srcPortIdx = srcPortIdx;
    newNet.dstPortIdx = dstPortIdx;
    newNet.transport = srcKind;
    newNet.itemId = (srcKind == TransportKind::Pipe) ? "manual_pipe_link" : "manual_link";

    const auto& gd = GameData::instance();
    const auto* srcRecipe = gd.getRecipe(srcNode->recipeId);
    const auto* dstRecipe = gd.getRecipe(dstNode->recipeId);
    if (srcRecipe && dstRecipe) {
        for (const auto& out : srcRecipe->outputs) {
            if ((srcKind == TransportKind::Pipe) != gd.isPipedItem(out.itemId)) continue;
            bool found = false;
            for (const auto& in : dstRecipe->inputs) {
                if (in.itemId == out.itemId) {
                    newNet.itemId = out.itemId;
                    found = true;
                    break;
                }
            }
            if (found) break;
        }
    }

    nets.push_back(std::move(newNet));
    srcNode->connectedNodeIds.push_back(dstNodeId);
    dstNode->connectedNodeIds.push_back(srcNodeId);
    refreshOptimizer(/*clearBestStates=*/true);
    return true;
}

bool OptimizerSession::removeConnectionsOnPort(int nodeId, int portIdx, bool isOutput) {
    std::vector<LogicNet> toDelete;
    auto it = std::remove_if(nets.begin(), nets.end(), [&](const LogicNet& net) {
        const bool match = isOutput
            ? (net.srcId == nodeId && net.srcPortIdx == portIdx)
            : (net.dstId == nodeId && net.dstPortIdx == portIdx);
        if (match) toDelete.push_back(net);
        return match;
    });
    if (it == nets.end()) return false;

    stopAndJoin();
    nets.erase(it, nets.end());
    for (const auto& dnet : toDelete) {
        for (auto& node : nodes) {
            if (node.id == dnet.srcId) {
                auto rit = std::find(node.connectedNodeIds.begin(), node.connectedNodeIds.end(), dnet.dstId);
                if (rit != node.connectedNodeIds.end()) node.connectedNodeIds.erase(rit);
            }
            if (node.id == dnet.dstId) {
                auto rit = std::find(node.connectedNodeIds.begin(), node.connectedNodeIds.end(), dnet.srcId);
                if (rit != node.connectedNodeIds.end()) node.connectedNodeIds.erase(rit);
            }
        }
    }

    refreshOptimizer(/*clearBestStates=*/true);
    return true;
}

bool OptimizerSession::addConduitLink(int inletNodeId, int outletNodeId) {
    if (inletNodeId == outletNodeId) return false;

    FacilityNode* srcNode = nullptr;
    FacilityNode* dstNode = nullptr;
    for (auto& n : nodes) {
        if (n.id == inletNodeId) srcNode = &n;
        if (n.id == outletNodeId) dstNode = &n;
    }
    if (!srcNode || !dstNode) return false;
    if (!canPairConduits(srcNode->typeId, dstNode->typeId)) return false;

    for (const auto& net : nets) {
        if (net.transport != TransportKind::UndergroundConduit) continue;
        if (net.srcId == inletNodeId || net.dstId == inletNodeId ||
            net.srcId == outletNodeId || net.dstId == outletNodeId) {
            return false;
        }
    }

    stopAndJoin();
    LogicNet newNet;
    newNet.srcId = inletNodeId;
    newNet.dstId = outletNodeId;
    newNet.srcPortIdx = -1;
    newNet.dstPortIdx = -1;
    newNet.transport = TransportKind::UndergroundConduit;
    newNet.itemId = "underground_conduit";

    nets.push_back(std::move(newNet));
    srcNode->connectedNodeIds.push_back(outletNodeId);
    dstNode->connectedNodeIds.push_back(inletNodeId);
    refreshOptimizer(/*clearBestStates=*/true);
    return true;
}

bool OptimizerSession::removeConduitLinksForNode(int nodeId) {
    std::vector<LogicNet> toDelete;
    auto it = std::remove_if(nets.begin(), nets.end(), [&](const LogicNet& net) {
        const bool match = (net.transport == TransportKind::UndergroundConduit) &&
                           (net.srcId == nodeId || net.dstId == nodeId);
        if (match) toDelete.push_back(net);
        return match;
    });
    if (it == nets.end()) return false;

    stopAndJoin();
    nets.erase(it, nets.end());
    for (const auto& dnet : toDelete) {
        for (auto& node : nodes) {
            if (node.id == dnet.srcId) {
                auto rit = std::find(node.connectedNodeIds.begin(), node.connectedNodeIds.end(), dnet.dstId);
                if (rit != node.connectedNodeIds.end()) node.connectedNodeIds.erase(rit);
            }
            if (node.id == dnet.dstId) {
                auto rit = std::find(node.connectedNodeIds.begin(), node.connectedNodeIds.end(), dnet.srcId);
                if (rit != node.connectedNodeIds.end()) node.connectedNodeIds.erase(rit);
            }
        }
    }

    refreshOptimizer(/*clearBestStates=*/true);
    return true;
}

void OptimizerSession::setIOLineConfig(int northLen, int westLen) {
    ioLineConfig.enabled = true;
    ioLineConfig.lengths[IOLineConfig::DIR_N] = std::clamp(northLen, Defaults::MIN_IO_LENGTH, Defaults::MAX_IO_LENGTH);
    ioLineConfig.lengths[IOLineConfig::DIR_W] = std::clamp(westLen, Defaults::MIN_IO_LENGTH, Defaults::MAX_IO_LENGTH);
    if (!isOptimizing()) {
        sa.refreshState();
        routingDirty = true;
    }
}

void OptimizerSession::setRegionMode(RegionMode mode) {
    ioLineConfig.enabled = true;
    ioLineConfig.region = mode;
    if (!isOptimizing()) {
        refreshOptimizer(/*clearBestStates=*/true);
    }
}

void OptimizerSession::setWolongConfig(const std::array<bool, 4>& waterSides,
                                       int maxBusPorts,
                                       int maxBusSections) {
    ioLineConfig.enabled = true;
    ioLineConfig.waterSides = waterSides;
    ioLineConfig.maxBusPorts = std::max(0, maxBusPorts);
    ioLineConfig.maxBusSections = std::max(0, maxBusSections);
    if (!isOptimizing()) {
        refreshOptimizer(/*clearBestStates=*/true);
    }
}

void OptimizerSession::updateRoutes(bool force) {
    if (!force && !routingDirty) return;
    RouterOptions routeOpts;
    routeOpts.bendWeight = static_cast<float>(sa.config.zeta);
    routeOpts.enableDynamicPorts = sa.config.enableDynamicPorts;
    routeOpts.netOrderingMode = NetOrderingMode::AdaptiveFailFirst;
    routeOpts.maxFailFirstRetries = 2;
    routedNets = Router::routeAll(nodes, nets, grid.width, grid.height, routeOpts);
    sa.syncState(nodes, routedNets, &nets);
    routingDirty = false;
}

bool OptimizerSession::commitRoutedPorts() {
    bool portChanged = false;
    for (const auto& rNet : routedNets) {
        if (rNet.success &&
            rNet.netIdx >= 0 && rNet.netIdx < static_cast<int>(nets.size()) &&
            rNet.srcPortIdx >= 0 && rNet.dstPortIdx >= 0) {
            if (nets[rNet.netIdx].srcPortIdx != rNet.srcPortIdx ||
                nets[rNet.netIdx].dstPortIdx != rNet.dstPortIdx) {
                nets[rNet.netIdx].srcPortIdx = rNet.srcPortIdx;
                nets[rNet.netIdx].dstPortIdx = rNet.dstPortIdx;
                portChanged = true;
            }
        }
    }
    if (portChanged) {
        routingDirty = true;
        updateRoutes(true);
    }
    return portChanged;
}

void OptimizerSession::refreshOptimizer(bool clearBestStates) {
    stopAndJoin();

    CompactorSA::LayoutState savedBest;
    CompactorSA::LayoutState savedBestValid;
    if (!clearBestStates) {
        savedBest = sa.bestState;
        savedBestValid = sa.bestValidState;
    }

    sa.init(nodes, nets, grid, &ioLineConfig);

    if (!clearBestStates) {
        sa.bestState = std::move(savedBest);
        sa.bestValidState = std::move(savedBestValid);
    }

    routingDirty = true;
    updateRoutes(true);
}

void OptimizerSession::setGridDimensions(int width, int height, bool reheatIfRunning) {
    const int clampedW = std::clamp(width, FixedOutlineGrid::MIN_DIMENSION, FixedOutlineGrid::MAX_DIMENSION);
    const int clampedH = std::clamp(height, FixedOutlineGrid::MIN_DIMENSION, FixedOutlineGrid::MAX_DIMENSION);

    const bool running = isOptimizing();
    sa.setGridDimensionsThreadSafe(clampedW, clampedH, reheatIfRunning && running);
    if (!running) {
        sa.syncState(nodes, routedNets, &nets);
    }
    routingDirty = true;
}


} // namespace OptimizerHelpers
