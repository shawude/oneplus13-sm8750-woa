"""Run the actual PE agent with a fake sensor and fake input sink on x64."""
from pathlib import Path
import subprocess as sp
from tempfile import TemporaryDirectory
import pefile
import pe_touch as b

MODEL=r'''
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "op13_touch_shared.h"
#include "TouchHealth.h"
#define CHECK(x) do{if(!(x))ExitProcess(__LINE__);}while(0)
static DWORD index_,stamp=0xfffffff0u,last_error;
static int opens,closes,downs,ups,cancels,mouseDowns,mouseUps,frames;
static int retries,init;
static LONG lastX,lastY;
static void check_health(void){
    OP13_RECOVERY h={0};
    for(int i=0;i<100000;i++)CHECK(!op13_recovery_step(&h,OP13_QUIET,0));
    for(int i=0;i<700;i++)CHECK(!op13_recovery_step(&h,OP13_BAD_READ,0));
    for(int i=0;i<127;i++)CHECK(!op13_recovery_step(&h,OP13_BAD_READ,1));
    CHECK(op13_recovery_step(&h,OP13_BAD_READ,1)&&h.attempts==1);
    CHECK(!op13_recovery_step(&h,OP13_RESTART,1));
    CHECK(!op13_recovery_step(&h,OP13_REPORT,1)&&!h.pending);
    for(int i=0;i<3000;i++)CHECK(!op13_recovery_step(&h,OP13_QUIET,0));
    CHECK(op13_recovery_step(&h,OP13_RESTART,0));
    for(int i=0;i<15000;i++)op13_recovery_step(&h,OP13_BAD_READ,1);
    CHECK(h.attempts==3);
}
static BOOL fake_touch(UINT32 n,POINTER_TOUCH_INFO *events){
    CHECK(n==1 && events[0].pointerInfo.pointerId==0);
    POINTER_INFO pi=events[0].pointerInfo;
    if(index_==2&&!retries++){last_error=ERROR_NOT_READY;return FALSE;}
    if(index_==8){last_error=ERROR_INVALID_PARAMETER;return FALSE;}
    if(pi.pointerFlags&POINTER_FLAG_DOWN){
        ++downs;
        lastX=pi.ptPixelLocation.x;lastY=pi.ptPixelLocation.y;
        CHECK(lastX==100&&lastY==939);
    } else if(pi.pointerFlags&POINTER_FLAG_UP){
        CHECK(pi.ptPixelLocation.x==lastX&&pi.ptPixelLocation.y==lastY);
        if(pi.pointerFlags&POINTER_FLAG_CANCELED)++cancels;
        else ++ups;
    } else CHECK(0);
    ++frames;return TRUE;
}
static UINT fake_mouse(INPUT *e){
    if(e->mi.dwFlags&MOUSEEVENTF_LEFTDOWN)++mouseDowns;
    if(e->mi.dwFlags&MOUSEEVENTF_LEFTUP)++mouseUps;
    return 1;
}
static BOOL fake_read(OP13_TOUCH_STATE *s,DWORD *n) {
    DWORD now=index_++;
    if(now>=13 && now<=18)return FALSE;
    if(now==23){
        CHECK(opens==2&&closes==1&&init==1);
        CHECK(retries==2 && downs==4&&ups==3&&cancels==1&&frames==8);
        CHECK(mouseDowns==1&&mouseUps==1);
        check_health();ExitProcess(0);
    }
    *n=sizeof(*s);
    s->magic=OP13_TOUCH_MAGIC;s->ready=1;
    s->seq=now+1;
    if(now==4||now==5)s->seq=4;
    if(now==3||now==10)stamp+=3000;
    s->count=(now==1||now==3||now==4||now==5||now==7||now==9||now==11||now==20||now==21)?1:0;
    s->contacts[0].active=1;s->contacts[0].slot=now==21?99:0;
    s->contacts[0].x=500;s->contacts[0].y=100;
    return TRUE;
}
#define SetProcessDPIAware() ((void)0)
#define GetSystemMetrics(i) ((i)==SM_CXSCREEN?3168:1440)
#define CreateFileW(...) ((HANDLE)(UINT_PTR)++opens)
#define GetLastError() (last_error)
#define GetTickCount() (stamp)
#define CloseHandle(x) (++closes)
#define InitializeTouchInjection(n,f) (++init,TRUE)
#define ReadFile(h,b,n,s,o) fake_read((b),(s))
#define Sleep(n) ((void)(stamp+=(n)))
#define SendInput(n,e,k) fake_mouse(e)
#define InjectTouchInput(n,p) fake_touch(n,p)
#define WriteFile(...) ((void)0)
#define WinMainCRTStartup entry
#include "Op13TouchAgent.c"
'''
def main():
    with TemporaryDirectory() as td:
        out=Path(td)
        (out/'test.c').write_bytes(MODEL.encode('ascii'))
        sp.run([b.b.LLVM/'clang.exe','--target=x86_64-pc-windows-msvc','-std=c11','-ffreestanding',
                '-O2','-fno-stack-protector','-DUNICODE','-D_UNICODE','-D_WIN32_WINNT=0x0A00',
                *b.agent_options(),'-I',b.SYNA/'agent','-I',b.SYNA/'driver','-I',b.LIVE,
                '-c','test.c','-o','test.obj'],cwd=out,check=True)
        sp.run([b.b.LLVM/'lld-link.exe','/entry:entry','/nodefaultlib','/opt:ref','/machine:x64',
                '/subsystem:console','test.obj',b.b.SDK/"Lib"/b.b.VER/"um/x64/kernel32.lib","/out:test.exe"],
               cwd=out,check=True)
        with pefile.PE(str(out/'test.exe')) as pe:
            imports={(lib.dll.lower(),sym.name) for lib in pe.DIRECTORY_ENTRY_IMPORT for sym in lib.imports}
            if imports!={(b'kernel32.dll',b'ExitProcess')}:raise ValueError(imports)
        rc=sp.run([out/'test.exe'],cwd=out,timeout=5).returncode
        if rc:raise ValueError(f"Touch model failed at test.c line {rc}")
    print("PASS: tap retry, stale cancel, fallback/rejoin, malformed slot, handle reopen, IRQ evidence and cooldown")
if __name__=="__main__":main()
