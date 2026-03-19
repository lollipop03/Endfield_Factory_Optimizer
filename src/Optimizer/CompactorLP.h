#pragma once

#include "../Core/FacilityNode.h"
#include "../Core/LogicNet.h"
#include <vector>

/** @brief Experimental 1D Linear Programming (LP) compaction engine. */
class CompactorLP {
public:
    /** @brief Squeezes nodes toward (0,0) based on AABB constraints. */
    static void compact(std::vector<FacilityNode>& nodes, const std::vector<LogicNet>& nets);

private:
    static bool compact1D(std::vector<FacilityNode>& nodes, const std::vector<LogicNet>& nets, bool isXAxis);
    static bool areConnected(const FacilityNode& a, const FacilityNode& b, const std::vector<LogicNet>& nets);
};
