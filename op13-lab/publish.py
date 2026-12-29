"""Publish a verified build for the old WinPE LanRun shortcut, without touching USB."""
import hashlib
from pathlib import Path
import wifi_release as rel

root = Path(__file__).resolve().parent
lan = root.parent / "lan-debug"
app = rel.APP


def issue(path, data):
    if path.resolve()!=path or path.is_symlink():
        raise ValueError("Unexpected staging path")
    if not path.exists():
        with path.open("xb") as f:
            f.write(data)
    if path.read_bytes()!=data:
        raise IOError("Different file already present: "+path.name)


def publish():
    rel.verify_release(app)
    payload=app.read_bytes()
    sha256 = hashlib.sha256(payload).hexdigest()
    if sha256!=rel.APP_HASH:
        raise IOError("Q5 changed during verification")
    issue(lan/(rel.TAG+".exe"),payload)
    launcher = r"""@echo off
setlocal EnableExtensions DisableDelayedExpansion
if /i not "%SystemRoot%"=="X:\Windows" exit /b 3
if not exist "X:\Op13Touch\Op13TouchLive.sys" exit /b 3
if not exist "X:\OP13" mkdir "X:\OP13"
set "exe=X:\OP13\@APP@.exe"
set "tmp=X:\OP13\incoming-%RANDOM%-%RANDOM%.tmp"
echo [OP13] Fetching standalone Wi-Fi diagnostic. No driver is running yet.
for /L %%i in (1,1,8) do (
    curl.exe -fsS --noproxy "*" --connect-timeout 2 --max-time 30 -o "%tmp%" http://169.254.189.90:8899/@APP@.exe
    if not errorlevel 1 goto :verify
    echo Waiting for the Ethernet link ... %%i/8
    timeout /t 3 /nobreak >nul
)
echo [OP13] PC not reachable. Open OP13\@APP@.exe on your USB stick.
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
""".replace("@HASH@",sha256).replace("@APP@",rel.TAG)
    name="run-"+rel.TAG+".cmd"
    issue(lan/name,launcher.replace("\n","\r\n").encode("ascii"))
    print("Staged",name,rel.TAG+".exe",sha256)


if __name__ == "__main__":
    publish()

