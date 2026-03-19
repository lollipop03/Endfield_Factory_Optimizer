#pragma once
#include "../Core/FacilityNode.h"
#include "../Core/LogicNet.h"
#include <vector>

struct RoutedNet {
    int netIdx;
    std::vector<Port> path;
    bool success;
};

class Router {
public:
    static std::vector<RoutedNet> routeAll(const std::vector<FacilityNode>& nodes, 
                                           const std::vector<LogicNet>& nets, 
                                           int gridW, int gridH);
};
