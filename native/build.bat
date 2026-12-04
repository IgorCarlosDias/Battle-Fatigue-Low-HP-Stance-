@echo off
setlocal
g++ -O2 -shared -std=c++17 -static -static-libgcc -static-libstdc++ ^
    -Wall -Wextra -Wno-unused-parameter ^
    "%~dp0BattleFatigue.cpp" ^
    -o "%~dp0BattleFatigue.asi" ^
    -lpsapi -lgdi32 -luser32
if %errorlevel% neq 0 exit /b %errorlevel%
echo Built: %~dp0BattleFatigue.asi
