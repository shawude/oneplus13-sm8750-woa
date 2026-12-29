"""Exercise C6 PC storage and the real framing code without connecting a phone."""
from contextlib import redirect_stdout
import io
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

import host_link as h
from test_usb import FAKE_PATH as hpath
from test_c5_host import Phone, NEXT, ACK, frame as legacy

CURRENT = b"ae289094f2eb82a099c96c2d7e5e8c693c446f94e6efa252ac32b64e6254a5ca"
OLD = b"89ebd37262a0312e7eeefe388325f0e9b6d843be64f7e88a1899f7f35526af87"


def frame(n=0, echo=b"00000000", sys=CURRENT, running=b"1", lines=b""):
    prefix = b"usb_c6 round=%d echo=%s speed=2 events=134 sys=%s running=%s\n"
    return (h.HEADER + prefix % (n, echo, sys, running) + lines + b"END\n").ljust(h.REPORT_LEN,b"\0")


class Host6(unittest.TestCase):
    def setUp(self):
        self.out = Path(self.enterContext(tempfile.TemporaryDirectory())).resolve()
        self.log = self.enterContext(redirect_stdout(io.StringIO()))
        self.enterContext(patch.object(h.secrets, "randbelow", side_effect=[0xabcdef00, 0]))
        self.enterContext(patch.object(h.time, "sleep"))

    def test_every_frame_read_back_before_ack(self):
        bodies=[frame(),frame(1,b"ABCDEF01",lines=b"stuck: ce3 src hp=12 tp=12\n"),
                frame(2,b"00000001",lines=b"[wifi] stat stage=5 scans=0 bss=0 err=-11\n")]
        phone=Phone(*bodies)
        def check(body,folder):
            self.assertNotIn(ACK,phone.writes)
            series,=self.out.glob("*.frames")
            self.assertEqual([p.read_bytes() for p in sorted(series.glob("*.txt"))],
                             [h.parse(f) for f in bodies])
            return persist(body,folder)
        persist=h.persist
        with patch.object(h,"persist",side_effect=check):
            dest=phone.receive(hpath, self.out, samples=3)
        self.assertEqual(dest.read_bytes(),h.parse(bodies[-1]))
        self.assertEqual(phone.writes,[NEXT,b"OP13-NEXT/1 00000001\n", ACK])
        self.assertIn("Q2",self.log.getvalue())

    def test_no_ack_on_partial_series(self):
        phone=Phone(frame(),frame(1,b"ABCDEF01"))
        with patch.object(Path, "read_bytes", return_value=b"short"):
            self.assertRaises(h.ExchangeError,phone.receive,hpath,self.out)
        self.assertEqual(phone.writes,[NEXT])
        self.assertFalse(list(self.out.glob("*.txt")))

    def test_no_ack_on_disconnect(self):
        phone=Phone(frame(),OSError("disconnect"))
        self.assertRaises(h.ExchangeError,phone.receive,hpath,self.out)
        self.assertEqual(phone.writes,[NEXT])
        self.assertEqual(phone.events[-2:], [("free",456), ("close",123)])

    def test_cannot_switch_version(self):
        for first,last in [(frame(), legacy(1,b"ABCDEF01")), (legacy(),frame(1,b"00000001"))]:
            phone=Phone(first,last)
            self.assertRaises(ValueError,phone.receive,hpath,self.out)
            self.assertEqual(len(phone.writes),1)
        self.assertFalse(list(self.out.iterdir()))

    def test_driver_identity(self):
        for digest,word in [(CURRENT,"Q2"),(OLD,"旧包"),(b"f"*64,"其他版本"),(b"unknown","未读到")]:
            info=h.wifi_info(h.parse(frame(sys=digest,running=b"0")))
            self.assertIn(word,info)
            self.assertIn("未确认",info)
        for data in (frame(sys=CURRENT[:-1]), frame(sys=CURRENT.upper()), frame(sys=b""),
                     frame(running=b"2"),frame(lines=b"[wifi] bss private\n"),
                     frame(lines=b"ssid secret\n"),frame(lines=b"usb_c6 unexpected\n")):
            self.assertRaises(ValueError,h.parse,data)


if __name__ == "__main__":
    unittest.main()
