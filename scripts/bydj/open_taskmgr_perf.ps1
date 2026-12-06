Start-Sleep -Seconds 3
powercfg /x monitor-timeout-ac 0 | Out-Null
powercfg /x monitor-timeout-dc 0 | Out-Null
if (Test-Path "X:\Op13Touch\StartOp13Touch.cmd") {
    Start-Process -FilePath "cmd.exe" -ArgumentList "/c", "X:\Op13Touch\StartOp13Touch.cmd", "--auto" -WindowStyle Hidden
}
