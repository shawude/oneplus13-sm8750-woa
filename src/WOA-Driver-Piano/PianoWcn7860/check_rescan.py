"""Run the generated scan cache transitions on the host, with deterministic events."""
from pathlib import Path
from tempfile import TemporaryDirectory
import subprocess
from build_win import BASE,LLVM,KIT,VER
from check_paired import section
from lab_profiles import stage

MODEL=r"""
__declspec(dllimport) void __stdcall ExitProcess(unsigned);
#define CHECK(c) do{if(!(c))ExitProcess(__LINE__);}while(0)
typedef unsigned char uint8_t;
typedef unsigned char u8;
typedef __SIZE_TYPE__ size_t;
#define MAX_BSS 48
struct bss {unsigned id;};
static struct bss g_bss[MAX_BSS],op13_fresh[MAX_BSS];
static int g_nbss,op13_nfresh,op13_scan_queued,g_scan_running,g_connect_waits;
static int locked,g_vif=1,g_hw=1,op13_join_pending,g_scan_directed,g_scan_ssid_len;
enum { NW_STA_OFF,NW_STA_IDLE,NW_STA_SCANNING,NW_STA_AUTH,NW_STA_ASSOC,NW_STA_KEYS,NW_STA_UP };
enum {REQ_NONE,REQ_SCAN,REQ_CONNECT,REQ_DISCONNECT};
static struct {int kind;} g_req;
static struct {int state;} C={NW_STA_IDLE};
static struct {int stage,scans,bss_seen,last_err;} nw_wifi_stats;
static void lock(void){CHECK(!locked);locked=1;}
static void unlock(void){CHECK(locked);locked=0;}
void *memcpy(void *d,const void *s,size_t n){
    volatile uint8_t *a=d; const uint8_t *b=s;
    for(size_t i=0;i<n;i++)a[i]=b[i];
    return d;
}
"""
TEST=r"""
static void begin(void){
    CHECK(!nw_wifi_scan(0,0));
    CHECK(g_req.kind==REQ_SCAN && op13_scan_queued && nw_wifi_stats.stage==5);
    CHECK(!g_scan_directed && !g_scan_ssid_len);
    g_req.kind=REQ_NONE;
    CHECK(nw_wifi_scan(0,0)!=0);
    op13_begin_scan();
    CHECK(g_scan_running && !op13_scan_queued && C.state==NW_STA_SCANNING);
    CHECK(nw_wifi_scan(0,0)!=0);
}
void entry(void){
    begin();
    op13_nfresh=2;op13_fresh[0].id=1;op13_fresh[1].id=2;
    op13_end_scan(0,1);
    CHECK(nw_wifi_stats.scans==1 && nw_wifi_stats.bss_seen==2 && g_nbss==2 && C.state==NW_STA_IDLE);
    CHECK(g_bss[0].id==1 && g_bss[1].id==2);
    begin();op13_nfresh=1;op13_fresh[0].id=3;
    CHECK(g_bss[0].id==1 && g_nbss==2);
    op13_end_scan(-125,1);
    CHECK(nw_wifi_stats.last_err==-125 && nw_wifi_stats.scans==2 && g_nbss==2 && !op13_fresh[0].id);
    begin();op13_end_scan(-110,0);
    CHECK(nw_wifi_stats.last_err==-110 && nw_wifi_stats.scans==2 && g_nbss==2 && g_bss[0].id==1);
    begin();op13_nfresh=1;op13_fresh[0].id=4;op13_end_scan(0,1);
    CHECK(!nw_wifi_stats.last_err && nw_wifi_stats.scans==3 && g_nbss==1 && g_bss[0].id==4 && !g_bss[1].id);
    begin();op13_end_scan(0,1);
    CHECK(!g_nbss && !g_bss[0].id && !nw_wifi_stats.bss_seen && nw_wifi_stats.scans==4);
    C.state=NW_STA_UP;CHECK(nw_wifi_scan(0,0)!=0);
    C.state=NW_STA_AUTH;CHECK(nw_wifi_scan(0,0)!=0);
    C.state=NW_STA_IDLE;op13_join_pending=1;CHECK(nw_wifi_scan(0,0)!=0);
    CHECK(!locked);ExitProcess(0);
}
"""
def main():
    with TemporaryDirectory() as tmp:
        d=Path(tmp)
        stage(BASE,d,"rescan")
        gen=d/"generated"
        station=gen/"nw_sta.c"
        body="\n".join(section(station,m) for m in ("static void op13_forget(","static void op13_begin_scan(",
                                                    "static void op13_end_scan(","int nw_wifi_scan("))
        wire=(gen/"wmi.c").read_text("utf8")
        assert "op13_track.scan != le32_to_cpu(scan_ev.scan_id)" in wire
        mac=(gen/"mac.c").read_text("utf8")
        assert "op13_current_id = ATH12K_SCAN_ID | (op13_scan_sequence++ & 0xfffU)" in mac
        assert "? op13_current_id : ATH12K_SCAN_ID" in mac
        nw=section(gen/"nw_wifi.c","static void on_scan_done(")
        assert nw.index("nw_sta_scan_done(aborted)")<nw.index("nw_wifi_bss_count()")
        assert "if (s_scan_done) {" in (gen/"PianoWcn7860.cpp").read_text("utf8")
        (d/"rescan.c").write_bytes((MODEL+body+TEST).encode("ascii"))
        subprocess.run([LLVM/"clang.exe","--target=x86_64-pc-windows-msvc","-std=c11","-ffreestanding",
                        "-O2","-Wall","-Werror","-c","rescan.c","-o","rescan.obj"],cwd=d,check=True)
        subprocess.run([LLVM/"lld-link.exe","/entry:entry","/nodefaultlib","/machine:x64","/subsystem:console",
                        "rescan.obj",KIT/"Lib"/VER/"um/x64/kernel32.lib","/out:rescan.exe"],cwd=d,check=True)
        result=subprocess.run([d/"rescan.exe"],cwd=d,timeout=5)
        if result.returncode:raise ValueError(f"Failed rescan.c line {result.returncode}")
    print("PASS: fresh lists, aborted and failed scans, shrinking and empty results, new IDs, busy/linked guard")
if __name__=="__main__":main()
