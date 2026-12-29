"""Check the passive profile's HAL overrides and bounded slot observations."""
from pathlib import Path
from tempfile import TemporaryDirectory
import subprocess
from build_win import BASE, LLVM, KIT, VER
from check_paired import section
from lab_profiles import stage

MODEL=r"""
__declspec(dllimport) void __stdcall ExitProcess(unsigned);
#define CHECK(c) do{if(!(c))ExitProcess(__LINE__);}while(0)
typedef unsigned u32;
#define ATH12K_HW_QCC2072_HW10 12
#define HAL_RX_BUF_RBM_SW1_BM 6
#define HAL_RX_BUF_RBM_FW_BM 4
#define HAL_SRNG_DIR_SRC 0
#define HAL_SRNG_FLAGS_LMAC_RING (1u<<31)
#define dma_rmb() (++barriers)
#define READ_ONCE(x) (++reads,(x))
struct ath12k_hw_hal_params { u32 mask,rx_buf_rbm,other; };
struct ath12k_base {struct{u32 device;}id;struct{const struct ath12k_hw_hal_params *hal_params;}hal;u32 hw_rev;};
struct hal_srng {u32 initialized,ring_id,ring_dir,flags,num_entries,entry_size,ring_size,*ring_base_vaddr;};
static unsigned barriers,reads,words[1025];
"""
TEST=r"""
void entry(void){
    static const struct ath12k_hw_hal_params normal={0x50,6,3},alt={0x70,8,4};
    struct ath12k_base ab={{0x110e},{0},12};
    op13_select_return_path(&ab);CHECK(!ab.hal.hal_params);
    ab.hal.hal_params=&alt;
    op13_select_return_path(&ab);CHECK(ab.hal.hal_params==&alt);
    ab.hal.hal_params=&normal;ab.id.device=0x1107;
    op13_select_return_path(&ab);CHECK(ab.hal.hal_params==&normal);
    ab.id.device=0x110e;ab.hw_rev=13;
    op13_select_return_path(&ab);CHECK(ab.hal.hal_params==&normal);
    ab.hw_rev=12;op13_select_return_path(&ab);op13_select_return_path(&ab);
    CHECK(ab.hal.hal_params==&op13_passive_hal && normal.rx_buf_rbm==6);
    CHECK(ab.hal.hal_params->rx_buf_rbm==4 && ab.hal.hal_params->mask==0x50 && ab.hal.hal_params->other==3);
    struct hal_srng ring={1,160,0,HAL_SRNG_FLAGS_LMAC_RING,512,2,1024,0};
    CHECK(op13_occupied(0,160)==-1 && op13_occupied(&ring,160)==-1);
    ring.ring_base_vaddr=words;
    CHECK(op13_occupied(&ring,161)==-1);
    ring.ring_id=162;CHECK(op13_occupied(&ring,162)==-1);
    ring.ring_id=160;ring.ring_dir=1;CHECK(op13_occupied(&ring,160)==-1);
    ring.ring_dir=0;ring.initialized=0;CHECK(op13_occupied(&ring,160)==-1);
    ring.initialized=1;ring.flags=0;CHECK(op13_occupied(&ring,160)==-1);
    ring.flags=HAL_SRNG_FLAGS_LMAC_RING;ring.entry_size=1;CHECK(op13_occupied(&ring,160)==-1);
    ring.entry_size=2;ring.num_entries=511;CHECK(op13_occupied(&ring,160)==-1);
    ring.num_entries=512;ring.ring_size=1025;CHECK(op13_occupied(&ring,160)==-1);
    CHECK(!reads && !barriers);
    ring.ring_size=1024;words[1024]=1;
    for(u32 i=1;i<1024;i+=2)words[i]=9;
    CHECK(!op13_occupied(&ring,160) && reads==512);
    words[1022]=1;ring.ring_id=161;CHECK(op13_occupied(&ring,161)==1);
    for(u32 i=2;i<1024;i+=2)words[i]=1;
    ring.ring_id=169;CHECK(op13_occupied(&ring,169)==511);
    words[0]=1;CHECK(op13_occupied(&ring,169)==512 && reads==2048 && barriers==4);
    ExitProcess(0);
}
"""
def main():
    with TemporaryDirectory() as tmp:
        d=Path(tmp)
        stage(BASE,d,"fwreturn")
        gen=d/"generated"
        hal=(gen/"hal.c").read_text("utf8")
        assert hal.index("op13_select_return_path(ab);")<hal.index("ret = hal->ops->create_srng_config(hal);")
        block=section(gen/"hal.c","static struct ath12k_hw_hal_params op13_passive_hal;")
        block+="\n"+section(gen/"wmi.c","static int op13_occupied(")
        (d/"slots.c").write_bytes((MODEL+block+TEST).encode("ascii"))
        subprocess.run([LLVM/"clang.exe","--target=x86_64-pc-windows-msvc","-std=c11","-ffreestanding",
                        "-O2","-Wall","-Werror","-c","slots.c","-o","slots.obj"],cwd=d,check=True)
        subprocess.run([LLVM/"lld-link.exe","/entry:entry","/nodefaultlib","/machine:x64","/subsystem:console",
                        "slots.obj",KIT/"Lib"/VER/"um/x64/kernel32.lib","/out:slots.exe"],cwd=d,check=True)
        code=subprocess.run([d/"slots.exe"],cwd=d,timeout=5).returncode
        if code:raise ValueError(f"Failed at slots.c line {code}")
    print("PASS: isolated return manager, unchanged mask, bounded 0/1/511/512 counts and invalid ring rejection")
if __name__=="__main__":main()
