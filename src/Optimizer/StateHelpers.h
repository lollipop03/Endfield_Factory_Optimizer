#pragma once

#include "CompactorSA.h"
#include "FixedOutlineGrid.h"
#include "Core/BlueprintParser.h"
#include "Core/LogicNet.h"
#include <vector>

namespace OptimizerHelpers {

BlueprintParser::LayoutStats makeStatsFromState(const CompactorSA::LayoutState& state);

int calcOverlapAreaForNodes(const std::vector<FacilityNode>& nodes);

bool reconcileBestValidState(CompactorSA& sa,
                             FixedOutlineGrid& grid,
                             const std::vector<LogicNet>& nets,
                             bool enableDynamicPorts);

void ensureBestValidState(CompactorSA& sa,
                          FixedOutlineGrid& grid,
                          const std::vector<LogicNet>& nets,
                          bool enableDynamicPorts);

BlueprintParser::OptimizerStateMetadata makeOptimizerStateMetadata(const CompactorSA& sa);

} // namespace OptimizerHelpers
