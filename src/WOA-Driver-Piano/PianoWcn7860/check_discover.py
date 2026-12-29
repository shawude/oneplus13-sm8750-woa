"""Validate the real channel selection and final WMI policy using a fake wiphy."""
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory
from check_paired import section
from check_upper5 import CHANNELS
from build_win import BASE,LLVM,KIT,VER
from lab_profiles import stage

MODEL=r"""
__declspec(dllimport) void __stdcall ExitProcess(unsigned);
#define CHECK(x) do{if(!(x))ExitProcess(__LINE__);}while(0)
typedef unsigned u32;
#define bool _Bool
#define NL80211_BAND_2GHZ 0
#define IEEE80211_CHAN_NO_IR 2
#define ATH12K_SCAN_ID 0xa000
#define memset __builtin_memset
int memcmp(const void *p,const void *q,__SIZE_TYPE__ n){
    const unsigned char *a=p,*b=q;
    for(__SIZE_TYPE__ i=0;i<n;++i)if(a[i]!=b[i])return a[i]-b[i];
    return 0;
}
#define ath12k_ar_to_hw(x) (x)
struct fake_hw {struct ieee80211_channel *wiphy;};
static struct ieee80211_channel *ieee80211_get_channel(struct ieee80211_channel *c, u32 f){
    for(int j=0;j<6;++j)if(c[j].center_freq==f)return &c[j];
    return 0;
}
"""
EXTRA=r"""
    unsigned scan_id,dwell_time_passive,dwell_time_active,dwell_time_active_2g;
    unsigned scan_f_filter_prb_req,scan_f_ofdm_rates,num_bssid;
    struct { unsigned ssid_len; unsigned char bytes[32]; } ssid[1];
    struct { unsigned char addr[6]; } bssid_list[1];
"""
TEST=r"""
void entry(void){
    struct ieee80211_channel c[]={{0,2412,0},{0,2437,2},{0,2462,0},{0,2452,4},{0,2422,1},{1,5180,0}};
    struct ieee80211_channel *list[]={&c[0],&c[1],&c[2],&c[3],&c[4],&c[5]};
    struct fake_hw hw={c};
    u32 out[6]={0};
    struct ath12k_wmi_scan_req_arg s={.scan_id=ATH12K_SCAN_ID,.num_chan=6,.chan_list=out,.num_ssids=1,
        .num_bssid=1,.bssid_list={{{255,255,255,255,255,255}}}};
    CHECK(!op13_dual_channels(&s,list,6));
    CHECK(!policy(&hw,&s) && s.scan_f_passive && s.dwell_time_passive==350 && !s.n_probes && s.num_chan==3);
    s.num_chan=6;s.num_ssids=1;s.scan_id++;
    CHECK(!op13_dual_channels(&s,list,6));
    CHECK(!policy(&hw,&s) && !s.scan_f_passive && s.n_probes==2 && s.scan_f_bcast_probe);
    CHECK(s.num_chan==2 && out[0]==2412 && out[1]==2462 && !s.ssid[0].ssid_len && s.scan_f_strict_passive_pch);
    c[0].flags=2;CHECK(policy(&hw,&s)==-EINVAL);c[0].flags=0;
    s.ssid[0].ssid_len=1;CHECK(policy(&hw,&s)==-EINVAL);s.ssid[0].ssid_len=0;
    s.bssid_list[0].addr[2]=0;CHECK(policy(&hw,&s)==-EINVAL);s.bssid_list[0].addr[2]=255;
    s.scan_id=ATH12K_SCAN_ID;CHECK(policy(&hw,&s)==-EINVAL);s.scan_id++;
    s.scan_f_force_active_dfs_chn=1;CHECK(policy(&hw,&s)==-EINVAL);s.scan_f_force_active_dfs_chn=0;
    c[0].flags=c[2].flags=2;s.num_chan=6;
    CHECK(!op13_dual_channels(&s,list,6) && s.scan_f_passive && !s.n_probes && !policy(&hw,&s));
    c[0].flags=c[1].flags=c[2].flags=1;s.num_chan=6;
    CHECK(op13_dual_channels(&s,list,6)==-EINVAL);
    ExitProcess(0);
}
"""
def main():
    with TemporaryDirectory() as temp:
        d=Path(temp)
        stage(BASE,d,"discover")
        gen=d/"generated"
        chan=CHANNELS.rstrip().removesuffix("};")+EXTRA+"};\n"
        mask=section(gen/"mac.c","static u32 op13_channel_mask(")
        assert section(gen/"wmi.c","static u32 op13_channel_mask(")==mask
        body=section(gen/"mac.c","static int op13_dual_channels(")
        fn=section(gen/"wmi.c","int ath12k_wmi_send_scan_start_cmd(")
        part=fn[fn.index("bool active = !arg->scan_f_passive;"):fn.index("op13_track = (struct op13_scan_track)")]
        policy="static int policy(struct fake_hw *ar,struct ath12k_wmi_scan_req_arg *arg){u32 i;\n"+part+"return 0;}\n"
        (d/"discover.c").write_bytes((chan+MODEL+mask+"\n"+body+"\n"+policy+TEST).encode("ascii"))
        subprocess.run([LLVM/"clang.exe","--target=x86_64-pc-windows-msvc","-std=c11","-ffreestanding","-O2",
                        "-Wall","-Werror","-c","discover.c","-o","discover.obj"],cwd=d,check=True)
        subprocess.run([LLVM/"lld-link.exe","/entry:entry","/nodefaultlib","/machine:x64","/subsystem:console",
                        "discover.obj",KIT/"Lib"/VER/"um/x64/kernel32.lib","/out:discover.exe"],cwd=d,check=True)
        rc=subprocess.run([d/"discover.exe"],cwd=d,timeout=5).returncode
        if rc:raise ValueError(f"Failed at discover.c line {rc}")
    print("PASS: passive boot, idle refresh, wildcard only, channel restriction recheck, no directed discovery")
if __name__=="__main__": main()
