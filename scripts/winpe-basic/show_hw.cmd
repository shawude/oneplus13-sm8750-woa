@echo off
title OnePlus 13 (SM8750 / Snapdragon 8 Elite) - Windows 11 ARM64
color 0B
echo ============================================================
echo   OnePlus 13 (SM8750) Native Windows 11 ARM64 Hardware Info
echo ============================================================
ver
echo.
echo [ENV] Arch=%PROCESSOR_ARCHITECTURE%  Cores=%NUMBER_OF_PROCESSORS%
echo [ENV] Identifier=%PROCESSOR_IDENTIFIER%
echo.
reg query "HKLM\HARDWARE\DESCRIPTION\System\CentralProcessor\0" /v ProcessorNameString 2>nul
reg query "HKLM\HARDWARE\DESCRIPTION\System\BIOS" /v SystemManufacturer 2>nul
reg query "HKLM\HARDWARE\DESCRIPTION\System\BIOS" /v SystemProductName 2>nul
echo.
echo Launching Graphical Task Manager (Performance Tab)...
reg add "HKCU\Software\Microsoft\Windows\CurrentVersion\TaskManager" /v StartUpTab /t REG_DWORD /d 1 /f >nul 2>&1
start "" X:\Windows\System32\taskmgr.exe
