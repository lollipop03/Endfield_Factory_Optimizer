#!/bin/bash
# Generate Doxygen documentation for Endfield Factory Optimizer

set -e

echo "=== Endfield Factory Optimizer - Doxygen Documentation Generator ==="
echo ""

# Check if Doxygen is installed
if ! command -v doxygen &> /dev/null; then
    echo "ERROR: Doxygen is not installed"
    echo ""
    echo "To install Doxygen on Ubuntu/Debian:"
    echo "  sudo apt-get update"
    echo "  sudo apt-get install doxygen graphviz"
    echo ""
    echo "To install Doxygen on macOS:"
    echo "  brew install doxygen graphviz"
    echo ""
    exit 1
fi

# Display Doxygen version
echo "Doxygen version: $(doxygen --version)"
echo ""

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$REPO_ROOT"

# Generate documentation
echo "Generating documentation..."
doxygen docs/Doxyfile

# Check if generation was successful
if [ -d "docs/doxygen/html" ]; then
    echo ""
    echo "✓ Documentation generated successfully!"
    echo ""
    echo "Output location: docs/doxygen/html/"
    echo ""
    echo "To view the documentation:"
    echo "  Open docs/doxygen/html/index.html in your web browser"
    echo ""
    echo "Or use a local server:"
    echo "  cd docs/doxygen/html && python3 -m http.server 8000"
    echo "  Then open http://localhost:8000 in your browser"
else
    echo ""
    echo "✗ Documentation generation failed"
    exit 1
fi
