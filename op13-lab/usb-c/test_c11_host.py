"""Replay progress-only C11 reports and the driver's event flags on Windows."""
import tempfile
import io
import subprocess as sp
import unittest
from pathlib import Path
from unittest.mock import patch
from contextlib import redirect_stdout
from test_usb import FAKE_PATH
from test_c5_host import Phone,ACK,NEXT
from test_c10_host import frame as c10
import build_link as b
import host_link as h

def sample(n=0,nonce=b"00000000",suffix=b"watch=543 delay=3540"):
    blob=c10(n,nonce).rstrip(b"\0").replace(b"usb_c10 ",b"usb_c11 ",1)
    return blob.replace(b"\nwifi_q4 ",b" "+suffix+b"\nwifi_q4 ",1).ljust(h.REPORT_LEN,b"\0")

class Host11(unittest.TestCase):
    def test_display_report(self):
        line=b"display dpi=240 window=240 ui=250\n"
        def add(raw,record):
            body=raw.rstrip(b"\0")
            lines=body.splitlines(keepends=True)
            self.assertTrue(lines[3].startswith(b"wifi_q4 "))
            return b"".join(lines[:4]+[record]+lines[4:]).ljust(h.REPORT_LEN,b"\0")
        info=h.wifi_info(h.parse(add(sample(),line)))
        self.assertIn("系统缩放 250%",info)
        self.assertIn("窗口 240 DPI",info)
        self.assertIn("USB 界面 250%",info)
        self.assertIn("系统缩放 100%",h.wifi_info(h.parse(add(sample(),line.replace(b"dpi=240",b"dpi=96")))))
        self.assertNotIn("系统缩放",h.wifi_info(h.parse(sample())))
        for bad in (line+line,line.replace(b"ui=250",b"ui=0"),line.replace(b"dpi=240",b"dpi=99x"),
                    line.replace(b"window=240",b"window=999"),line.rstrip()+b" private\n"):
            self.assertRaises(ValueError,h.parse,add(sample(),bad))
        self.assertRaises(ValueError,h.parse,add(c10(),line))

    def test_delivery(self):
        with tempfile.TemporaryDirectory() as d,patch.object(h.secrets,"randbelow",return_value=0xabcdef00),redirect_stdout(io.StringIO()) as log:
            p=Phone(sample(),sample(1,b"ABCDEF01"))
            path=p.receive(FAKE_PATH,Path(d).resolve())
            self.assertEqual(p.writes,[NEXT,ACK])
            self.assertIn("C11",log.getvalue())
            self.assertIn("已读到连接请求",log.getvalue())
            self.assertIn("3540 毫秒",log.getvalue())
            self.assertIn(b"usb_c11 round=1",path.read_bytes())
            self.assertEqual(len(list(Path(d).glob("*.frames/*.txt"))),2)
    def test_fields(self):
        for s in (b"watch=4096 delay=20",b"watch=10 delay=120001",b"watch=-1 delay=50",b"watch=1"):
            self.assertRaises(ValueError,h.parse,sample(suffix=s))
        self.assertIn("暂未读到",h.wifi_info(h.parse(sample(suffix=b"watch=0 delay=0"))))
        self.assertIn("长度不符",h.wifi_info(h.parse(sample(suffix=b"watch=128 delay=1"))))
    def test_reset_before_retry(self):
        quick=(sample(suffix=b"watch=543 delay=110").replace(b"changes=3",b"changes=0")
               .replace(b"retry=4",b"retry=3"))
        self.assertIn("在重试前已收到复位",h.wifi_info(h.parse(quick)))
        self.assertNotIn("在重试前",h.wifi_info(h.parse(sample())))
        later=quick.rstrip(b"\0").replace(b"delay=110",b"delay=6599")
        self.assertNotIn("在重试前",h.wifi_info(h.parse(later.ljust(h.REPORT_LEN,b"\0"))))

    def test_mixed(self):
        with tempfile.TemporaryDirectory() as d,patch.object(h.secrets,"randbelow",return_value=0xabcdef00):
            p=Phone(sample(),c10(1,b"ABCDEF01"))
            self.assertRaises(ValueError,p.receive,FAKE_PATH,Path(d).resolve())
            self.assertEqual(p.writes,[NEXT])
    def test_isolated_build(self):
        baseline={name:b.sha(b.SRC/name) for name in ("SessionFilter.c","build_session.py")}
        for tag in ("C8","C9","C10","C11"):
            with b.session_sources(tag) as src:
                self.assertEqual(src==b.SRC,tag!="C11")
                self.assertEqual("Op13TimerMark" in (src/"SessionFilter.c").read_text("utf8"),tag=="C11")
                self.assertEqual("OP13_SESSION_WATCH" in (src/"build_session.py").read_text("utf8"),tag=="C11")
                self.assertEqual(b.sha(src/"SessionSignal.h"),b.sha(b.SRC/"SessionSignal.h"))
                self.assertEqual(b.sha(src/"SessionState.h"),b.sha(b.SRC/"SessionState.h"))
            if tag=="C11":
                self.assertFalse(src.exists())
            self.assertEqual(baseline,{name:b.sha(b.SRC/name) for name in baseline})

    def test_driver_status(self):
        with tempfile.TemporaryDirectory() as d:
            for target,machine in [("aarch64","arm64"),("x86_64","x64")]:
                sp.run([b.CLANG/"clang.exe","--target="+target+"-pc-windows-msvc",
                        "-ffreestanding","-O2","-Wall","-Werror","-c",b.SRC/"test_watch.c","-o","test.obj"],cwd=d,check=True)
                exe=Path(d)/(machine+".exe")
                sp.run([b.CLANG/'lld-link.exe','/nodefaultlib','/entry:entry','/opt:ref',
                        '/subsystem:console','/machine:'+machine,'test.obj','kernel32.lib',
                        '/libpath:'+str(b.WIN/'Lib'/b.VER/'um'/machine),'/out:'+str(exe)],cwd=d,check=True)
            code=sp.run([exe],cwd=d,timeout=6).returncode
            self.assertEqual(code,0,f"Replay failed at test_watch.c:{code}")

if __name__=="__main__":unittest.main()
