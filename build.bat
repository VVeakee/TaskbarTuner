@echo off
rem ---------------------------------------------------------------
rem TaskbarTuner build
rem Does NOT call vcvars64.bat: that script execs reg.exe, which is on
rem the local security blacklist, so env init would fail. We build the
rem PATH / INCLUDE / LIB env by hand instead - same result.
rem ---------------------------------------------------------------
setlocal enabledelayedexpansion
cd /d "%~dp0"

set "VSROOT=C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools"
set "SDKROOT=C:\Program Files (x86)\Windows Kits\10"

set "MSVC="
for /d %%D in ("%VSROOT%\VC\Tools\MSVC\*") do set "MSVC=%%~fD"
if not defined MSVC (
    echo [ERROR] MSVC toolset not found
    exit /b 1
)

set "SDKVER="
for /d %%D in ("%SDKROOT%\Include\10.*") do set "SDKVER=%%~nxD"
if not defined SDKVER (
    echo [ERROR] Windows SDK not found
    exit /b 1
)

set "PATH=%MSVC%\bin\Hostx64\x64;%SDKROOT%\bin\%SDKVER%\x64;%PATH%"
set "INCLUDE=%MSVC%\include;%SDKROOT%\Include\%SDKVER%\ucrt;%SDKROOT%\Include\%SDKVER%\um;%SDKROOT%\Include\%SDKVER%\shared"
set "LIB=%MSVC%\lib\x64;%SDKROOT%\Lib\%SDKVER%\ucrt\x64;%SDKROOT%\Lib\%SDKVER%\um\x64"

echo [env] MSVC = %MSVC%
echo [env] SDK  = %SDKVER%

if not exist "icons\out\A_jelly.ico" (
    echo [ERROR] icons\out\A_jelly.ico missing - run: python icons\process_icons.py
    exit /b 1
)

rc /nologo /fo app.res app.rc
if errorlevel 1 (
    echo [ERROR] rc failed
    exit /b 1
)

cl /nologo /utf-8 /EHsc /O2 /MT /W3 /DUNICODE /D_UNICODE main.cpp app.res /link /SUBSYSTEM:WINDOWS /OUT:TaskbarTuner.exe
if errorlevel 1 (
    echo [ERROR] compile failed
    exit /b 1
)

if exist TaskbarTuner.exe (
    echo [OK] TaskbarTuner.exe built
    for %%F in (TaskbarTuner.exe) do echo        size = %%~zF bytes
) else (
    echo [ERROR] output missing
    exit /b 1
)
endlocal
