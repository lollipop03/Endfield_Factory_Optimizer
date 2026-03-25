#pragma once
#include "../Core/FacilityNode.h"
#include "../Core/LogicNet.h"
#include <vector>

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

/** @brief Global A* pathfinder for orthogonal conveyor belt routing. */
class Router {
public:
    /** @brief Routes all connections in the layout, avoiding buildings. */
    static std::vector<RoutedNet> routeAll(const std::vector<FacilityNode>& nodes, 
                                           const std::vector<LogicNet>& nets, 
                                           int gridW, int gridH,
                                           float bendWeight = 10.0f,
                                           float intersectWeight = 20.0f,
                                           bool enableDynamicPorts = true);
};
