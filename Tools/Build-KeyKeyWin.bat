@echo off
setlocal
set "ARCH=%~1"
if "%ARCH%"=="" set "ARCH=x64"

set "VS_ROOT=C:\Program Files (x86)\Microsoft Visual Studio\2019\BuildTools"
if not exist "%VS_ROOT%\VC\Auxiliary\Build\vcvarsall.bat" (
    set "VS_ROOT="
    for /f "usebackq tokens=*" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VS_ROOT=%%i"
)
if not defined VS_ROOT (
    echo ERROR: No Visual Studio installation with the MSVC x86/x64 C++ toolset was found. 1>&2
    exit /b 1
)
if not exist "%VS_ROOT%\VC\Auxiliary\Build\vcvarsall.bat" (
    echo ERROR: vcvarsall.bat not found under "%VS_ROOT%". 1>&2
    exit /b 1
)

if /i "%ARCH%"=="x64" (
    set "VCVARS_ARCH=amd64"
    set "BUILD_DIR=%~dp0..\build-x64"
) else (
    set "VCVARS_ARCH=x86"
    set "BUILD_DIR=%~dp0..\build-x86"
)
if not "%~2"=="" set "BUILD_DIR=%~f2"

call "%VS_ROOT%\VC\Auxiliary\Build\vcvarsall.bat" %VCVARS_ARCH%
if errorlevel 1 exit /b %errorlevel%

set "PATH=%VS_ROOT%\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin;%VS_ROOT%\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja;%PATH%"

cmake -G Ninja -S "%~dp0.." -B "%BUILD_DIR%" -DCMAKE_BUILD_TYPE=Release
if errorlevel 1 exit /b %errorlevel%

if "%~3"=="" (
    cmake --build "%BUILD_DIR%"
) else (
    cmake --build "%BUILD_DIR%" --target %~3
)
exit /b %errorlevel%
