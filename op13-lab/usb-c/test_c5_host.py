"""C5 host protocol replays. No USB API, device discovery or real report folder."""
from contextlib import redirect_stdout
import io
from pathlib import Path
import tempfile
import unittest
from unittest.mock import call, patch

import host_link as h
from test_usb import Fake, FAKE_PATH, FRAME


def frame(index=0, echo=b"00000000", speed=2, events=134, extra=b""):
    line = b"usb_c5 round=%d echo=%s speed=%d events=%d\n" % (index, echo, speed, events)
    return (b"OP13-LINK/1\nDEVICE: OP13 WinPE ARM64\n" + line + extra + b"END\n").ljust(4095, b"\0")


FIRST = frame()
LAST = frame(1, b"ABCDEF01", extra=b"htt_sample ring=169\n")
NEXT = b"OP13-NEXT/1 ABCDEF01\n"
ACK = b"OP13-ACK/1\n"


class Phone(Fake):
    """Scripted reads and real host code, with test_usb's mock WinUSB ABI."""
    def __init__(self, *replies, short_write=None):
        super().__init__()
        self.replies = iter(replies)
        self.short_write = short_write
        self.interfaces = lambda: [FAKE_PATH]
        self.presence = lambda: ()

    def read(self, *args):
        self.report = next(self.replies)
        if isinstance(self.report, OSError):
            raise self.report
        return super().read(*args)

    def write(self, handle, ep, buf, n, sent, overlapped):
        ok = super().write(handle, ep, buf, n, sent, overlapped)
        if len(self.writes) == self.short_write:
            return self.set(sent, h.u32, n-1)
        return ok


class C5Host(unittest.TestCase):
    def setUp(self):
        self.out = Path(self.enterContext(tempfile.TemporaryDirectory())).resolve()
        self.log = self.enterContext(redirect_stdout(io.StringIO()))
        self.random = self.enterContext(patch.object(h.secrets, "randbelow", return_value=0xABCDEF00))
        self.sleep = self.enterContext(patch.object(h.time, "sleep"))

    def test_default_round_trip_and_archive(self):
        phone = Phone(FIRST, LAST)
        save = h.persist
        def verify_before_ack(body, folder):
            self.assertEqual(phone.writes, [NEXT])
            self.assertEqual(body, LAST.rstrip(b"\0"))
            return save(body, folder)
        with patch.object(h, "persist", side_effect=verify_before_ack) as persist:
            path = phone.receive(FAKE_PATH, self.out)
        persist.assert_called_once()
        self.assertEqual(phone.writes, [NEXT, ACK])
        self.assertEqual([len(x) for x in phone.writes], [21, 11])
        self.assertEqual(list(self.out.iterdir()), [path])
        self.assertEqual(path.read_bytes(), h.parse(LAST))
        self.assertEqual(phone.events[-2:], [("free", 456), ("close", 123)])
        self.assertIn("双向回显", self.log.getvalue())
        self.sleep.assert_not_called()

    def test_twenty_frames_unique_challenges_and_spacing(self):
        # Draw 1 twice, forcing regeneration. Exercise both nonzero nonce limits.
        values = list(range(1, 19)) + [0xffffffff]
        self.random.side_effect = [0] + [n-1 for n in values]
        codes = [b"%08X" % n for n in values]
        reports = [FIRST] + [frame(i, code) for i, code in enumerate(codes, 1)]
        phone = Phone(*reports)
        self.sleep.side_effect = lambda seconds: phone.events.append(("wait", seconds))
        path = phone.receive(FAKE_PATH, self.out, samples=20)
        self.assertEqual(phone.writes, [b"OP13-NEXT/1 " + n + b"\n" for n in codes] + [ACK])
        self.assertEqual(self.sleep.call_args_list, [call(1)] * 18)
        self.assertEqual([e[0] for e in phone.events[3:-2]],
                         ["read", "write", "read"] + ["wait", "write", "read"] * 18 + ["write"])
        self.assertEqual(path.read_bytes(), reports[-1].rstrip(b"\0"))
        self.assertEqual(list(self.out.iterdir()), [path])

    def test_legacy_always_uses_one_frame(self):
        phone = Phone(FRAME)
        path = phone.receive(FAKE_PATH, self.out, samples=20)
        self.assertEqual(phone.writes, [ACK])
        self.assertEqual(path.read_bytes(), FRAME.rstrip(b"\0"))
        self.assertNotIn("双向回显", self.log.getvalue())
        self.random.assert_not_called()
        self.sleep.assert_not_called()

    def test_sample_bounds_before_open(self):
        phone = Phone()
        with patch.object(h, "Link") as link:
            for samples in (True, 1, 21, 2.0, "2", None):
                self.assertRaises(ValueError, phone.receive, FAKE_PATH, self.out, samples)
                self.assertRaises(ValueError, h.listen, 1, samples)
            link.assert_not_called()
        self.assertEqual(phone.events, [])

    def test_metadata_and_framing(self):
        for good in (frame(speed=0, events=0), frame(19, b"FFFFFFFF", 255, 0xffffffff)):
            self.assertEqual(h.parse(good), good.rstrip(b"\0"))
        bad = [
            frame(20, b"00000001"), frame(-1), frame(0, b"00000001"), frame(1),
            frame(speed=256), frame(speed=-1), frame(events=0x100000000), frame(events=-1),
            frame(1, b"abcdef01"), frame(1, b"1234567"), frame(1, b"123456789"),
            frame(1, b"0123456G"), frame(1, b"12345678 speed=1"),
            frame(extra=b"usb_c5 round=0 echo=00000000 speed=2 events=134\n"),
            frame(extra=b"htt_probe usb_c5 round=0\n"), frame(extra=b"private id\n"),
            frame(extra=b"htt_probe " + b"x"*171 + b"\n"),
            frame(extra=b"htt_sample \0bad\n"), frame(extra=b"htt_sample ok\r\n"),
            FIRST.replace(b"round=0 ", b"round=00"), FIRST.replace(b"usb_c5", b"usb_c6"),
            FIRST[:10], FIRST+b"\0", FIRST[:-1]+b"!", FIRST.replace(b"END\n", b"end\n")
        ]
        for i, data in enumerate(bad):
            with self.subTest(case=i):
                phone = Phone(data)
                self.assertRaises(ValueError, phone.receive, FAKE_PATH, self.out)
                self.assertFalse(phone.writes)
        self.assertFalse(list(self.out.iterdir()))

    def test_out_of_order_echo_and_downgrade(self):
        # Valid as an archive but not as the start of a fresh exchange.
        phone = Phone(LAST)
        self.assertRaises(ValueError, phone.receive, FAKE_PATH, self.out)
        self.assertFalse(phone.writes)
        for bad in (FIRST, FRAME, LAST[:-1], frame(2, b"ABCDEF01"),
                    frame(1, b"ABCDEF02"), frame(1, b"ABCDEF01", extra=b"bad\n")):
            phone = Phone(FIRST, bad)
            self.assertRaises(ValueError, phone.receive, FAKE_PATH, self.out)
            self.assertEqual(phone.writes, [NEXT])
            self.assertEqual(phone.events[-2:], [("free", 456), ("close", 123)])
        self.random.side_effect = [0xABCDEF00, 0xABCDEF01]
        phone = Phone(FIRST, LAST, frame(2, b"ABCDEF01"))
        self.assertRaises(ValueError, phone.receive, FAKE_PATH, self.out, 3)
        self.assertEqual(phone.writes, [NEXT, b"OP13-NEXT/1 ABCDEF02\n"])
        self.assertFalse(list(self.out.iterdir()))

    def test_readback_mismatch_blocks_ack(self):
        phone = Phone(FIRST, LAST)
        with patch.object(Path, "read_bytes", return_value=b"bad"):
            self.assertRaises(h.ExchangeError, phone.receive, FAKE_PATH, self.out)
        self.assertEqual(phone.writes, [NEXT])

    def test_short_next_or_missing_echo_stops_listener(self):
        for phone in (Phone(FIRST, short_write=1), Phone(FIRST, OSError("disconnected"))):
            with patch.object(h, "Link", return_value=phone), patch.object(h, "persist") as save:
                self.assertRaises(h.ExchangeError, h.listen, 3)
            self.assertEqual(phone.writes, [NEXT])
            self.assertEqual(sum(e[0]=="open" for e in phone.events), 1)
            save.assert_not_called()
        self.sleep.assert_not_called()

    def test_short_ack_keeps_report_without_reopening(self):
        phone = Phone(FIRST, LAST, short_write=2)
        with self.assertRaises(h.ExchangeError):
            phone.receive(FAKE_PATH, self.out)
        self.assertEqual(phone.writes, [NEXT, ACK])
        report, = self.out.iterdir()
        self.assertEqual(report.read_bytes(), h.parse(LAST))
        self.assertEqual(phone.events[-2:], [("free", 456), ("close", 123)])

    def test_listener_passes_sample_count_and_distinguishes_final_ack(self):
        self.random.side_effect = [0xABCDEF00, 0]
        phone = Phone(FIRST, LAST, frame(2, b"00000001"))
        save = h.persist
        with patch.object(h, "Link", return_value=phone), \
                patch.object(h, "persist", side_effect=lambda body, folder: save(body, self.out)):
            self.assertTrue(h.listen(5, samples=3))
        self.assertEqual(phone.writes, [NEXT, b"OP13-NEXT/1 00000001\n", ACK])
        self.assertIn("双向回显", self.log.getvalue())
        self.assertIn("手机是否收到", self.log.getvalue())


if __name__ == "__main__":
    unittest.main()
