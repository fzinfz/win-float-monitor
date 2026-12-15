@echo off
rem install-autostart.bat - start win-float-monitor elevated at every logon.
rem
rem Why: per-process download stats (SetPerTcpConnectionEStats) require admin,
rem so the DOWN label can only show the process name in an elevated instance.
rem A logon task with /rl highest starts the app elevated, with no UAC prompt
rem at logon. Double-click this file; it asks for elevation once via UAC.
rem
rem Undo:  schtasks /delete /tn "WinFloatMonitor" /f

setlocal
set "TASKNAME=WinFloatMonitor"

rem --- locate exe: first existing path wins ---
set "EXE="
for %%P in (
    "%~dp0build\win-float-monitor.exe"
    "%~dp0win-float-monitor.exe"
) do if not defined EXE if exist "%%~P" set "EXE=%%~P"

rem --- self-elevate (net session fails for non-admin) ---
net session >nul 2>&1
if errorlevel 1 (
    echo Requesting administrator privileges...
    powershell -NoProfile -Command "Start-Process -FilePath '%~f0' -Verb RunAs"
    exit /b
)

if not defined EXE (
    echo [FAIL] win-float-monitor.exe not found (tried %~dp0build and %~dp0) - run build.bat first.
    pause
    exit /b 1
)

schtasks /create /tn "%TASKNAME%" /tr "\"%EXE%\"" /sc onlogon /rl highest /f
if errorlevel 1 (
    echo [FAIL] could not create task "%TASKNAME%"
    pause
    exit /b 1
)
echo [OK] task "%TASKNAME%" created for %EXE%

rem Start it now so no re-login is needed. If a non-elevated instance is
rem already running, the new one exits (single-instance guard): right-click
rem the monitor, choose Exit, then run "schtasks /run /tn WinFloatMonitor".
schtasks /run /tn "%TASKNAME%"
pause
endlocal
