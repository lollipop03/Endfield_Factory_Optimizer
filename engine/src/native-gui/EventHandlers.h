/** @file EventHandlers.h - GUI event processing for user interactions. */
#pragma once

#include "core/FacilityNode.h"
#include "core/LogicNet.h"
#include "native-gui/AppWindow.h"
#include <vector>

/**
 * @namespace GUIHandlers
 * @brief Handlers for GUI interaction events (connections, deletions, rotations)
 */
namespace GUIHandlers {

/**
 * @brief Processes a user request to create a connection between two facilities
 * @param nodes Vector of facility nodes (modified if connection is valid)
 * @param nets Vector of logic nets (new net added if connection created)
 * @param req Connection request from user interaction
 * @return true if a connection was successfully created, false otherwise
 */
bool processConnectionRequest(std::vector<FacilityNode>& nodes,
                              std::vector<LogicNet>& nets,
                              AppWindow::ConnectRequest& req);

/**
 * @brief Processes a user request to delete a connection between facilities
 * @param nodes Vector of facility nodes (for validation)
 * @param nets Vector of logic nets (modified to remove net if found)
 * @param req Delete request from user interaction
 * @return true if a connection was successfully deleted, false otherwise
 */
bool processDeleteRequest(std::vector<FacilityNode>& nodes,
                          std::vector<LogicNet>& nets,
                          AppWindow::DeleteRequest& req);

/**
 * @brief Processes a user request to rotate a facility 90 degrees clockwise
 * @param nodes Vector of facility nodes (modified to rotate target node)
 * @param req Rotate request from user interaction
 * @return true if a facility was successfully rotated, false otherwise
 */
bool processRotateRequest(std::vector<FacilityNode>& nodes,
                          AppWindow::RotateRequest& req);

} // namespace GUIHandlers
