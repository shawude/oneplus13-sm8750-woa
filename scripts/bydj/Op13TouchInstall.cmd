@echo off
setlocal
set "LOG=X:\Op13Touch\install.log"
if not exist "X:\Op13Touch" mkdir "X:\Op13Touch"
echo ==== install start %DATE% %TIME% ==== > "%LOG%"

certutil -addstore -f Root "X:\Op13Touch\Op13TouchTest.cer" >> "%LOG%" 2>&1
certutil -addstore -f TrustedPublisher "X:\Op13Touch\Op13TouchTest.cer" >> "%LOG%" 2>&1

pnputil /add-driver "X:\Op13Touch\NxSynaTouch.inf" /install >> "%LOG%" 2>&1
pnputil /scan-devices >> "%LOG%" 2>&1

timeout /t 5 /nobreak >nul
echo ---- after 5s ---- >> "%LOG%"
sc query NxSynaTouch >> "%LOG%" 2>&1
reg query "HKLM\SYSTEM\CurrentControlSet\Services\NxSynaTouch\Parameters" >> "%LOG%" 2>&1

timeout /t 8 /nobreak >nul
echo ---- after self-test window ---- >> "%LOG%"
reg query "HKLM\SYSTEM\CurrentControlSet\Services\NxSynaTouch\Parameters" >> "%LOG%" 2>&1
exit /b 0
