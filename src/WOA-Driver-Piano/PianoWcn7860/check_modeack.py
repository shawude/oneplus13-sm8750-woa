"""Check the exact generated DBS response parser without a radio or firmware."""
import subprocess
import tempfile
from pathlib import Path
from build_win import BASE, ATH, WIN, LLVM, KIT, VER, run
from lab_profiles import stage

MODEL=r"""
__declspec(dllimport) void __stdcall ExitProcess(unsigned);
#define CHECK(x) do { if (!(x)) ExitProcess(__LINE__); } while (0)
typedef unsigned char u8;
typedef unsigned int __le32, u32;
struct ath12k_base { int id; };
struct completion { int done; };
#define complete(c) ((c)->done = 1)
#define completion_done(c) ((c)->done)
#define wait_for_completion_timeout(c,t) ((c)->done)
#define WMI_TLV_LEN 0xffffu
#define WMI_TLV_TAG 0xffff0000u
#define WMI_TAG_PDEV_SET_HW_MODE_RESPONSE_EVENT 0x206u
#define WMI_PDEV_ID_SOC 0
#define le32_get_bits(x,m) ((m)==WMI_TLV_LEN ? (x) & (m) : (x)>>16)
#define le32_to_cpu(x) (x)
#define ETIMEDOUT 110
#define EPROTO 71
#define NULL ((void *)0)
#define ath12k_info(a,...) ((void)0)
#define memcpy __builtin_memcpy
"""
TEST=r"""
static struct ath12k_base radio, other;
void entry(void)
{
    u32 frame[] = {0x00100004,0,0x0206000c,0,0,1};
    u8 *buf = (u8 *)frame;
    op13_mode_event(&radio,buf,sizeof(frame));
    CHECK(!op13_mode.done.done);
    op13_mode.owner = &radio;
    for (u32 n=0; n<sizeof(frame); ++n) {
        op13_mode_event(&radio,buf,n);
        CHECK(!op13_mode.done.done);
    }
    op13_mode_event(&other,buf,sizeof(frame));
    frame[2] = 0x02060008;
    op13_mode_event(&radio,buf,sizeof(frame));
    frame[2] = 0x0206ffff;
    op13_mode_event(&radio,buf,sizeof(frame));
    frame[2] = 0x0206000c;
    frame[3] = 1;
    op13_mode_event(&radio,buf,sizeof(frame));
    CHECK(!op13_mode.done.done);
    CHECK(op13_wait_mode(&radio,1)==-ETIMEDOUT && !op13_mode.owner);
    frame[3] = 0;
    op13_mode_event(&radio,buf,sizeof(frame));
    CHECK(!op13_mode.done.done);
    op13_mode.owner = &radio;
    op13_mode_event(&radio,buf,sizeof(frame));
    frame[4] = 5;
    op13_mode_event(&radio,buf,sizeof(frame));
    CHECK(op13_wait_mode(&radio,1)==0 && !op13_mode.owner);
    op13_mode.owner = &radio;
    op13_mode.done.done = 0;
    op13_mode_event(&radio,buf,sizeof(frame));
    CHECK(op13_wait_mode(&radio,1)==-EPROTO && !op13_mode.owner);
    frame[4] = 0;
    frame[5] = 5;
    op13_mode.owner = &radio;
    op13_mode.done.done = 0;
    op13_mode_event(&radio,buf,sizeof(frame));
    CHECK(op13_wait_mode(&radio,1)==-EPROTO && !op13_mode.owner);
    ExitProcess(0);
}
"""

def main():
    with tempfile.TemporaryDirectory() as tmp:
        d=Path(tmp)
        stage(BASE,d,"modeack")
        src=(d/"generated/wmi.c").read_text("utf-8")
        block=src[src.index("struct op13_mode_ack {"):src.index("int ath12k_wmi_set_hw_mode(")]
        assert "case WMI_PDEV_SET_HW_MODE_RESP_EVENTID:" in src
        cc=LLVM/"clang.exe"
        includes=[ATH/"shim/include",ATH/"include",WIN/"pinned",ATH/"src",
                  WIN/"ath12k-src",WIN/"ath12k-src/wifi7",WIN/"mhi-src",WIN]
        defs=r"""
_Static_assert(WMI_PDEV_SET_HW_MODE_RESP_EVENTID == 0x4010, "SET_HW_MODE event");
_Static_assert(WMI_TAG_PDEV_SET_HW_MODE_RESPONSE_EVENT == 0x206, "DBS response tag");
_Static_assert(WMI_PDEV_ID_SOC == 0 && WMI_HOST_HW_MODE_DBS == 1, "DBS selector");
"""
        (d/"wire.c").write_bytes((src+defs).encode("utf-8"))
        subprocess.run([cc,"--target=aarch64-pc-windows-msvc","-std=gnu11","-ffreestanding","-nostdinc",
                        "-isystem",ATH/"shim/libc","-isystem",run(cc,"-print-resource-dir")+"/include",
                        "-include","lx_pci.h","-DCONFIG_ATH12K_DEBUG","-w","-fsyntax-only",
                        *(x for inc in includes for x in ("-I",inc)),"wire.c"],cwd=d,check=True)
        (d/"ack.c").write_bytes((MODEL+block+TEST).encode("ascii"))
        subprocess.run([cc,"--target=x86_64-pc-windows-msvc","-std=c11","-ffreestanding",
                        "-O2","-Wall","-Werror","-c","ack.c","-o","ack.obj"],cwd=d,check=True)
        subprocess.run([LLVM/"lld-link.exe","/entry:entry","/nodefaultlib","/machine:x64","/subsystem:console",
                        "ack.obj",KIT/"Lib"/VER/"um/x64/kernel32.lib","/out:ack.exe"],cwd=d,check=True)
        code=subprocess.run([d/"ack.exe"],cwd=d,timeout=5).returncode
        if code:
            raise ValueError(f"Failed at ack.c line {code}")
    print("PASS: DBS wire values, bounded TLVs, other device, timeout, duplicate and bad response")

if __name__=="__main__":
    main()
