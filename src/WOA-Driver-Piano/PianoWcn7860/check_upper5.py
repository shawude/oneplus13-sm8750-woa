"""Exercise the receive-only MAC1 lab variant against synthetic channel lists."""
from pathlib import Path
from tempfile import TemporaryDirectory
import subprocess
from build_win import BASE,LLVM,KIT,VER
from check_macorder import MODEL
from check_paired import section
from lab_profiles import stage

CHANNELS=r"""
void *memcpy(void *dst,const void *src,__SIZE_TYPE__ n){
    volatile unsigned char *d=dst;
    const unsigned char *s=src;
    for(__SIZE_TYPE__ i=0;i<n;++i)d[i]=s[i];
    return dst;
}
#define IEEE80211_CHAN_DISABLED 1
#define IEEE80211_CHAN_RADAR 4
#define NL80211_BAND_5GHZ 1
#define EINVAL 22
struct ieee80211_channel {unsigned band,center_freq,flags;};
struct ath12k_wmi_scan_req_arg {
    unsigned num_chan,*chan_list;
    struct { unsigned len; } extraie;
    unsigned num_ssids,n_probes,scan_f_passive,scan_f_strict_passive_pch,scan_f_bcast_probe,
             scan_f_force_active_dfs_chn,scan_f_offchan_mgmt_tx,scan_f_offchan_data_tx,
             scan_ev_start_failed,scan_ev_foreign_chn_exit;
};
"""
TEST=r"""
void entry(void){
    struct hw hw={2,1};
    radio.id.device=0x110e;radio.hw_params=&hw;
    radio.dp.rx_mac_buf_ring[0].ring_id=161;radio.dp.rx_mac_buf_ring[1].ring_id=169;
    count=1;CHECK(!op13_mac_pairs(&radio)&&count==2);
    count=1;CHECK(!ath12k_dp_rxdma_ring_sel_config_qcc2072(&radio)&&count==2);
    count=1;fail=2;CHECK(ath12k_dp_rxdma_ring_sel_config_qcc2072(&radio)==-110);
    radio.id.device=0x1107;count=fail=0;
    CHECK(!op13_mac_pairs(&radio)&&count==2);
    count=0;CHECK(!ath12k_dp_rxdma_ring_sel_config_qcc2072(&radio)&&count==2);

    struct ieee80211_channel c[]={
        {0,2412,0},{1,5180,0},{1,5500,4},{1,5745,0},{1,5745,0},{1,5805,1},
        {1,5785,4},{1,5825,0},{1,5845,0},{1,5750,0},{2,5765,0},{1,5765,0}};
    struct ieee80211_channel *list[13]={0};
    for(int i=0;i<12;i++)list[i]=&c[i];
    unsigned out[13]={0};
    struct ath12k_wmi_scan_req_arg arg={.num_chan=13,.chan_list=out,.num_ssids=1,.n_probes=2,
        .scan_f_bcast_probe=1,.scan_f_force_active_dfs_chn=1,.scan_f_offchan_mgmt_tx=1,.scan_f_offchan_data_tx=1};
    CHECK(!op13_upper_channels(&arg,list,13));
    CHECK(arg.num_chan==3 && out[0]==5745 && out[1]==5825 && out[2]==5765);
    CHECK(!arg.num_ssids && !arg.n_probes && !arg.scan_f_bcast_probe && !arg.scan_f_force_active_dfs_chn);
    CHECK(!arg.scan_f_offchan_mgmt_tx && !arg.scan_f_offchan_data_tx);
    CHECK(arg.scan_f_passive && arg.scan_f_strict_passive_pch && arg.scan_ev_start_failed);
    arg.num_chan=3;CHECK(op13_upper_channels(&arg,list,3)==-EINVAL && arg.num_chan==0);
    CHECK(op13_upper_channels(&arg,list,0)==-EINVAL);
    arg.num_chan=13;arg.extraie.len=3;CHECK(op13_upper_channels(&arg,list,13)==-EINVAL);
    arg.extraie.len=0;CHECK(op13_upper_channels(&arg,list,12)==-EINVAL);
    CHECK(op13_upper_channels(&arg,(void*)0,13)==-EINVAL);
    c[5].flags=0;c[6].flags=0;
    CHECK(!op13_upper_channels(&arg,list,13)&&arg.num_chan==5);
    ExitProcess(0);
}
"""
def main():
    with TemporaryDirectory() as tmp:
        d=Path(tmp)
        stage(BASE,d,"upper5")
        gen=d/"generated"
        body=section(gen/"mac.c","static int op13_upper_channels(")
        body+="\n"+section(gen/"dp_rx.c","static int op13_mac_pairs(")
        body+="\n"+section(gen/"wifi7_dp_rx.c","int ath12k_dp_rxdma_ring_sel_config_qcc2072(")
        wire=section(gen/"wmi.c","int ath12k_wmi_send_scan_start_cmd(")
        assert wire.index("!arg->scan_f_passive")<wire.index("ath12k_wmi_alloc_skb(")
        assert "arg->num_chan > 5" in wire and "arg->scan_f_force_active_dfs_chn" in wire
        assert 'if (ar->ab->id.device == 0x110e) {' in section(gen/"mac.c","static int ath12k_mac_initiate_hw_scan(")
        (d/"upper.c").write_bytes((MODEL+CHANNELS+body+TEST).encode("ascii"))
        subprocess.run([LLVM/"clang.exe","--target=x86_64-pc-windows-msvc","-std=c11","-ffreestanding",
                        "-O2","-Wall","-Werror","-c","upper.c","-o","upper.obj"],cwd=d,check=True)
        subprocess.run([LLVM/"lld-link.exe","/entry:entry","/nodefaultlib","/machine:x64","/subsystem:console",
                        "upper.obj",KIT/"Lib"/VER/"um/x64/kernel32.lib","/out:upper.exe"],cwd=d,check=True)
        code=subprocess.run([d/"upper.exe"],cwd=d,timeout=5).returncode
        if code:raise ValueError(f"Failed at upper.c line {code}")
    print("PASS: MAC1 only, bounded passive channel subset, duplicates, empty list, no active probes, unchanged other targets")
if __name__=="__main__":main()
