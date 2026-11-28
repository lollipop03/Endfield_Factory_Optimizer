/**
 * @file LogicNet.h
 * @brief Directed logical connection model between facility output and input ports.
 */
#pragma once
#include "core/GameData.h"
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
    /** @brief Specific output port index on source node (-1 for auto). */
    int srcPortIdx = -1;
    /** @brief Specific input port index on destination node (-1 for auto). */
    int dstPortIdx = -1;
    /** @brief Transport medium for this connection (Conveyor belt vs Water/Fluid pipe). */
    TransportKind transport = TransportKind::Conveyor;
};
