"""Publish a verified build for the old WinPE LanRun shortcut, without touching USB."""
import hashlib
from pathlib import Path
import shutil

root = Path(__file__).resolve().parent
lan = root.parent / "lan-debug"
app = root / "out" / "arm64" / "OP13-WiFi.exe"


def publish():
    sha256 = hashlib.sha256(app.read_bytes()).hexdigest()
    tmp = lan / "OP13-WiFi.exe.next"
    shutil.copyfile(app, tmp)
    if hashlib.sha256(tmp.read_bytes()).hexdigest() != sha256:
        raise IOError("Copy did not verify")
    tmp.replace(lan / "OP13-WiFi.exe")
    launcher = r"""@echo off
setlocal EnableExtensions DisableDelayedExpansion
if /i not "%SystemRoot%"=="X:\Windows" exit /b 3
if not exist "X:\Op13Touch\Op13TouchLive.sys" exit /b 3
if not exist "X:\OP13" mkdir "X:\OP13"
set "exe=X:\OP13\OP13-WiFi.exe"
set "tmp=X:\OP13\incoming-%RANDOM%-%RANDOM%.tmp"
echo [OP13] Fetching standalone Wi-Fi diagnostic. No driver is running yet.
for /L %%i in (1,1,8) do (
    curl.exe -fsS --noproxy "*" --connect-timeout 2 --max-time 30 -o "%tmp%" http://169.254.189.90:8899/OP13-WiFi.exe
    if not errorlevel 1 goto :verify
    echo Waiting for the Ethernet link ... %%i/8
    timeout /t 3 /nobreak >nul
)
echo [OP13] PC not reachable. Open OP13\OP13-WiFi.exe on your USB stick.
goto :failed
:verify
certutil.exe -hashfile "%tmp%" SHA256 | findstr.exe /i /c:"@HASH@" >nul
if errorlevel 1 (
    echo [OP13] The downloaded file did not verify. Use the USB copy.
    goto :failed
)
move /y "%tmp%" "%exe%" >nul
if errorlevel 1 goto :failed
start "" "%exe%"
exit /b 0
:failed
pause
exit /b 1
""".replace("@HASH@", sha256)
    tmp = lan / "run.cmd.next"
    tmp.write_bytes(launcher.replace("\n", "\r\n").encode("ascii"))
    tmp.replace(lan / "run.cmd")
    print("Published", app.name, sha256)


if __name__ == "__main__":
    publish()

