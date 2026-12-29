"""Hardware-free tests of the private bench handoff. No GUI/driver imports."""
from pathlib import Path
from tempfile import TemporaryDirectory
import subprocess as sp
import pefile
import build as b

PREFIX=r'''
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "WifiSnapshot.h"
static int mode,active,clicks;
static DWORD elapsed;
static unsigned launches;
#define CHECK(x) do { if (!(x))ExitProcess(__LINE__); }while(0)
static DWORD Wait(HANDLE,DWORD ms){elapsed+=ms;return (mode==1||(mode==10&&ms==10000))?WAIT_OBJECT_0:WAIT_TIMEOUT;}
static HWND Find(LPCWSTR,LPCWSTR){return (HWND)1;}
static DWORD Thread(HWND,DWORD* pid){*pid=mode==2?21:20;return 1;}
static HWND Button(HWND h,int id){CHECK(id==1);return (HWND)2;}
static BOOL Enabled(HWND){return mode!=3;}
static BOOL Visible(HWND){return mode!=4;}
static LRESULT Text(HWND h,UINT code,WPARAM cap,LPARAM dest,UINT flags,UINT ms,PDWORD_PTR len){
    CHECK(h==(HWND)2&&cap==64&&code==WM_GETTEXT&&flags==SMTO_ABORTIFHUNG&&ms==300);
    if(mode==5)return 0;
    ((WCHAR*)dest)[0]=mode==6?L'N':L'Y';
    ((WCHAR*)dest)[1]=0;
    *len=1;
    return 1;
}
static BOOL Post(HWND h,UINT msg,WPARAM code,LPARAM src){
    CHECK(h==(HWND)1 && msg==WM_COMMAND && code==1 && src==2);++clicks;return TRUE;
}
#define WaitForSingleObject Wait
#define FindWindowW Find
#define GetWindowThreadProcessId Thread
#define GetDlgItem Button
#define IsWindowEnabled Enabled
#define IsWindowVisible Visible
#define SendMessageTimeoutW Text
#define PostMessageW Post
static bool finalResult(WifiSnapshot *s){
    s->source=mode==7?2:1;s->state=mode==8?1:2;s->error=-11;s->count=mode==9?4:0;
    return mode!=11;
}
static bool receivedAck(){return mode==14?elapsed>=240000:mode!=12;}
static BOOL fakeTitle(HWND,LPCWSTR){return TRUE;}
static BOOL fakeWindow(HWND){return mode!=13;}
static BOOL fakeProcess(LPCWSTR path,LPWSTR command,void*,void*,BOOL inherit,DWORD flags,void*,LPCWSTR,void*,void*){
    CHECK(!lstrcmpW(path,L"X:\\Windows\\System32\\wpeutil.exe"));
    CHECK(!lstrcmpW(command,L"X:\\Windows\\System32\\wpeutil.exe reboot"));
    CHECK(!flags&&!inherit);
    ++launches;
    return TRUE;
}
static BOOL closeTest(HANDLE){return TRUE;}
#define SetWindowTextW fakeTitle
#define IsWindow fakeWindow
#define CreateProcessW fakeProcess
#define CloseHandle closeTest
'''
MAIN=r'''
extern "C" void entry(){
    PROCESS_INFORMATION p={};p.dwProcessId=20;
    for(mode=0;mode<7;++mode){
        elapsed=clicks=0;
        CHECK(advance(&p,L"test",L"Y",4)==(mode==0));
        CHECK(clicks==(mode==0)&&elapsed<=400);
    }
    for(mode=0;mode<=14;mode++){
        elapsed=launches=0;
        DWORD r=returnAfterTest(p);
        CHECK(r==(mode==12?12:0));
        CHECK(launches==((mode==0||mode==14||(mode>=3&&mode<=6))?1:0));
        CHECK(!launches||elapsed>=10000);
        if(mode==12)CHECK(elapsed==300000);
        if(mode==14)CHECK(elapsed>=250000);
    }
    ExitProcess(0);
}'''
def main():
    src=(b.ROOT/"WifiRun.cpp").read_text("utf8")
    body=src[src.index('static bool advance('):src.index('static bool finalResult(')]
    body+=src[src.index('static DWORD returnAfterTest('):src.index('\n#endif\n#ifdef OP13_DISPLAY250')]
    with TemporaryDirectory() as t:
        out=Path(t)
        (out/'model.cpp').write_bytes((PREFIX+body+MAIN).encode())
        inc=b.SDK/'Include'/b.VER
        opts=[flag for p in (b.ROOT,b.VC,inc/'ucrt',inc/'um',inc/'shared') for flag in ('-isystem',p)]
        sp.run([b.LLVM/'clang++.exe','--target=x86_64-pc-windows-msvc','-std=c++17','-ffreestanding',
             '-fno-builtin','-O2','-fno-stack-protector','-DUNICODE','-D_UNICODE',*opts,
             '-c','model.cpp','-o','model.obj'],check=True,cwd=out)
        sp.run([b.LLVM/'lld-link.exe','/entry:entry','/nodefaultlib','/machine:x64','/subsystem:console',
              'model.obj', b.SDK/'Lib'/b.VER/'um/x64/kernel32.lib','/out:model.exe'],check=True,cwd=out)
        with pefile.PE(str(out/'model.exe')) as pe:
            imports={(t.dll.lower(),i.name) for t in pe.DIRECTORY_ENTRY_IMPORT for i in t.imports}
        assert imports<={(b'kernel32.dll',i) for i in (b'lstrcmpW',b'ExitProcess')}
        sp.run([out/"model.exe"],cwd=out,check=True,timeout=4)
    print('PASS: same process, expected label, visibility, cancellation, delayed ACK, timeout and no repeated clicks')
if __name__=="__main__":main()
