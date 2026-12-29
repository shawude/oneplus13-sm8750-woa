"""Verify per-ring lengths in the 2:1 supply experiment."""
from pathlib import Path
from tempfile import TemporaryDirectory
import subprocess
from build_win import BASE,LLVM,KIT,VER
from check_fwreturn import MODEL
from check_paired import section
from lab_profiles import stage

TEST=r"""
static u32 shared[2049];
void entry(void){
    struct hal_srng r={1,160,0,HAL_SRNG_FLAGS_LMAC_RING,512,2,1024,words};
    CHECK(op13_occupied(&r,160)==-1 && !reads);
    r.ring_id=161;words[1022]=1;words[1024]=1;
    CHECK(op13_occupied(&r,161)==1 && reads==512);
    r.ring_id=169;CHECK(op13_occupied(&r,169)==1 && reads==1024);
    r.ring_base_vaddr=shared;r.num_entries=1024;r.ring_size=2048;
    CHECK(op13_occupied(&r,169)==-1 && reads==1024);
    r.ring_id=160;shared[2048]=1;
    for(unsigned i=0;i<1023;i++)shared[i*2]=42;
    CHECK(op13_occupied(&r,160)==1023 && reads==2048);
    shared[2046]=7;CHECK(op13_occupied(&r,160)==1024 && reads==3072);
    r.ring_size=1024;CHECK(op13_occupied(&r,160)==-1 && reads==3072);
    r.ring_size=2048;r.entry_size=4;CHECK(op13_occupied(&r,160)==-1 && reads==3072);
    CHECK(barriers==4);ExitProcess(0);
}
"""
def main():
    with TemporaryDirectory() as tmp:
        d=Path(tmp)
        stage(BASE,d,"twopool")
        gen=d/"generated"
        rx=(gen/"dp_rx.c").read_text("utf8")
        assert 'int refill_entries = full ? 1024 : DP_RXDMA_BUF_RING_SIZE;' in rx
        assert 'int mac_entries = full ? 512 : DP_RX_MAC_BUF_RING_SIZE;' in rx
        assert 'ATH12K_RX_DESC_COUNT(ab) >= 4096 && nw_board_option("rx64", 0)' in rx
        assert 'done + 1 != rx_ring->bufs_max' in rx
        block=section(gen/"wmi.c","static int op13_occupied(")
        (d/"pool.c").write_bytes((MODEL+block+TEST).encode("ascii"))
        subprocess.run([LLVM/"clang.exe","--target=x86_64-pc-windows-msvc","-std=c11","-ffreestanding",
                        "-O2","-Wall","-Werror","-c","pool.c","-o","pool.obj"],cwd=d,check=True)
        subprocess.run([LLVM/"lld-link.exe","/entry:entry","/nodefaultlib","/machine:x64","/subsystem:console",
                        "pool.obj",KIT/"Lib"/VER/"um/x64/kernel32.lib","/out:pool.exe"],cwd=d,check=True)
        code=subprocess.run([d/"pool.exe"],cwd=d,timeout=5).returncode
        if code:raise ValueError(f"Failed at pool.c line {code}")
    print("PASS: 1024-entry shared ring, two 512-entry receivers, slot bounds and mismatched sizes")
if __name__=="__main__":main()
