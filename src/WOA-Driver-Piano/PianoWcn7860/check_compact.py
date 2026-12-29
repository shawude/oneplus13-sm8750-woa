"""Test sizing and the submission/consumption distinction on fake CE tails."""
from pathlib import Path
import subprocess
import tempfile
from build_win import BASE, KIT, VER, LLVM
from lab_profiles import stage
from check_paired import SHIM, section

TEST=r"""
void entry(void){
    board.id.device=0x110e;
    struct ce_ring ce={10};
    board.htc.endpoint[1].ul_pipe_id=4;
    board.htc.endpoint[2].tx_credits=2;
    board.ce.ce_pipe[4].src_ring=&ce;
    struct hal_srng *s=board.hal.srng_list;
    s[10].u.src_ring.hp=16;
    CHECK(op13_sample_htt(&board,1,161,0)==-EINVAL);
    s[10].initialized=1;s[10].u.src_ring.tp_addr=&tail;
    s[10].ring_dir=1;
    CHECK(op13_sample_htt(&board,1,161,0)==-EINVAL);
    s[10].ring_dir=0;
    CHECK(op13_sample_htt(&board,99,161,0)==-EINVAL);
    for(unsigned i=0;i<4;i++){
        waits=0;arrive=i==0?0:i==1?1:i==2?250:251;tail=i?12:16;
        int r=op13_sample_htt(&board,1,185,i&1);
        CHECK(r==(arrive>250?-ETIMEDOUT:0));
        CHECK(waits==(arrive>250?250:arrive));
        CHECK(tail==(arrive>250?12:16));
        CHECK(board.htc.endpoint[2].tx_credits==2);
    }
    CHECK(!telemetry);
    ExitProcess(0);
}
"""
def main():
    with tempfile.TemporaryDirectory() as tmp:
        d=Path(tmp)
        stage(BASE,d,"compact")
        src=d/"generated"
        body=section(src/"dp_htt.c","static int op13_sample_htt(")
        src_htt=(src/"dp_htt.c").read_text("utf8")
        assert src_htt.count("if (!ret && ab->id.device == 0x110e)\n\t\treturn op13_sample_htt(")==2
        rx=section(src/"dp_rx.c","int ath12k_dp_rx_alloc(")
        for n,fallback in ((512,"BUF"),(128,"ERR_DST"),(64,"MON_STATUS")):
            assert f"full ? {n} : DP_RXDMA_{fallback}_RING_SIZE" in rx
        assert "full ? 512 : DP_RX_MAC_BUF_RING_SIZE" in rx
        model=SHIM.split("static int ath12k_dp_rx_bufs_replenish")[0].replace("static int wanted,missing;","")
        model+="#define EINVAL 22\n#define ETIMEDOUT 110\n"
        (d/"compact.c").write_bytes((model+body+TEST).encode("ascii"))
        subprocess.run([LLVM/"clang.exe","--target=x86_64-pc-windows-msvc","-std=c11","-ffreestanding",
                        "-O2","-Wall","-Werror","-c","compact.c","-o","compact.obj"],cwd=d,check=True)
        subprocess.run([LLVM/"lld-link.exe","/entry:entry","/nodefaultlib","/machine:x64","/subsystem:console",
                        "compact.obj",KIT/"Lib"/VER/"um/x64/kernel32.lib","/out:compact.exe"],cwd=d,check=True)
        code=subprocess.run([d/"compact.exe"],cwd=d,timeout=5).returncode
        if code:
            raise ValueError(f"Failed at compact.c line {code}")
    print("PASS: compact layout, invalid CE, immediate, final poll and timeout")

if __name__=="__main__":
    main()
