#pragma once
#include <string>

/**
 * @brief Represents a logical connection (conveyor/pipe) between two facilities.
 */
struct LogicNet {
    /** @brief Source facility node ID. */
    int srcId = -1;
    /** @brief Destination facility node ID. */
    int dstId = -1;
    /** @brief The ID of the item flowing through the net. */
    std::string itemId;
};
