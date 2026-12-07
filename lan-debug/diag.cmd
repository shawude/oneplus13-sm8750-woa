@echo off
echo === Op13 Touch LAN Diagnostic === > X:\diag.txt
echo [1] Processes: >> X:\diag.txt
tasklist | findstr /I "Op13" >> X:\diag.txt 2>&1
echo [2] Services: >> X:\diag.txt
sc query NxSynaTouch >> X:\diag.txt 2>&1
sc query Op13CpuFreq >> X:\diag.txt 2>&1
echo [3] PnP Problem Devices: >> X:\diag.txt
pnputil /enum-devices /problem >> X:\diag.txt 2>&1
echo [4] Touch Probe: >> X:\diag.txt
curl -s http://169.254.189.90:8899/Op13TouchProbe.exe -o X:\Op13TouchProbe.exe
X:\Op13TouchProbe.exe >> X:\diag.txt 2>&1
type X:\diag.txt
curl -s -X POST --data-binary @X:\diag.txt http://169.254.189.90:8899/report
echo.
echo [DONE] Report uploaded to PC!
pause
