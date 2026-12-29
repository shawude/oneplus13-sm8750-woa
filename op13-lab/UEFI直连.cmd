@echo off
setlocal
pushd "%~dp0" || exit /b 1
"..\venv\Scripts\python.exe" "usb-c\uefi_link.py" --wait 300
set "status=%errorlevel%"
echo.
pause
popd
exit /b %status%
