@echo off
chcp 936 >nul
cd /d "%~dp0"
echo.
echo   If the desktop turned black (wallpaper layer left over), run this.
echo   It hides the empty leftover WorkerW layer. It does NOT touch icons
echo   or the wallpaper image itself.
echo.
tools\fixdesk.exe hideempty
echo.
timeout /t 3 >nul
