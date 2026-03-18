#pragma once

#include "../Core/FacilityNode.h"
#include "../Core/LogicNet.h"
#include <vector>

class CompactorLP {
public:
    // Run LP compaction for X and Y iteratively until no changes occur
    static void compact(std::vector<FacilityNode>& nodes, const std::vector<LogicNet>& nets);

private:
    static bool compact1D(std::vector<FacilityNode>& nodes, const std::vector<LogicNet>& nets, bool isXAxis);
    static bool areConnected(const FacilityNode& a, const FacilityNode& b, const std::vector<LogicNet>& nets);
};
