#!/bin/bash
# The plugin in the real libobs on Linux, with a pretend phone.
# Needs: g++ libobs-dev libavcodec-dev xvfb ffmpeg python3 (and build/scrcpy from build.sh)
set -e
cd "$(dirname "$0")/.."
mkdir -p build/linux && cp -r data build/linux/
cp build/scrcpy/*/scrcpy-server build/linux/data/
F="$(pkg-config --cflags libobs libavcodec)"
g++ -std=c++17 -O2 -Wall -Wextra -fPIC -shared $F src/*.cpp -o build/linux/M1RR0R.so -lobs -lavcodec -lavutil -lpthread
g++ -std=c++17 -O1 $F tests/host.cpp -o build/linux/host -lobs
xvfb-run -a python3 tests/run.py build/linux/host libobs-opengl "$PWD/build/linux/M1RR0R.so" "$PWD/build/linux/data" de-DE
