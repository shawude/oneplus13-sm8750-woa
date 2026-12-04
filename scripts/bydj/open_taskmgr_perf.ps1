Start-Sleep -Seconds 3
powercfg /x monitor-timeout-ac 0 | Out-Null
powercfg /x monitor-timeout-dc 0 | Out-Null

if (Test-Path 'X:\Op13Touch\Op13TouchTest.cer') {
    certutil -f -addstore Root 'X:\Op13Touch\Op13TouchTest.cer' | Out-Null
    certutil -f -addstore TrustedPublisher 'X:\Op13Touch\Op13TouchTest.cer' | Out-Null
    pnputil /add-driver 'X:\Op13Touch\NxSynaTouch.inf' /install | Out-Null
}

Start-Process powershell.exe -ArgumentList '-NoExit','-Command','while($true){ cls; reg query HKLM\SYSTEM\CurrentControlSet\Services\NxSynaTouch\Parameters; Start-Sleep -Seconds 1 }'