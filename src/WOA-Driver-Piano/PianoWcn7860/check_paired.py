"""Test the generated Q6 refill and CE observation functions without a device."""
import subprocess
import tempfile
from pathlib import Path
from build_win import BASE, LLVM, KIT, VER
from lab_profiles import stage

def section(path, marker):
    text=path.read_text("utf8")
    start=text.index(marker)
    return text[start:text.index("\n}", start)+2]

SHIM=r"""
__declspec(dllimport) void __stdcall ExitProcess(unsigned);
#define CHECK(x) do{if(!(x))ExitProcess(__LINE__);}while(0)
typedef unsigned u32;
#define ARRAY_SIZE(a) (sizeof(a)/sizeof((a)[0]))
#define ATH12K_HTC_EP_COUNT 4
#define ATH12K_HTC_EP_2 2
#define HAL_SRNG_DIR_SRC 0
#define HAL_RXDMA_BUF 14
#define ENOMEM 12
#define LIST_HEAD(x) int x=0
#define READ_ONCE(x) (x)
#define dma_rmb() ((void)0)
struct dp_rxdma_ring {int bufs_max;struct {int ring_id,size;} refill_buf_ring;};
struct hal_srng { int initialized,ring_dir;struct{struct{u32 *tp_addr,hp;}src_ring;}u; };
struct ce_ring {u32 hal_ring_id;};
struct ath12k_base {
  struct {u32 device;}id;
  struct {struct {int ul_pipe_id,tx_credits;} endpoint[4];} htc;
  struct {struct {struct ce_ring *src_ring;} ce_pipe[9];} ce;
  struct {struct hal_srng srng_list[208];} hal;
};
static struct ath12k_base board;
static u32 waits,arrive,telemetry,tail;
static int wanted,missing;
static void msleep(u32 ms){CHECK(ms==1);if(++waits==arrive)tail=16;}
static void info(const char *m,...){if(m[0]=='r'&&m[8]=='c')++telemetry;}
#define ath12k_info(ab,...) info(__VA_ARGS__)
#define ath12k_ab_to_dp(ab) (ab)
#define ath12k_hal_srng_get_entrysize(a,t) (8)
static int ath12k_dp_rx_bufs_replenish(struct ath12k_base *a,struct dp_rxdma_ring *r,int *list,int requested){
    wanted=requested;
    return (requested?requested:r->bufs_max-1)-missing;
}
"""
TEST=r"""
void entry(void){
    struct dp_rxdma_ring r={0,{160,4096*8+7}};
    board.id.device=0x110e;
    CHECK(!ath12k_dp_rxdma_ring_buf_setup(&board,&r)&&wanted==2048&&r.bufs_max==4096);
    missing=1;
    CHECK(ath12k_dp_rxdma_ring_buf_setup(&board,&r)==-ENOMEM);
    missing=0;r.refill_buf_ring.size=512*8+7;
    CHECK(!ath12k_dp_rxdma_ring_buf_setup(&board,&r)&&wanted==0&&r.bufs_max==512);
    board.id.device=0x1107;r.refill_buf_ring.size=4096*8+7;
    CHECK(!ath12k_dp_rxdma_ring_buf_setup(&board,&r)&&wanted==0);
    board.id.device=0x110e;
    struct ce_ring ce={10};
    board.htc.endpoint[1].ul_pipe_id=4;board.htc.endpoint[2].tx_credits=2;
    board.ce.ce_pipe[4].src_ring=&ce;
    struct hal_srng *s=board.hal.srng_list;
    s[10].u.src_ring.tp_addr=&tail;s[10].u.src_ring.hp=16;
    u32 pool=512,ch0=4,ch1=0;
    s[160].u.src_ring.tp_addr=&pool;s[161].u.src_ring.tp_addr=&ch0;s[169].u.src_ring.tp_addr=&ch1;
    s[160].initialized=s[161].initialized=s[169].initialized=1;
    for(unsigned i=0;i<4;i++){
        waits=0;arrive=i==0?0:i==1?1:i==2?16:251;tail=i?12:16;
        op13_sample_htt(&board,1,169,0);
        CHECK(waits==(arrive>250?250:arrive));
        CHECK(tail==(arrive>250?12:16));
        CHECK(board.htc.endpoint[2].tx_credits==2);
    }
    CHECK(telemetry==4);
    s[169].initialized=0;tail=16;op13_sample_htt(&board,1,161,0);
    op13_sample_htt(&board,999,169,0);
    CHECK(telemetry==4&&pool==512&&ch0==4&&ch1==0);
    ExitProcess(0);
}
"""
def trial(profile,expected):
    with tempfile.TemporaryDirectory() as tmp:
        d=Path(tmp)
        stage(BASE,d,profile)
        src=d/"generated"
        body=section(src/"dp_rx.c","static int ath12k_dp_rxdma_ring_buf_setup(")
        observe=section(src/"dp_htt.c","static void op13_sample_htt(")
        (d/"check.c").write_text(SHIM+body+"\n"+observe+TEST.replace("wanted==2048",f"wanted=={expected}"),encoding="ascii")
        subprocess.run([LLVM/"clang.exe","--target=x86_64-pc-windows-msvc","-std=c11","-ffreestanding",
                        "-O2","-Wall","-Werror","-c","check.c","-o","check.obj"],check=True,cwd=d)
        subprocess.run([LLVM/"lld-link.exe","/entry:entry","/nodefaultlib","/machine:x64","/subsystem:console",
                        "check.obj",KIT/"Lib"/VER/"um/x64/kernel32.lib","/out:check.exe"],cwd=d,check=True)
        code=subprocess.run([d/"check.exe"],cwd=d,timeout=5).returncode
        if code:raise ValueError(f"Failed at line {code}")
    print("PASS:",profile,"seed size, partial refill, small pools, bounded tail wait, no fake credits")
if __name__=="__main__":
    trial("paired",2048)
    trial("windowed",256)
