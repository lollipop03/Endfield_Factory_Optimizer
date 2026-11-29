/**
 * @file Router.h
 * @brief Orthogonal A* conveyor belt router and endpoint-keyed LRU route cache.
 */
#pragma once
#include "core/FacilityNode.h"
#include "core/LogicNet.h"
#include <vector>
#include <unordered_map>
#include <list>
#include <optional>

/** @brief Stores the result of a single A* orthogonal path. */
struct RoutedNet {
    int netIdx = -1;
    std::vector<Port> path;
    bool success = false;
    int length = 0;
    int bends = 0;
    int intersections = 0;
    int srcPortIdx = -1;
    int dstPortIdx = -1;
    TransportKind transport = TransportKind::Conveyor;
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
    uint8_t transport = 0;

    bool operator==(const RouteCacheKey& other) const {
        return netIdx == other.netIdx &&
               srcX == other.srcX && srcY == other.srcY && srcRot == other.srcRot &&
               dstX == other.dstX && dstY == other.dstY && dstRot == other.dstRot &&
               srcPortIdx == other.srcPortIdx && dstPortIdx == other.dstPortIdx &&
               gridW == other.gridW && gridH == other.gridH &&
               transport == other.transport;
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
            size_t h12 = std::hash<uint8_t>{}(k.transport);

            return h1 ^ (h2 << 1) ^ (h3 << 2) ^ (h4 << 3) ^
                   (h5 << 4) ^ (h6 << 5) ^ (h7 << 6) ^
                   (h8 << 7) ^ (h9 << 8) ^ (h10 << 9) ^ (h11 << 10) ^ (h12 << 11);
        }
    };
}

/** @brief LRU cache for route results to avoid redundant A* searches. */
class RouteCache {
private:
    std::unordered_map<RouteCacheKey, RoutedNet> cache_;
    std::list<RouteCacheKey> lruList_;
    std::unordered_map<RouteCacheKey, std::list<RouteCacheKey>::iterator> lruMap_;
    size_t maxSize_;

    size_t hits_ = 0;
    size_t misses_ = 0;

public:
    explicit RouteCache(size_t maxSize = 10000) : maxSize_(maxSize) {}

    /** @brief Attempts to retrieve a cached route result. */
    std::optional<RoutedNet> get(const RouteCacheKey& key) {
        auto it = cache_.find(key);
        if (it != cache_.end()) {
            hits_++;
            // Move to front of LRU list (most recently used)
            auto itLru = lruMap_.find(key);
            if (itLru != lruMap_.end()) {
                lruList_.erase(itLru->second);
                lruList_.push_front(key);
                lruMap_[key] = lruList_.begin();
            }
            return it->second;
        }
        misses_++;
        return std::nullopt;
    }

    /** @brief Stores a route result in the cache with LRU eviction. */
    void put(const RouteCacheKey& key, const RoutedNet& result) {
        // If key exists, update and move to front
        auto it = cache_.find(key);
        if (it != cache_.end()) {
            it->second = result;
            auto itLru = lruMap_.find(key);
            if (itLru != lruMap_.end()) {
                lruList_.erase(itLru->second);
            }
            lruList_.push_front(key);
            lruMap_[key] = lruList_.begin();
            return;
        }

        // Evict LRU if at capacity
        if (cache_.size() >= maxSize_) {
            auto lruKey = lruList_.back();
            lruList_.pop_back();
            lruMap_.erase(lruKey);
            cache_.erase(lruKey);
        }

        // Insert new entry
        cache_[key] = result;
        lruList_.push_front(key);
        lruMap_[key] = lruList_.begin();
    }

    /** @brief Invalidates all cached routes for a specific net. */
    void invalidateNet(int netIdx) {
        auto it = cache_.begin();
        while (it != cache_.end()) {
            if (it->first.netIdx == netIdx) {
                auto itLru = lruMap_.find(it->first);
                if (itLru != lruMap_.end()) {
                    lruList_.erase(itLru->second);
                    lruMap_.erase(itLru);
                }
                it = cache_.erase(it);
            } else {
                ++it;
            }
        }
    }

    /** @brief Clears all cached routes. */
    void clear() {
        cache_.clear();
        lruList_.clear();
        lruMap_.clear();
        hits_ = 0;
        misses_ = 0;
    }

    /** @brief Returns current cache size. */
    [[nodiscard]] size_t size() const noexcept { return cache_.size(); }

    /** @brief Returns cache hit count. */
    [[nodiscard]] size_t getHits() const noexcept { return hits_; }

    /** @brief Returns cache miss count. */
    [[nodiscard]] size_t getMisses() const noexcept { return misses_; }

    /** @brief Returns cache hit rate (0.0 to 1.0). */
    [[nodiscard]] double getHitRate() const noexcept {
        size_t total = hits_ + misses_;
        return total > 0 ? static_cast<double>(hits_) / total : 0.0;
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
     * @param enableDynamicPorts Allow dynamic port selection optimization (default: true)
     * @param cache Optional route cache for performance (default: nullptr)
     * @return Vector of routed nets with success status and path details
     */
    [[nodiscard]] static std::vector<RoutedNet> routeAll(const std::vector<FacilityNode>& nodes, 
                                           const std::vector<LogicNet>& nets, 
                                           int gridW, int gridH,
                                           float bendWeight = 10.0f,
                                           bool enableDynamicPorts = true,
                                           RouteCache* cache = nullptr);
};
