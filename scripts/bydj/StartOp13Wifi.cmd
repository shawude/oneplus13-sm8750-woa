@echo off
setlocal
set "SRC=X:\Op13Wifi"

echo ===============================================
echo   OnePlus 13 (SM8750) WCN7851 Wi-Fi 7 Loader
echo ===============================================
echo [1/4] Disabling BSOD auto-reboot & staging peach firmware...
reg add "HKLM\SYSTEM\CurrentControlSet\Control\CrashControl" /v AutoReboot /t REG_DWORD /d 0 /f >nul 2>&1
certutil -addstore -f Root "%SRC%\Op13TouchTest.cer" >nul 2>&1
certutil -addstore -f TrustedPublisher "%SRC%\Op13TouchTest.cer" >nul 2>&1
if not exist "X:\Windows\System32\drivers\peach" mkdir "X:\Windows\System32\drivers\peach"
copy /Y "%SRC%\peach\*.*" "X:\Windows\System32\drivers\peach\" >nul
copy /Y "%SRC%\PianoWcn7860.sys" "X:\Windows\System32\drivers\PianoWcn7860.sys" >nul

echo [2/4] Registering PianoWcn7860 kernel driver...
sc stop PianoWcn7860 >nul 2>&1
sc delete PianoWcn7860 >nul 2>&1
del /F /Q "X:\Windows\PianoWcn7860.log" >nul 2>&1
sc create PianoWcn7860 type= kernel start= demand binPath= "\SystemRoot\System32\drivers\PianoWcn7860.sys"

echo [3/4] Starting PianoWcn7860 (PCIe0 + Peach WCN7851 + Ath12k)...
sc start PianoWcn7860

echo [4/4] Live log polling (8s)...
for /L %%i in (1,1,8) do (
    timeout /t 1 /nobreak >nul
    if exist "X:\Windows\PianoWcn7860.log" (
        cls
        echo === PianoWcn7860.log (t=%%is) ===
        type "X:\Windows\PianoWcn7860.log"
    )
)
echo.
echo --- PianoWifi.exe status ---
"%SRC%\PianoWifi.exe" status
echo.
pause
