/** @file CompactorLP.cpp - Iterative 1D constraint-based layout compaction. */
#include "optimizer/CompactorLP.h"
#include "core/Debug.h"
#include <algorithm>
#include <queue>

bool CompactorLP::areConnected(const FacilityNode& a, const FacilityNode& b, const std::vector<LogicNet>& nets) {
    for (const auto& net : nets) {
        if ((net.srcId == a.id && net.dstId == b.id) ||
            (net.srcId == b.id && net.dstId == a.id)) return true;
    }
    return false;
}

bool CompactorLP::compact1D(std::vector<FacilityNode>& nodes, const std::vector<LogicNet>& nets, bool isXAxis) {
    int n = (int)nodes.size();
    if (n == 0) return false;

    DEBUG_LOG("LP", "Starting 1D compaction (" << (isXAxis ? "X-axis" : "Y-axis") << ") for " << n << " nodes");

    std::vector<std::vector<std::pair<int, int>>> adj(n);
    std::vector<int> indegree(n, 0);

    int constraints = 0;
    for (int i = 0; i < n; i++) {
        for (int j = 0; j < n; j++) {
            if (i == j) continue;
            
            bool connected = areConnected(nodes[i], nodes[j], nets);
            int gap = 0;
            if (connected && !allowsDirectIOAttachment(nodes[i].typeId, nodes[j].typeId)) {
                gap = 1;
            }

            if (isXAxis) {
                // Check Y-overlap
                int ay1 = nodes[i].y;
                int ay2 = nodes[i].y + nodes[i].getH();
                int by1 = nodes[j].y;
                int by2 = nodes[j].y + nodes[j].getH();
                
                if (std::max(ay1, by1) < std::min(ay2, by2)) {
                    // Overlap in Y. Order them in X.
                    if (nodes[i].x + nodes[i].getW() <= nodes[j].x) {
                        adj[i].emplace_back(j, nodes[i].getW() + gap);
                        indegree[j]++;
                        constraints++;
                    }
                }
            } else {
                // Check X-overlap
                int ax1 = nodes[i].x;
                int ax2 = nodes[i].x + nodes[i].getW();
                int bx1 = nodes[j].x;
                int bx2 = nodes[j].x + nodes[j].getW();
                
                if (std::max(ax1, bx1) < std::min(ax2, bx2)) {
                    // Overlap in X. Order them in Y.
                    if (nodes[i].y + nodes[i].getH() <= nodes[j].y) {
                        adj[i].emplace_back(j, nodes[i].getH() + gap);
                        indegree[j]++;
                        constraints++;
                    }
                }
            }
        }
    }

    DEBUG_LOG("LP", "Generated " << constraints << " constraints");

    // Longest path from virtual source (0)
    std::vector<int> pos(n, 0); 
    std::queue<int> q;
    
    for (int i = 0; i < n; i++) {
        if (indegree[i] == 0) q.push(i);
    }

    while (!q.empty()) {
        int u = q.front();
        q.pop();

        for (const auto& edge : adj[u]) {
            int to = edge.first;
            int weight = edge.second;
            if (pos[u] + weight > pos[to]) {
                pos[to] = pos[u] + weight;
            }
            indegree[to]--;
            if (indegree[to] == 0) {
                q.push(to);
            }
        }
    }

    bool changed = false;
    int moved = 0;
    for (int i = 0; i < n; i++) {
        if (isXAxis) {
            if (nodes[i].x != pos[i]) {
                nodes[i].x = pos[i];
                nodes[i].invalidatePortCache();
                changed = true;
                moved++;
            }
        } else {
            if (nodes[i].y != pos[i]) {
                nodes[i].y = pos[i];
                nodes[i].invalidatePortCache();
                changed = true;
                moved++;
            }
        }
    }
    
    DEBUG_LOG("LP", "Compaction " << (changed ? "CHANGED" : "CONVERGED") << " | Nodes moved: " << moved);
    
    return changed;
}

void CompactorLP::compact(std::vector<FacilityNode>& nodes, const std::vector<LogicNet>& nets) {
    DEBUG_LOG("LP", "Starting LP compaction with " << nodes.size() << " nodes");
    
    int max_iters = 10;
    for (int i = 0; i < max_iters; i++) {
        DEBUG_LOG("LP", "Iteration " << (i + 1) << " / " << max_iters);
        bool cx = compact1D(nodes, nets, true);
        bool cy = compact1D(nodes, nets, false);
        if (!cx && !cy) {
            DEBUG_LOG("LP", "LP compaction converged after " << (i + 1) << " iterations");
            break;
        }
    }
    
    DEBUG_LOG("LP", "LP compaction complete");
}
