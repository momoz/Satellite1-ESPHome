#!/bin/sh
# Tests of the firmware's plain C++ parts, on the Mac.
set -e
cd "$(dirname "$0")/.."
mkdir -p .work
c++ -std=c++20 -O2 -Wall -Wextra -fsanitize=undefined tests/host/test_playback.cpp -o .work/test_playback
.work/test_playback
