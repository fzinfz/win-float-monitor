@echo off
rem Build win-float-monitor with MSVC (VS 18 Community) + Windows SDK
rem Looks up VS 18 Community on d:\ first, then C:\Program Files\Microsoft Visual Studio\18\Community
setlocal

rem --- locate VS 18 Community root ---
set "VSROOT="
if exist "d:\Program Files\Microsoft Visual Studio\18\Community\VC\Tools\MSVC" set "VSROOT=d:\Program Files\Microsoft Visual Studio\18\Community"
if not defined VSROOT if exist "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Tools\MSVC" set "VSROOT=C:\Program Files\Microsoft Visual Studio\18\Community"
if not defined VSROOT (
    echo [FAIL] VS 18 Community not found
    exit /b 1
)

rem --- newest MSVC toolset under VSROOT ---
set "MSVCVER="
for /f "delims=" %%v in ('dir /b /ad /o-n "%VSROOT%\VC\Tools\MSVC" 2^>nul') do if not defined MSVCVER set "MSVCVER=%%v"
if not defined MSVCVER (
    echo [FAIL] no MSVC toolset in "%VSROOT%\VC\Tools\MSVC"
    exit /b 1
)
set "MSVC=%VSROOT%\VC\Tools\MSVC\%MSVCVER%"

rem --- locate Windows Kits 10 ---
set "WINSDK="
if exist "d:\Windows Kits\10\Include" set "WINSDK=d:\Windows Kits\10"
if not defined WINSDK if exist "C:\Program Files (x86)\Windows Kits\10\Include" set "WINSDK=C:\Program Files (x86)\Windows Kits\10"
if not defined WINSDK (
    echo [FAIL] Windows Kits 10 not found
    exit /b 1
)

rem --- newest Windows SDK version ---
set "SDKVER="
for /f "delims=" %%v in ('dir /b /ad /o-n "%WINSDK%\Include" 2^>nul') do if not defined SDKVER set "SDKVER=%%v"
if not defined SDKVER (
    echo [FAIL] no Windows SDK headers in "%WINSDK%\Include"
    exit /b 1
)

set "PATH=%MSVC%\bin\Hostx64\x64;%PATH%"
set "INCLUDE=%MSVC%\include;%WINSDK%\Include\%SDKVER%\ucrt;%WINSDK%\Include\%SDKVER%\um;%WINSDK%\Include\%SDKVER%\shared;%WINSDK%\Include\%SDKVER%\winrt"
set "LIB=%MSVC%\lib\x64;%WINSDK%\Lib\%SDKVER%\ucrt\x64;%WINSDK%\Lib\%SDKVER%\um\x64"

if not exist "%~dp0build" mkdir "%~dp0build"

cl /nologo /std:c++17 /O2 /W4 /EHsc /utf-8 /DUNICODE /D_UNICODE /DNOMINMAX /DWIN32_LEAN_AND_MEAN ^
   /Fo"%~dp0build\\" /Fe"%~dp0build\win-float-monitor.exe" ^
   "%~dp0src\main.cpp" "%~dp0src\metrics.cpp" ^
   /link /SUBSYSTEM:WINDOWS /INCREMENTAL:NO ^
   user32.lib gdi32.lib dwmapi.lib iphlpapi.lib advapi32.lib wlanapi.lib

if errorlevel 1 (
    echo [FAIL] build failed
    exit /b 1
)
echo [OK] build\win-float-monitor.exe
endlocal
