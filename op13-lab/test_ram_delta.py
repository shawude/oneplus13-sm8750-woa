"""Replay dodge's real UEFI parser on a private, copy-on-write PE image."""
from pathlib import Path
import ctypes as c
import mmap
import struct
import subprocess
import tempfile
import make_ram_delta as m
from build import LLVM,SDK,VC,VER

HOST = r"""
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <bcrypt.h>
typedef unsigned long long UINTN;
typedef unsigned int UINT32;
typedef unsigned char UINT8;
typedef int EFI_STATUS;
#define STATIC static
#define EFI_SUCCESS 0
#define EFI_INVALID_PARAMETER 1
#define EFI_INCOMPATIBLE_VERSION 2
#define EFI_BAD_BUFFER_SIZE 3
#define EFI_CRC_ERROR 4
static int Sha256HashAll(const UINT8 *p,UINTN n,UINT8 *out){
    return BCryptHash(BCRYPT_SHA256_ALG_HANDLE,NULL,0,(PUCHAR)p,(ULONG)n,out,32)==0;
}
static int CompareMem(const void *a,const void *b,UINTN n){
    const UINT8 *p=a,*q=b;
    while(n--)if(*p++!=*q++)return 1;
    return 0;
}
static void CopyMem(UINT8 *a,const UINT8 *b,UINTN n){
    while(n--)*a++=*b++;
}
static void ZeroMem(void *a,UINTN n){volatile UINT8 *p=a;while(n--)*p++=0;}
#include "Delta.h"
__declspec(dllexport) int apply(UINT8 *data,UINTN n,const UINT8 *d,UINTN bytes){
    return PeUpdateRam(data,n,d,bytes);
}
"""

def run():
    pkg=m.ROOT.parent/"Mu-Silicium"/"Platforms"/"OnePlus"/"dodgePkg"/"Application"/"PeRam"
    inc=SDK/"Include"/VER
    delta=(m.NEW.parent/"Pe02.delta").read_bytes()
    with tempfile.TemporaryDirectory() as tmp:
        opts=[]
        import make_pe_layout
        make_pe_layout.build(Path(tmp)/"Pe01Meta.h")
        for d in (Path(tmp),pkg,VC,inc/"ucrt",inc/"shared",inc/"um"):
            opts+=["-isystem",d]
        (Path(tmp)/"test.c").write_text(HOST,encoding="ascii")
        subprocess.run([LLVM/"clang.exe","--target=x86_64-pc-windows-msvc","-ffreestanding",
            "-fno-stack-protector","-O2","-Wall","-Werror","-D_WIN32_WINNT=0x0A00",*opts,
            "-c","test.c","-o","test.obj"],cwd=tmp,check=True)
        subprocess.run([LLVM/"lld-link.exe","/dll","/noentry","/nodefaultlib","/machine:x64","/out:test.dll",
            "/libpath:"+str(SDK/"Lib"/VER/"um"/"x64"),"test.obj","bcrypt.lib"],cwd=tmp,check=True)
        lib=c.CDLL(str(Path(tmp)/"test.dll"))
        lib.apply.argtypes=[c.c_void_p,c.c_size_t,c.c_char_p,c.c_size_t]
        lib.apply.restype=c.c_int
        def replay(data,expected,cap=m.SIZE,mutate=False):
            with m.OLD.open("rb") as f,mmap.mmap(f.fileno(),0,access=mmap.ACCESS_COPY) as ram:
                if mutate is True: ram[m.WIM+8]^=1
                if mutate=="mounted":
                    for idx in (4096+488,7*4096+492,32*4096+7,288*4096+7,544*4096+352,545*4096,8596*4096+542*4096+18,m.OLD_END+4000,m.SIZE-1):
                        ram[idx]^=0x35
                if mutate=="bcd":ram[(542+3687)*4096+55]^=1
                ptr=c.addressof(c.c_char.from_buffer(ram))
                code=lib.apply(ptr,cap,data,len(data))
                m.require(code==expected,f"Parser returned {code}, expected {expected}")
                if not expected:
                    with m.NEW.open("rb") as new:
                        for pos in range(0,len(ram),1048576):
                            m.require(new.read(1048576)==ram[pos:pos+1048576],"RAM mismatch")
        try:
            replay(delta,0)
            replay(delta,0,mutate="mounted")
            replay(delta,2,mutate="bcd")
            replay(delta,1,cap=m.SIZE-1)
            replay(delta[:111],1)
            replay(b"bad"+delta[3:],1)
            replay(delta,2,mutate=True)
            replay(delta[:112]+struct.pack("<III",m.SIZE-1,m.LITERAL,2)+b"xx",3)
            replay(delta[:112]+struct.pack("<III",m.OLD_END,m.OLD_END-1,2),3)
            replay(delta[:112]+struct.pack("<III",0,m.LITERAL,0),3)
            replay(delta[:112]+struct.pack("<III",0,m.LITERAL,2)+b"x",3)
            replay(delta[:112]+struct.pack("<III",3,m.LITERAL,1)+b"a"+
                   struct.pack("<III",3,m.LITERAL,1)+b"b",3)
            replay(delta+b"x",4)
            replay(delta[:-1]+bytes([delta[-1]^1]),4)
            m.require(m.sha(m.OLD.read_bytes()).hex()==m.OLD_SHA,"Original image changed")
        finally:
            import _ctypes
            _ctypes.FreeLibrary(lib._handle)
    print("PASS: real Delta.h, 1 GiB byte comparison after FAT drift and 12 negative cases, PE 01 unchanged")

if __name__=="__main__":
    run()
