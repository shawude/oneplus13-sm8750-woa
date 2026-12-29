"""Verify that a primary-only scan cannot request the unconfigured radio."""
from pathlib import Path
from tempfile import TemporaryDirectory
import subprocess
from build_win import BASE,LLVM,KIT,VER
from check_macorder import MODEL
from check_paired import section
from check_upper5 import CHANNELS
from lab_profiles import stage

CASES=r"""
void entry(void){
    struct hw hw={2,1};
    radio.id.device=0x110e;radio.hw_params=&hw;
    radio.dp.rx_mac_buf_ring[0].ring_id=161;radio.dp.rx_mac_buf_ring[1].ring_id=169;
    CHECK(!op13_mac_pairs(&radio)&&count==1);
    count=0;CHECK(!ath12k_dp_rxdma_ring_sel_config_qcc2072(&radio)&&count==1);
    count=0;fail=1;CHECK(ath12k_dp_rxdma_ring_sel_config_qcc2072(&radio)==-110&&count==1);
    struct ieee80211_channel ch[17];
    struct ieee80211_channel *list[17];
    u32 out[17]={0};
    for(unsigned i=0;i<17;i++){
        list[i]=&ch[i];
        ch[i]=(struct ieee80211_channel){0,2412+i*5,0};
    }
    ch[13]=(struct ieee80211_channel){1,5180,0};
    ch[14]=(struct ieee80211_channel){1,5745,0};
    ch[15]=(struct ieee80211_channel){1,2412,0};
    ch[16]=(struct ieee80211_channel){0,2413,0};
    struct ath12k_wmi_scan_req_arg a={.num_chan=17,.chan_list=out,.n_probes=9,.num_ssids=3};
    CHECK(!op13_dual_channels(&a,list,17)&&a.num_chan==11&&out[0]==2412&&out[10]==2462);
    CHECK(!a.n_probes&&!a.num_ssids&&a.scan_f_passive&&a.scan_f_strict_passive_pch);
    a.num_chan=17;ch[1].flags=1;ch[10].flags=4;
    CHECK(!op13_dual_channels(&a,list,17)&&a.num_chan==9&&out[1]==2422&&out[8]==2457);
    a.num_chan=6;CHECK(op13_dual_channels(&a,list+11,6)==-EINVAL&&!a.num_chan);
    radio.id.device=0x1107;count=fail=0;CHECK(!op13_mac_pairs(&radio)&&count==2);
    ExitProcess(0);
}
"""

def main():
    with TemporaryDirectory() as tmp:
        d=Path(tmp)
        stage(BASE,d,"primary")
        gen=d/"generated"
        mask=section(gen/"mac.c","static u32 op13_channel_mask(")
        assert mask==section(gen/"wmi.c","static u32 op13_channel_mask(")
        wire=section(gen/"wmi.c","int ath12k_wmi_send_scan_start_cmd(")
        assert "arg->num_chan > 11" in wire and "op13_channel_mask(arg->chan_list[i])" in wire
        assert "info->aborted = true;" in section(gen/"mac.c","static void ath12k_mac_scan_send_complete(")
        body=mask+"\n"+section(gen/"mac.c","static int op13_dual_channels(")
        body+="\n"+section(gen/"dp_rx.c","static int op13_mac_pairs(")
        body+="\n"+section(gen/"wifi7_dp_rx.c","int ath12k_dp_rxdma_ring_sel_config_qcc2072(")
        (d/"primary.c").write_bytes((MODEL+CHANNELS+"\n#define NL80211_BAND_2GHZ 0\n"+body+CASES).encode("ascii"))
        subprocess.run([LLVM/"clang.exe","--target=x86_64-pc-windows-msvc","-std=c11","-ffreestanding",
                        "-O2","-Wall","-Werror","-c","primary.c","-o","primary.obj"],cwd=d,check=True)
        subprocess.run([LLVM/"lld-link.exe","/entry:entry","/nodefaultlib","/machine:x64","/subsystem:console",
                        "primary.obj",KIT/"Lib"/VER/"um/x64/kernel32.lib","/out:primary.exe"],cwd=d,check=True)
        code=subprocess.run([d/"primary.exe"],cwd=d,timeout=5).returncode
        if code:raise ValueError(f"Failed at primary.c line {code}")
    print("PASS: primary MAC and filter, passive 2.4 GHz only, band mismatch, invalid and disabled channels")
if __name__=="__main__":main()
