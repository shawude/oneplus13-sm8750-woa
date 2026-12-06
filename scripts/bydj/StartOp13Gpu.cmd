@echo off
setlocal
set "SRC=X:\Op13Gpu"

echo ===============================================
echo   OnePlus 13 (SM8750) Adreno 830 GPU Loader
echo ===============================================
echo [1/4] Disabling BSOD auto-reboot & staging PianoA830.sys...
reg add "HKLM\SYSTEM\CurrentControlSet\Control\CrashControl" /v AutoReboot /t REG_DWORD /d 0 /f >nul 2>&1
certutil -addstore -f Root "%SRC%\Op13TouchTest.cer" >nul 2>&1
certutil -addstore -f TrustedPublisher "%SRC%\Op13TouchTest.cer" >nul 2>&1
copy /Y "%SRC%\PianoA830.sys" "X:\Windows\System32\drivers\PianoA830.sys" >nul

echo [2/4] Registering PianoA830 kernel GPU driver...
sc stop PianoA830 >nul 2>&1
sc delete PianoA830 >nul 2>&1
del /F /Q "X:\Windows\PianoA830.log" >nul 2>&1
sc create PianoA830 type= kernel start= demand binPath= "\SystemRoot\System32\drivers\PianoA830.sys"

echo [3/4] Starting PianoA830 (SM8750 GMU + Adreno 830)...
sc start PianoA830

echo [4/4] Live log polling (8s)...
for /L %%i in (1,1,8) do (
    timeout /t 1 /nobreak >nul
    if exist "X:\Windows\PianoA830.log" (
        cls
        echo === PianoA830.log (t=%%is) ===
        type "X:\Windows\PianoA830.log"
    )
)
echo.
pause
