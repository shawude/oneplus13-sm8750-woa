"""Compile and run the single-MAC negotiation guards without a device."""
from pathlib import Path
from tempfile import TemporaryDirectory
import subprocess
from build_win import BASE,LLVM,KIT,VER
from check_paired import section
from lab_profiles import stage

MODEL=r"""
__declspec(dllimport) void __stdcall ExitProcess(unsigned);
#define CHECK(c) do{if(!(c))ExitProcess(__LINE__);}while(0)
typedef unsigned u32;
#define bool _Bool
#define true 1
#define false 0
#define ATH12K_HW_QCC2072_HW10 12
#define WMI_HOST_HW_MODE_SINGLE 0
#define ATH12K_HW_MODE_SMM 0
#define completion_done(d) (*(d))
#define ath12k_info(...) ((void)0)
struct ath12k_hw_mode_freq_range_arg {u32 low_2ghz_freq,high_2ghz_freq,low_5ghz_freq,high_5ghz_freq;};
struct ath12k_base {struct{u32 device;}id;u32 hw_rev;
    struct {struct {struct ath12k_hw_mode_freq_range_arg freq_range_caps[1][1];}hw_mode_info;}wmi_ab;};
static struct ath12k_base *op13_single_board;
static struct {u32 mode,status,done;} op13_mode;
static unsigned bss24,bss5,bssother,logs,callbacks;
static unsigned freqs[]={2412,2462,5180,5825,0,6000};
struct nw_bss_info {unsigned freq_mhz;};
struct ieee80211_hw {int x;};
static int nw_wifi_bss_count(void){return 7;}
static int nw_wifi_bss_get(int i,struct nw_bss_info *p){
    if(i==6)return -1;
    p->freq_mhz=freqs[i];return 0;
}
static void nw_sta_scan_done(bool aborted){++callbacks;}
#define lx_log(l,s,n,a,b,c) do{CHECK((n)==7);logs++;bss24=(a);bss5=(b);bssother=(c);}while(0)
"""
CASES=r"""
void entry(void){
    struct ath12k_base ab={{0x110e},12,{{{{{2401,2495,4890,7125}}}}}};
    struct ath12k_hw_mode_freq_range_arg *r=&ab.wmi_ab.hw_mode_info.freq_range_caps[0][0];
    CHECK(!op13_single_available(0)&&!op13_single_available(&ab));
    op13_single_board=&ab;
    CHECK(op13_single_available(&ab)&&!op13_single_ready(&ab));
    op13_mode.done=1;op13_mode.mode=1;CHECK(!op13_single_ready(&ab));
    op13_mode.mode=0;op13_mode.status=1;CHECK(!op13_single_ready(&ab));
    op13_mode.status=0;CHECK(op13_single_ready(&ab));
    r->low_5ghz_freq=0;CHECK(!op13_single_ready(&ab));
    r->low_5ghz_freq=5180;r->high_5ghz_freq=5824;CHECK(!op13_single_ready(&ab));
    r->high_5ghz_freq=5825;r->low_2ghz_freq=2413;CHECK(!op13_single_ready(&ab));
    r->low_2ghz_freq=2412;r->high_2ghz_freq=2461;CHECK(!op13_single_ready(&ab));
    r->high_2ghz_freq=2462;CHECK(op13_single_ready(&ab));
    ab.hw_rev=10;CHECK(!op13_single_ready(&ab));
    ab.hw_rev=12;ab.id.device=0x1107;CHECK(!op13_single_ready(&ab));
    on_scan_done(0,1);CHECK(!logs&&callbacks==1);
    on_scan_done(0,0);CHECK(logs==1&&callbacks==2&&bss24==2&&bss5==2&&bssother==3);
    ExitProcess(0);
}
"""
def main():
    with TemporaryDirectory() as tmp:
        d=Path(tmp)
        stage(BASE,d,"singlemac")
        gen=d/"generated"
        block=section(gen/"wmi.c","bool op13_single_available(")
        block+="\n"+section(gen/"wmi.c","static bool op13_single_ready(struct ath12k_base *ab)\n{")
        block+="\n"+section(gen/"nw_wifi.c","static void on_scan_done(")
        assert "i != 0" in section(gen/"dp_rx.c","static int op13_mac_pairs(")
        assert "i != 0" in section(gen/"wifi7_dp_rx.c","int ath12k_dp_rxdma_ring_sel_config_qcc2072(")
        wmi=(gen/"wmi.c").read_text("utf8")
        assert "le32_to_cpu(hw_mode_caps->phy_id_map) == 1" in wmi
        assert "if (!op13_single_ready(ar->ab))" in wmi
        assert "mode = WMI_HOST_HW_MODE_SINGLE;" in (gen/"core.c").read_text("utf8")
        (d/"single.c").write_bytes((MODEL+block+CASES).encode("ascii"))
        subprocess.run([LLVM/"clang.exe","--target=x86_64-pc-windows-msvc","-std=c11","-ffreestanding",
                        "-O2","-Wall","-Werror","-c","single.c","-o","single.obj"],cwd=d,check=True)
        subprocess.run([LLVM/"lld-link.exe","/entry:entry","/nodefaultlib","/machine:x64","/subsystem:console",
                        "single.obj",KIT/"Lib"/VER/"um/x64/kernel32.lib","/out:single.exe"],cwd=d,check=True)
        code=subprocess.run([d/"single.exe"],cwd=d,timeout=5).returncode
        if code:raise ValueError(f"Failed at single.c line {code}")
    print("PASS: board, ranges, single mode confirmation, primary path, band counts and suppressed aborted results")
if __name__=="__main__":main()
