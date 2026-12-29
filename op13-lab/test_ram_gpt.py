"""Check the actual board GPT writer against EDK2's types and a second decoder."""
import ctypes as c
import mmap
from pathlib import Path
import struct
import subprocess
import tempfile
import uuid
import zlib
from build import LLVM,ROOT
import make_ram_delta as m

SOURCE=r'''
#include <Uefi.h>
#include <Uefi/UefiGpt.h>
#include <IndustryStandard/Mbr.h>
#include <Guid/Gpt.h>
EFI_GUID gEfiPartTypeSystemPartGuid = EFI_PART_TYPE_EFI_SYSTEM_PART_GUID;
static void CopyMem(UINT8 *a,const UINT8 *b,UINTN n){ while(n--)*a++=*b++; }
static void ZeroMem(UINT8 *p,UINTN n){ while(n--)*p++=0; }
#define CopyGuid(a,b) CopyMem((UINT8*)(a),(const UINT8*)(b),16)
#define CopyMem(a,b,n) CopyMem((UINT8*)(a),(const UINT8*)(b),n)
static UINT32 CalculateCrc32(void *p,UINTN n){
    UINT8 *b=p;
    UINT32 v=0xffffffff;
    while(n--){
        v^=*b++;
        for(UINTN i=0;i<8;++i)v=(v>>1)^((v&1)?0xedb88320u:0);
    }
    return ~v;
}
#define PE_SIZE 0x40000000U
#define PE_BLOCK 4096U
#include "RamGpt.h"
__declspec(dllexport) void build(UINT8 *p){ BuildRamGpt(p); }
'''

def run():
    mu=ROOT.parent/"Mu-Silicium"
    pkg=mu/"Platforms/OnePlus/dodgePkg/Application/PeRam"
    inc=mu/"Mu_Basecore/MdePkg/Include"
    block=4096
    pad=1024**2
    total=m.SIZE+2*pad
    ends=total//block-1
    with tempfile.TemporaryDirectory() as tmp:
        (Path(tmp)/"test.c").write_text(SOURCE,"ascii")
        subprocess.run([LLVM/"clang.exe","--target=x86_64-pc-windows-msvc","-ffreestanding",
            "-fno-builtin","-fno-stack-protector","-O2","-Wall","-Werror","-fshort-wchar",
            "-isystem",inc/"X64","-isystem",inc,"-isystem",pkg,
            "-c","test.c","-o","test.obj"],cwd=tmp,check=True)
        subprocess.run([LLVM/"lld-link.exe","/dll","/noentry","/nodefaultlib","/machine:x64",
                        "/out:test.dll","test.obj"],cwd=tmp,check=True)
        lib=c.CDLL(str(Path(tmp)/"test.dll"))
        lib.build.argtypes=[c.c_void_p]
        lib.build.restype=None
        try:
            with mmap.mmap(-1,total) as mem,m.NEW.open("rb") as f:
                for pos in range(pad,total-pad,pad):
                    mem[pos:pos+pad]=f.read(pad)
                lib.build(c.addressof(c.c_char.from_buffer(mem)))
                m.require(mem[510:512]==b"\x55\xaa" and mem[450]==0xee and
                          struct.unpack_from("<II",mem,454)==(1,ends),"Invalid protective MBR")
                for current,other,table in [(1,ends,2),(ends,1,ends-4)]:
                    pos=current*block
                    hdr=bytearray(mem[pos:pos+92])
                    sign,ver,n,crc,res,my,alt,first,last,disk,sector,count,size,tcrc=struct.unpack(
                        "<8sIIIIQQQQ16sQIII",hdr)
                    m.require((sign,ver,n,res,my,alt,first,last,sector,count,size)==
                              (b"EFI PART",65536,92,0,current,other,6,ends-5,table,128,128),"GPT fields")
                    hdr[16:20]=b"\0"*4
                    m.require(zlib.crc32(hdr)==crc,"GPT header CRC")
                    entries=mem[table*block:table*block+16384]
                    m.require(zlib.crc32(entries)==tcrc and not any(entries[128:]),"GPT entries")
                    kind,ident,begin,end,flags,label=struct.unpack_from("<16s16sQQQ72s",entries)
                    m.require(str(uuid.UUID(bytes_le=kind))=="c12a7328-f81f-11d2-ba4b-00a0c93ec93b" and
                              str(uuid.UUID(bytes_le=ident))=="863c79c5-d4c0-4037-9d90-b8cc71d4b5e4" and
                              begin==pad//block and end+1==begin+m.SIZE//block and not flags and
                              label.decode("utf-16-le").rstrip("\0")=="OP13 RAM PE","RAM ESP geometry")
                f.seek(0)
                m.require(all(mem[i:i+pad]==f.read(pad) for i in range(pad,total-pad,pad)),
                          "RAM partition changed")
        finally:
            import _ctypes
            _ctypes.FreeLibrary(lib._handle)
    print("PASS: protective MBR, primary and backup GPTs, CRCs and all 1 GiB FAT bytes")

if __name__=="__main__":
    run()
