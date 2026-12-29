"""Exercise the generated first scan/refill code on an in-memory ring."""
from pathlib import Path
import tempfile
import subprocess
from build_win import BASE, KIT, VER, LLVM
from lab_profiles import stage
from check_paired import section
MODEL=r"""
__declspec(dllimport) void __stdcall ExitProcess(unsigned);
#define CHECK(X) do{ if (!(X)) ExitProcess(__LINE__); }while(0)
#define LIST_HEAD(x) int x=0
#define READ_ONCE(x) (x)
#define HAL_SRNG_SW2RXDMA_BUF0 160
#define HAL_SRNG_FLAGS_LMAC_RING 8
#define HAL_RXDMA_BUF 14
#define HAL_SRNG_DIR_SRC 0
#define ENOMEM 12
#define EINVAL 22
#define ath12k_info(ab,...) ((void)0)
#define ath12k_hal_srng_get_entrysize(a,t) 8
#define ath12k_ab_to_dp(ab) (&(ab)->dp)
struct dp_rxdma_ring{unsigned bufs_max;struct {unsigned size,ring_id;}refill_buf_ring;};
struct ath12k_dp{struct dp_rxdma_ring rx_refill_buf_ring;};
struct hal_srng{int initialized,ring_dir,flags;unsigned num_entries;struct{struct {unsigned hp,*tp_addr;}src_ring;}u;};
struct ath12k_base{struct{unsigned device;}id;struct ath12k_dp dp;struct{struct hal_srng srng_list[208];}hal;};
static struct ath12k_base board;
static int fill_calls,partial;
static int ath12k_dp_rx_bufs_replenish(struct ath12k_dp *dp,struct dp_rxdma_ring *ring,int *list,int n){
    ++fill_calls;
    CHECK(dp==&board.dp&&ring==&board.dp.rx_refill_buf_ring);
    int seeded=n?n:(int)ring->bufs_max-1;
    board.hal.srng_list[160].u.src_ring.hp=2*(seeded-partial);
    return seeded-partial;
}
"""
TEST=r"""
void entry(void) {
    struct dp_rxdma_ring *r=&board.dp.rx_refill_buf_ring;
    struct hal_srng *s=&board.hal.srng_list[160];
    unsigned tail=0;
    board.id.device=0x110e;
    r->refill_buf_ring.ring_id=160;r->refill_buf_ring.size=4096*8+7;
    CHECK(ath12k_dp_rxdma_ring_buf_setup(&board,r)==-EINVAL&&!fill_calls);
    s->initialized=1;s->flags=8;s->num_entries=4096;s->u.src_ring.tp_addr=&tail;
    CHECK(ath12k_dp_rxdma_ring_buf_setup(&board,r)==0&&!fill_calls);
    CHECK(op13_scan_refill(&board)==0&&fill_calls==1&&s->u.src_ring.hp==512);
    CHECK(op13_scan_refill(&board)==0&&fill_calls==1);
    s->u.src_ring.hp=0;tail=8;
    CHECK(op13_scan_refill(&board)==0&&fill_calls==1);
    tail=0;partial=1;
    CHECK(op13_scan_refill(&board)==-ENOMEM&&fill_calls==2);
    s->u.src_ring.hp=0;s->flags=0;
    CHECK(op13_scan_refill(&board)==-EINVAL&&fill_calls==2);
    board.id.device=0x1107;partial=0;
    CHECK(ath12k_dp_rxdma_ring_buf_setup(&board,r)==0&&fill_calls==3);
    CHECK(op13_scan_refill(&board)==0&&fill_calls==3);
    ExitProcess(0);
}
"""
def replay(profile, entry, expected_head):
    with tempfile.TemporaryDirectory() as tmp:
        d=Path(tmp)
        stage(BASE,d,profile)
        rx=d/'generated/dp_rx.c'
        start=section(d/'generated/mac.c','static int ath12k_start_scan(')
        call=start.index('ret = '+entry+'(')
        assert call<start.index('return ret;',call)<start.index('ath12k_wmi_send_scan_start_cmd')
        body="\n".join(section(rx,x) for x in ('static int op13_fill_rx(',
            'static int ath12k_dp_rxdma_ring_buf_setup(','int op13_scan_refill('))
        if profile=="scanfull":
            assert start.index("op13_scan_trace(ar->ab, 0") < call < start.index("op13_scan_trace(ar->ab, 1")
            assert start.index("wait_for_completion_timeout") < start.index("op13_scan_trace(ar->ab, 2")
            assert start.index("ath12k_scan_stop(ar)") < start.index("op13_scan_trace(ar->ab, 3")
            mac=(d/"generated/mac.c").read_text("utf-8")
            branch=mac[mac.index("if (ret && ar->ab->id.device == 0x110e)"):]
            assert branch.index("complete(&ar->completed_11d_scan)") < branch.index("else {") < branch.index("ath12k_mac_11d_scan_start(")
        (d/'test.c').write_bytes((MODEL+body+TEST.replace("hp==512",f"hp=={expected_head}")).encode())
        subprocess.run([LLVM/'clang.exe','--target=x86_64-pc-windows-msvc','-std=c11','-ffreestanding',
                        '-O2','-Wall','-Werror','-c','test.c','-o','test.obj'],cwd=d,check=True)
        subprocess.run([LLVM/'lld-link.exe','/entry:entry','/nodefaultlib','/machine:x64','/subsystem:console',
                        'test.obj',KIT/'Lib'/VER/'um/x64/kernel32.lib','/out:test.exe'],cwd=d,check=True)
        r=subprocess.run([d/'test.exe'],cwd=d,timeout=4)
        if r.returncode:raise ValueError(f"test.c failed at {r.returncode}")
    print("PASS:", profile, "deferred receive, initialization checks, live ring, partial fill and other hardware")

def main():
    replay("scanfill","op13_scan_refill",512)
    replay("scanfull","op13_prime_scan",8190)
if __name__=='__main__':main()
