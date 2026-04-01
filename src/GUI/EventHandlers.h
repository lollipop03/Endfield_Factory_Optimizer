#pragma once

#include "Core/FacilityNode.h"
#include "Core/LogicNet.h"
#include "AppWindow.h"
#include <vector>

namespace GUIHandlers {

bool processConnectionRequest(std::vector<FacilityNode>& nodes,
                              std::vector<LogicNet>& nets,
                              AppWindow::ConnectRequest& req);

bool processDeleteRequest(std::vector<FacilityNode>& nodes,
                          std::vector<LogicNet>& nets,
                          AppWindow::DeleteRequest& req);

bool processRotateRequest(std::vector<FacilityNode>& nodes,
                          AppWindow::RotateRequest& req);

} // namespace GUIHandlers
