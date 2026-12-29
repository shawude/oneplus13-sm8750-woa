"""Replay the generated write-pointer allocation with the actual board arena."""
from pathlib import Path
import subprocess
import tempfile
from build_win import BASE, LLVM, KIT, VER
from lab_profiles import stage

MODEL=r"""
#include "WifiDma.h"
#include <stddef.h>
__declspec(dllimport) void __stdcall ExitProcess(unsigned);
#define CHECK(x) do { if (!(x)) ExitProcess(__LINE__); } while (0)
#define PAGE_SIZE 4096
#define HAL_SRNG_NUM_PMAC_RINGS 24
#define HAL_SRNG_NUM_DMAC_RINGS 23
#define container_of(p,t,m) ((t *)((unsigned char *)(p) - offsetof(t,m)))
#define EINVAL 22
#define ENOMEM 12
typedef unsigned u32;
static PwDma arena;
static unsigned char pool[PAGE_SIZE*6];
struct ath12k_hal { struct { void *vaddr; uint64_t paddr; } wrp; };
struct ath12k_base { struct { unsigned device; } id; struct ath12k_hal hal; };
static size_t requested;
static unsigned skew,fail;
static void *reserve(size_t n, uint64_t *addr) {
    requested=n;
    if (fail) return NULL;
    void *block = pw_dma_alloc(&arena,n,addr);
    if (skew) *addr += 4;
    return block;
}
static void release(size_t n, void *p, uint64_t addr) {
    CHECK(n==requested && p && addr);
    pw_dma_free(&arena,p);
}
#define dma_alloc_coherent(dev,n,b,flags) reserve(n,b)
#define dma_free_coherent(dev,n,p,b) release(n,p,b)
"""
TEST=r"""
void entry(void)
{
    struct ath12k_base board={{0x110e},{{0,0}}};
    struct ath12k_hal *h=&board.hal;
    uint64_t bus=0;
    CHECK(!pw_dma_init(&arena,pool,0x13000000,sizeof(pool)));
    void *first=pw_dma_alloc(&arena,111,&bus);
    CHECK(first && !(bus&63));
    unsigned used=arena.in_use;
    CHECK(!ath12k_hal_alloc_cont_wrp(h));
    CHECK(h->wrp.vaddr && !(h->wrp.paddr & 4095) && requested==PAGE_SIZE);
    CHECK(arena.in_use==used+PAGE_SIZE);
    ath12k_hal_free_cont_wrp(h);
    CHECK(!h->wrp.vaddr && arena.in_use==used);
    unsigned frees=arena.frees;
    ath12k_hal_free_cont_wrp(h);
    CHECK(frees==arena.frees);
    skew=1;
    CHECK(ath12k_hal_alloc_cont_wrp(h)==-EINVAL && !h->wrp.vaddr);
    CHECK(used==arena.in_use && arena.frees==frees+1);
    skew=0;fail=1;
    CHECK(ath12k_hal_alloc_cont_wrp(h)==-ENOMEM && !h->wrp.vaddr);
    CHECK(used==arena.in_use && arena.frees==frees+1);
    fail=0;board.id.device=0x1107;
    CHECK(!ath12k_hal_alloc_cont_wrp(h) && requested==47*sizeof(u32));
    ath12k_hal_free_cont_wrp(h);
    pw_dma_free(&arena,first);
    CHECK(!arena.in_use && arena.allocs==arena.frees);
    ExitProcess(0);
}
"""

def main():
    with tempfile.TemporaryDirectory() as tmp:
        d=Path(tmp)
        stage(BASE,d,"wrppage")
        src=(d/"generated/hal.c").read_text("utf-8")
        block=src[src.index("static size_t op13_wrp_size("):src.index("static void ath12k_hal_srng_hw_init(")]
        (d/"ptr.c").write_bytes((MODEL+block+TEST).encode("ascii"))
        for f in (d/"ptr.c",BASE/"WifiDma.c"):
            subprocess.run([LLVM/"clang.exe","--target=x86_64-pc-windows-msvc","-std=c11",
                            "-ffreestanding","-fno-stack-protector","-DOP13_RX_POLL=1",
                            "-O2","-Wall","-Werror","-I",BASE,"-c",f,"-o",f.stem+".obj"],cwd=d,check=True)
        subprocess.run([LLVM/"lld-link.exe","/entry:entry","/nodefaultlib","/machine:x64","/subsystem:console",
                        "ptr.obj","WifiDma.obj",KIT/"Lib"/VER/"um/x64/kernel32.lib","/out:ptr.exe"],cwd=d,check=True)
        code=subprocess.run([d/"ptr.exe"],cwd=d,timeout=5).returncode
        if code:
            raise ValueError(f"Failed at ptr.c line {code}")
    print("PASS: WRP page isolation, allocation failure, misalignment, release and other devices")

if __name__=="__main__":
    main()
