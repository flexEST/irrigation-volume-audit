#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
build="$(mktemp -d)"
trap 'rm -rf "$build"' EXIT HUP INT TERM
"${CXX:-c++}" -std=c++17 -O2 -pedantic -Wall -Wextra -Werror audit.cpp -o "$build/audit"
python3 tests/test_cli.py "$build/audit"
"${CXX:-c++}" -std=c++17 -O1 -g -pedantic -Wall -Wextra -Werror -fsanitize=undefined \
    -fno-sanitize-recover=undefined audit.cpp -o "$build/audit"
python3 tests/test_cli.py "$build/audit"
