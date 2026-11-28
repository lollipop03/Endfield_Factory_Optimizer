/**
 * @file GuiRunner.h
 * @brief Entry point declaration for native Raylib/ImGui interactive mode.
 */
#pragma once

#include "cli/Arguments.h"

namespace GUI {

/**
 * @brief Runs the graphical user interface mode
 * @param args Validated command-line arguments used to initialize GUI defaults/state
 * @return Exit code (0 for success)
 */
int run(const CLI::Arguments& args = CLI::Arguments{});

} // namespace GUI
