"""Exercise the actual passive selection and scan event accounting compiled for Q27."""
from pathlib import Path
from tempfile import TemporaryDirectory
import subprocess
from build_win import BASE,LLVM,KIT,VER
from check_macorder import MODEL
from check_paired import section
from check_upper5 import CHANNELS
from lab_profiles import stage

EVENTS=r"""
#define NL80211_BAND_2GHZ 0
#define NULL ((void *)0)
#define false 0
#define WMI_SCAN_EVENT_STARTED 1
#define WMI_SCAN_EVENT_COMPLETED 2
#define WMI_SCAN_EVENT_FOREIGN_CHAN 8
#define WMI_SCAN_EVENT_DEQUEUED 16
#define WMI_SCAN_EVENT_START_FAILED 64
#define WMI_SCAN_EVENT_FOREIGN_CHAN_EXIT 256
#define WMI_SCAN_REASON_COMPLETED 0
#define le32_to_cpu(x) (x)
static unsigned frames,visited,exits;
#define ath12k_info(ab,fmt,ok,start,done,reason,late,v,x,m) do{frames=(m);visited=(v);exits=(x);}while(0)
struct wmi_scan_event {u32 scan_id,scan_req_id,vdev_id,event_type,channel_freq,reason;};
static struct {u32 mgmt;} op13_evt;
"""
TEST=r"""
static void scan(void){
    op13_track=(struct op13_scan_track){.owner=&radio,.scan=17,.request=1,.vdev=9,.channels=0xfffff,.reason=~0u};
}
static void event(u32 kind, u32 f, u32 reason){
    struct wmi_scan_event v={17,1,9,kind,f,reason};
    op13_track_scan(&radio,&v);
}
void entry(void){
    struct hw hw={2,1};
    radio.id.device=0x110e;radio.hw_params=&hw;
    radio.dp.rx_mac_buf_ring[0].ring_id=161;radio.dp.rx_mac_buf_ring[1].ring_id=169;
    CHECK(!op13_mac_pairs(&radio)&&count==2);
    count=0;CHECK(!ath12k_dp_rxdma_ring_sel_config_qcc2072(&radio)&&count==2);
    struct ieee80211_channel ch[28];
    struct ieee80211_channel *list[28];
    u32 out[28]={0};
    for(u32 i=0;i<28;i++){
        list[i]=&ch[i];
        u32 f=i<11 ? 2412+5*i : i<15 ? 5180+(i-11)*20 : i<20 ? 5745+(i-15)*20 : 0;
        ch[i]=(struct ieee80211_channel){i<11 ? 0u:1u,f,0};
        if(i<20)CHECK(op13_channel_mask(f)==(1u<<i));
    }
    ch[20]=ch[1];ch[21]=(struct ieee80211_channel){0,2472,0};
    ch[22]=(struct ieee80211_channel){0,5240,0};
    ch[23]=(struct ieee80211_channel){2,5825,0};
    ch[24]=(struct ieee80211_channel){1,5260,0};
    ch[25]=(struct ieee80211_channel){1,5800,0};
    ch[26]=(struct ieee80211_channel){0,2413,0};list[27]=NULL;
    struct ath12k_wmi_scan_req_arg arg={.num_chan=28,.chan_list=out,.num_ssids=1,.n_probes=3,
        .scan_f_bcast_probe=1,.scan_f_force_active_dfs_chn=1,.scan_f_offchan_mgmt_tx=1,.scan_f_offchan_data_tx=1};
    CHECK(!op13_dual_channels(&arg,list,28)&&arg.num_chan==20);
    for(u32 i=0;i<20;i++)CHECK(out[i]==ch[i].center_freq);
    CHECK(!arg.num_ssids&&!arg.n_probes&&!arg.scan_f_bcast_probe&&!arg.scan_f_force_active_dfs_chn);
    CHECK(!arg.scan_f_offchan_mgmt_tx&&!arg.scan_f_offchan_data_tx&&arg.scan_f_passive&&arg.scan_f_strict_passive_pch);
    ch[0].flags=1;ch[14].flags=4;ch[19].flags=4;arg.num_chan=28;
    CHECK(!op13_dual_channels(&arg,list,28)&&arg.num_chan==17&&out[0]==2417&&out[16]==5805);
    arg.num_chan=1;CHECK(op13_dual_channels(&arg,list,1)==-EINVAL);
    arg.num_chan=28;arg.extraie.len=1;CHECK(op13_dual_channels(&arg,list,28)==-EINVAL);
    scan();
    struct wmi_scan_event v={17,1,8,1,0,7};
    op13_track_scan(&radio,&v);v.vdev_id=9;v.scan_id=16;op13_track_scan(&radio,&v);
    v.scan_id=17;v.scan_req_id=2;op13_track_scan(&radio,&v);
    CHECK(op13_track.unmatched==3 && !op13_track.started);
    event(1,0,7);event(8,2412,7);event(8,2412,7);event(8,5800,7);
    event(256,2412,7);event(8,5825,7);event(2,0,0);op13_evt.mgmt=13;
    CHECK(op13_scan_finished(&radio,0)&&visited==2&&exits==1&&frames==13);
    CHECK(!op13_scan_finished(&radio,0));
    for(unsigned i=1;i<=7;i++){
        scan();event(1,0,7);event(2,0,i);CHECK(!op13_scan_finished(&radio,0));
    }
    scan();event(2,0,0);event(1,0,7);CHECK(!op13_scan_finished(&radio,0));
    scan();event(1,0,7);CHECK(!op13_scan_finished(&radio,0));
    scan();event(1,0,7);event(2,0,0);CHECK(!op13_scan_finished(&radio,1));
    scan();event(1,0,7);event(2,0,0);event(2,0,0);CHECK(!op13_scan_finished(&radio,0));
    scan();event(1,0,7);event(16,0,7);event(2,0,0);CHECK(!op13_scan_finished(&radio,0));
    ExitProcess(0);
}
"""

def main():
    with TemporaryDirectory() as tmp:
        d=Path(tmp)
        stage(BASE,d,"dualrx")
        gen=d/"generated"
        mask=section(gen/"mac.c","static u32 op13_channel_mask(")
        assert mask==section(gen/"wmi.c","static u32 op13_channel_mask(")
        body=mask+"\n"+section(gen/"mac.c","static int op13_dual_channels(")
        body+="\n"+section(gen/"dp_rx.c","static int op13_mac_pairs(")
        body+="\n"+section(gen/"wifi7_dp_rx.c","int ath12k_dp_rxdma_ring_sel_config_qcc2072(")
        wmi=(gen/"wmi.c").read_text("utf8")
        body+="\n"+wmi[wmi.index("static struct op13_scan_track {"):wmi.index("int ath12k_wmi_send_scan_start_cmd(")]
        body+="\n"+section(gen/"wmi.c","static u32 op13_bit_count(")
        body+="\n"+section(gen/"wmi.c","bool op13_scan_finished(")
        wire=section(gen/"wmi.c","int ath12k_wmi_send_scan_start_cmd(")
        assert wire.index("!arg->scan_f_passive")<wire.index("op13_track =")<wire.index("ath12k_wmi_alloc_skb(")
        assert "arg->num_chan > 20" in wire and "(seen & bit)" in wire
        assert "op13_track_scan(ab, &scan_ev);" in wmi
        assert "info->aborted = true;" in section(gen/"mac.c","static void ath12k_mac_scan_send_complete(")
        (d/"dual.c").write_bytes((MODEL+CHANNELS+EVENTS+body+TEST).encode("ascii"))
        subprocess.run([LLVM/"clang.exe","--target=x86_64-pc-windows-msvc","-std=c11","-ffreestanding",
                        "-O2","-Wall","-Werror","-c","dual.c","-o","dual.obj"],cwd=d,check=True)
        subprocess.run([LLVM/"lld-link.exe","/entry:entry","/nodefaultlib","/machine:x64","/subsystem:console",
                        "dual.obj",KIT/"Lib"/VER/"um/x64/kernel32.lib","/out:dual.exe"],cwd=d,check=True)
        code=subprocess.run([d/"dual.exe"],cwd=d,timeout=5).returncode
        if code:raise ValueError(f"Failed at dual.c line {code}")
    print("PASS: both MACs, 20 passive channels, denied channels, completion IDs, reasons, aborts, duplicates and visits")
if __name__=="__main__":main()
