@echo off
setlocal
pushd "%~dp0"
if not exist "..\venv\Scripts\python.exe" (
  echo Local Python environment not found.
  pause
  popd
  exit /b 2
)
"..\venv\Scripts\python.exe" "debug_pc.py"
echo.
pause
popd