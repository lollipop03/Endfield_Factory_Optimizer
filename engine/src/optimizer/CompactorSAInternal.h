/**
 * @file CompactorSAInternal.h
 * @brief Internal shared route-metric aggregation helper for CompactorSA translation units.
 */
#pragma once

#include "optimizer/Router.h"
#include <vector>

namespace CompactorSADetail {

inline void computeRouteMetrics(const std::vector<RoutedNet>& routes,
                                int totalNets,
                                int& outUnrouted,
                                int& outBends) {
    outUnrouted = 0;
    outBends = 0;

    for (const auto& route : routes) {
        if (route.success) {
            outBends += route.bends;
        } else {
            ++outUnrouted;
        }
    }

    if (static_cast<int>(routes.size()) < totalNets) {
        outUnrouted += totalNets - static_cast<int>(routes.size());
    }
    if (outUnrouted > totalNets) {
        outUnrouted = totalNets;
    }
}

} // namespace CompactorSADetail
