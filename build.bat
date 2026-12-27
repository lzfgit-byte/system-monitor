@echo off
setlocal
rem ============================================================
rem  Monitor build script (MSVC x64)
rem  Usage:  build.bat        build
rem          build.bat run    build and run
rem ============================================================

set "VCDIR=C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools"
if not exist "%VCDIR%" (
    echo Visual Studio BuildTools not found
    exit /b 1
)
call "%VCDIR%\VC\Auxiliary\Build\vcvarsall.bat" x64 >nul
if errorlevel 1 exit /b 1

if not exist build mkdir build

rem ---- compile resources (manifest + icon), rc.exe comes from Windows SDK ----
set "RC="
for /d %%D in ("C:\Program Files (x86)\Windows Kits\10\bin\10.0.*") do (
    if exist "%%D\x64\rc.exe" set "RC=%%D\x64\rc.exe"
)
set "RES="
if defined RC (
    "%RC%" /nologo /fo build\monitor.res src\monitor.rc
    if errorlevel 1 exit /b 1
    set "RES=build\monitor.res"
) else (
    echo Warning: rc.exe not found, skipping manifest and icon resources
)

rem ---- compile ----
cl /nologo /W3 /O2 /MT /EHsc /std:c++17 /utf-8 /DUNICODE /D_UNICODE ^
   /Fo:build\ /Fe:build\monitor.exe ^
   src\common.cpp src\config.cpp src\pdh_query.cpp src\nvml_helper.cpp ^
   src\collector.cpp src\taskbar_window.cpp src\panel_window.cpp ^
   src\settings_window.cpp src\history_window.cpp src\stats_store.cpp ^
   src\main.cpp ^
   %RES% ^
   /link user32.lib gdi32.lib shell32.lib advapi32.lib iphlpapi.lib pdh.lib comctl32.lib winhttp.lib /SUBSYSTEM:WINDOWS
if errorlevel 1 exit /b 1

echo.
echo Build OK: build\monitor.exe

if /i "%1"=="run" start "" build\monitor.exe