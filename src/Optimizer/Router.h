#pragma once
#include "../Core/FacilityNode.h"
#include "../Core/LogicNet.h"
#include <vector>
#include <unordered_map>
#include <list>
#include <optional>

/** @brief Stores the result of a single A* orthogonal path. */
struct RoutedNet {
    int netIdx;
    std::vector<Port> path;
    bool success;
    int length = 0;
    int bends = 0;
    int intersections = 0;
    int srcPortIdx = -1;
    int dstPortIdx = -1;
};

/** @brief Cache key for route results based on net and endpoint configurations. */
struct RouteCacheKey {
    int netIdx;
    int srcX, srcY, srcRot;
    int dstX, dstY, dstRot;
    int srcPortIdx;
    int dstPortIdx;
    int gridW;
    int gridH;
    
    bool operator==(const RouteCacheKey& other) const {
        return netIdx == other.netIdx &&
               srcX == other.srcX && srcY == other.srcY && srcRot == other.srcRot &&
               dstX == other.dstX && dstY == other.dstY && dstRot == other.dstRot &&
               srcPortIdx == other.srcPortIdx && dstPortIdx == other.dstPortIdx &&
               gridW == other.gridW && gridH == other.gridH;
    }
};

namespace std {
    template<>
    struct hash<RouteCacheKey> {
        size_t operator()(const RouteCacheKey& k) const {
            // Combine hashes using simple XOR with bit shifts
            size_t h1 = std::hash<int>{}(k.netIdx);
            size_t h2 = std::hash<int>{}(k.srcX);
            size_t h3 = std::hash<int>{}(k.srcY);
            size_t h4 = std::hash<int>{}(k.srcRot);
            size_t h5 = std::hash<int>{}(k.dstX);
            size_t h6 = std::hash<int>{}(k.dstY);
            size_t h7 = std::hash<int>{}(k.dstRot);
            size_t h8 = std::hash<int>{}(k.srcPortIdx);
            size_t h9 = std::hash<int>{}(k.dstPortIdx);
            size_t h10 = std::hash<int>{}(k.gridW);
            size_t h11 = std::hash<int>{}(k.gridH);
            
            return h1 ^ (h2 << 1) ^ (h3 << 2) ^ (h4 << 3) ^ 
                   (h5 << 4) ^ (h6 << 5) ^ (h7 << 6) ^
                   (h8 << 7) ^ (h9 << 8) ^ (h10 << 9) ^ (h11 << 10);
        }
    };
}

/** @brief LRU cache for route results to avoid redundant A* searches. */
class RouteCache {
private:
    std::unordered_map<RouteCacheKey, RoutedNet> cache;
    std::list<RouteCacheKey> lruList;
    std::unordered_map<RouteCacheKey, std::list<RouteCacheKey>::iterator> lruMap;
    size_t maxSize;
    
    size_t hits = 0;
    size_t misses = 0;
    
public:
    explicit RouteCache(size_t maxSize = 10000) : maxSize(maxSize) {}
    
    /** @brief Attempts to retrieve a cached route result. */
    std::optional<RoutedNet> get(const RouteCacheKey& key) {
        auto it = cache.find(key);
        if (it != cache.end()) {
            hits++;
            // Move to front of LRU list (most recently used)
            auto itLru = lruMap.find(key);
            if (itLru != lruMap.end()) {
                lruList.erase(itLru->second);
                lruList.push_front(key);
                lruMap[key] = lruList.begin();
            }
            return it->second;
        }
        misses++;
        return std::nullopt;
    }
    
    /** @brief Stores a route result in the cache with LRU eviction. */
    void put(const RouteCacheKey& key, const RoutedNet& result) {
        // If key exists, update and move to front
        auto it = cache.find(key);
        if (it != cache.end()) {
            it->second = result;
            auto itLru = lruMap.find(key);
            if (itLru != lruMap.end()) {
                lruList.erase(itLru->second);
            }
            lruList.push_front(key);
            lruMap[key] = lruList.begin();
            return;
        }
        
        // Evict LRU if at capacity
        if (cache.size() >= maxSize) {
            auto lruKey = lruList.back();
            lruList.pop_back();
            lruMap.erase(lruKey);
            cache.erase(lruKey);
        }
        
        // Insert new entry
        cache[key] = result;
        lruList.push_front(key);
        lruMap[key] = lruList.begin();
    }
    
    /** @brief Invalidates all cached routes for a specific net. */
    void invalidateNet(int netIdx) {
        auto it = cache.begin();
        while (it != cache.end()) {
            if (it->first.netIdx == netIdx) {
                auto itLru = lruMap.find(it->first);
                if (itLru != lruMap.end()) {
                    lruList.erase(itLru->second);
                    lruMap.erase(itLru);
                }
                it = cache.erase(it);
            } else {
                ++it;
            }
        }
    }
    
    /** @brief Clears all cached routes. */
    void clear() {
        cache.clear();
        lruList.clear();
        lruMap.clear();
        hits = 0;
        misses = 0;
    }
    
    /** @brief Returns current cache size. */
    size_t size() const { return cache.size(); }
    
    /** @brief Returns cache hit count. */
    size_t getHits() const { return hits; }
    
    /** @brief Returns cache miss count. */
    size_t getMisses() const { return misses; }
    
    /** @brief Returns cache hit rate (0.0 to 1.0). */
    double getHitRate() const {
        size_t total = hits + misses;
        return total > 0 ? static_cast<double>(hits) / total : 0.0;
    }
};

/** @brief Global A* pathfinder for orthogonal conveyor belt routing. */
class Router {
public:
    /**
     * @brief Routes all connections in the layout, avoiding buildings
     * @param nodes Vector of facility nodes to route between
     * @param nets Logic nets defining source-destination connections
     * @param gridW Grid width in cells
     * @param gridH Grid height in cells
     * @param bendWeight Penalty weight for path bends (default: 10.0)
     * @param intersectWeight Penalty weight for belt intersections (default: 20.0)
     * @param enableDynamicPorts Allow dynamic port selection optimization (default: true)
     * @param cache Optional route cache for performance (default: nullptr)
     * @return Vector of routed nets with success status and path details
     */
    [[nodiscard]] static std::vector<RoutedNet> routeAll(const std::vector<FacilityNode>& nodes, 
                                           const std::vector<LogicNet>& nets, 
                                           int gridW, int gridH,
                                           float bendWeight = 10.0f,
                                           float intersectWeight = 20.0f,
                                           bool enableDynamicPorts = true,
                                           RouteCache* cache = nullptr);
};
