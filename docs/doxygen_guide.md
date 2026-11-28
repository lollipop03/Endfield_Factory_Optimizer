# Doxygen Documentation Guide

This document explains how to generate and view the API documentation for Endfield Factory Optimizer.

## Prerequisites

### Ubuntu/Debian
```bash
sudo apt-get update
sudo apt-get install doxygen graphviz
```

### macOS
```bash
brew install doxygen graphviz
```

### Windows
Download and install from:
- Doxygen: https://www.doxygen.nl/download.html
- Graphviz: https://graphviz.org/download/

## Generating Documentation

### Quick Start
Simply run the provided script from the repository root:
```bash
npm run docs:generate
# or: ./docs/generate_docs.sh
```

### Manual Generation
Alternatively, run Doxygen directly:
```bash
doxygen docs/Doxyfile
```

## Viewing Documentation

The generated documentation will be in `docs/doxygen/html/`.

### Option 1: Open in Browser
Simply open the file in your browser:
```bash
# Linux
xdg-open docs/doxygen/html/index.html

# macOS
open docs/doxygen/html/index.html

# Windows
start docs/doxygen/html/index.html
```

### Option 2: Local Web Server
For better browsing experience:
```bash
cd docs/doxygen/html
python3 -m http.server 8000
```
Then open http://localhost:8000 in your browser.

## Documentation Structure

The Doxygen documentation includes:

### 1. **File Documentation**
- Every source file (`.h`, `.cpp`) has a `@file` comment describing its purpose
- Files are organized under `engine/src/` by directory: `core/`, `optimizer/`, `cli/`, `wasm/`, and `native-gui/`

### 2. **Class/Struct Documentation**
- `FacilityNode` - Factory building representation
- `LogicNet` - Connection between facilities
- `CompactorSA` - Single-threaded Simulated Annealing
- `CompactorMT` - Multi-threaded Simulated Annealing
- `CompactorLP` - Linear Programming compaction
- `Router` - A* pathfinding
- `AppWindow` - GUI window manager
- `ImGuiLayer` - UI controls

### 3. **Function Documentation**
All public functions are documented with:
- `@brief` - Short description
- `@param` - Parameter descriptions
- `@return` - Return value description

### 4. **Namespaces**
- `CLI` - Command-line interface
- `GUI` - Graphical interface
- `Headless` - Headless runner
- `OptimizerGeometry` - Shared constraint geometry helpers
- `OptimizerHelpers` - State and session utilities

### 5. **Call Graphs & Diagrams**
If Graphviz is installed, the documentation includes:
- Class inheritance diagrams
- Collaboration diagrams
- Include dependency graphs
- Directory structure graphs

## Configuration

Documentation settings are in `docs/Doxyfile`. Key options:

- **PROJECT_NAME**: Endfield Factory Optimizer
- **OUTPUT_DIRECTORY**: docs/doxygen
- **EXTRACT_ALL**: YES (documents all members)
- **SOURCE_BROWSER**: YES (includes source code)
- **GENERATE_TREEVIEW**: YES (side navigation)
- **JAVADOC_AUTOBRIEF**: YES (first sentence is brief description)

## Customizing Documentation

### Adding Comments to New Code

#### File Header
```cpp
/**
 * @file MyClass.h
 * @brief Short description of file purpose
 */
```

#### Class/Struct
```cpp
/**
 * @brief Short description of the class
 * 
 * Detailed description can span multiple lines.
 */
class MyClass {
    // ...
};
```

#### Functions
```cpp
/**
 * @brief Short description
 * @param arg1 Description of first parameter
 * @param arg2 Description of second parameter
 * @return Description of return value
 */
int myFunction(int arg1, bool arg2);
```

#### Member Variables
```cpp
/// Short description of member variable
int memberVar;
```

## Troubleshooting

### "Doxygen not found"
Install Doxygen using the commands in Prerequisites section above.

### "Dot not found" warnings
Install Graphviz to enable diagram generation.

### Empty documentation
Ensure source files contain `/**` style comments (not `//` or `/*`).

### Missing files
Check `INPUT` and `EXCLUDE` patterns in Doxyfile.

## Updating Documentation

After making code changes:
1. Add/update Doxygen comments
2. Run `npm run docs:generate` (or `./docs/generate_docs.sh`)
3. Review generated docs in browser
4. Commit code changes (docs/doxygen/ is gitignored)

## Further Reading

- Doxygen Manual: https://www.doxygen.nl/manual/
- Comment Style Guide: https://www.doxygen.nl/manual/docblocks.html
- Special Commands: https://www.doxygen.nl/manual/commands.html
