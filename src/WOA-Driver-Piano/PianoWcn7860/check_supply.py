"""The actual generated supply block must run between the common and MAC rings."""
from pathlib import Path
from tempfile import TemporaryDirectory
import subprocess
from lab_profiles import stage
from build_win import BASE, LLVM, KIT, VER

MODEL=r"""
__declspec(dllimport) void __stdcall ExitProcess(unsigned);
#define CHECK(x) do{if(!(x))ExitProcess(__LINE__);}while(0)
#define EBUSY 16
#define EIO 5
#define HAL_SRNG_SW2RXDMA_BUF0 160
#define HAL_SRNG_DIR_SRC 0
#define HAL_SRNG_FLAGS_LMAC_RING 8
#define dma_rmb() ((void)0)
#define READ_ONCE(x) (x)
struct hal_srng { int initialized,ring_dir,flags;struct{struct{unsigned hp,*tp_addr;}src_ring;}u; };
struct ath12k_base { struct {unsigned device;} id;struct {struct hal_srng srng_list[161];}hal; };
static struct ath12k_base b;
static unsigned tail,calls,mode,echoes;
static int op13_scan_refill(struct ath12k_base *ab) {
    CHECK(ab==&b&&++calls==1&&!echoes);
    if (mode==0)ab->hal.srng_list[160].u.src_ring.hp=1022;
    return mode==1?-12:0;
}
void op13_check_echo(struct ath12k_base *ab,int point) {
    CHECK(ab==&b&&calls==1&&point==1600);
    ++echoes;
}
static int prime(struct ath12k_base *ab) {
    int ret=0;
"""
TEST=r"""
    return ret;
}
void entry(void) {
    struct hal_srng *s=&b.hal.srng_list[160];
    CHECK(prime(&b)==0&&!calls);
    b.id.device=0x110e;
    CHECK(prime(&b)==-EBUSY&&!calls);
    s->initialized=1;s->flags=8;s->u.src_ring.tp_addr=&tail;
    tail=2;CHECK(prime(&b)==-EBUSY&&!calls);tail=0;
    s->ring_dir=1;CHECK(prime(&b)==-EBUSY&&!calls);s->ring_dir=0;
    mode=1;CHECK(prime(&b)==-12&&calls==1&&!echoes);
    mode=2;calls=0;CHECK(prime(&b)==-EIO&&calls==1&&!echoes);
    mode=0;calls=0;CHECK(!prime(&b)&&calls==1&&echoes==1);
    CHECK(prime(&b)==-EBUSY&&calls==1&&echoes==1);
    ExitProcess(0);
}
"""
def main():
    with TemporaryDirectory() as tmp:
        d=Path(tmp)
        stage(BASE,d,"supply")
        rx=(d/"generated/dp_rx.c").read_text("utf8")
        fn=rx[rx.index("static int op13_configure_rings("):]
        first=fn.index("ret = ath12k_dp_tx_htt_srng_setup(")
        emit=fn.index("op13_scan_refill(ab);")
        second=fn.index("ret = ath12k_dp_tx_htt_srng_setup(",first+1)
        block=fn[fn.index("if (ab->id.device == 0x110e) {"):fn.index("if (ab->hw_params->rx_mac_buf_ring) {")]
        assert first<emit<second and rx.count("op13_scan_refill(ab);")==1
        (d/"supply.c").write_bytes((MODEL+block+TEST).encode("ascii"))
        subprocess.run([LLVM/"clang.exe","--target=x86_64-pc-windows-msvc","-std=c11","-ffreestanding",
                        "-O2","-Wall","-Werror","-c","supply.c","-o","supply.obj"],cwd=d,check=True)
        subprocess.run([LLVM/"lld-link.exe","/entry:entry","/nodefaultlib","/machine:x64","/subsystem:console",
                        "supply.obj",KIT/"Lib"/VER/"um/x64/kernel32.lib","/out:supply.exe"],cwd=d,check=True)
        code=subprocess.run([d/"supply.exe"],cwd=d,timeout=5).returncode
        if code:raise ValueError(f"Failed at supply.c line {code}")
    print("PASS: common ring, one fill, echo, MAC ring, empty ring and failure checks")
if __name__=="__main__":main()
