"""Check the delayed-HTT state machine extracted from the generated driver."""
from pathlib import Path
import tempfile
import subprocess
from build_win import BASE, KIT, VER, LLVM
from lab_profiles import stage

MODEL=r"""
__declspec(dllimport) void __stdcall ExitProcess(unsigned);
#define CHECK(x) do { if (!(x)) ExitProcess(__LINE__); } while (0)
#define ath12k_info(...) ((void)0)
#define EINVAL 22
#define EBUSY 16
struct ath12k_base { struct { unsigned device; } id; };
static struct ath12k_base board={{0x110e}}, second={{0x110e}}, other={{0x1107}};
static int seeded, submitted, seed_error, setup_error;
int op13_prime_scan(struct ath12k_base *ab);
int ath12k_dp_rx_htt_setup(struct ath12k_base *ab);
static int op13_scan_refill(struct ath12k_base *ab){
    CHECK(ab==&board && !submitted);
    ++seeded;
    CHECK(op13_prime_scan(ab)==-EBUSY);
    return seed_error;
}
static int op13_configure_rings(struct ath12k_base *ab){
    if (ab==&other) return 42;
    CHECK(ab==&board && seeded==1);
    CHECK(ath12k_dp_rx_htt_setup(ab)==-EBUSY && op13_prime_scan(ab)==-EBUSY);
    ++submitted;
    return setup_error;
}
"""
TEST=r"""
void entry(void) {
    CHECK(op13_prime_scan(&board)==-EINVAL);
    CHECK(ath12k_dp_rx_htt_setup(&other)==42);
    CHECK(!op13_prime_scan(&other));
    for(int step=0;step<3;step++){
        seed_error=step==0?-12:0;
        setup_error=step==1?-5:0;
        submitted=seeded=0;
        CHECK(!ath12k_dp_rx_htt_setup(&board) && !submitted && !seeded);
        CHECK(op13_prime_scan(&second)==-EINVAL);
        CHECK(op13_prime_scan(&board)==(seed_error?seed_error:setup_error));
        CHECK(op13_prime_scan(&board)==(step<2?-EBUSY:0));
        CHECK(seeded==1 && submitted==(step!=0));
    }
    ExitProcess(0);
}
"""

POSTMODEL=r"""
__declspec(dllimport) void __stdcall ExitProcess(unsigned);
#define CHECK(x) do { if (!(x)) ExitProcess(__LINE__); } while (0)
#define ath12k_info(...) ((void)0)
#define EINVAL 22
#define EBUSY 16
#define EIO 5
#define HAL_SRNG_SW2RXDMA_BUF0 160
#define HAL_SRNG_DIR_SRC 0
#define HAL_SRNG_FLAGS_LMAC_RING 8
#define dma_rmb() ((void)0)
#define READ_ONCE(x) (x)
struct hal_srng { int initialized,ring_dir,flags;struct{struct{unsigned hp,*tp_addr;}src_ring;}u; };
struct ath12k_base { struct { unsigned device; } id; struct { struct hal_srng srng_list[161]; }hal; };
static struct ath12k_base b;
static unsigned tail,step,mode;
int op13_prime_scan(struct ath12k_base *ab);
static int op13_configure_rings(struct ath12k_base *ab){
    CHECK(!step && ab==&b);
    step=1;
    CHECK(op13_prime_scan(ab)==-EBUSY);
    if (mode==2)tail=2;
    return mode==1?-110:0;
}
static int op13_scan_refill(struct ath12k_base *ab){
    CHECK(step==1 && ab==&b);
    step=2;
    if(mode==3)return -12;
    if(mode!=4)b.hal.srng_list[160].u.src_ring.hp=1022;
    return 0;
}
"""
POSTTEST=r"""
void entry(void) {
    struct hal_srng *s=&b.hal.srng_list[160];
    b.id.device=0x110e;
    s->flags=8;s->initialized=1;s->u.src_ring.tp_addr=&tail;
    for(mode=0;mode<7;mode++){
        CHECK(!ath12k_dp_rx_htt_setup(&b));
        step=0;tail=mode==5?2:0;s->u.src_ring.hp=mode==6?2:0;
        int ret=op13_prime_scan(&b);
        int expected=mode==0?0:mode==1?-110:mode==2?-EBUSY:mode==3?-12:mode==4?-EIO:-EINVAL;
        CHECK(ret==expected);
        CHECK(step==(mode>=5?0:mode==1||mode==2?1:2));
        CHECK(op13_prime_scan(&b)==(mode?-EBUSY:0));
    }
    ExitProcess(0);
}
"""

def trial(profile,model,test):
    with tempfile.TemporaryDirectory() as tmp:
        d=Path(tmp)
        stage(BASE,d,profile)
        s=(d/"generated/dp_rx.c").read_text("utf-8")
        block=s[s.index("static struct ath12k_base *op13_ring_owner;"):s.index("/* OP13 scan rings end.")]
        mac=(d/"generated/mac.c").read_text("utf-8")
        i=mac.index("ret = op13_prime_scan(ar->ab);")
        assert mac.index("if (ret)",i)<mac.index("ath12k_wmi_send_scan_start_cmd(ar, arg);",i)
        (d/"rings.c").write_bytes((model+block+test).encode("ascii"))
        subprocess.run([LLVM/"clang.exe","--target=x86_64-pc-windows-msvc","-std=c11","-ffreestanding",
                        "-O2","-Wall","-Werror","-c","rings.c","-o","rings.obj"],cwd=d,check=True)
        subprocess.run([LLVM/"lld-link.exe","/entry:entry","/nodefaultlib","/machine:x64","/subsystem:console",
                        "rings.obj",KIT/"Lib"/VER/"um/x64/kernel32.lib","/out:rings.exe"],cwd=d,check=True)
        code=subprocess.run([d/"rings.exe"],cwd=d,timeout=5).returncode
        if code:
            raise ValueError(f"Failed at rings.c line {code}")
    print("PASS:",profile,"owner, ordering, recursion, short refill, setup failure, repeated scans")

def main():
    trial("scanrings",MODEL,TEST)
    trial("postlast",POSTMODEL,POSTTEST)

if __name__=="__main__":
    main()
