@echo off
rem FOR BUILDING FROM SOURCE ONLY: the release zip already has everything, so release users never need this.
rem Downloads ONNX Runtime with DirectML and the ZipDepth HD depth model beside a self-built StereoForge.exe.
rem Safe to run again: anything already there is skipped.
cd /d "%~dp0"
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0get_files.ps1"
if errorlevel 1 (
    echo.
    echo SOMETHING FAILED. The error text is above.
    pause
    exit /b 1
)
echo.
echo All done. You can now run StereoForge.exe.
pause
