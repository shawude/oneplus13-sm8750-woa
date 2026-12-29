"""Exercise the actual 13-word receive message gate in the polling profile."""
from pathlib import Path
from tempfile import TemporaryDirectory
import subprocess
from build_win import BASE,LLVM,KIT,VER
from check_paired import section
from lab_profiles import stage

MODEL=r"""
__declspec(dllimport) void __stdcall ExitProcess(unsigned);
#define CHECK(c) do{if(!(c))ExitProcess(__LINE__);}while(0)
typedef unsigned u32;
#define bool _Bool
#define false 0
#define ATH12K_HW_QCC2072_HW10 12
struct ath12k_base {struct{u32 device;}id;u32 hw_rev;};
enum hal_ring_type {HAL_RXDMA_BUF=14,HAL_RXDMA_DST=15,HAL_RXDMA_MONITOR_STATUS=17};
"""
TEST=r"""
void entry(void){
    struct ath12k_base ab={{0x110e},12};
    unsigned short_count=0;
    for(u32 r=0;r<256;r++)for(unsigned k=0;k<25;k++){
        int yes=op13_short_setup(&ab,r,(enum hal_ring_type)k);
        if(yes)++short_count;
        CHECK(yes==((k==14&&(r==160||r==161||r==169))||
                    (k==15&&r==186)||(k==17&&(r==185||r==193))));
    }
    CHECK(short_count==6);
    ab.hw_rev=10;CHECK(!op13_short_setup(&ab,161,HAL_RXDMA_BUF));
    ab.id.device=0x1107;ab.hw_rev=12;CHECK(!op13_short_setup(&ab,160,HAL_RXDMA_BUF));
    ExitProcess(0);
}
"""
def main():
    with TemporaryDirectory() as tmp:
        d=Path(tmp)
        stage(BASE,d,"plainrx")
        gen=d/"generated"
        body=section(gen/"dp_htt.c","static bool op13_short_setup(")
        wire=section(gen/"dp_htt.c","int ath12k_dp_tx_htt_srng_setup(")
        assert "sizeof(*cmd) == 52" in wire and "sizeof(*cmd) + (extended ? sizeof(__le32) : 0)" in wire
        assert "&& !op13_short_setup(ab, ring_id, ring_type)" in wire
        assert wire.index("if (extended) {")<wire.index("op13_expect_setup(ab, cmd)")<wire.index("ath12k_htc_send(")
        assert "op13_check_echo(ab, ring_id);" in wire and "op13_sample_htt(ab," in wire
        assert "i != 1" not in section(gen/"dp_rx.c","static int op13_mac_pairs(")
        assert "arg->num_chan > 20" in section(gen/"wmi.c","int ath12k_wmi_send_scan_start_cmd(")
        (d/"short.c").write_bytes((MODEL+body+TEST).encode("ascii"))
        subprocess.run([LLVM/"clang.exe","--target=x86_64-pc-windows-msvc","-std=c11","-ffreestanding",
                        "-O2","-Wall","-Werror","-c","short.c","-o","short.obj"],cwd=d,check=True)
        subprocess.run([LLVM/"lld-link.exe","/entry:entry","/nodefaultlib","/machine:x64","/subsystem:console",
                        "short.obj",KIT/"Lib"/VER/"um/x64/kernel32.lib","/out:short.exe"],cwd=d,check=True)
        code=subprocess.run([d/"short.exe"],cwd=d,timeout=5).returncode
        if code:raise ValueError(f"Failed at short.c line {code}")
    print("PASS: only the six matching RX setups use the short format, dual scan and CE/WMI checks retained")
if __name__=="__main__":main()
