@echo off
setlocal
set "SRC=%~dp0"
if "%SRC:~-1%"=="\" set "SRC=%SRC:~0,-1%"

echo ===============================================
echo   OnePlus 13 (SM8750) WCN7851 Wi-Fi 7 Loader
echo ===============================================
echo [1/4] Trusting test cert & staging peach firmware...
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

echo [4/4] Waiting 10s for PCIe L0 + MHI + Wi-Fi bring-up...
timeout /t 10 /nobreak >nul
echo.
echo --- X:\Windows\PianoWcn7860.log ---
if exist "X:\Windows\PianoWcn7860.log" (
    type "X:\Windows\PianoWcn7860.log"
) else (
    echo [WARN] Log not created yet.
    sc query PianoWcn7860
)
echo.
echo --- PianoWifi.exe status ---
"%SRC%\PianoWifi.exe" status
echo.
echo Usage: "%SRC%\PianoWifi.exe" scan
echo        "%SRC%\PianoWifi.exe" connect "SSID" "PASSWORD"
pause
