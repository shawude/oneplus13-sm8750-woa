"""Verify CE2 receive capacity using the actual generated helper."""
from pathlib import Path
import subprocess
import tempfile
from build_win import BASE, KIT, VER, LLVM
from lab_profiles import stage
from check_paired import section

MODEL=r"""
__declspec(dllimport) void __stdcall ExitProcess(unsigned);
#define CHECK(x) do { if (!(x)) ExitProcess(__LINE__); } while (0)
#define ATH12K_HTC_MAX_LEN 4096
struct ath12k_base {struct {unsigned device;} id;};
struct ce_attr {unsigned src_nentries, dest_nentries, src_sz_max; int recv_cb;};
"""
TEST=r"""
void entry(void){
    struct ath12k_base dev={{0x110e}};
    struct ce_attr a={0,64,2048,1};
    for(int i=0;i<16;++i)
        CHECK(op13_rx_room(&dev,i,&a)==(i==2?4096:2048));
    dev.id.device=0x1107;
    CHECK(op13_rx_room(&dev,2,&a)==2048);
    dev.id.device=0x110e;
    a.src_nentries=32;CHECK(op13_rx_room(&dev,2,&a)==2048);
    a.src_nentries=0;a.dest_nentries=128;CHECK(op13_rx_room(&dev,2,&a)==2048);
    a.dest_nentries=64;a.recv_cb=0;CHECK(op13_rx_room(&dev,2,&a)==2048);
    a.recv_cb=1;a.src_sz_max=1024;CHECK(op13_rx_room(&dev,2,&a)==1024);
    a.src_sz_max=8192;CHECK(op13_rx_room(&dev,2,&a)==8192);
    ExitProcess(0);
}
"""
def main():
    with tempfile.TemporaryDirectory() as tmp:
        d=Path(tmp)
        stage(BASE,d,"ce2room")
        path=d/"generated/ce.c"
        source=path.read_text("utf8")
        assert source.count("op13_rx_room(")==3
        assert "params.max_buffer_len = op13_rx_room(ab, ce_id," in source
        assert "pipe->buf_sz = op13_rx_room(ab, i, attr);" in source
        assert "dev_alloc_skb(pipe->buf_sz)" in source
        assert "if (unlikely(max_nbytes < nbytes || nbytes == 0))" in source
        block=section(path,"static unsigned int op13_rx_room(")
        (d/"room.c").write_bytes((MODEL+block+TEST).encode("ascii"))
        subprocess.run([LLVM/"clang.exe","--target=x86_64-pc-windows-msvc","-std=c11","-ffreestanding",
                        "-O2","-Wall","-Werror","-c","room.c","-o","room.obj"],cwd=d,check=True)
        subprocess.run([LLVM/"lld-link.exe","/entry:entry","/nodefaultlib","/machine:x64","/subsystem:console",
                        "room.obj",KIT/"Lib"/VER/"um/x64/kernel32.lib","/out:room.exe"],cwd=d,check=True)
        code=subprocess.run([d/"room.exe"],cwd=d,timeout=5).returncode
        if code:
            raise ValueError(f"Failed at room.c line {code}")
    print("PASS: 110e CE2 RX only, descriptor limit equals allocation, TX and other targets unchanged")

if __name__=="__main__":
    main()
