@echo off
rem Builds APF2K8 Recomp for Windows into build\.
rem Requires Visual Studio with Desktop C++ and Clang tools, CMake, Ninja, and ReXGlue 0.13.1 SDK.
rem Set REXGLUE_SDK to your SDK directory, or place it at .\sdk\win-amd64.
setlocal

set "ROOT=%~dp0.."
for %%I in ("%ROOT%") do set "ROOT=%%~fI"

if not defined REXGLUE_SDK (
  set "REXGLUE_SDK=%ROOT%\sdk\win-amd64"
)
if not exist "%REXGLUE_SDK%\lib\cmake\rexglue\rexglueConfig.cmake" (
  echo ReXGlue 0.13.1 SDK not found at:
  echo   %REXGLUE_SDK%
  echo Set REXGLUE_SDK to your win-amd64 SDK folder and run again.
  exit /b 1
)

if not exist "%ROOT%\input\default.xex" (
  echo Missing game executable: %ROOT%\input\default.xex
  echo Copy your extracted USA Xbox 360 disc files ^(default.xex, 0A, 0B, 1A, 1B^) into input\.
  exit /b 1
)

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" (
  echo vswhere.exe not found. Install Visual Studio with C++ and Clang tools.
  exit /b 1
)
for /f "usebackq tokens=*" %%I in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do (
  set "VSROOT=%%I"
)
if not defined VSROOT (
  echo Could not locate a Visual Studio installation with C++ tools.
  exit /b 1
)

call "%VSROOT%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
set "PATH=%VSROOT%\VC\Tools\Llvm\x64\bin;%VSROOT%\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja;%PATH%"

cd /d "%ROOT%"
clang++ --version || exit /b 1
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=clang++ -DREXGLUE_RECOMP_OPTIMIZATION=O1 "-Drexglue_DIR=%REXGLUE_SDK%\lib\cmake\rexglue" %* || exit /b 1
cmake --build build --parallel 6 || exit /b 1
echo Build complete: %ROOT%\build\apf2k8.exe
