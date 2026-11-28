/**
 * @file EventHandlers.cpp
 * @brief GUI event handler implementations for facility interactions
 */

#include "native-gui/EventHandlers.h"
#include "core/GameData.h"
#include <algorithm>

namespace GUIHandlers {

bool processConnectionRequest(std::vector<FacilityNode>& nodes,
                              std::vector<LogicNet>& nets,
                              AppWindow::ConnectRequest& req) {
    if (!req.active()) return false;

    int sIdx = req.srcNodeIdx;
    int dIdx = req.dstNodeIdx;
    int sPort = req.srcPortIdx;
    int dPort = req.dstPortIdx;
    req.clear();

    if (sIdx >= 0 && sIdx < (int)nodes.size() && dIdx >= 0 && dIdx < (int)nodes.size() && sIdx != dIdx) {
        int sId = nodes[sIdx].id;
        int dId = nodes[dIdx].id;
        bool exists = false;
        for (const auto& net : nets) {
            // Prevent multiple routes from using the exact same physical port index
            if ((net.srcId == sId && net.srcPortIdx == sPort) ||
                (net.dstId == dId && net.dstPortIdx == dPort)) { 
                exists = true; 
                break; 
            }
        }
        if (!exists) {
            LogicNet newNet;
            newNet.srcId = sId;
            newNet.dstId = dId;
            newNet.srcPortIdx = sPort;
            newNet.dstPortIdx = dPort;
            newNet.itemId = "manual_link";
            
            const auto* srcRecipe = GameData::instance().getRecipe(nodes[sIdx].recipeId);
            const auto* dstRecipe = GameData::instance().getRecipe(nodes[dIdx].recipeId);
            if (srcRecipe && dstRecipe) {
                for (const auto& out : srcRecipe->outputs) {
                    bool found = false;
                    for (const auto& in : dstRecipe->inputs) {
                        if (in.itemId == out.itemId) {
                            newNet.itemId = out.itemId;
                            found = true; break;
                        }
                    }
                    if (found) break;
                }
            }
            
            nets.push_back(newNet);
            nodes[sIdx].connectedNodeIds.push_back(dId);
            nodes[dIdx].connectedNodeIds.push_back(sId);
            return true;
        }
    }
    return false;
}

bool processDeleteRequest(std::vector<FacilityNode>& nodes,
                          std::vector<LogicNet>& nets,
                          AppWindow::DeleteRequest& req) {
    if (!req.active()) return false;

    int nIdx = req.nodeIdx;
    int pIdx = req.portIdx;
    bool isOut = req.isOutput;
    req.clear();

    if (nIdx >= 0 && nIdx < (int)nodes.size()) {
        int facId = nodes[nIdx].id;
        std::vector<LogicNet> toDelete;
        
        auto it = std::remove_if(nets.begin(), nets.end(), [&](const LogicNet& net) {
            bool match = isOut ? (net.srcId == facId && net.srcPortIdx == pIdx) 
                               : (net.dstId == facId && net.dstPortIdx == pIdx);
            if (match) toDelete.push_back(net);
            return match;
        });
        
        if (it != nets.end()) {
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
            return true;
        }
    }
    return false;
}

bool processRotateRequest(std::vector<FacilityNode>& nodes,
                          AppWindow::RotateRequest& req) {
    if (!req.active()) return false;

    int nIdx = req.nodeIdx;
    req.clear();

    if (nIdx >= 0 && nIdx < (int)nodes.size()) {
        nodes[nIdx].rotation = (nodes[nIdx].rotation + 90) % 360;
        nodes[nIdx].invalidatePortCache();
        return true;
    }
    return false;
}

} // namespace GUIHandlers
