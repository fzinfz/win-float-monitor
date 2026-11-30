@echo off
rem Build if needed, then launch the floating monitor
setlocal
set "EXE=%~dp0build\win-float-monitor.exe"
if not exist "%EXE%" call "%~dp0build.bat"
if not exist "%EXE%" exit /b 1
start "" "%EXE%"
endlocal
