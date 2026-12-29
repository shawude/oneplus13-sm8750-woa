"""Hardware-free checks of the WinPE report and temporary boot workflow."""
import unittest
from pathlib import Path
import tempfile
import contextlib
import io
import http.client
import threading
from unittest.mock import patch

import boot_once as boot
import collect
import debug_pc
import publish

class Fake:
    def __init__(self,mode="fastboot",slot="a",model="PJZ110"):
        self.mode,self.slot,self.model=mode,slot,model
        self.calls=[]
    def __call__(self,program,*args,**kw):
        self.calls.append((program,*args))
        if args==("devices",):
            if program==boot.FB and self.mode=="fastboot":
                return boot.SERIAL+"\tfastboot"
            if program==boot.ADB and self.mode=="android":
                return boot.SERIAL+"\tdevice"
            return ""
        if args[:2]!=("-s",boot.SERIAL):
            raise AssertionError("Incorrect target")
        if args[2:4]==("shell","getprop"):
            return {"sys.boot_completed":"1", "ro.product.model":self.model,
                    "ro.boot.slot_suffix":"_"+self.slot}[args[4]]
        if args[2:]==("shell","dumpsys","battery"):
            return getattr(self,"battery","  health: 2\r\n  level: 80\r\n  temperature: 350\r\n")
        if args[2:]==("reboot","bootloader"):
            self.mode="fastboot"
            return ""
        if args[2]=="getvar":
            want=self.slot if args[3]=="current-slot" else getattr(self,"unlocked","yes") if args[3]=="unlocked" else boot.VARS[args[3]]
            return f"{args[3]}: {want}\nFinished. Total time: 0.002s"
        if args[2:] in (("boot",str(boot.IMAGE)),("boot",str(boot.RAM_IMAGE)),("boot",str(boot.UEFI_IMAGE)),("boot",str(boot.C8_IMAGE)),("boot",str(boot.SCAN_IMAGE)),("boot",str(boot.BASELINE_IMAGE)),("boot",str(boot.STATION_IMAGE)),("boot",str(boot.DISCOVER_IMAGE))):
            return "Booting            OKAY [  0.372s]\nFinished."
        raise AssertionError("Unexpected command")
    def writes(self):
        return [t[3] for t in self.calls if len(t)>3 and t[3] not in ("getvar","shell")]

class BootTests(unittest.TestCase):
    def run_kit(self,fake,arm=True,android=True,**kw):
        with contextlib.redirect_stdout(io.StringIO()):
            return boot.start(arm,android,5,call=fake,sleep=lambda _:None,**kw)
    def test_image(self):
        boot.ensure_image(boot.IMAGE)
        with tempfile.TemporaryDirectory() as d:
            p=Path(d)/"other.img"
            p.write_bytes(b"not v43")
            self.assertRaises(RuntimeError,boot.ensure_image,p)
    def test_device(self):
        self.assertFalse(boot.has_device("notours\tfastboot","fastboot"))
        self.assertFalse(boot.has_device(boot.SERIAL+"1\tfastboot","fastboot"))
        self.assertFalse(boot.has_device(boot.SERIAL+"\tunauthorized","device"))
        self.assertTrue(boot.has_device(boot.SERIAL+"\tfastboot","fastboot"))
    def test_getvar(self):
        self.assertTrue(boot.variable_ok("product","sun","(bootloader) product: sun\r\nFinished."))
        self.assertFalse(boot.variable_ok("current-slot","a","current-slot: ab"))
        self.assertFalse(boot.variable_ok("current-slot","a","current-slot: a\ncurrent-slot: b"))
    def test_read_only_default(self):
        for mode in ("android","fastboot"):
            f=Fake(mode)
            self.run_kit(f,False,False)
            self.assertEqual(f.writes(),[])
    def test_wrong_identity(self):
        for f in [Fake("android","b"),Fake("fastboot","b"),Fake("android","a","Other")]:
            self.assertRaises(RuntimeError,self.run_kit,f)
            self.assertEqual(f.writes(),[])
    def test_authorized_once(self):
        for mode,commands in (("android",["reboot","boot"]),("fastboot",["boot"])):
            f=Fake(mode)
            self.assertIn("Booting OKAY",self.run_kit(f))
            self.assertEqual(f.writes(),commands)
    def test_ram(self):
        for lock in ("no","unknown","bad"):
            f=Fake()
            f.unlocked=lock
            self.assertRaises(RuntimeError,self.run_kit,f,ram=True)
            self.assertEqual(f.writes(),[])
        f=Fake("android")
        self.assertIn("v51 Booting OKAY",self.run_kit(f,ram=True))
        self.assertEqual(f.writes(),["reboot","boot"])
        self.assertEqual(f.calls[-1][-1],str(boot.RAM_IMAGE))
    def test_scan_boot(self):
        for mode in ("fastboot","android"):
            f=Fake(mode)
            verified=[]
            self.assertIn("Q32 Booting OKAY",self.run_kit(f,scan=True,verify=verified.append))
            self.assertEqual(verified,[boot.SCAN_IMAGE,boot.SCAN_IMAGE])
            self.assertEqual(f.writes(),["boot"] if mode=="fastboot" else ["reboot","boot"])
            self.assertEqual(f.calls[-1][-1],str(boot.SCAN_IMAGE))
        f=Fake()
        f.unlocked="no"
        self.assertRaises(RuntimeError,self.run_kit,f,scan=True,verify=lambda _:None)
        self.assertRaises(ValueError,self.run_kit,f,scan=True,tested=True)
        self.assertEqual(f.writes(),[])
        for raw in ("","health: 2\nlevel: 20\ntemperature: 340","health: 2\nlevel: 80\ntemperature: 420",
                    "health: 3\nlevel: 80\ntemperature: 330","health: 2\nhealth: 2\nlevel: 85\ntemperature: 330"):
            f=Fake("android")
            f.battery=raw
            self.assertRaises(RuntimeError,self.run_kit,f,scan=True,verify=lambda _:None)
            self.assertEqual(f.writes(),[])

    def test_scan_baseline(self):
        fake=Fake("fastboot")
        verified=[]
        self.assertIn("Q28 Booting OKAY",self.run_kit(fake,baseline=True,verify=verified.append))
        self.assertEqual(verified,[boot.BASELINE_IMAGE,boot.BASELINE_IMAGE])
        self.assertEqual(fake.writes(),["boot"])
        self.assertRaises(ValueError,self.run_kit,Fake(),scan=True,baseline=True)
        self.assertRaises(ValueError,self.run_kit,Fake(),ram=True,baseline=True)
        self.assertNotEqual(boot.SCAN_HASH,boot.BASELINE_HASH)

    def test_discover_boot(self):
        for mode in ("android","fastboot"):
            f=Fake(mode)
            verified=[]
            self.assertIn("Q35 Booting OKAY",self.run_kit(f,discover=True,verify=verified.append))
            self.assertEqual(verified,[boot.DISCOVER_IMAGE]*2)
            self.assertEqual(f.writes(),["reboot","boot"] if mode=="android" else ["boot"])
        f=Fake()
        f.unlocked="no"
        self.assertRaises(RuntimeError,self.run_kit,f,discover=True,verify=lambda _:None)
        self.assertFalse(f.writes())
        self.assertRaises(ValueError,self.run_kit,f,station=True,discover=True)

    def test_station_boot(self):
        for mode in ("android","fastboot"):
            f=Fake(mode)
            verified=[]
            self.assertIn("Q33 Booting OKAY",self.run_kit(f,station=True,verify=verified.append))
            self.assertEqual(verified,[boot.STATION_IMAGE]*2)
            self.assertEqual(f.writes(),["reboot","boot"] if mode=="android" else ["boot"])
        f=Fake("android")
        f.battery=""
        self.assertRaises(RuntimeError,self.run_kit,f,station=True,verify=lambda _:None)
        self.assertFalse(f.writes())
        self.assertRaises(ValueError,self.run_kit,f,scan=True,station=True)
        self.assertRaises(ValueError,self.run_kit,f,baseline=True,station=True)

    def test_station_entry(self):
        import sys
        from unittest.mock import Mock
        host=Mock()
        with tempfile.TemporaryDirectory() as d,patch.dict(sys.modules,{"host_link":host}), \
             patch.object(sys,"argv",["debug_pc.py","--station-usb","--seconds","360"]), \
             patch.object(boot,"STATION_IMAGE",Path(d)/"q33.img"),patch.object(boot,"start") as start, \
             contextlib.redirect_stdout(io.StringIO()):
            debug_pc.main()
            start.assert_not_called()
            boot.STATION_IMAGE.write_bytes(b"test fixture only")
            with patch("builtins.input",return_value="n"):
                debug_pc.main()
            start.assert_not_called()
            with patch("builtins.input",return_value="y"):
                start.return_value="Q33 Booting OKAY"
                debug_pc.main()
            start.assert_called_once_with(True,True,station=True)
            host.listen.assert_called_once_with(360,2)

    def test_scan_entry(self):
        import sys
        from unittest.mock import Mock
        host=Mock()
        with tempfile.TemporaryDirectory() as d,patch.dict(sys.modules,{"host_link":host}), \
             patch.object(sys,"argv",["debug_pc.py","--scan-usb","--seconds","360"]), \
             patch.object(boot,"SCAN_IMAGE",Path(d)/"q32.img"),patch.object(boot,"start") as start, \
             contextlib.redirect_stdout(io.StringIO()):
            with patch("builtins.input",side_effect=AssertionError):
                debug_pc.main()
            start.assert_not_called()
            boot.SCAN_IMAGE.write_bytes(b"test fixture only")
            with patch("builtins.input",return_value="n"):
                debug_pc.main()
            start.assert_not_called()
            with patch("builtins.input",return_value="Y"):
                start.return_value="not started"
                debug_pc.main()
                host.listen.assert_not_called()
                start.return_value="Q32 Booting OKAY"
                debug_pc.main()
            start.assert_called_with(True,True,scan=True)
            host.listen.assert_called_once_with(360,2)

    def test_known_c8(self):
        boot.ensure_image(boot.C8_IMAGE)
        f=Fake("fastboot")
        self.assertIn("v50 RAM Booting OKAY",self.run_kit(f,tested=True))
        self.assertEqual(f.calls[-1][-1],str(boot.C8_IMAGE))
        self.assertEqual(f.writes(),["boot"])
        f=Fake()
        f.unlocked="no"
        self.assertRaises(RuntimeError,self.run_kit,f,tested=True)
        self.assertEqual(f.writes(),[])
    def test_uefi_only(self):
        boot.ensure_image(boot.UEFI_IMAGE)
        f=Fake("fastboot")
        self.assertIn("03 高级工具",self.run_kit(f,uefi=True))
        self.assertEqual(f.calls[-1][-1],str(boot.UEFI_IMAGE))
        self.assertEqual(f.writes(),["boot"])
        f=Fake("fastboot")
        f.unlocked="no"
        self.assertRaises(RuntimeError,self.run_kit,f,uefi=True)
        self.assertRaises(ValueError,self.run_kit,f,ram=True,uefi=True)
        self.assertEqual(f.writes(),[])
    def test_hash_changed(self):
        checks=iter((True,False))
        def guard(_):
            if not next(checks): raise RuntimeError("changed")
        f=Fake()
        self.assertRaises(RuntimeError,self.run_kit,f,verify=guard)
        self.assertEqual(f.writes(),[])

class ReportTests(unittest.TestCase):
    def test_local_receiver(self):
        with tempfile.TemporaryDirectory() as d,patch.object(collect,"LAN",Path(d)):
            with debug_pc.lan.WifiSession(("127.0.0.1",0),Path(d)) as srv:
                srv.allowed.clear()
                srv.daemon_threads=False
                worker=threading.Thread(target=srv.serve_forever,args=(0.05,))
                worker.start()
                try:
                    def request(method,path,body=None):
                        with contextlib.closing(http.client.HTTPConnection(*srv.server_address,timeout=3)) as c:
                            c.request(method,path,body)
                            r=c.getresponse()
                            return (r.status,r.read())
                    with contextlib.redirect_stdout(io.StringIO()),contextlib.redirect_stderr(io.StringIO()):
                        self.assertEqual(request("GET","/op13-ready"),(200,b"OP13-WIFI/1\n"))
                        self.assertEqual(request("GET","/run.cmd")[0],404)
                        self.assertEqual(request("POST","/report",b"not a report")[0],400)
                        self.assertIsNone(debug_pc.newest())
                        raw=collect.HEADER+b" Lab ===\nRESULT: host_test\n"
                        self.assertEqual(request("POST","/report",raw),(200,b"OK\n"))
                        self.assertEqual(debug_pc.newest().read_bytes(),raw)
                        self.assertEqual((Path(d)/"last_report.txt").read_bytes(),raw)
                finally:
                    srv.shutdown()
                    worker.join(timeout=3)
    def test_versioned_kit(self):
        with tempfile.TemporaryDirectory() as d,patch.object(publish,"lan",Path(d)):
            root=Path(d)
            (root/"OP13-WiFi.exe").write_bytes(b"older")
            (root/"run.cmd").write_bytes(b"old launcher")
            with contextlib.redirect_stdout(io.StringIO()):
                publish.publish()
            self.assertEqual((root/"OP13-WiFi.exe").read_bytes(),b"older")
            self.assertEqual((root/"run.cmd").read_bytes(),b"old launcher")
            self.assertRaises(IOError,publish.issue,root/"run.cmd",b"different")
            with debug_pc.lan.WifiSession(("127.0.0.1",0),root) as srv:
                t=threading.Thread(target=srv.serve_forever,args=(0.05,))
                t.start()
                def get(path):
                    with contextlib.closing(http.client.HTTPConnection(*srv.server_address,timeout=3)) as c:
                        c.request("GET",path)
                        r=c.getresponse()
                        return r.status,r.read()
                try:
                    with contextlib.redirect_stderr(io.StringIO()):
                        status,launcher=get("/run.cmd")
                        self.assertEqual(status,200)
                        self.assertIn(publish.rel.APP_HASH.encode(),launcher)
                        self.assertIn(b"/Q5.exe",launcher)
                        self.assertEqual(get("/Q5.exe"),(200,publish.app.read_bytes()))
                        self.assertEqual(get("/OP13-WiFi.exe")[0],404)
                finally:
                    srv.shutdown()
                    t.join(timeout=3)
    def test_q4_summary(self):
        body=(b"BUNDLE: abc\nSYS_FILE: abc\nQUEUES: first=169\n"
              b"[wifi] stat stage=4 scans=0 bss=0 err=0\n"
              b"[wifi] stat stage=5 scans=0 bss=0 err=-11\n"
              b"failed to create WMI vdev 0: -11\n[wifi] scan_done bss_count=0\n"
              b"[wifi] bss PRIVATE\n")
        s="\n".join(collect.summary(body))
        self.assertIn("SYS_FILE: abc",s)
        self.assertIn("WMI vdev creation failed",s)
        self.assertNotIn("stage=4",s)
        self.assertNotIn("PRIVATE",s)
        self.assertIn("aborted","\n".join(collect.summary(b"wifi: scan 1 finished (aborted), 0 networks\n")))
    def test_observed(self):
        def summary(name):
            return "\n".join(collect.summary(collect.read_only(collect.LAN/"reports"/name)))
        self.assertIn("WARNING:",summary("20261214-011005-864546.bin"))
        s=summary("20261214-011519-484440.bin")
        self.assertNotIn("WARNING:",s)
        self.assertIn("Last matched CE3 sample: 2a_macbuf161",s)
        self.assertIn("2b_macbuf169 (rc=0 credit=0 hp=64 tp=60)",s)
    def test_htt(self):
        sample=(b"htt_sample ring=160 sel=0 ce=4 hp=16 tp=16 initial=12 early=12 cr=2\n"
                b"htt_sample ring=169 sel=1 ce=4 hp=44 tp=20 initial=20 early=20 cr=2\n"
                b"[wifi] bss PRIVATE\n")
        s="\n".join(collect.summary(sample))
        self.assertIn("CE4 filter 169",s)
        self.assertIn("1 HTT sample(s) caught up",s)
        self.assertNotIn("PRIVATE",s)
    def test_import(self):
        with tempfile.TemporaryDirectory() as d,patch.object(collect,"LAN",Path(d)):
            p=Path(d)/"20261214-011519-123-aabbccdd.txt"
            p.write_bytes(b"not a report")
            self.assertIsNone(collect.copy_report(p))
            p.write_bytes(collect.HEADER+b" Lab ===\nRESULT: ok")
            with contextlib.redirect_stdout(io.StringIO()):
                target=collect.copy_report(p)
            self.assertEqual(target.read_bytes(),p.read_bytes())
            self.assertIsNone(collect.copy_report(p))
            p.write_bytes(b"x"*(collect.LIMIT+1))
            self.assertRaises(ValueError,collect.copy_report,p)

if __name__=="__main__":
    unittest.main()
