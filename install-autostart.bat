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
set "EXE=%~dp0build\win-float-monitor.exe"

rem --- self-elevate (net session fails for non-admin) ---
net session >nul 2>&1
if errorlevel 1 (
    echo Requesting administrator privileges...
    powershell -NoProfile -Command "Start-Process -FilePath '%~f0' -Verb RunAs"
    exit /b
)

if not exist "%EXE%" (
    echo [FAIL] %EXE% not found - run build.bat first.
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
