@echo off
setlocal
set "DIR=X:\Op13Touch"
set "CPUDIR=X:\Op13Cpu"

certutil -addstore -f Root "%DIR%\Op13TouchTest.cer" >nul 2>&1
certutil -addstore -f TrustedPublisher "%DIR%\Op13TouchTest.cer" >nul 2>&1
reg add "HKCU\Software\Microsoft\Windows\CurrentVersion\Explorer\Advanced" /v AutoCheckSelect /t REG_DWORD /d 0 /f >nul 2>&1

copy /Y "%DIR%\Op13TouchLive.sys" "X:\Windows\System32\drivers\Op13TouchLive.sys" >nul 2>&1
sc query Op13TouchLive >nul 2>&1 || sc create Op13TouchLive type= kernel start= demand binPath= "\SystemRoot\System32\drivers\Op13TouchLive.sys" >nul 2>&1
sc start Op13TouchLive >nul 2>&1

sc query Op13CpuFreq >nul 2>&1 || sc create Op13CpuFreq type= kernel binPath= "%CPUDIR%\Op13CpuFreq.sys" >nul 2>&1
sc start Op13CpuFreq >nul 2>&1

timeout /t 1 /nobreak >nul
powershell -NoProfile -Command "Stop-Process -Name Op13TouchAgent -Force -ErrorAction SilentlyContinue" >nul 2>&1
start "" /B "%DIR%\Op13TouchAgent.exe"

if /I "%~1"=="--auto" exit /b 0

echo Op13TouchLive (Android LBP 10pt) + Op13CpuFreq started.
sc query Op13TouchLive
sc query Op13CpuFreq
if exist "%CPUDIR%\cpufreq.log" type "%CPUDIR%\cpufreq.log"
pause
exit /b 0
