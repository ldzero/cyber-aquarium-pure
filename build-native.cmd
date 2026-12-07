@echo off
rem 原生版构建：Win32 + C++17 + 位图字库，产物为单文件 exe（静态链接，无运行时依赖）
rem 依赖：MinGW-w64 g++（PATH 里能找到即可）
setlocal
cd /d "%~dp0"
if not exist build mkdir build

echo [1/3] 编译主程序...
rem -mwindows：GUI 子系统，双击运行不会弹出黑色控制台窗口。
rem -e mainCRTStartup：入口仍走 main()，所以 --selftest 这类命令行参数和 printf 都照旧可用。
g++ -std=c++17 -O2 -DUNICODE -D_UNICODE -fno-exceptions -fno-rtti ^
    src\main.cpp ^
    src\sim.cpp src\sim-core.cpp src\sim-fish.cpp src\sim-env.cpp ^
    src\species-json.cpp ^
    src\fb.cpp src\draw.cpp src\font.cpp src\glyphfish.cpp src\menu.cpp ^
    -o build\cyber-aquarium.exe ^
    -mwindows -e mainCRTStartup ^
    -lgdi32 -luser32 -lshell32 -static -s
if errorlevel 1 goto :fail

echo [2/3] 编译截图工具（开发用）...
g++ -std=c++17 -O2 tools-native\screenshot.cpp -o build\screenshot.exe -lgdi32 -luser32 -static -s
if errorlevel 1 goto :fail

echo [3/3] 完成
for %%F in (build\cyber-aquarium.exe) do echo     主程序 %%~zF 字节
echo.
echo 直接双击 build\cyber-aquarium.exe，或命令行参数：
echo   --selftest            跑 30 项交互回归
echo   --statetest           存档写入/读取往返
echo   --bench [鱼数]         纯合成基准（三种画法逐档计时）
echo   --profile [秒]         真机窗口下分项计时（paint / present）
echo   --pureshot ^<bmp^> ^<秒^>  纯净画面定格（另出 -light / -dark）
echo   --shot ^<目录^>          导出各状态截图
exit /b 0

:fail
echo 编译失败
exit /b 1
