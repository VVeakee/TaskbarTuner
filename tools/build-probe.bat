@echo off
rem Build small probe tools. Same hand-made env as build.bat (no vcvars).
setlocal enabledelayedexpansion
cd /d "%~dp0.."

set "VSROOT=C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools"
set "SDKROOT=C:\Program Files (x86)\Windows Kits\10"
set "MSVC="
for /d %%D in ("%VSROOT%\VC\Tools\MSVC\*") do set "MSVC=%%~fD"
set "SDKVER="
for /d %%D in ("%SDKROOT%\Include\10.*") do set "SDKVER=%%~nxD"
set "PATH=%MSVC%\bin\Hostx64\x64;%SDKROOT%\bin\%SDKVER%\x64;%PATH%"
set "INCLUDE=%MSVC%\include;%SDKROOT%\Include\%SDKVER%\ucrt;%SDKROOT%\Include\%SDKVER%\um;%SDKROOT%\Include\%SDKVER%\shared"
set "LIB=%MSVC%\lib\x64;%SDKROOT%\Lib\%SDKVER%\ucrt\x64;%SDKROOT%\Lib\%SDKVER%\um\x64"

if not exist "tools\out" mkdir "tools\out"
cl /nologo /utf-8 /EHsc /O2 /MT /W3 tools\accentprobe.cpp /link /SUBSYSTEM:CONSOLE /OUT:tools\out\accentprobe.exe user32.lib
if errorlevel 1 exit /b 1
echo [OK] tools\out\accentprobe.exe

cl /nologo /utf-8 /EHsc /O2 /MT /W3 tools\winact.cpp /link /SUBSYSTEM:CONSOLE /OUT:tools\out\winact.exe user32.lib
if errorlevel 1 exit /b 1
echo [OK] tools\out\winact.exe
cl /nologo /utf-8 /EHsc /O2 /MT /W3 tools\fullscreen.cpp /link /SUBSYSTEM:CONSOLE /OUT:tools\out\fullscreen.exe user32.lib gdi32.lib
if errorlevel 1 exit /b 1
echo [OK] tools\out\fullscreen.exe
