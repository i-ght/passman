#!/bin/sh
set -e
cd "$(dirname "$0")"
mkdir -p bin
gcc -Wall -Wextra src/*.c -Iinclude -lsodium -o bin/passman
