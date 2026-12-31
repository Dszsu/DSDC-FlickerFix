@echo off
setlocal

if defined VCINSTALLDIR goto :have_vc
if defined VCVARS goto :call_vc

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" goto :no_vc
for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do (
    if exist "%%i\VC\Auxiliary\Build\vcvars64.bat" set "VCVARS=%%i\VC\Auxiliary\Build\vcvars64.bat"
)
if not defined VCVARS goto :no_vc

:call_vc
call "%VCVARS%"
if errorlevel 1 exit /b 1
goto :have_vc

:no_vc
echo ERROR: Could not locate vcvars64.bat via vswhere.exe.
echo Run this script from an x64 Native Tools Command Prompt, or set VCVARS to the path of vcvars64.bat.
exit /b 1

:have_vc
cd /d "%~dp0"
if not exist "build" mkdir "build"

echo Compiling version resource...
rc /nologo /fo build\version.res src\version.rc
if errorlevel 1 exit /b 1

echo Building dxgi.dll (Release x64, /W4)...
cl /nologo /std:c++17 /W4 /O2 /EHsc /LD /MD /utf-8 ^
   /Fo:build\ ^
   src\dllmain.cpp src\common.cpp src\scanner.cpp src\dxgi_proxy.cpp ^
   src\hooks_menu.cpp src\hooks_hud.cpp src\hooks_lights.cpp src\hooks_dlss.cpp ^
   build\version.res ^
   /link /DEF:dxgi.def /OUT:dxgi.dll /IMPLIB:build\dxgi.lib user32.lib
if errorlevel 1 exit /b 1
echo Build succeeded: %~dp0dxgi.dll

if /I "%~1"=="test" (
    echo Building offline resolver test...
    cl /nologo /std:c++17 /W4 /O2 /EHsc /MD /utf-8 ^
       /Fo:build\ /Fe:build\test_resolver.exe ^
       tests\test_resolver.cpp src\scanner.cpp
    if errorlevel 1 exit /b 1
    echo Running offline resolver test...
    build\test_resolver.exe "%~2"
    if errorlevel 1 exit /b 1
)
