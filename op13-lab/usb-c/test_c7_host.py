"""Q4 result and C7 frame compatibility, no live driver or USB device."""
from contextlib import redirect_stdout
from pathlib import Path
import io
import tempfile
import unittest
from unittest.mock import patch
import host_link as h
from test_c5_host import ACK, NEXT, Phone
from test_c6_host import frame as c6
from test_usb import FAKE_PATH

DRIVER=b"c2a809d9ca8560f112ad4ebd57bdf49e7bc67f2f0b4055afe4725812c3d68194"
SNAP=b"wifi_q4 source=1 state=2 win32=0 stage=5 scans=0 bss=0 err=-11\n"
def frame(n=0, echo=b"00000000", lines=SNAP):
    return c6(n,echo,sys=DRIVER,lines=lines).replace(b"usb_c6 ",b"usb_c7 ",1)

class Host7(unittest.TestCase):
    def setUp(self):
        self.out=Path(self.enterContext(tempfile.TemporaryDirectory())).resolve()
        self.log=self.enterContext(redirect_stdout(io.StringIO()))
        self.enterContext(patch.object(h.secrets,"randbelow",return_value=0xabcdef00))

    def test_store_and_ack(self):
        phone=Phone(frame(),frame(1,b"ABCDEF01"))
        data=phone.receive(FAKE_PATH,self.out).read_bytes()
        self.assertIn(b"wifi_q4 ",data)
        self.assertEqual(phone.writes,[NEXT,ACK])
        self.assertEqual(len(list(self.out.glob("*.frames/*.txt"))),2)
        self.assertIn("Q4",self.log.getvalue())
        self.assertIn("-11",self.log.getvalue())

    def test_version_change(self):
        for a,b in [(c6(),frame(1,b"ABCDEF01")), (frame(),c6(1,b"ABCDEF01"))]:
            phone=Phone(a,b)
            self.assertRaises(ValueError,phone.receive,FAKE_PATH,self.out)
            self.assertEqual(phone.writes,[NEXT])
            self.assertFalse(list(self.out.iterdir()))

    def test_bad_snapshot(self):
        for payload in [SNAP.replace(b"q4",b"q3"),SNAP.replace(b"state=2",b"state=1"),
                        SNAP.replace(b"bss=0",b"bss=99999"),SNAP*2,
                        b"[wifi] bss PRIVATE\n",SNAP+b"unfiltered\n"]:
            self.assertRaises(ValueError,h.parse,frame(lines=payload))

    def test_success_and_no_scan(self):
        snap=b"wifi_q4 source=1 state=1 win32=0 stage=6 scans=1 bss=5 err=0\n"
        self.assertIn("扫描完成",h.wifi_info(h.parse(frame(lines=snap))))
        self.assertRaises(ValueError,h.parse,frame(lines=snap.replace(b"scans=1",b"scans=0")))
        self.assertIn("Q4",h.wifi_info(h.parse(frame(lines=b""))))

if __name__=="__main__":
    unittest.main()
