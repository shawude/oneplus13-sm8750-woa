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
#define CHECK(x) do { if (!(x))ExitProcess(__LINE__); }while(0)
static DWORD Wait(HANDLE,DWORD ms){elapsed+=ms;return mode==1?WAIT_OBJECT_0:WAIT_TIMEOUT;}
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
'''
MAIN=r'''
extern "C" void entry(){
    PROCESS_INFORMATION p={};p.dwProcessId=20;
    for(mode=0;mode<7;++mode){
        elapsed=clicks=0;
        CHECK(advance(&p,L"test",L"Y",4)==(mode==0));
        CHECK(clicks==(mode==0)&&elapsed<=400);
    }
    ExitProcess(0);
}'''
def main():
    src=(b.ROOT/"WifiRun.cpp").read_text("utf8")
    body=src[src.index('static bool advance('):src.index('static bool finalResult(')]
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
    print('PASS: same process, expected label, visibility, cancellation, timeout and no retries')
if __name__=="__main__":main()
