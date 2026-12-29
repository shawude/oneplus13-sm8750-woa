"""Validate the shared build/receiver manifest without loading private images."""
import ast
from pathlib import Path
import unittest
from wifi_catalog import BY_DRIVER, DEFAULT, PROFILES, select
from peach_inputs import STOCK_TAGS

class Catalog(unittest.TestCase):
    def test_safe_default(self):
        self.assertEqual(DEFAULT,"Q5")
        for raw in (None,"","Q5"):
            self.assertEqual(select(raw),("Q5",PROFILES["Q5"]))
        self.assertFalse(PROFILES["Q5"].return_on_failure)
        self.assertFalse(PROFILES["Q5"].stock)
        for raw in ("Q0","Q5 ","q5","../Q5","Q4R","unknown"):
            self.assertRaises(ValueError,select,raw)

    def test_unique(self):
        self.assertEqual(len(BY_DRIVER),len(PROFILES))
        self.assertEqual(len({row.app for row in PROFILES.values()}),len(PROFILES))
        for tag,row in PROFILES.items():
            self.assertRegex(tag,r"^Q[1-9]\d*$")
            self.assertRegex(row.name,r"^[a-z0-9]+$")
            for pin in (row.driver,row.app):
                self.assertRegex(pin,r"^[a-f0-9]{64}$")
            self.assertEqual(BY_DRIVER[row.driver],tag)
            self.assertEqual(select(tag),(tag,row))
            self.assertTrue(row.label.strip())
        self.assertEqual({tag for tag in STOCK_TAGS if int(tag[1:])<=20},
                         {"Q16","Q17","Q18","Q19","Q20"})

    def test_driver_profiles(self):
        root=Path(__file__).resolve().parents[1]
        rel=Path("WOA-Driver-Piano/PianoWcn7860/lab_profiles.py")
        path=next(p for p in [root/rel,root/"src"/rel] if p.is_file())
        ast_tree=ast.parse(path.read_text(encoding="utf8"))
        choices=next(ast.literal_eval(node.value) for node in ast_tree.body
                     if isinstance(node,ast.Assign) and isinstance(node.targets[0],ast.Name)
                     and node.targets[0].id=="PROFILES")
        for row in PROFILES.values():
            self.assertIn(row.name,choices)
if __name__=="__main__":unittest.main()
