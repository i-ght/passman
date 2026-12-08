#!/bin/sh
# Builds passman and the unit tests, then runs both suites.
# Usage: tests/run.sh [integration test names...]
set -e
cd "$(dirname "$0")/.."

./build.sh
mkdir -p tests/tmp
gcc -Wall -Wextra tests/unit.c $(ls src/*.c | grep -v '/code\.c$') -Iinclude -lsodium -o bin/unit

status=0
bin/unit tests/tmp || status=1
python3 -I tests/integration.py "$@" || status=1
rm -rf tests/tmp/unit-*  # unit tests leave their scratch dir for inspection on failure
exit $status
