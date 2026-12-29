"""C8 USB event / short-packet replays via two standard pipes, no device access."""
from pathlib import Path
import tempfile
import subprocess as sp
import pefile
import build_link as b
import host_link as h
from test_pe_logic import take, CLIENT
from test_usb import Fake, FAKE_PATH
from unittest.mock import patch

def cases():
    # Never send stored log bytes to real USB or the network.
    yield "empty",b""
    yield "Q4 snapshot",b"Q4 fixture\n[wifi] bss PRIVATE\n"
    yield "Q2 simulator", (b"htt_sample ring=160 sel=0 ce=4 hp=16 tp=16 initial=12 early=16 cr=2\n"
                           b"htt_sample ring=169 sel=1 ce=4 hp=44 tp=20 initial=20 early=20 cr=2\n"
                           b"[wifi] bss PRIVATE\n[wifi] scan_done bss_count=0\n")
    yield "large input",(b"htt_probe 1_refill160: rc=0 cr=2 hp=56 tp=56\n"*5000)
    yield "latest",(b"[wifi] stat stage=5 scans=0 bss=0 err=-11\nstuck: ce4 src old\n" +
                    b"htt_probe 1_refill160: rc=0 cr=2 hp=56 tp=56\n"*5000 +
                    b"[wifi] bss PRIVATE\nstuck: ce4 src new\n[wifi] stat stage=6 scans=1 bss=4 err=0\n"+
                    b"[wifi] stat stage=7 unfinished")
    yield "invalid bytes", b"htt_probe \x1b[32m\n[wifi] bss PRIVATE\nhtt_sel "+b"a"*200+b"\n"
    for file in sorted((b.LAB.parent/"lan-debug/reports").glob("20261214-01*.bin")):
        if not file.is_file() or file.is_symlink() or file.stat().st_size>270000: continue
        yield file.name,file.read_bytes()
def main():
    client=CLIENT.read_text("utf-8")
    source="\n".join(take(client,start,end) for start,end in [
        ("static bool match(","static bool starts("),
        ("static BYTE tx[","static HANDLE stopEvent;"),
        ("static USBFN_CLASS_INFORMATION_PACKET classes;","static ULONG problemStatus(")])
    source=source.replace("GetTickCount64()","fakeTicks()")
    with tempfile.TemporaryDirectory(dir=b.OUT,prefix="lab-usb-io-") as temp:
        root=Path(temp)
        b.require(root.resolve().parent==b.OUT,"Wrong test folder")
        (root/"transport.inl").write_text(source,encoding="utf-8")
        inc=b.WIN/'Include'/b.VER
        flags=[]
        for item in (root,b.VC,inc/'ucrt',inc/'um',inc/'shared'): flags+=['-isystem',item]
        sp.run([b.CLANG/'clang++.exe','--target=x86_64-pc-windows-msvc','-std=c++17','-O2',
                '-ffreestanding','-fno-builtin','-fno-stack-protector','-fno-exceptions','-fno-rtti',
                '-DUNICODE','-D_UNICODE','-D_WIN32_WINNT=0x0A00',*flags,'-c',b.SRC/'test_transport.cpp',
                '-o','test.obj'],cwd=root,check=True)
        sp.run([b.CLANG/'lld-link.exe','/entry:entry','/subsystem:console','/nodefaultlib','/opt:ref','/machine:x64',
                '/libpath:'+str(b.WIN/'Lib'/b.VER/'um/x64'),'test.obj','kernel32.lib','user32.lib','/out:test.exe'],
                cwd=root,check=True)
        exe=root/"test.exe"
        with pefile.PE(str(exe)) as pe:
            entries={(table.dll.lower(),e.name) for table in pe.DIRECTORY_ENTRY_IMPORT for e in table.imports}
        allowed={(b'kernel32.dll',fn) for fn in (b'lstrcmpW',b'ExitProcess',b'GetStdHandle',b'ReadFile',b'WriteFile')}
        allowed.update({(b'user32.dll',b'wsprintfA'),(b'user32.dll',b'wsprintfW')})
        b.require(entries<=allowed,"Unexpected external import: "+str(entries-allowed))
        for label,sample in cases():
            result=sp.run([exe],input=sample,capture_output=True,cwd=root,timeout=6)
            b.require(result.returncode==0,f"Transport replay failed at test_transport.cpp:{result.returncode}")
            b.require(len(result.stdout)==2*h.REPORT_LEN,"Expected two complete frames")
            initial,final=result.stdout[:h.REPORT_LEN],result.stdout[h.REPORT_LEN:]
            body=h.parse(final)
            # Feed the actual C++ frames through the PC's WinUSB client, replacing
            # only WinUSB calls. Check the exact bytes simulated on the C++ side.
            f=Fake(initial)
            def respond(*args):
                result=Fake.write(f,*args)
                f.report=final
                return result
            f.write=respond
            with patch.object(h.secrets,"randbelow",return_value=0xAB12009F-1):
                report=f.receive(FAKE_PATH,root/"rx")
            b.require(report.read_bytes()==body and f.writes==[b"OP13-NEXT/1 AB12009F\n",h.ACK],"Wire mismatch")
            b.require(b"PRIVATE" not in body and b"bss PRIVATE" not in body,"Unexpected content")
            if label=="20261214-011519-484440.bin":
                b.require(b"htt_probe 2b_macbuf169" in body and b"stuck: ce4 src" in body,"Missing CE evidence")
            if label=="Q2 simulator": b.require(body.count(b"htt_sample")==2,"Missing Q2 sample")
            if label in ("empty","invalid bytes"):
                b.require(body==h.HEADER+b"usb_c8 round=1 echo=AB12009F speed=2 events=134 sys=unknown running=0\nEND\n","Expected only a handshake")
            if label=="Q4 snapshot": b.require(b"wifi_q4 source=1 state=1 win32=0 stage=6 scans=2 bss=8 err=0" in body,"Missing result")
            if label=="latest":
                b.require(b"stage=6 scans=1 bss=4 err=0" in body and body.count(b"stat stage=")==1 and
                          b"ce4 src new" in body and b"ce4 src old" not in body,"stale status")
            print("PASS",label,"- 34 simulated device paths, parsed",len(body),"bytes")
if __name__=="__main__":
    main()
