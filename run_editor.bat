@echo off
setlocal
cd /d "%~dp0"
call build_windows.bat studio
if errorlevel 1 exit /b 1
set "STUDIO=build\arcglass-msvc-release\bin\ArcglassStudio.exe"
if not exist "%STUDIO%" exit /b 1
start "" "%STUDIO%"
