#!/usr/bin/env bash
cd "$(dirname "$0")"
mkdir -p build
[ -f build/sqlite3.o ] || { echo "Compiling SQLite (first run only)..."; gcc -O2 -c third_party/sqlite3.c -o build/sqlite3.o || exit 1; }
echo "Compiling NL2SQL..."
g++ -std=c++17 -O2 -Ithird_party src/*.cpp build/sqlite3.o -o build/nl2sql -lpthread -ldl || exit 1
echo "Open http://localhost:8080"
./build/nl2sql
