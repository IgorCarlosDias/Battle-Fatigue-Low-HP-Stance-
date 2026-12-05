@echo off
setlocal
set MH=%~dp0third_party\minhook
set IM=%~dp0third_party\imgui

gcc -O2 -c -I"%MH%\include" "%MH%\src\buffer.c" -o "%~dp0mh_buffer.o"
gcc -O2 -c -I"%MH%\include" "%MH%\src\hook.c" -o "%~dp0mh_hook.o"
gcc -O2 -c -I"%MH%\include" "%MH%\src\trampoline.c" -o "%~dp0mh_tramp.o"
gcc -O2 -c -I"%MH%\include" "%MH%\src\hde\hde64.c" -o "%~dp0mh_hde64.o"

g++ -O2 -DNDEBUG -std=c++17 -c -I"%IM%" -I"%IM%\backends" "%IM%\imgui.cpp" -o "%~dp0im_core.o"
g++ -O2 -DNDEBUG -std=c++17 -c -I"%IM%" -I"%IM%\backends" "%IM%\imgui_draw.cpp" -o "%~dp0im_draw.o"
g++ -O2 -DNDEBUG -std=c++17 -c -I"%IM%" -I"%IM%\backends" "%IM%\imgui_tables.cpp" -o "%~dp0im_tables.o"
g++ -O2 -DNDEBUG -std=c++17 -c -I"%IM%" -I"%IM%\backends" "%IM%\imgui_widgets.cpp" -o "%~dp0im_widgets.o"
g++ -O2 -DNDEBUG -std=c++17 -c -I"%IM%" -I"%IM%\backends" "%IM%\backends\imgui_impl_win32.cpp" -o "%~dp0im_win32.o"
g++ -O2 -DNDEBUG -std=c++17 -c -I"%IM%" -I"%IM%\backends" "%IM%\backends\imgui_impl_dx12.cpp" -o "%~dp0im_dx12.o"

g++ -O2 -DNDEBUG -shared -std=c++17 -static -static-libgcc -static-libstdc++ ^
    -Wall -Wextra -Werror -Wno-unused-parameter ^
    -I"%MH%\include" -I"%IM%" -I"%IM%\backends" ^
    "%~dp0BattleFatigue.cpp" ^
    "%~dp0mh_buffer.o" "%~dp0mh_hook.o" "%~dp0mh_tramp.o" "%~dp0mh_hde64.o" ^
    "%~dp0im_core.o" "%~dp0im_draw.o" "%~dp0im_tables.o" "%~dp0im_widgets.o" "%~dp0im_win32.o" "%~dp0im_dx12.o" ^
    -o "%~dp0BattleFatigue.asi" ^
    -lpsapi -luser32 -lgdi32 -ld3d12 -ldxgi -ld3dcompiler -ldwmapi
if %errorlevel% neq 0 exit /b %errorlevel%
del /q "%~dp0mh_*.o" "%~dp0im_*.o"
echo Built: %~dp0BattleFatigue.asi
