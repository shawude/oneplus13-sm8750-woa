"""One verified source for the WinPE, stick and Ethernet builds."""
from pathlib import Path
import hashlib
import os

from wifi_catalog import select

ROOT = Path(__file__).resolve().parent
TAG, PROFILE = select(os.environ.get("OP13_WIFI_BENCH"))
DRIVER = ROOT.parent/"WOA-Driver-Piano"/"PianoWcn7860"/"out"/f"{TAG.lower()}-{PROFILE.name}"/"PianoWcn7860.sys"
DRIVER_HASH = PROFILE.driver
LEGACY_HASH = "89ebd37262a0312e7eeefe388325f0e9b6d843be64f7e88a1899f7f35526af87"
APP = ROOT/"out"/TAG/"arm64"/"OP13-WiFi.exe"
APP_HASH = PROFILE.app

def sha(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream,"sha256").hexdigest()

def verify_release(app=APP):
    if sha(app)!=APP_HASH or sha(app.parent/"101.bin")!=DRIVER_HASH:
        raise ValueError(f"{TAG} 程序或驱动不匹配，请重新核对构建产物。")
    from verify import inspect_app
    inspect_app(app,app.parent/"101.bin",tag=TAG)
    return app
