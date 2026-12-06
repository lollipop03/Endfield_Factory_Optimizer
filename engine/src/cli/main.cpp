/**
 * @file main.cpp
 * @brief Application entry point for Endfield Factory Optimizer
 * 
 * Parses command-line arguments, initializes game data singleton,
 * and launches headless CLI optimization mode.
 */

#include "core/GameData.h"
#include "core/Debug.h"
#include "cli/Arguments.h"
#include "cli/HeadlessRunner.h"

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
    
    return Headless::run(cliArgs);
}
