"""Test local resource selection with synthetic data, no firmware required."""
from pathlib import Path
from tempfile import TemporaryDirectory
from unittest.mock import patch
import hashlib
import unittest
import peach_inputs as p

class Inputs(unittest.TestCase):
    def setUp(self):
        folder=Path(self.enterContext(TemporaryDirectory()))
        self.base=folder/"baseline"
        self.private=folder/"local"
        for d in (self.base,self.private):
            (d/"peach").mkdir(parents=True)
        pins={}
        for name in p.STOCK:
            expected=b"self-test-"+name.encode()
            old=name in ("bdwlan.elf","regdb.bin")
            (self.base/"peach"/name).write_bytes(b"old" if old else expected)
            if old:
                (self.private/"peach"/name).write_bytes(expected)
            pins[name]=hashlib.sha256(expected).hexdigest()
        self.enterContext(patch.object(p,"STOCK",pins))

    def read(self,tag,name):
        return p.firmware_bytes(tag,"peach/"+name,self.base,self.private)

    def test_versions(self):
        for name in p.STOCK:
            with self.subTest(name=name):
                self.assertEqual(self.read("Q16",name),b"self-test-"+name.encode())
                for tag in ("Q5","Q15"):
                    self.assertEqual(self.read(tag,name),(self.base/"peach"/name).read_bytes())

    def test_no_fallback(self):
        (self.private/"peach/regdb.bin").unlink()
        with self.assertRaises(FileNotFoundError):
            self.read("Q16","regdb.bin")
        self.assertEqual(self.read("Q5","regdb.bin"),b"old")

    def test_mismatch(self):
        for name in p.STOCK:
            with self.subTest(name=name):
                path=self.private/"peach"/name
                if not path.exists():path=self.base/"peach"/name
                path.write_bytes(b"bad")
                self.assertRaises(ValueError,self.read,"Q16",name)

    def test_paths(self):
        for name in ("../bdwlan.elf","other.bin","/regdb.bin","x/../regdb.bin"):
            self.assertRaises(ValueError,self.read,"Q16",name)

if __name__=="__main__":unittest.main()
