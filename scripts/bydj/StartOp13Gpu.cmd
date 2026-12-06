@echo off
setlocal
set "SRC=%~dp0"
if "%SRC:~-1%"=="\" set "SRC=%SRC:~0,-1%"

echo ===============================================
echo   OnePlus 13 (SM8750) Adreno 830 GPU Loader
echo ===============================================
echo [1/4] Trusting test cert & staging PianoA830.sys...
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

echo [4/4] Waiting 5s for GMU + Ringbuffer bring-up...
timeout /t 5 /nobreak >nul
echo.
echo --- X:\Windows\PianoA830.log ---
if exist "X:\Windows\PianoA830.log" (
    type "X:\Windows\PianoA830.log"
) else (
    echo [WARN] PianoA830.log not created yet.
    sc query PianoA830
)
echo.
pause
