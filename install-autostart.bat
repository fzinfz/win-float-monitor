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
set "EXENAME=win-float-monitor.exe"

rem --- locate exe: first existing path wins (checked before the UAC prompt) ---
set "EXE="
for %%P in (
    "%~dp0build\win-float-monitor.exe"
    "%~dp0win-float-monitor.exe"
) do if not defined EXE if exist "%%~P" set "EXE=%%~P"

if not defined EXE (
    echo [FAIL] %EXENAME% not found next to this script - run build.bat first.
    pause
    exit /b 1
)

rem --- self-elevate ---
rem %~1 "elevated" marks the relaunch below, so a failing probe can never
rem create an endless UAC loop. fltmc needs admin and works even when the
rem Server service is stopped (the classic "net session" probe does not).
if /i "%~1"=="elevated" goto :elevated
fltmc >nul 2>&1
if not errorlevel 1 goto :elevated
echo Requesting administrator privileges...
powershell -NoProfile -Command "Start-Process -FilePath '%~f0' -ArgumentList 'elevated' -Verb RunAs"
if errorlevel 1 (
    echo [FAIL] elevation cancelled or blocked.
    pause
)
exit /b

:elevated
rem --- register the logon task ---
schtasks /create /tn "%TASKNAME%" /tr "\"%EXE%\"" /sc onlogon /rl highest /f
if errorlevel 1 (
    echo [FAIL] could not create task "%TASKNAME%"
    pause
    exit /b 1
)

rem schtasks cannot clear the "start only on AC power" task setting and it
rem defaults to on: on battery the logon trigger silently never starts.
rem Also let the task keep running after a switch to battery power.
powershell -NoProfile -Command "$ErrorActionPreference='Stop'; $t=Get-ScheduledTask -TaskName '%TASKNAME%'; $t.Settings.DisallowStartIfOnBatteries=$false; $t.Settings.StopIfGoingOnBatteries=$false; Set-ScheduledTask -TaskName '%TASKNAME%' -Settings $t.Settings | Out-Null" || echo [WARN] could not allow on-battery start - the task may not start on battery.

echo [OK] task "%TASKNAME%" registered for %EXE%
echo      starts elevated at every logon - no UAC prompt.

rem --- close a running instance so the elevated start is not silently skipped ---
rem The app exits right away when a same-name process exists (single-instance
rem guard). WM_CLOSE lets it save its window position first (WM_DESTROY in
rem src/main.cpp).
taskkill /im "%EXENAME%" >nul 2>&1
if not errorlevel 1 (
    echo Closed the running %EXENAME% - saving its window position.
    ping -n 4 127.0.0.1 >nul
)

rem --- start it now so no re-login is needed ---
schtasks /run /tn "%TASKNAME%"
if errorlevel 1 echo [WARN] could not start the task now - it runs at next logon.
ping -n 4 127.0.0.1 >nul
tasklist /fi "imagename eq %EXENAME%" 2>nul | find /i "%EXENAME%" >nul
if errorlevel 1 (
    echo [WARN] %EXENAME% is not running yet - check task "%TASKNAME%" in Task Scheduler.
) else (
    echo [OK] %EXENAME% is running elevated now.
)
echo.
echo Undo: schtasks /delete /tn "%TASKNAME%" /f
pause
endlocal
