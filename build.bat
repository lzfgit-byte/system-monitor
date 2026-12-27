@echo off
setlocal
rem ============================================================
rem  Monitor build script (MSVC x64)
rem  Usage:  build.bat        build
rem          build.bat run    build and run
rem          build.bat 1.2.0  build with explicit version
rem  Version single source: root VERSION file (arg / MONITOR_VERSION env override).
rem  Generates build\app_version.h consumed by src\monitor.rc so the exe file
rem  properties always carry the release version.
rem ============================================================

set "VCDIR=C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools"
if not exist "%VCDIR%" (
    echo Visual Studio BuildTools not found
    exit /b 1
)
call "%VCDIR%\VC\Auxiliary\Build\vcvarsall.bat" x64 >nul
if errorlevel 1 exit /b 1

if not exist build mkdir build

rem ---- version resolution: arg > MONITOR_VERSION env > VERSION file > default ----
set "VERSION="
set "RUNIT="
if not "%~1"=="" if /i not "%~1"=="run" set "VERSION=%~1"
if /i "%~1"=="run" set "RUNIT=1"
if /i "%~2"=="run" set "RUNIT=1"
if not defined VERSION if defined MONITOR_VERSION set "VERSION=%MONITOR_VERSION%"
if not defined VERSION if exist VERSION set /p VERSION=<VERSION
if not defined VERSION set "VERSION=1.0.0"

rem split into 4-part numeric + string form
set "V1=0" & set "V2=0" & set "V3=0" & set "V4=0"
for /f "tokens=1,2,3,4 delims=." %%A in ("%VERSION%") do (
    set "V1=%%A"
    set "V2=%%B"
    set "V3=%%C"
    set "V4=%%D"
)
if not defined V1 set "V1=0"
if "%V2%"=="" set "V2=0"
if "%V3%"=="" set "V3=0"
if "%V4%"=="" set "V4=0"
> build\app_version.h echo #define APP_VERSION_NUM %V1%,%V2%,%V3%,%V4%
>> build\app_version.h echo #define APP_VERSION_STR "%V1%.%V2%.%V3%.%V4%"
>> build\app_version.h echo #define APP_VERSION_W L"%V1%.%V2%.%V3%.%V4%"
echo Version: %VERSION%

rem ---- compile resources (manifest + icon), rc.exe comes from Windows SDK ----
set "RC="
for /d %%D in ("C:\Program Files (x86)\Windows Kits\10\bin\10.0.*") do (
    if exist "%%D\x64\rc.exe" set "RC=%%D\x64\rc.exe"
)
set "RES="
if defined RC (
    "%RC%" /nologo /i build /fo build\monitor.res src\monitor.rc
    if errorlevel 1 exit /b 1
    set "RES=build\monitor.res"
) else (
    echo Warning: rc.exe not found, skipping manifest and icon resources
)

rem ---- compile ----
cl /nologo /W3 /O2 /MT /EHsc /std:c++17 /utf-8 /DUNICODE /D_UNICODE /I build ^
   /Fo:build\ /Fe:build\monitor.exe ^
   src\common.cpp src\config.cpp src\pdh_query.cpp src\nvml_helper.cpp ^
   src\collector.cpp src\taskbar_window.cpp src\overlay_window.cpp src\panel_window.cpp ^
   src\settings_window.cpp src\history_window.cpp src\stats_store.cpp ^
   src\main.cpp ^
   %RES% ^
   /link user32.lib gdi32.lib shell32.lib advapi32.lib iphlpapi.lib pdh.lib comctl32.lib winhttp.lib /SUBSYSTEM:WINDOWS
if errorlevel 1 exit /b 1

echo.
echo Build OK: build\monitor.exe

if defined RUNIT start "" build\monitor.exe
