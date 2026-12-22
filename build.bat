@echo off
rem Builds StereoForge. Double-click this file.
setlocal
cd /d "%~dp0"

if not exist "third_party\onnxruntime\.done" goto :setup
if not exist "third_party\directml\.done" goto :setup
if not exist "models\depth_anything_v2_small.onnx" goto :setup
goto :vs

:setup
echo Downloading ONNX Runtime, DirectML and the depth model...
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0setup.ps1"
if errorlevel 1 goto :fail

:vs
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" (
    echo Visual Studio was not found. Install Visual Studio Community with "Desktop development with C++".
    goto :fail
)
set "VSDIR="
for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSDIR=%%i"
if not defined VSDIR (
    echo The C++ tools are missing. Open Visual Studio Installer, Modify, and tick "Desktop development with C++".
    goto :fail
)
call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 goto :fail

cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
if errorlevel 1 goto :fail
cmake --build build
if errorlevel 1 goto :fail

echo.
echo ============================================================
echo  Built: %~dp0bin\StereoForge.exe
echo ============================================================
pause
exit /b 0

:fail
echo.
echo BUILD FAILED. Copy the error text above and send it to Claude.
pause
exit /b 1
