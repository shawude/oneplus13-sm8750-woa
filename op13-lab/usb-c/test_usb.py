"""Hardware-free end-to-end tests of the lab USB protocol and build artifacts."""
from pathlib import Path
import ctypes as c
from contextlib import redirect_stdout
import hashlib
import io
import re
import struct
import tempfile
import unittest
from unittest.mock import patch, Mock

import build_link as b
import host_link as h
import transfer as t

FAKE_PATH=r"\\?\usb#vid_1209&pid_0001#6&0000&0&1#"+h.PC_GUID
FRAME=(h.HEADER+b"htt_probe 2a_macbuf161: rc=0 cr=1 hp=60 tp=60\n"
       b"[wifi] stat stage=5 scans=0 bss=0 err=-11\nEND\n").ljust(4095,b"\0")

class Fake(h.Link):
    """Drive exactly the PC implementation, replacing only external ABI calls."""
    def __init__(self,report=FRAME):
        self.report=report
        self.events=[]
        self.writes=[]
        self.create=lambda *args:self.events.append(("open",args)) or 123
        self.init=lambda fd,handle:self.set(handle,h.ptr,456)
        self.close=lambda fd:self.events.append(("close",fd))
        self.free=lambda handle:self.events.append(("free",handle.value))
        self.policy=lambda handle,ep,code,size,t:self.events.append(("policy",ep,code,size,self.get(t,h.u32))) or 1
        self.interface=lambda handle,n,d:self.assign(d,h.Interface(9,4,0,0,2,255,0,0,0))
        self.pipe=lambda handle,alt,i,p:self.assign(p,h.Pipe(2,(0x02,0x81)[i],512,0))
    def get(self,ptr,kind):
        return c.cast(ptr,c.POINTER(kind)).contents.value
    def set(self,ptr,kind,value):
        c.cast(ptr,c.POINTER(kind)).contents.value=value
        return 1
    def assign(self,ptr,src):
        c.memmove(ptr,c.byref(src),c.sizeof(src))
        return 1
    def read(self,handle,ep,buf,n,got,o):
        assert n==4096 and n>=len(self.report) and o is None and ep==0x81
        self.events.append(("read",ep,n))
        c.memmove(buf,self.report,len(self.report))
        return self.set(got,h.u32,len(self.report))
    def write(self,handle,ep,buf,n,sent,o):
        assert ep==2 and o is None
        self.writes.append(c.string_at(buf,n))
        self.events.append(("write",ep,n))
        return self.set(sent,h.u32,n)

class Usb(unittest.TestCase):
    def setUp(self):
        self.tmp=tempfile.TemporaryDirectory()
        self.out=Path(self.tmp.name).resolve()
    def tearDown(self):
        self.tmp.cleanup()
    def run_link(self,link):
        with redirect_stdout(io.StringIO()):
            return link.receive(FAKE_PATH,self.out)
    def test_exchange(self):
        f=Fake()
        path=self.run_link(f)
        self.assertEqual(f.writes,[b"OP13-ACK/1\n"])
        self.assertEqual(path.read_bytes(),FRAME.rstrip(b"\0"))
        self.assertEqual(f.events[0][1],(FAKE_PATH,0xc0000000,3,None,3,0x40000000,None))
        self.assertEqual(f.events[1:],[("policy",129,3,4,6000),("policy",2,3,4,6000),
                                     ("read",129,4096),("write",2,11),("free",456),("close",123)])
    def test_other_interface(self):
        f=Fake()
        for path in (FAKE_PATH[:-1],FAKE_PATH.replace("1209","1200"),FAKE_PATH+"\\",FAKE_PATH.replace("0001","0002")):
            self.assertRaises(ValueError,f.receive,path,self.out)
        self.assertEqual(f.events,[])
    def test_io_error(self):
        for step in ("init","interface","pipe","policy","read","write"):
            f=Fake()
            setattr(f,step,lambda *x:0)
            self.assertRaises(OSError,self.run_link,f)
            self.assertEqual(f.events[-1],("close",123))
            if step!="init": self.assertEqual(f.events[-2],("free",456))
            self.assertFalse(f.writes)
    def test_no_ack_on_bad_packet(self):
        for packet in (FRAME[:120],FRAME+b"\0",FRAME.replace(b"htt_probe ",b"dummy_log "),
                       FRAME.replace(b"stage=",b"stage\0"),FRAME.replace(b"\nEND",b" END")):
            f=Fake(packet)
            self.assertRaises(ValueError,self.run_link,f)
            self.assertFalse(f.writes)
            self.assertEqual(f.events[-2:],[("free",456),("close",123)])
        self.assertFalse(list(self.out.iterdir()))
    def test_failed_persistence(self):
        f=Fake()
        with patch.object(h,"persist",side_effect=OSError("disk full")):
            self.assertRaises(OSError,self.run_link,f)
        self.assertFalse(f.writes)
    def test_duplicate(self):
        f=Mock()
        f.interfaces.return_value=[FAKE_PATH]*2
        with patch.object(h,"Link",return_value=f),redirect_stdout(io.StringIO()):
            self.assertRaises(ValueError,h.listen,2)
        f.receive.assert_not_called()
    def test_device_constants(self):
        self.assertEqual(b.PC_GUID,h.PC_GUID)
        self.assertEqual(b.PID,1)
        cpp=(b.SRC/"Link.cpp").read_text(encoding="utf-8")
        self.assertIn(h.ACK.decode().replace("\n","\\n"),cpp)
        self.assertIn(h.HEADER.decode().replace("\n","\\n"),cpp)
        fields=[]
        for table in ("keys","history"):
            keys=re.search(r"\*"+table+r"\[\]=\{(.+?)\};",cpp,re.S).group(1)
            fields.extend(x.encode() for x in re.findall(r'"([^"]+)"',keys))
        self.assertCountEqual(fields,h.ALLOWED)
    def test_descriptors(self):
        desc,compat,prop=b.descriptors()
        self.assertEqual((desc[:2],desc[4:8]),(b"\x09\x04",bytes((2,255,0,0))))
        self.assertEqual(struct.unpack_from("<BBBBHB",desc,9),(7,5,0x81,2,512,0))
        self.assertEqual(struct.unpack_from("<BBBBHB",desc,16),(7,5,2,2,512,0))
        self.assertEqual(struct.unpack_from("<IHHB7xBB8s8s6x",compat),(len(compat),256,4,1,0,1,b"WINUSB\0\0",b"\0"*8))
        self.assertEqual(struct.unpack_from("<IHHH",prop),(len(prop),256,5,1))
        length,kind,n=struct.unpack_from("<IIH",prop,10)
        self.assertEqual((length,kind),(len(prop)-10,7))
        self.assertEqual(prop[20:20+n].decode("utf-16-le"),"DeviceInterfaceGUIDs\0")
        size,=struct.unpack_from("<I",prop,20+n)
        self.assertEqual(size,len(prop)-(24+n))
        self.assertEqual(prop[24+n:].decode("utf-16-le"),h.PC_GUID+"\0\0")
    def test_ufx_binding_from_iso(self):
        import sys
        sys.path.append(str(b.OUT/"reg-lib"))
        from Registry import Registry
        name=r"Control\Wdf\Kmdf\UFX\Versions\1\1"
        for origin in ("usb-iso","usb-pe"):
            r=Registry.Registry(io.BytesIO((b.OUT/origin/"SYSTEM").read_bytes()))
            base="ControlSet%03d\\"%r.open("Select").value("Default").value()
            service=r.open(base+"Services\\ufxsynopsys")
            dep=[x for x in service.value("DependOnService").value() if x]
            self.assertEqual(dep,["ufx01000"])
            if origin=="usb-iso":
                value=r.open(base+name).value("Service")
                self.assertEqual(value.value(),"Ufx01000")
                self.assertEqual(value.value_type_str(),"RegSZ")
                key=r.open(base+"Services\\"+value.value())
                self.assertEqual(key.value("Start").value(),3)
                self.assertEqual(key.value("Type").value(),1)
                self.assertEqual(key.value("ImagePath").value().lower(),r"system32\drivers\ufx01000.sys")
            else:
                self.assertRaises(Registry.RegistryKeyNotFoundException,r.open,base+name)
                self.assertRaises(Registry.RegistryKeyNotFoundException,r.open,base+r"Services\Ufx01000")
        cpp=(b.SRC/"Link.cpp").read_text("utf-8")
        self.assertIn(r'Control\\Wdf\\Kmdf";',cpp)
        self.assertIn(r'{L"UFX",L"Versions",L"1",L"1"}',cpp)
        self.assertIn('str(k,L"Service",L"Ufx01000")',cpp)
        self.assertLess(cpp.index("if(!kmdfMapping(true)"),cpp.index('UpdateDriverForPlugAndPlayDevicesW'))
        self.assertEqual(b.sha(b.OUT/"usb-pe/usbxhci.inf"),b.HOST_INF_HASH)
    def test_c2_release(self):
        out=b.OUT/"C2"
        files={name:digest for digest,name in (line.split() for line in (out/"SHA256SUMS.txt").read_text().splitlines())}
        self.assertEqual(files["ufx01000.sys"],b.UFX_HASH)
        self.assertEqual(files["Op13Link.cat"],b.C1_CAT_HASH)
        self.assertEqual(files["C2.exe"],"f9d09a67b585cdc6335b960bbd2e7082788e55f5a3243c5b2a14e9acb3a4d755")
        self.assertEqual(b.sha(out/"C2.exe"),files["C2.exe"])
        pe=b.pefile.PE(str(out/"C2.exe"))
        self.assertEqual(pe.FILE_HEADER.Machine,0xaa64)
        self.assertEqual(pe.OPTIONAL_HEADER.Subsystem,2)
        imports={e.name for table in pe.DIRECTORY_ENTRY_IMPORT for e in table.imports}
        self.assertIn(b"UpdateDriverForPlugAndPlayDevicesW",imports)
        self.assertFalse({b"ExitWindowsEx",b"InitiateSystemShutdownExW",b"RegDeleteTreeW",b"DeviceInstallExW"} & imports)
        pe.close()
    def test_c3_service_query(self):
        # C2 used sizeof(raw)==512 KiB and collapsed the failed query into 0xD.
        # C3 exercises the actual read-only QueryServiceConfigW on x64 at build time.
        cpp=(b.OUT/'C3/source/Link.cpp').read_text('utf-8')
        self.assertIn('BYTE configBytes[8192]',cpp)
        self.assertIn('QueryServiceConfigW(svc,cfg,sizeof(configBytes),&need)',cpp)
        self.assertNotIn('QueryServiceConfigW(s,cfg,sizeof(raw)',cpp)
        self.assertIn('P3Q',cpp)
        self.assertIn('P3B',cpp)
        self.assertIn('P3T',cpp)
        self.assertEqual(b.sha(b.OUT/"C3/C3.exe"),"df9556831ab7c1fcc7e285d47dacb6fa75557f7527ca3224b1bf842bc8cd8f4f")
        pe=b.pefile.PE(str(b.OUT/"C3/C3.exe"))
        self.assertEqual(pe.FILE_HEADER.Machine,0xaa64)
        funcs={entry.name for table in pe.DIRECTORY_ENTRY_IMPORT for entry in table.imports}
        self.assertIn(b"QueryServiceConfigW",funcs)
        self.assertFalse({b"ChangeServiceConfigW",b"DeleteService",b"ExitWindowsEx"} & funcs)
        pe.close()
    def test_c4_release(self):
        self.assertEqual(b.sha(b.OUT/"C4/C4.exe"),"2ad6887a60f2d4e58c6142957836f776d6f1902a3b16c439d50929b725baac25")
    def test_c5_release(self):
        self.assertEqual(b.sha(b.OUT/"C5/C5.exe"),"5e40ea9641f285c73a8b00add04f29a0ac9b89618b5db640b58e5e8fce8cd156")
    def test_c6_release(self):
        self.assertEqual(b.sha(b.OUT/"C6/C6.exe"),"fcbafd15ea3aa791acb37e9e7fd41d2b292225a6359f4b161b6865c7491308d2")
    def test_c7_release(self):
        self.assertEqual(b.sha(b.OUT/"C7/C7.exe"),"ee3a5d2d6fec9556bd4df218fe21744e7fd64cf958147dca33b0d04dfe90467b")
    def test_c8_release(self):
        self.assertEqual((t.BUILD,t.FILENAME),("C8","USB直连-C8.exe"))
        out=b.OUT/t.BUILD
        files={name:digest for digest,name in (line.split() for line in (out/"SHA256SUMS.txt").read_text().splitlines())}
        self.assertEqual(b.sha(t.PACKAGE),t.SHA)
        self.assertEqual(files["C8.exe"],t.SHA)
        self.assertEqual(files["ufx01000.sys"],b.UFX_HASH)
        self.assertEqual(files["Op13Link.cat"],b.sha(out/"package/Op13Link.cat"))
        self.assertEqual(files["Op13Session.sys"],b.sha(out/"package/Op13Session.sys"))
        self.assertEqual((out/"package/Op13Link.inf").read_text("utf-16"),(b.SRC/"Op13Session.inf").read_text("utf-8"))
        self.assertEqual((out/"session_inputs.txt").read_text("ascii"),b.session_inputs(out/"package"))
        with b.pefile.PE(str(t.PACKAGE)) as pe:
            self.assertEqual((pe.FILE_HEADER.Machine,pe.OPTIONAL_HEADER.Subsystem),(0xaa64,2))
            entries={r.id:r.directory.entries[0].data.struct for group in pe.DIRECTORY_ENTRY_RESOURCE.entries
                     if group.id==10 for r in group.directory.entries}
            self.assertEqual(set(entries),{201,202,203,204})
            for n,name in enumerate(("ufx01000.sys","Op13Link.inf","Op13Link.cat","Op13Session.sys"),201):
                item=entries[n]
                self.assertEqual(hashlib.sha256(pe.get_data(item.OffsetToData,item.Size)).hexdigest(),files[name])
            funcs={entry.name for table in pe.DIRECTORY_ENTRY_IMPORT for entry in table.imports}
            self.assertTrue({b"StartTraceW",b"ControlTraceW",b"CM_Get_Child",b"CM_Get_Sibling",b"CM_Reenumerate_DevNode",
                             b"QueryServiceConfigW",b"UpdateDriverForPlugAndPlayDevicesW"}<=funcs)
            self.assertFalse({b"ChangeServiceConfigW",b"DeleteService",b"ExitWindowsEx",b"RegDeleteTreeW"}&funcs)
        cpp=(b.SRC/"Link.cpp").read_text("utf-8")
        self.assertLess(cpp.index("if(!configure()||!prepared()"),cpp.index("UpdateDriverForPlugAndPlayDevicesW"))
        self.assertLess(cpp.index("if(!switching&&(!prepared()"),cpp.index("startUfxTrace();"))
        self.assertLess(cpp.index("startUfxTrace();"),cpp.index("UpdateDriverForPlugAndPlayDevicesW"))
    def test_transfer(self):
        dest=self.out/"OP13"
        dest.mkdir()
        marker=dest/"C1.exe"
        marker.write_bytes((b.OUT/"C1/C1.exe").read_bytes())
        with patch.object(t,"find_stick",return_value=self.out),patch.object(t,"MARKERS",{"C1.exe":t.MARKERS["C1.exe"]}):
            target=t.check()
            self.assertEqual(target,dest/t.FILENAME)
            self.assertTrue(t.copy_verified(target))
            self.assertEqual(t.digest(target),t.SHA)
            self.assertFalse(t.copy_verified(target))
            target.write_bytes(b"keep this")
            self.assertRaises(ValueError,t.copy_verified,target)
            self.assertEqual(target.read_bytes(),b"keep this")
            self.assertEqual(t.digest(marker),t.MARKERS["C1.exe"])
    def test_transfer_changed(self):
        folder=self.out/"OP13"
        folder.mkdir()
        with patch.object(t,"find_stick",return_value=self.out):
            self.assertRaises(ValueError,t.check)
        with patch.object(t,"check",side_effect=[folder/t.FILENAME,self.out/t.FILENAME]):
            self.assertRaises(ValueError,t.copy_verified,folder/t.FILENAME)
        self.assertFalse(list(folder.iterdir()))
    def test_decline_transfer(self):
        with patch.object(t,"check",return_value=self.out/t.FILENAME),patch.object(t,"copy_verified") as copy,\
             patch('builtins.input',return_value='n'),redirect_stdout(io.StringIO()):
            self.assertFalse(t.ask())
        copy.assert_not_called()
    def test_release(self):
        out=b.OUT/"C1"
        files={name:digest for digest,name in (line.split() for line in (out/"SHA256SUMS.txt").read_text().splitlines())}
        self.assertEqual(files["ufx01000.sys"],b.UFX_HASH)
        self.assertEqual(files["C1.exe"],"a95466a526f189356d9bb53ed64a51fae9a35614831b4ca3ddc2f75e3adf52fb")
        self.assertEqual(b.sha(out/"C1.exe"),files["C1.exe"])
        pe=b.pefile.PE(str(out/"C1.exe"))
        self.assertEqual(pe.FILE_HEADER.Machine,0xaa64)
        self.assertEqual(pe.OPTIONAL_HEADER.Subsystem,2)
        entries={r.id:r.directory.entries[0].data.struct for t in pe.DIRECTORY_ENTRY_RESOURCE.entries
                 if t.id==10 for r in t.directory.entries}
        for n,name in enumerate(("ufx01000.sys","Op13Link.inf","Op13Link.cat"),201):
            item=entries[n]
            self.assertEqual(hashlib.sha256(pe.get_data(item.OffsetToData,item.Size)).hexdigest(),files[name])
        pe.close()

if __name__=="__main__":
    unittest.main()
