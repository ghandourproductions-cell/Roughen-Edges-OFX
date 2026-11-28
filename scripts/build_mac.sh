#!/bin/bash
# Build a universal (Apple Silicon + Intel) bundle and install it for DaVinci Resolve.
# Needs: Xcode Command Line Tools (xcode-select --install) and CMake (brew install cmake).
set -euo pipefail
cd "$(dirname "$0")/.."
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --parallel
codesign --force --sign - build/RoughenEdges.ofx.bundle/Contents/MacOS/RoughenEdges.ofx
echo "Installing to /Library/OFX/Plugins (asks for your password)..."
sudo mkdir -p /Library/OFX/Plugins
sudo rm -rf /Library/OFX/Plugins/RoughenEdges.ofx.bundle
sudo cp -R build/RoughenEdges.ofx.bundle /Library/OFX/Plugins/
echo "Done. Restart DaVinci Resolve."
