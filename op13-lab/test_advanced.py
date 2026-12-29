"""Replay UEFI Link against the actual PC parser. Never open hardware."""
from pathlib import Path
import ctypes as c
import struct
import subprocess
import sys
import tempfile
import pefile
from build import ROOT,LLVM
sys.path.insert(0,str(ROOT/'usb-c'))
import uefi_link as link

def main():
    base=ROOT.parent/'Mu-Silicium'
    mu=base/'Mu_Basecore'
    apps=base/'Platforms/OnePlus/dodgePkg/Application'
    dirs=[mu/'MdePkg/Include/X64',mu/'MdePkg/Include',mu/'ShellPkg/Application/Shell',
          base/'Silicon/Qualcomm/QcomPkg/Include',apps/'PhoneLink',apps/'StorageInfo',apps/'UsbDiag']
    flags=[arg for path in dirs for arg in ('-isystem',path)]
    with tempfile.TemporaryDirectory() as temp:
        subprocess.run([LLVM/'clang.exe','--target=x86_64-pc-windows-msvc','-std=c11','-ffreestanding',
            '-fno-builtin','-fno-stack-protector','-fshort-wchar','-Wall','-Werror','-O2',
            *flags,'-c',ROOT/'test_advanced.c','-o','test.obj'],cwd=temp,check=True)
        subprocess.run([LLVM/'lld-link.exe','/dll','/noentry','/nodefaultlib','/machine:x64',
                        'test.obj','/out:test.dll'],cwd=temp,check=True)
        path=Path(temp)/"test.dll"
        with pefile.PE(str(path)) as pe: assert not hasattr(pe,'DIRECTORY_ENTRY_IMPORT')
        lib=c.CDLL(str(path))
        lib.Setup.argtypes=[c.c_ubyte,c.c_ubyte,c.c_ushort,c.c_ushort,c.c_ushort,c.c_void_p]
        lib.Round.argtypes=[c.c_char_p,c.c_size_t,c.c_void_p]
        def setup(t,r,v=0,i=0,n=0):
            a=c.create_string_buffer(1024)
            size=lib.Setup(t,r,v,i,n,a)
            if size==-1:return None
            assert 0<=size<=n
            return a.raw[:size]
        def transfer(data):
            a=c.create_string_buffer(1024)
            n=lib.Round(data,len(data),a)
            assert n>=0,n
            return a.raw[:n]
        try:
            for test in (lib.Cards,lib.Pad,lib.Drp):
                n=test();assert n==0,(test.__name__,n)
            for mode in (0,1):
                assert lib.Begin(mode)==0
                desc=setup(128,6,256,n=255)
                assert len(desc)==18 and desc[8:12]==bytes.fromhex("09120200")
                cfg=setup(128,6,512,n=255)
                assert len(cfg)==32 and cfg[14:17]==b"\xff\0\0"
                assert cfg[20]==129 and cfg[27]==1 and cfg[22:24]==b"\0\2"
                assert setup(128,6,512,n=9)==cfg[:9]
                assert setup(128,6,0x03ee,n=18)[2:16].decode("utf-16-le")=="MSFT100"
                assert setup(0xc0,33,i=4,n=40)[18:24]==b"WINUSB"
                prop=setup(0xc1,33,i=5,n=65535)
                assert len(prop)==146 and prop[20:62].decode("utf-16-le")=="DeviceInterfaceGUIDs\0"
                assert prop[66:].decode("utf-16-le")==link.GUID+"\0\0"
                assert setup(0xc0,99,i=4,n=4096) is None
                assert setup(0,9,2) is None
                assert setup(0,9,1)==b""
                assert setup(128,8,n=1)==b"\x01"
                for bad in [b"",b"x"*16,b"x"*1024,b"DGE1PING"+bytes(8),
                            link.REQUEST.pack(b"DGE1ACK!",1,0xfffffffe)]:
                    assert transfer(bad)==b""
                replies=[]
                for i in range(1,101):
                    data=link.exchange(lambda msg:replies.append(transfer(msg)),lambda:replies.pop(0))
                    assert data==dict(version=51,speed=3,resets=1,completed=i,uptime=0,width=1440,height=3168)
                token=link.REQUEST.pack(b"DGE1PING",9,0xfffffff6)
                assert transfer(token)[:8]==b"DGE1PONG"
                assert not transfer(link.REQUEST.pack(b"DGE1ACK!",8,0xfffffff7))
                assert lib.Disconnect()==0
                assert setup(0,9,1)==b""
                assert not transfer(link.REQUEST.pack(b"DGE1ACK!",9,0xfffffff6))
                assert lib.Speed(0)==512
                assert lib.Speed(1)==-1 and lib.Speed(6)==-1
                assert lib.Speed(2)==64
                assert setup(128,6,512,n=255)[22:24]==bytes((64,0))
                for speed in (4,5):
                    assert lib.Speed(speed)==1024
                    assert setup(128,6,256,n=18)[7]==9
                    ss=setup(128,6,512,n=65535)
                    assert len(ss)==44 and ss[22:24]==bytes((0,4)) and ss[25:27]==bytes((6,48))
                    assert len(setup(128,6,0x0f00,n=255))==22
                    assert setup(0,9,1)==b""
                    assert link.exchange(lambda msg:replies.append(transfer(msg)),lambda:replies.pop(0))["speed"]==speed
                assert lib.Disconnect()==0
            for forged in (b"",b"DGE1PONG"+bytes(24),b"A"*32):
                try:link.exchange(lambda _:None,lambda:forged)
                except ValueError:pass
                else:raise AssertionError("Bad echo accepted")
            assert not link.DEVICE.fullmatch(r"\\?\usb#vid_1209&pid_0001#dev#"+link.GUID)
            assert link.DEVICE.fullmatch(r"\\?\usb#vid_1209&pid_0002#dev#"+link.GUID)
        finally:
            import _ctypes
            _ctypes.FreeLibrary(lib._handle)
    print("PASS: DRP gates, physical-key editor, UFS/RPMB metadata, Microsoft descriptors, two EP0 modes, 204 simulated exchanges including USB 3.x, disconnect and invalid frames")
if __name__=="__main__":main()
