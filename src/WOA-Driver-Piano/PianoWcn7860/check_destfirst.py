"""Run the three generated receive setup functions on a synthetic device."""
from pathlib import Path
from tempfile import TemporaryDirectory
import subprocess
from build_win import BASE, LLVM, KIT, VER
from lab_profiles import stage
from check_paired import section

MODEL=r"""
__declspec(dllimport) void __stdcall ExitProcess(unsigned);
#define CHECK(c) do{if(!(c))ExitProcess(__LINE__);}while(0)
#define bool _Bool
#define ath12k_warn(...) ((void)0)
#define READ_ONCE(x) (x)
#define dma_rmb() ((void)0)
#define EBUSY 16
#define EIO 5
#define HAL_SRNG_SW2RXDMA_BUF0 160
#define HAL_SRNG_DIR_SRC 0
#define HAL_SRNG_FLAGS_LMAC_RING 8
#define HAL_RXDMA_BUF 14
#define HAL_RXDMA_DST 15
#define HAL_RXDMA_MONITOR_BUF 16
#define HAL_RXDMA_MONITOR_STATUS 17
#define ath12k_ab_to_dp(ab) (&(ab)->dp)
typedef unsigned u32;
struct hal_srng {int initialized,ring_dir,flags;struct{struct{u32 hp,*tp_addr;}src_ring;}u;};
struct ring {u32 ring_id;};
struct group {struct ring refill_buf_ring;};
struct ath12k_dp {
    struct group rx_refill_buf_ring,rx_mon_status_refill_ring[2],rxdma_mon_buf_ring;
    struct ring rx_mac_buf_ring[2],rxdma_err_dst_ring[1];
};
struct ath12k_base;
struct ops {int (*rxdma_ring_sel_config)(struct ath12k_base*);};
struct hw {int rx_mac_buf_ring,rxdma1_enable,num_rxdma_per_pdev,num_rxdma_dst_ring;struct ops *hw_ops;};
struct ath12k_base { struct{unsigned device;}id;struct hw *hw_params;struct ath12k_dp dp;struct{struct hal_srng srng_list[161];}hal;};
static struct ath12k_base b;
static unsigned tail,step,stop,filled,confirmed;
static const unsigned *expected;
static int ath12k_dp_tx_htt_srng_setup(struct ath12k_base *ab,u32 id,int mac,int type){
    CHECK(ab==&b && step<6 && id==expected[step]);
    if (ab->id.device==0x110e)
        CHECK(filled==(int)(step>0 || !SEED_POS) && filled==confirmed);
    else CHECK(!filled && !confirmed);
    CHECK(mac==(id==169||id==193));
    CHECK(type==((id==185||id==193)?17:id==186?15:14));
    return ++step==stop?-110:0;
}
static int op13_scan_refill(struct ath12k_base *ab) {
    CHECK(step==SEED_POS && !filled++);
    ab->hal.srng_list[160].u.src_ring.hp=1022;
    return 0;
}
void op13_check_echo(struct ath12k_base *ab,int point){CHECK(step==SEED_POS && point==1600 && filled==1 && !confirmed++);}
static int filters(struct ath12k_base *ab){ CHECK(ab==&b && step==6); ++step;return 0; }
"""
TEST=r"""
void entry(void){
    static const unsigned after[]={160,186,185,193,169,161},base[]={160,161,169,186,185,193};
    struct ops ops={filters};
    struct hw hw={1,0,2,1,&ops};
    b.hw_params=&hw;
    b.id.device=0x110e;
    b.dp.rx_refill_buf_ring.refill_buf_ring.ring_id=160;
    b.dp.rx_mac_buf_ring[0].ring_id=161;
    b.dp.rx_mac_buf_ring[1].ring_id=169;
    b.dp.rxdma_err_dst_ring[0].ring_id=186;
    b.dp.rx_mon_status_refill_ring[0].refill_buf_ring.ring_id=185;
    b.dp.rx_mon_status_refill_ring[1].refill_buf_ring.ring_id=193;
    struct hal_srng *s=&b.hal.srng_list[160];
    s->initialized=1;s->flags=8;s->u.src_ring.tp_addr=&tail;
    for(unsigned profile=0;profile<2;profile++){
        b.id.device=profile?0x1107:0x110e;
        expected=profile?base:after;
        for(stop=0;stop<=6;stop++){
            s->u.src_ring.hp=step=filled=confirmed=0;
            int rc=op13_configure_rings(&b);
            CHECK(rc==(stop?-110:0)&&step==(stop?stop:7));
        }
    }
    ExitProcess(0);
}
"""
def trial(profile,seed_pos):
    with TemporaryDirectory() as tmp:
        d=Path(tmp)
        stage(BASE,d,profile)
        rx=d/"generated/dp_rx.c"
        body="\n".join(section(rx,"static int op13_"+s+"(") for s in ("mac_pairs","rx_destinations","configure_rings"))
        (d/"seq.c").write_bytes((f"#define SEED_POS {seed_pos}\n"+MODEL+body+TEST).encode("ascii"))
        subprocess.run([LLVM/"clang.exe","--target=x86_64-pc-windows-msvc","-std=c11","-ffreestanding",
                        "-O2","-Wall","-Werror","-c","seq.c","-o","seq.obj"],cwd=d,check=True)
        subprocess.run([LLVM/"lld-link.exe","/entry:entry","/nodefaultlib","/machine:x64","/subsystem:console",
                        "seq.obj",KIT/"Lib"/VER/"um/x64/kernel32.lib","/out:seq.exe"],cwd=d,check=True)
        code=subprocess.run([d/"seq.exe"],cwd=d,timeout=5).returncode
        if code:raise ValueError(f"Failed at seq.c line {code}")
    print("PASS:",profile,"supply timing, destinations first, original non-Peach ordering, stop at all six failures")

def main():
    trial("destfirst",1)
    trial("primed",0)
if __name__=="__main__":main()
