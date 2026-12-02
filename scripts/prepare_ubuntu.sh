#!/usr/bin/env bash
# Optional root install (the preferred no-root path is bootstrap_qt5_local.sh).
set -euo pipefail

sudo apt-get update
sudo apt-get install -y \
    build-essential cmake ninja-build \
    qtbase5-dev qtbase5-dev-tools qt5-qmake qt5-qmake-bin \
    libqt5svg5-dev libqt5concurrent5t64 \
    libantlr3c-dev libantlr3c-3.4-0
