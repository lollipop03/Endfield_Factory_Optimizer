/**
 * @file HeadlessRunner.h
 * @brief Entry point declaration for headless CLI optimization mode.
 */
#pragma once

#include "cli/Arguments.h"

namespace Headless {

/**
 * @brief Runs the optimizer in headless (no GUI) mode.
 * 
 * Loads a layout from file, runs simulated annealing optimization,
 * optionally applies LP compaction, and saves the result.
 * 
 * @param args Validated command-line arguments
 * @return 0 on success, 1 on error
 */
int run(const CLI::Arguments& args);

} // namespace Headless
