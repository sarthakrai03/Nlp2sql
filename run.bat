@echo off
cd /d "%~dp0"
where g++ >nul 2>nul
if errorlevel 1 (
  echo g++ not found. Install MinGW-w64 ^(MSYS2 or winlibs^) and add its bin folder to PATH.
  pause
  exit /b 1
)
if not exist build mkdir build
if not exist build\sqlite3.o (
  echo Compiling SQLite - first run only, about 30 seconds...
  gcc -O2 -c third_party\sqlite3.c -o build\sqlite3.o
  if errorlevel 1 ( pause & exit /b 1 )
)
echo Compiling NL2SQL - about a minute...
g++ -std=c++17 -O2 -Ithird_party src\*.cpp build\sqlite3.o -o build\nl2sql.exe -static -lws2_32 -lwsock32
if errorlevel 1 ( pause & exit /b 1 )
echo Starting server. The browser opens by itself. Keep this window open.
build\nl2sql.exe
pause
