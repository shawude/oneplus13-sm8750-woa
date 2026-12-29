"""One verified source for the WinPE, stick and Ethernet builds."""
from pathlib import Path
import hashlib

ROOT = Path(__file__).resolve().parent
TAG = "Q5"
DRIVER = ROOT.parent / "WOA-Driver-Piano" / "PianoWcn7860" / "out" / "q5-ordered" / "PianoWcn7860.sys"
DRIVER_HASH = "9e1340f2fa12dc0d02cc329f4d3e6964a7057413d6b30d39ec9ca7f328ed24bf"
LEGACY_HASH = "89ebd37262a0312e7eeefe388325f0e9b6d843be64f7e88a1899f7f35526af87"
APP = ROOT / "out" / TAG / "arm64" / "OP13-WiFi.exe"
APP_HASH = "5060526ab5905a855c187e8cb9ff16066fd64a1e44a258274cc9bf78f66aec70"

def sha(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream,"sha256").hexdigest()

def verify_release(app=APP):
    if sha(app)!=APP_HASH or sha(app.parent/"101.bin")!=DRIVER_HASH:
        raise ValueError("Q5 程序或驱动不匹配，请重新核对构建产物。")
    from verify import inspect_app
    inspect_app(app,app.parent/"101.bin")
    return app
