@echo off
setlocal
pushd "%~dp0" || exit /b 1
"..\venv\Scripts\python.exe" "debug_pc.py" --tested-usb
set "status=%errorlevel%"
echo.
pause
popd
exit /b %status%
