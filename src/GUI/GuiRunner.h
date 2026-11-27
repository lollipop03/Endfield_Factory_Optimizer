#pragma once

#include "CLI/Arguments.h"

namespace GUI {

/**
 * @brief Runs the graphical user interface mode
 * @param args Validated command-line arguments used to initialize GUI defaults/state
 * @return Exit code (0 for success)
 */
int run(const CLI::Arguments& args = CLI::Arguments{});

} // namespace GUI
