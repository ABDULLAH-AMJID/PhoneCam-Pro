#!/bin/bash
# PhoneCam Pro — macOS Installer
# Run with: sudo bash install_mac.sh

set -e

echo ""
echo "============================================================"
echo "  PhoneCam Pro — macOS Installation"
echo "============================================================"
echo ""

# Check root
if [ "$EUID" -ne 0 ]; then
    echo "[ERROR] Please run as root: sudo bash install_mac.sh"
    exit 1
fi

# Check Xcode tools
if ! command -v clang++ &>/dev/null; then
    echo "[1/4] Installing Xcode Command Line Tools..."
    xcode-select --install
    echo "      After install completes, re-run this script."
    exit 0
fi
echo "[1/4] Xcode tools found."

# Check cmake
if ! command -v cmake &>/dev/null; then
    echo "[2/4] cmake not found."
    echo "      Install with: brew install cmake"
    echo "      Then re-run: sudo bash install_mac.sh"
    exit 1
fi
echo "[2/4] cmake found."

# Install Python packages
echo "[3/4] Installing Python packages..."
pip3 install flask flask-socketio opencv-python numpy pillow eventlet --quiet
echo "[3/4] Python packages installed."

# Build + install DAL plugin
echo "[4/4] Building and installing virtual camera plugin..."
cd "$(dirname "$0")/driver_mac"
mkdir -p build && cd build
cmake .. -DCMAKE_BUILD_TYPE=Release 2>&1 | tail -5
make -j$(sysctl -n hw.ncpu) 2>&1 | tail -10
make install

echo ""
echo "============================================================"
echo "  Installation complete!"
echo "============================================================"
echo ""
echo "  'PhoneCam Pro Virtual Camera' is now available system-wide."
echo "  You may need to restart Teams/Zoom for it to appear."
echo ""
echo "  Start the server:"
echo "    python3 src/server.py"
echo ""
