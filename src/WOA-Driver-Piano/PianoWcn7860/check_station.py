"""Offline tests of the PE station request queue. No AP, adapter or real credential."""
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory
from build_win import BASE,LLVM,KIT,VER
from lab_profiles import stage
from check_paired import section

MODEL=r"""
__declspec(dllimport) void __stdcall ExitProcess(unsigned);
#define CHECK(c) do{if(!(c))ExitProcess(__LINE__);}while(0)
typedef unsigned char u8;
typedef unsigned char uint8_t;
typedef __SIZE_TYPE__ size_t;
void *memcpy(void *d,const void *s,size_t n){
    volatile u8 *a=d; const u8 *b=s;
    for(size_t i=0;i<n;i++)a[i]=b[i];
    return d;
}
int memcmp(const void *d,const void *s,size_t n){
    const u8 *a=d,*b=s;
    for(size_t i=0;i<n;i++)if(a[i]!=b[i])return a[i]-b[i];
    return 0;
}
#define NW_STA_IDLE 1
enum {REQ_NONE,REQ_SCAN,REQ_CONNECT,REQ_DISCONNECT};
static int locked,op13_join_pending,started,g_vif=1,g_scan_running,g_connect_waits;
static struct {int state;} C={1};
static struct bss {u8 ssid[32],bssid[6],ie[1];unsigned ssid_len,freq,caps,ie_len;} g_bss[1];
static int g_nbss=1;
struct nw_bss_info {u8 ie[16];unsigned ssid_len,ie_len,caps,freq_mhz;};
static const u8 *find_rsn(const u8 *e,unsigned len){return len?e:0;}
static int rsn_check(const u8 *e){return !e||*e!=1;}
static void lock(void){CHECK(!locked);locked=1;}
static void unlock(void){CHECK(locked);locked=0;}
"""
CALLBACK=r"""
static void op13_start_request(const struct op13_request *r){
    CHECK(!locked&&r->has_bssid&&r->has_pass&&r->ssid_len==4&&r->pass_len==8);
    CHECK(!g_req.pass_len&&!g_req.has_pass);
    for(unsigned i=0;i<sizeof(g_req.pass);i++)CHECK(!g_req.pass[i]);
    started++;
}
"""
TEST=r"""
void entry(void){
    struct nw_bss_info b={{1},4,1,16,2412};
    CHECK(op13_can_join(&b)&&!op13_can_join(0));
    b.ie_len=17;CHECK(!op13_can_join(&b));b.ie_len=1;
    b.caps=0;CHECK(!op13_can_join(&b));b.caps=16;
    b.freq_mhz=5180;CHECK(!op13_can_join(&b));b.freq_mhz=2413;CHECK(!op13_can_join(&b));
    b.freq_mhz=2462;b.ie[0]=0;CHECK(!op13_can_join(&b));
    struct bss *ap=&g_bss[0];ap->ie[0]=1;ap->caps=16;ap->freq=2412;
    ap->ie_len=1;ap->ssid_len=4;ap->ssid[0]='T';ap->bssid[0]=2;
    const char dummy[64]={1,2,3,4,5,6,7,8};
    const u8 other[6]={4};
    CHECK(nw_wifi_connect(ap->ssid,4,ap->bssid,dummy,7));
    CHECK(nw_wifi_connect(ap->ssid,4,ap->bssid,dummy,64));
    CHECK(nw_wifi_connect(ap->ssid,4,other,dummy,8));
    CHECK(nw_wifi_connect(ap->ssid,4,ap->bssid,0,8));
    g_scan_running=1;CHECK(nw_wifi_connect(ap->ssid,4,ap->bssid,dummy,8));g_scan_running=0;
    CHECK(!nw_wifi_connect(ap->ssid,4,ap->bssid,dummy,8));
    CHECK(nw_wifi_connect(ap->ssid,4,ap->bssid,dummy,8));
    CHECK(g_req.kind==REQ_CONNECT&&op13_join_pending);
    g_req.kind=REQ_NONE;start_connect();CHECK(started==1&&!op13_join_pending);
    CHECK(!nw_wifi_connect(ap->ssid,4,ap->bssid,dummy,8));
    nw_wifi_disconnect();start_connect();
    CHECK(started==1&&g_req.kind==REQ_DISCONNECT&&!op13_join_pending&&!locked);
    for(unsigned i=0;i<sizeof(g_req.pass);i++)CHECK(!g_req.pass[i]);
    ExitProcess(0);
}
"""

def main():
    with TemporaryDirectory() as tmp:
        d=Path(tmp)
        stage(BASE,d,"station")
        p=d/"generated/nw_sta.c"
        lines=p.read_text("utf8").splitlines()
        request=next(x for x in lines if x.startswith("static struct op13_request {"))
        code=MODEL+request+"\n"+CALLBACK
        for name in ("static void op13_forget(","int op13_can_join(","int nw_wifi_connect(",
                     "void nw_wifi_disconnect(","static void start_connect("):
            code+="\n"+section(p,name)
        (d/"station.c").write_bytes((code+TEST).encode("ascii"))
        subprocess.run([LLVM/"clang.exe","--target=x86_64-pc-windows-msvc","-std=c11","-ffreestanding",
                        "-O2","-Wall","-Werror","-c","station.c","-o","station.obj"],cwd=d,check=True)
        subprocess.run([LLVM/"lld-link.exe","/entry:entry","/nodefaultlib","/machine:x64","/subsystem:console",
                        "station.obj",KIT/"Lib"/VER/"um/x64/kernel32.lib","/out:station.exe"],cwd=d,check=True)
        result=subprocess.run([d/"station.exe"],cwd=d,timeout=6)
        if result.returncode:raise ValueError(f"Failure in station.c line {result.returncode}")
    print("PASS: local station selection, unsupported profiles, cancellation and queue clearing")
if __name__=="__main__": main()
