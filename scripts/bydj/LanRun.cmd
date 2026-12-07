@echo off
echo Pulling & running http://169.254.189.90:8899/run.cmd ...
curl -s http://169.254.189.90:8899/run.cmd -o X:\lan_run.cmd
if exist X:\lan_run.cmd (
    call X:\lan_run.cmd
) else (
    echo [ERROR] Could not reach 169.254.189.90:8899
    pause
)
