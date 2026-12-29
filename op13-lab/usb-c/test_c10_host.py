"""No hardware. Test the C10 session gate and parse synthetic WinUSB frames."""
import io
from pathlib import Path
from contextlib import redirect_stdout
import subprocess as sp
import tempfile
import unittest
from unittest.mock import patch
import build_link as b
import host_link as h
from test_c5_host import Phone, NEXT, ACK
from test_c9_host import frame as c9
from test_usb import FAKE_PATH

def frame(n=0,echo=b"00000000",state=b"4",details=b"gate=2 seen=322 final=6 changes=3"):
    packet=c9(n,echo,state).rstrip(b"\0").replace(b"usb_c9 ",b"usb_c10 ",1)
    return packet.replace(b"\nwifi_q4 ",b" "+details+b"\nwifi_q4 ",1).ljust(h.REPORT_LEN,b"\0")

class Host10(unittest.TestCase):
    def test_gate(self):
        with tempfile.TemporaryDirectory() as d:
            for target,machine in [("aarch64","arm64"),("x86_64","x64")]:
                sp.run([b.CLANG/"clang++.exe","--target="+target+"-pc-windows-msvc",
                        "-std=c++17","-ffreestanding","-fno-builtin","-O2","-Wall","-Werror","-c",
                        b.SRC/"test_gate.cpp","-o","gate.obj"],cwd=d,check=True)
                exe=Path(d)/(machine+".exe")
                sp.run([b.CLANG/'lld-link.exe','/nodefaultlib','/entry:entry','/opt:ref',
                        '/subsystem:console','/machine:'+machine,'gate.obj','kernel32.lib',
                        '/libpath:'+str(b.WIN/'Lib'/b.VER/'um'/machine),'/out:'+str(exe)],cwd=d,check=True)
            code=sp.run([exe],cwd=d,timeout=6).returncode
            self.assertEqual(code,0,f"Session replay failed at test_gate.cpp:{code}")

    def test_history(self):
        result=h.wifi_info(h.parse(frame()))
        self.assertIn("C10",result)
        self.assertIn("已写入连接确认",result)
        self.assertIn("S6",result)
        self.assertIn("Q5",result)
        self.assertIn("过滤服务未就绪",h.wifi_info(h.parse(frame(state=b"3",details=b"gate=3 seen=0 final=0 changes=0"))))
        for field in (b"gate=2 seen=0 final=6 changes=0", b"gate=2 seen=8192 final=0 changes=0",
                      b"gate=2 seen=2 final=1 changes=3", b"gate=0 seen=66 final=6 changes=1",
                      b"gate=9 seen=0 final=0 changes=0", b"gate=2 seen=66 final=6 changes=2"):
            self.assertRaises(ValueError,h.parse,frame(details=field))

    def test_delivery(self):
        with tempfile.TemporaryDirectory() as d,patch.object(h.secrets,"randbelow",return_value=0xabcdef00),redirect_stdout(io.StringIO()) as log:
            p=Phone(frame(),frame(1,b"ABCDEF01"))
            path=p.receive(FAKE_PATH,Path(d).resolve())
            self.assertEqual(p.writes,[NEXT,ACK])
            self.assertIn("C10",log.getvalue())
            self.assertIn(b"usb_c10 round=1",path.read_bytes())
            self.assertEqual(len(list(Path(d).glob("*.frames/*.txt"))),2)

    def test_reject_mix(self):
        with tempfile.TemporaryDirectory() as d,patch.object(h.secrets,"randbelow",return_value=0xabcdef00):
            for a,z in ((frame(),c9(1,b"ABCDEF01")),(c9(),frame(1,b"ABCDEF01"))):
                p=Phone(a,z)
                self.assertRaises(ValueError,p.receive,FAKE_PATH,Path(d).resolve())
                self.assertEqual(p.writes,[NEXT])
            self.assertFalse(list(Path(d).iterdir()))

if __name__=="__main__":
    unittest.main()
