#!/bin/bash
# Kiểm thử luật vi phạm và vạch ảo bằng box giả lập, chạy trên PC, không cần board
set -e
cd "$(dirname "$0")/.."
TMP=$(mktemp -d); trap 'rm -rf "$TMP"' EXIT
g++ -std=c++14 -Isrc tests/test_rules.cc src/rules.cc -o "$TMP/rules" && "$TMP/rules"
g++ -std=c++14 -Isrc tests/test_tracker.cc src/tracker.cc src/rules.cc -o "$TMP/tracker" && "$TMP/tracker"
