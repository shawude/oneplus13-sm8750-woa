"""Validate scaled PE copies without mounting the WIM or accessing a live user hive."""
from pathlib import Path
import tempfile
import unittest

from pe_display import HIVES,Offline,VALUES,display_files,digest
from wifi_catalog import PROFILES

HERE=Path(__file__).resolve().parent
WIM=HERE/"out/pe-offline-01/boot.wim"
TOOL=HERE.parent/"downloads/wimlib/wimlib-imagex.exe"

class Display(unittest.TestCase):
    def test_profiles(self):
        self.assertEqual(VALUES,{"LogPixels":240,"Win8DpiScaling":1})
        self.assertEqual(VALUES["LogPixels"]*100//96,250)
        self.assertTrue(PROFILES["Q31"].display250)
        self.assertFalse(PROFILES["Q5"].display250 or PROFILES["Q28"].display250)
        self.assertEqual(set(HIVES),{r"\Windows\System32\config\DEFAULT",r"\Users\Default\NTUSER.DAT"})

    def test_no_foreign_sources(self):
        with tempfile.TemporaryDirectory() as td:
            d=Path(td)
            source=d/'DEFAULT'
            source.write_bytes(b"wrong input")
            target=d/'dst'
            reg=Offline()
            with self.assertRaises(ValueError):
                reg.render(source,target,next(iter(HIVES.values())))
            with self.assertRaises(ValueError):
                reg.render(source,target,digest(source))
            self.assertFalse(target.exists())
            self.assertEqual(source.read_bytes(),b"wrong input")

    def test_launcher(self):
        run=(HERE/"WifiRun.cpp").read_text("utf8")
        self.assertLess(run.index('if(!ready())'),run.index('    preferDesktopScale();'))
        self.assertLess(run.index('    preferDesktopScale();'),run.index('if(!spawn(wifi'))
        fn=run[run.index("static void preferDesktopScale()"):run.index("static DWORD bench()")]
        self.assertIn('OP13_SHELL_PIN',fn)
        self.assertIn("Screen:Set('DPI',250)",fn)
        self.assertNotIn("resolution",fn.lower())
        self.assertIn('GetDpiForSystem()==240',fn)
        self.assertIn('WaitForSingleObject(pi.hProcess,5000)',fn)

    @unittest.skipUnless(WIM.is_file() and TOOL.is_file(),"private PE 01 and wimlib required")
    def test_roundtrip(self):
        with tempfile.TemporaryDirectory() as td:
            commands,outputs=display_files(Path(td),WIM,TOOL)
            reg=Offline()
            self.assertEqual(len(commands),2)
            self.assertEqual(set(outputs),set(HIVES))
            for name,pin in HIVES.items():
                output=outputs[name]
                source=Path(td)/'display-base'/output.name
                self.assertEqual(digest(source),pin)
                self.assertNotEqual(digest(output),pin)
                reg.verify(output)
                with self.assertRaises(ValueError):
                    reg.render(source,source,pin)
                with self.assertRaises(ValueError):
                    reg.render(source,output,pin)
                self.assertEqual(digest(source),pin)

if __name__=="__main__":
    unittest.main()
