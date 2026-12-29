"""Exercise the real generated MAC iteration over two radios with distinct IDs."""
from pathlib import Path
from tempfile import TemporaryDirectory
import subprocess
from build_win import BASE, LLVM, KIT, VER
from lab_profiles import stage

MODEL=r"""
__declspec(dllimport) void __stdcall ExitProcess(unsigned);
#define CHECK(v) do{if(!(v))ExitProcess(__LINE__);}while(0)
#define HAL_RXDMA_BUF 14
#define ath12k_warn(...) ((void)0)
struct hw {int num_rxdma_per_pdev;};
struct ath12k_base { struct {unsigned device;}id;struct hw *hw_params; };
struct dp {struct {unsigned ring_id;}rx_mac_buf_ring[3];};
static unsigned seq[3],calls,failAt;
static int ath12k_dp_tx_htt_srng_setup(struct ath12k_base *ab,unsigned ring,int mac,unsigned type){
    CHECK(mac>=0 && mac<3 && ring==161+8*mac && type==HAL_RXDMA_BUF && calls<3);
    seq[calls++]=ring;
    return calls==failAt?-110:0;
}
static int check(struct ath12k_base *ab,struct dp *dp) {
    int ret;
    unsigned ring_id;
    calls=0;
    for(int i=0;i<ab->hw_params->num_rxdma_per_pdev;i++) {
"""
TEST=r"""
    }
    return 0;
}
void entry(void){
    struct hw hw={2};
    struct ath12k_base ab={{0x110e},&hw};
    struct dp dp={{{161},{169},{177}}};
    CHECK(!check(&ab,&dp)&&calls==2&&seq[0]==169&&seq[1]==161);
    failAt=1;
    CHECK(check(&ab,&dp)==-110&&calls==1&&seq[0]==169);
    failAt=0;
    ab.id.device=0x1107;
    CHECK(!check(&ab,&dp)&&calls==2&&seq[0]==161&&seq[1]==169);
    ab.id.device=0x110e;hw.num_rxdma_per_pdev=1;
    CHECK(!check(&ab,&dp)&&calls==1&&seq[0]==161);
    hw.num_rxdma_per_pdev=3;
    CHECK(!check(&ab,&dp)&&calls==3&&seq[0]==161&&seq[1]==169&&seq[2]==177);
    ExitProcess(0);
}
"""
def main():
    with TemporaryDirectory() as tmp:
        d=Path(tmp)
        stage(BASE,d,"reverse")
        rx=(d/"generated/dp_rx.c").read_text("utf8")
        a=rx.index("/* OP13 MAC submission begin */")
        b=rx.index("/* OP13 MAC submission end. */")
        assert rx.index("op13_check_echo(ab, 1600);")<a<b
        (d/"order.c").write_bytes((MODEL+rx[a:b]+TEST).encode("ascii"))
        subprocess.run([LLVM/"clang.exe","--target=x86_64-pc-windows-msvc","-std=c11","-ffreestanding",
                        "-O2","-Wall","-Werror","-c","order.c","-o","order.obj"],cwd=d,check=True)
        subprocess.run([LLVM/"lld-link.exe","/entry:entry","/nodefaultlib","/machine:x64","/subsystem:console",
                        "order.obj",KIT/"Lib"/VER/"um/x64/kernel32.lib","/out:order.exe"],cwd=d,check=True)
        code=subprocess.run([d/"order.exe"],cwd=d,timeout=5).returncode
        if code:raise ValueError(f"Failed at order.c line {code}")
    print("PASS: paired MAC addresses and indices, no retry on error, unchanged single/three-radio paths")
if __name__=="__main__":main()
