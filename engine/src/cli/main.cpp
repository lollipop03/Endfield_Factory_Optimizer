/**
 * @file main.cpp
 * @brief Application entry point for Endfield Factory Optimizer
 * 
 * Parses command-line arguments, initializes game data singleton,
 * and launches either GUI mode or headless optimization mode.
 */

#include "core/GameData.h"
#include "core/Debug.h"
#include "cli/Arguments.h"
#include "cli/HeadlessRunner.h"
#ifdef BUILD_NATIVE_GUI
#include "native-gui/GuiRunner.h"
#else
#include <iostream>
#endif

/**
 * @brief Main entry point
 * @param argc Argument count
 * @param argv Argument values
 * @return Exit code (0 = success)
 */
int main(int argc, char* argv[]) {
    const CLI::Arguments cliArgs = CLI::parseArguments(argc, argv);
    
    if (cliArgs.showHelp) {
        CLI::printHelp();
        return 0;
    }

    if (cliArgs.debugOutput) {
        Debug::setOutputEnabled(true);
    }
    
    // Initialize game data singleton
    GameData::instance();
    
    // Run in headless or GUI mode
    if (cliArgs.headless) {
        return Headless::run(cliArgs);
    }
    
#ifdef BUILD_NATIVE_GUI
    return GUI::run(cliArgs);
#else
    std::cerr << "Error: Native GUI support was disabled at build time (BUILD_NATIVE_GUI=OFF).\n"
              << "Run with --headless for CLI mode, or rebuild with -DBUILD_NATIVE_GUI=ON.\n";
    return 1;
#endif
}
