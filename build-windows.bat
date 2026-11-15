@echo off
setlocal
cd /d "%~dp0"
echo.
echo ===============================
echo     Commodiesel - Build
 echo ===============================
where cmake >nul 2>nul
if errorlevel 1 (
  echo ERROR: CMake is missing. Install CMake and add it to PATH.
  echo https://cmake.org/download/
  pause
  exit /b 1
)
where git >nul 2>nul
if errorlevel 1 (
  echo ERROR: Git is missing. Required for dependency downloads.
  echo https://git-scm.com/downloads/win
  pause
  exit /b 1
)
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
if errorlevel 1 goto FAILED
cmake --build build --config Release --parallel
if errorlevel 1 goto FAILED
echo.
echo Build complete. Run run-windows.bat to launch Commodiesel.
pause
exit /b 0
:FAILED
echo.
echo Build failed. Check the error above. Visual Studio 2022 with
 echo the Desktop development with C++ workload is required.
pause
exit /b 1
