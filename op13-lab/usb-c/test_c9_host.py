"""Replay the C9 handshake and validate the session retry state machine."""
from contextlib import redirect_stdout
from pathlib import Path
import io
import tempfile
import unittest
from unittest.mock import patch
import subprocess as sp
import build_link as b
import host_link as h
from test_c5_host import Phone,NEXT,ACK
from test_c8_host import frame as c8
from test_usb import FAKE_PATH

def frame(n=0,echo=b"00000000",state=b"4"):
    buf=c8(n,echo).rstrip(b"\0").replace(b"usb_c8 ",b"usb_c9 ",1)
    return buf.replace(b"running=1\n",b"running=1 retry="+state+b"\n",1).ljust(h.REPORT_LEN,b"\0")

class Host9(unittest.TestCase):
    def test_trace(self):
        for state in range(5):
            self.assertIn("C9",h.wifi_info(h.parse(frame(state=str(state).encode()))))
        for state in (b"5",b"",b"-1",b"44"):
            self.assertRaises(ValueError,h.parse,frame(state=state))

    def test_series(self):
        with tempfile.TemporaryDirectory() as d,patch.object(h.secrets,"randbelow",return_value=0xabcdef00),redirect_stdout(io.StringIO()) as log:
            p=Phone(frame(),frame(1,b"ABCDEF01"))
            path=p.receive(FAKE_PATH,Path(d).resolve())
            self.assertEqual(p.writes,[NEXT,ACK])
            self.assertIn("C9",log.getvalue())
            self.assertIn("Q5",log.getvalue())
            self.assertIn(b"usb_c9 ",path.read_bytes())
            self.assertEqual(len(list(Path(d).glob("*.frames/*.txt"))),2)

    def test_mixed(self):
        with tempfile.TemporaryDirectory() as d,patch.object(h.secrets,"randbelow",return_value=0xabcdef00):
            for a,z in ((frame(),c8(1,b"ABCDEF01")),(c8(),frame(1,b"ABCDEF01"))):
                p=Phone(a,z)
                self.assertRaises(ValueError,p.receive,FAKE_PATH,Path(d).resolve())
                self.assertEqual(p.writes,[NEXT])
            self.assertFalse(list(Path(d).iterdir()))

    def test_session(self):
        with tempfile.TemporaryDirectory() as d:
            for target,machine in [("aarch64","arm64"),("x86_64","x64")]:
                sp.run([b.CLANG/"clang++.exe","--target="+target+"-pc-windows-msvc",
                        "-std=c++17","-ffreestanding","-fno-builtin","-O2","-Wall","-Werror","-c",
                        b.SRC/"test_retry.cpp","-o","retry.obj"],cwd=d,check=True)
                exe=Path(d)/(machine+".exe")
                sp.run([b.CLANG/'lld-link.exe','/nodefaultlib','/entry:entry','/opt:ref',
                        '/subsystem:console','/machine:'+machine,'retry.obj','kernel32.lib',
                        '/libpath:'+str(b.WIN/'Lib'/b.VER/'um'/machine),'/out:'+str(exe)],cwd=d,check=True)
            code=sp.run([exe],cwd=d,timeout=6).returncode
            self.assertEqual(code,0,f"Session replay failed at test_retry.cpp:{code}")

if __name__=="__main__":
    unittest.main()
