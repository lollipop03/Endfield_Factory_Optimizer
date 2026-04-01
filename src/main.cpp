#include "Core/GameData.h"
#include "Core/Debug.h"
#include "CLI/Arguments.h"
#include "CLI/HeadlessRunner.h"
#include "GUI/GuiRunner.h"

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
    
    return GUI::run();
}
