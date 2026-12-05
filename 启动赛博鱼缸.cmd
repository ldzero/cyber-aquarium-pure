@echo off
rem 一键启动原生版主程序（若未编译则先编译）
setlocal
cd /d "%~dp0"
if not exist build\cyber-aquarium.exe call build-native.cmd
if errorlevel 1 exit /b 1
start "" build\cyber-aquarium.exe
