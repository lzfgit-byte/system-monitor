@echo off
setlocal
rem ============================================================
rem  Monitor installer build script
rem  Usage:  make_installer.bat [version]    (default: root VERSION file)
rem  Output: dist\Monitor-Setup-<version>.exe
rem  Requires: VS 2022 Build Tools, .NET SDK 10, Inno Setup 6
rem            (winget install -e --id JRSoftware.InnoSetup)
rem ============================================================

set "VERSION=%~1"
if not defined VERSION if exist VERSION set /p VERSION=<VERSION
if not defined VERSION set "VERSION=1.0.0"
set "MONITOR_VERSION=%VERSION%"

cd /d "%~dp0.."

rem ---- stop running monitor (locks build\monitor.exe) ----
taskkill /F /IM monitor.exe >nul 2>&1

rem ---- 1. compile monitor.exe (icon/manifest/version resources) ----
call build.bat
if errorlevel 1 exit /b 1

rem ---- 2. publish cputemp sidecar to a clean folder ----
if exist dist\sidecar rd /s /q dist\sidecar
pushd tools\cputemp
dotnet publish -c Release -o ..\..\dist\sidecar
if errorlevel 1 (
    popd
    echo dotnet publish failed
    exit /b 1
)
popd

rem ---- 3. stage package files ----
if not exist dist mkdir dist
if exist dist\stage rd /s /q dist\stage
mkdir dist\stage
copy /y build\monitor.exe dist\stage\ >nul
xcopy /y /i /s /q dist\sidecar dist\stage >nul
if errorlevel 1 exit /b 1
rem xcopy /exclude pattern matching is unreliable; delete intermediates explicitly
del /s /q dist\stage\*.pdb >nul 2>&1
del /s /q dist\stage\*.obj >nul 2>&1
del /s /q dist\stage\*.exp >nul 2>&1
del /s /q dist\stage\*.lib >nul 2>&1
del /s /q dist\stage\*.ilk >nul 2>&1

rem ---- 4. locate Inno Setup compiler ----
set "ISCC="
for /d %%D in ("%LOCALAPPDATA%\Programs\Inno Setup*") do if exist "%%D\ISCC.exe" set "ISCC=%%D\ISCC.exe"
if not defined ISCC for /d %%D in ("C:\Program Files (x86)\Inno Setup*") do if exist "%%D\ISCC.exe" set "ISCC=%%D\ISCC.exe"
if not defined ISCC for /d %%D in ("C:\Program Files\Inno Setup*") do if exist "%%D\ISCC.exe" set "ISCC=%%D\ISCC.exe"
if not defined ISCC (
    echo Inno Setup 6 not found: winget install -e --id JRSoftware.InnoSetup
    exit /b 1
)

rem ---- 5. compile installer ----
"%ISCC%" /DMyAppVersion=%VERSION% installer\setup.iss
if errorlevel 1 exit /b 1

echo.
echo Installer ready: dist\Monitor-Setup-%VERSION%.exe
