"""Exercise dodge's boot-manager USB function against fake registers."""
from pathlib import Path
from tempfile import TemporaryDirectory
import subprocess
from build import ROOT, LLVM, SDK, VER
MODEL=r"""
#define STATIC static
#define IN
#define CONST const
#define TRUE 1
typedef char CHAR8;
typedef unsigned int UINT32;
typedef unsigned long long UINT64;
typedef void VOID;
__declspec(dllimport) void __stdcall ExitProcess(unsigned);
#define CHECK(x) do{if(!(x))ExitProcess(__LINE__);}while(0)
#define EFI_D_ERROR 0
static void debug(int level,const char *format,...){(void)level;(void)format;}
#define DEBUG(args) debug args
static unsigned reads,writes,id,gctl,phy2,phy3,hs;
static UINT32 MmioRead32(UINT64);
static void MmioWrite32(UINT64,UINT32);
"""
TEST=r"""
static UINT32 MmioRead32(UINT64 addr){
    ++reads;
    if(addr==SM8750_DWC3_BASE+DWC3_GSNPSID)return id;
    if(addr==SM8750_DWC3_BASE)return 0;
    if(addr==SM8750_DWC3_BASE+DWC3_GCTL)return gctl;
    if(addr==SM8750_DWC3_BASE+DWC3_GUSB2PHYCFG)return phy2;
    if(addr==SM8750_DWC3_BASE+DWC3_GUSB3PIPECTL)return phy3;
    if(addr==QSCRATCH_HS_PHY_CTRL)return hs;
    ExitProcess(__LINE__);return 0;
}
static void MmioWrite32(UINT64 addr, UINT32 v){
    ++writes;
    if(addr==SM8750_DWC3_BASE+DWC3_GCTL)gctl=v;
    else if(addr==SM8750_DWC3_BASE+DWC3_GUSB2PHYCFG)phy2=v;
    else if(addr==SM8750_DWC3_BASE+DWC3_GUSB3PIPECTL)phy3=v;
    else if(addr==QSCRATCH_HS_PHY_CTRL)hs=v;
    else ExitProcess(__LINE__);
}
void entry(void) {
    ForceDwc3HostMode("BDS");CHECK(!writes);
    id=~0u;ForceDwc3HostMode("EBS");CHECK(!writes);
    reads=0;
    id=0x3331200a;gctl=0x80002000;phy2=0x1140;phy3=0x24000;hs=0x10100044;
    ForceDwc3HostMode("BDS");ForceDwc3HostMode("EBS");
#ifdef OP13_DIRECT_HANDOFF
    CHECK(!reads&&!writes&&gctl==0x80002000&&phy2==0x1140&&phy3==0x24000&&hs==0x10100044);
#else
    CHECK(reads && writes==8 && gctl==0x80001001 && phy2==0x1000 && phy3==0x4000 && hs==0x44);
#endif
    ExitProcess(0);
}
"""
def main():
    mu=ROOT.parent/"Mu-Silicium"
    path=mu/"Silicon/Qualcomm/QcomPkg/Library/PlatformBootManagerLib/PlatformBootManager.c"
    s=path.read_text("utf-8")
    start=s.index("#define SM8750_DWC3_BASE")
    fn=s[start:s.index("\n}",s.index("ForceDwc3HostMode ("))+2]
    for phase in ('"BDS"','"EBS"'):
        assert s.count("ForceDwc3HostMode ("+phase+");")==1
    dsc=(mu/"Platforms/OnePlus/dodgePkg/dodge.dsc").read_text("utf-8")
    assert "DEFINE OP13_DIRECT_CABLE       = 0" in dsc
    assert ("!if $(OP13_DIRECT_CABLE) == 1 && $(OP13_RAM_PE) == 1 && $(OP13_WIFI_BENCH) == 1 && $(OP13_DRP_TEST) == 0\n"
            "[BuildOptions]\n  *_*_*_CC_FLAGS = -DOP13_DIRECT_HANDOFF=1\n!endif") in dsc
    with TemporaryDirectory() as folder:
        d=Path(folder)
        (d/"host.c").write_text(MODEL+fn+TEST,"utf8")
        for flag in ([],["-DOP13_DIRECT_HANDOFF=1"]):
            subprocess.run([LLVM/"clang.exe","--target=x86_64-pc-windows-msvc","-std=c11","-ffreestanding",
                            "-O2","-Wall","-Werror","-Wno-unused-function",*flag,"-c","host.c","-o","host.obj"],cwd=d,check=True)
            subprocess.run([LLVM/"lld-link.exe","/entry:entry","/nodefaultlib","/machine:x64","/subsystem:console",
                            "host.obj",SDK/"Lib"/VER/"um/x64/kernel32.lib","/out:host.exe"],cwd=d,check=True)
            code=subprocess.run([d/"host.exe"],cwd=d,timeout=5).returncode
            if code:raise ValueError(f"Failed at host.c line {code}")
    print("PASS: default host BDS/EBS, bad IDs, direct-cable test touches no DWC3 registers")
if __name__=="__main__":main()
