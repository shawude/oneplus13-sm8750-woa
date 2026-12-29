"""Ensure the local hotspot list uses the Q28 radio path without new commands."""
from pathlib import Path
from tempfile import TemporaryDirectory
from build_win import BASE
from lab_profiles import stage
from check_paired import section

def main():
    with TemporaryDirectory() as td:
        copies=[]
        for profile in ("primary","nearby"):
            out=Path(td)/profile
            out.mkdir()
            stage(BASE,out,profile)
            copies.append({p.name:p.read_text("utf8") for p in (out/"generated").iterdir()})
        first,second=copies
        assert set(first)==set(second)
        assert {key for key in first if first[key]!=second[key]}=={"PianoWcn7860.cpp","nw_wifi.c"}
        assert first["PianoWcn7860.cpp"].replace("profile=primary ","profile=nearby ")==second["PianoWcn7860.cpp"]
        fn=section(Path(td)/"nearby/generated/nw_wifi.c","static void on_scan_done(")
        assert second["nw_wifi.c"].replace(fn,
            "static void on_scan_done(struct ieee80211_hw *hw, bool aborted) { (void)hw; nw_sta_scan_done(aborted); }")==first["nw_wifi.c"]
        assert "nw_wifi_bss_get" in fn and "b.freq_mhz" in fn and "n<=48" in fn
        assert not any(s in fn for s in ("bssid","ssid_len","signal_dbm","b.ssid","b.ie","nw_wifi_connect"))
    print("PASS: Q28 RF setup, bounded frequency counts, no identifiers in telemetry")
if __name__=="__main__":main()
