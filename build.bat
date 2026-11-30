@echo off
rem Build win-float-monitor with MSVC (VS 18 Community) + Windows SDK
setlocal

set "MSVC=d:\Program Files\Microsoft Visual Studio\18\Community\VC\Tools\MSVC\14.52.37025"
set "WINSDK=d:\Windows Kits\10"
set "SDKVER=10.0.26100.0"

set "PATH=%MSVC%\bin\Hostx64\x64;%PATH%"
set "INCLUDE=%MSVC%\include;%WINSDK%\Include\%SDKVER%\ucrt;%WINSDK%\Include\%SDKVER%\um;%WINSDK%\Include\%SDKVER%\shared;%WINSDK%\Include\%SDKVER%\winrt"
set "LIB=%MSVC%\lib\x64;%WINSDK%\Lib\%SDKVER%\ucrt\x64;%WINSDK%\Lib\%SDKVER%\um\x64"

if not exist "%~dp0build" mkdir "%~dp0build"

cl /nologo /std:c++17 /O2 /W4 /EHsc /utf-8 /DUNICODE /D_UNICODE /DNOMINMAX /DWIN32_LEAN_AND_MEAN ^
   /Fo"%~dp0build\\" /Fe"%~dp0build\win-float-monitor.exe" ^
   "%~dp0src\main.cpp" "%~dp0src\metrics.cpp" ^
   /link /SUBSYSTEM:WINDOWS /INCREMENTAL:NO ^
   user32.lib gdi32.lib dwmapi.lib iphlpapi.lib

if errorlevel 1 (
    echo [FAIL] build failed
    exit /b 1
)
echo [OK] build\win-float-monitor.exe
endlocal
