"""Exercise first filter failure and both remote cursors without a device."""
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
#define bool _Bool
#define true 1
#define dma_rmb() ((void)0)
#define READ_ONCE(x) (x)
#define HAL_SRNG_DIR_SRC 0
#define HAL_SRNG_FLAGS_LMAC_RING (1u<<31)
#define ath12k_ab_to_dp(a) (&(a)->dp)
#define ath12k_warn(...) ((void)0)
#define HTT_RX_TLV_FLAGS_RXDMA_RING 13
#define HTT_RX_FP_CTRL_PKT_FILTER_TLV_FLAGS2_BAR 1
#define HTT_RX_FP_DATA_PKT_FILTER_TLV_FLASG3_MCAST 2
#define HTT_RX_FP_DATA_PKT_FILTER_TLV_FLASG3_UCAST 4
#define HTT_RX_FP_DATA_PKT_FILTER_TLV_FLASG3_NULL_DATA 8
#define HAL_RXDMA_BUF 14
#define DP_RXDMA_REFILL_RING_SIZE 2048
#define offsetof(t,k) __builtin_offsetof(t,k)
#define ath12k_hal_rx_desc_get_mpdu_start_offset_qcc2072() 8
#define ath12k_hal_rx_desc_get_msdu_end_offset_qcc2072() 16
struct hal_rx_desc_qcc2072 { u32 pkt_hdr_tlv; };
struct htt_rx_ring_tlv_filter { u32 rx_filter,pkt_filter_flags2,pkt_filter_flags3,offset_valid,
    rx_packet_offset,rx_header_offset,rx_mpdu_start_offset,rx_msdu_end_offset; };
struct hal_srng {u32 initialized,ring_dir,flags,entry_size,num_entries,ring_size;
    struct{struct{volatile u32 *hp_addr;u32 *tp_addr;}src_ring;}u;};
struct hw {int num_rxdma_per_pdev, rx_mac_buf_ring;};
struct ring {u32 ring_id;};
struct ath12k_dp {struct ring rx_mac_buf_ring[2];struct {struct ring refill_buf_ring;} rx_refill_buf_ring;};
struct ath12k_base {struct{u32 device;}id;struct {u32 hal_desc_sz;}hal;struct hw *hw_params;struct ath12k_dp dp;};
static struct ath12k_base radio;
static unsigned count,fail;
static int ath12k_dp_tx_htt_srng_setup(struct ath12k_base *ab,u32 id,int i,int type){
    CHECK(ab==&radio && type==14 && count==(unsigned)i && id==161+count*8);
    count++;
    return fail==count?-110:0;
}
static int ath12k_dp_tx_htt_rx_filter_setup(struct ath12k_base *ab,u32 id,int i,int type,int n,struct htt_rx_ring_tlv_filter *filter){
    CHECK(n==2048 && filter->rx_filter==13 && filter->pkt_filter_flags3==14);
    return ath12k_dp_tx_htt_srng_setup(ab,id,i,type);
}
"""
TEST=r"""
void entry(void){
    struct hw hw={2,1};
    radio.id.device=0x110e;radio.hw_params=&hw;
    radio.dp.rx_mac_buf_ring[0].ring_id=161;radio.dp.rx_mac_buf_ring[1].ring_id=169;
    for(fail=0;fail<=2;fail++){
        count=0;
        CHECK(op13_mac_pairs(&radio)==(fail?-110:0));
        CHECK(count==(fail?fail:2));
        count=0;
        CHECK(ath12k_dp_rxdma_ring_sel_config_qcc2072(&radio)==(fail?-110:0));
        CHECK(count==(fail?fail:2));
    }
    radio.id.device=0x1107;count=0;fail=1;
    CHECK(ath12k_dp_rxdma_ring_sel_config_qcc2072(&radio)==0 && count==2);
    struct hal_srng ring={0};
    u32 hp=194,tp=2,h=0,t=0;
    CHECK(!op13_get_mac_cursors(&ring,&h,&t));
    ring.initialized=1;ring.flags=HAL_SRNG_FLAGS_LMAC_RING;ring.num_entries=512;
    ring.entry_size=2;ring.ring_size=1024;
    CHECK(!op13_get_mac_cursors(&ring,&h,&t));
    ring.u.src_ring.hp_addr=&hp;ring.u.src_ring.tp_addr=&tp;
    CHECK(op13_get_mac_cursors(&ring,&h,&t) && h==97 && t==1);
    hp=0;tp=1022;CHECK(op13_get_mac_cursors(&ring,&h,&t)&&!h&&t==511);
    tp=1024;CHECK(!op13_get_mac_cursors(&ring,&h,&t));
    tp=1;CHECK(!op13_get_mac_cursors(&ring,&h,&t));
    tp=0;hp=1024;CHECK(!op13_get_mac_cursors(&ring,&h,&t));
    hp=0;ring.ring_dir=1;CHECK(!op13_get_mac_cursors(&ring,&h,&t));
    ring.ring_dir=0;ring.entry_size=1;CHECK(!op13_get_mac_cursors(&ring,&h,&t));
    ExitProcess(0);
}
"""
def main():
    with TemporaryDirectory() as tmp:
        d=Path(tmp)
        stage(BASE,d,"macorder")
        gen=d/"generated"
        block=section(gen/"dp_rx.c","static int op13_mac_pairs(")
        block+="\n"+section(gen/"wifi7_dp_rx.c","int ath12k_dp_rxdma_ring_sel_config_qcc2072(")
        block+="\n"+section(gen/"wmi.c","static int op13_get_mac_cursors(")
        (d/"mac.c").write_bytes((MODEL+block+TEST).encode("ascii"))
        subprocess.run([LLVM/"clang.exe","--target=x86_64-pc-windows-msvc","-std=c11","-ffreestanding",
                        "-O2","-Wall","-Werror","-c","mac.c","-o","mac.obj"],cwd=d,check=True)
        subprocess.run([LLVM/"lld-link.exe","/entry:entry","/nodefaultlib","/machine:x64","/subsystem:console",
                        "mac.obj",KIT/"Lib"/VER/"um/x64/kernel32.lib","/out:mac.exe"],cwd=d,check=True)
        code=subprocess.run([d/"mac.exe"],cwd=d,timeout=5).returncode
        if code:raise ValueError(f"Failed at mac.c line {code}")
    print("PASS: filter error preservation, native MAC order, valid, unaligned and wrapping cursors")
if __name__=="__main__":main()
