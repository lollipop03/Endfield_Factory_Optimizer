#pragma once
#include <string>

struct LogicNet {
    int srcId = -1;   // source facility node id
    int dstId = -1;   // destination facility node id
    std::string itemId; // the item being transported
};
