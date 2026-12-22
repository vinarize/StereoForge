@echo off
rem Downloads and prepares everything StereoForge needs. Double-click this.
rem Safe to run again: anything already there is skipped.
cd /d "%~dp0"

echo === Step 1 of 2: ONNX Runtime, DirectML and the depth models ===
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0get_files.ps1"
if errorlevel 1 goto :fail

echo.
echo === Step 2 of 2: YOLO26 and ZipDepth models (made with Python) ===
if exist "models\yolo26n_depth.onnx" if exist "models\yolo26s_depth.onnx" if exist "models\zipdepth_672x384.onnx" if exist "models\zipdepth_1024x576.onnx" (
    echo YOLO26 and ZipDepth models already in place
    goto :done
)
py -3.12 --version >nul 2>&1
if errorlevel 1 (
    echo Python 3.12 was not found, so the YOLO26 models are skipped. Everything else is ready.
    goto :done
)
echo Installing the conversion tools - Ultralytics and ONNX...
py -3.12 -m pip install --upgrade ultralytics onnx onnxslim onnxscript onnxsim
if errorlevel 1 goto :fail
py -3.12 "%~dp0export_models.py"
if errorlevel 1 goto :fail

:done
echo.
echo All done. You can now run StereoForge.exe.
pause
exit /b 0

:fail
echo.
echo SOMETHING FAILED. Copy the error text above and send it to Claude.
pause
exit /b 1
