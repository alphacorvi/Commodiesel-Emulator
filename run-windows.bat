@echo off
setlocal
cd /d "%~dp0"
if not exist "build\Release\commodiesel.exe" (
  echo Commodiesel is not built yet. Please run build-windows.bat first.
  pause
  exit /b 1
)
"build\Release\commodiesel.exe"
echo.
echo Commodiesel exited.
pause
