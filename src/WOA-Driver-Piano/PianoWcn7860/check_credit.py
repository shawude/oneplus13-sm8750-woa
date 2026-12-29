"""Run the PE credit wait's actual pending-entry logic against fake CE2 rings."""
from pathlib import Path
import tempfile
import subprocess
from build_win import BASE,KIT,VER,LLVM
from lab_profiles import stage

C=r"""
typedef unsigned int u32;
#define NULL ((void*)0)
#define HAL_SRNG_DIR_DST 1
#define ARRAY_SIZE(x) (sizeof(x)/sizeof((x)[0]))
#define READ_ONCE(x) (x)
#define dma_rmb() ((void)0)
#define ATH12K_FLAG_CRASH_FLUSH 0
#define test_bit(n,x) (*(x))
struct hal_srng {
  int initialized,ring_dir;
  u32 entry_size,ring_size;
  struct{ struct {u32 *hp_addr;u32 tp;} dst_ring; } u;
};
struct ring {u32 hal_ring_id;};
struct ath12k_ce_pipe {int recv_cb;struct ring *status_ring;};
struct ath12k_base {
  struct {u32 device;} id;
  struct {struct ath12k_ce_pipe ce_pipe[4];} ce;
  struct {struct hal_srng srng_list[3];} hal;
  int dev_flags;
};
__declspec(dllimport) void __stdcall ExitProcess(unsigned);
#define CHECK(c) do{if(!(c))ExitProcess(__LINE__);}while(0)
static void ath12k_ce_per_engine_service(struct ath12k_base *,int);
static struct ath12k_base b;
"""
TEST=r"""
static int calls;
static void ath12k_ce_per_engine_service(struct ath12k_base *board,int ce){
  CHECK(board==&b&&ce==2&&op13_ce2_busy);
  ++calls;op13_receive_credit(board);
  board->hal.srng_list[2].u.dst_ring.tp=*board->hal.srng_list[2].u.dst_ring.hp_addr;
}
void entry(void){
    struct ring r={2}; u32 head=12;
    struct hal_srng *s=&b.hal.srng_list[2];
    s->u.dst_ring.hp_addr=&head;s->u.dst_ring.tp=8;
    s->initialized=1;s->ring_dir=1;s->ring_size=256;s->entry_size=4;
    b.ce.ce_pipe[2].status_ring=&r;b.ce.ce_pipe[2].recv_cb=1;
    op13_receive_credit(&b);CHECK(!calls);
    b.id.device=0x110e;b.dev_flags=1;op13_receive_credit(&b);
    b.dev_flags=0;head=256;op13_receive_credit(&b);
    head=9;op13_receive_credit(&b);
    head=8;op13_receive_credit(&b);
    head=12;r.hal_ring_id=3;op13_receive_credit(&b);
    r.hal_ring_id=2;s->initialized=0;op13_receive_credit(&b);
    s->initialized=1;s->ring_dir=0;op13_receive_credit(&b);
    s->ring_dir=1;s->entry_size=0;op13_receive_credit(&b);CHECK(!calls);
    s->entry_size=4;op13_receive_credit(&b);
    CHECK(calls==1 && !op13_ce2_busy && op13_ce2_polls==1);
    op13_receive_credit(&b);CHECK(calls==1);
    head=0;s->u.dst_ring.tp=252;op13_receive_credit(&b);
    CHECK(calls==2&&op13_ce2_polls==2&&!op13_wmi_samples);
    ExitProcess(0);
}
"""
def main():
    with tempfile.TemporaryDirectory() as tmp:
        d=Path(tmp)
        stage(BASE,d,"credit")
        src=(d/'generated/wmi.c').read_text('utf8')
        block=src[src.index('static int op13_ce2_busy;'):src.index("int ath12k_wmi_cmd_send(")]
        assert 'tx_credits' not in block
        assert 'if (ret == -EAGAIN && cmd_id == WMI_PDEV_SET_PARAM_CMDID)' in src
        (d/'credit.c').write_bytes((C+block+TEST).encode('ascii'))
        subprocess.run([LLVM/"clang.exe","--target=x86_64-pc-windows-msvc","-std=c11","-ffreestanding",
            "-O2","-Wall","-Werror","-c","credit.c","-o","credit.obj"],cwd=d,check=True)
        subprocess.run([LLVM/"lld-link.exe","/entry:entry","/nodefaultlib","/machine:x64","/subsystem:console",
            "credit.obj",KIT/"Lib"/VER/"um/x64/kernel32.lib","/out:credit.exe"],cwd=d,check=True)
        code=subprocess.run([d/"credit.exe"],cwd=d,timeout=5).returncode
        if code:raise ValueError(f"Failed at credit.c line {code}")
    print("PASS: CE2 validity, pending data, wraparound, crash flush and re-entry control")
if __name__=="__main__":main()
