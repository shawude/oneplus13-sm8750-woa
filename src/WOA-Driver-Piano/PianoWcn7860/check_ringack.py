"""Run the generated HTT setup and WMI echo paths against synthetic replies."""
from pathlib import Path
from tempfile import TemporaryDirectory
import subprocess
from build_win import BASE, ATH, WIN, LLVM, KIT, VER, run
from lab_profiles import stage

MODEL=r"""
__declspec(dllimport) void __stdcall ExitProcess(unsigned);
#define CHECK(x) do{if(!(x))ExitProcess(__LINE__);}while(0)
#define NULL ((void *)0)
#define EBUSY 16
#define EPROTO 71
#define ETIMEDOUT 110
#define ESHUTDOWN 108
#define EAGAIN 11
#define WMI_TLV_LEN 0xffffU
#define WMI_TLV_TAG 0xffff0000U
#define WMI_TAG_ECHO_EVENT 54u
#define WMI_TAG_ECHO_CMD 149u
#define WMI_ECHO_CMDID 0x1d001u
#define HTT_SRNG_SETUP_CMD_INFO2_RESPONSE_REQUIRED (1u<<19)
#define le32_get_bits(x,mask) ((mask)==WMI_TLV_LEN?((x)&(mask)):((x)>>16))
#define le32_to_cpu(x) (x)
#define cpu_to_le32(x) (x)
#define ath12k_info(ab,...) ((void)0)
#define memcpy __builtin_memcpy
#define true 1
#define false 0
typedef _Bool bool;
typedef unsigned char u8;
typedef unsigned int u32;
typedef u32 __le32;
struct completion {int done;};
#define completion_done(c) ((c)->done)
#define init_completion(c) ((c)->done=0)
#define complete(c) ((c)->done=1)
#define msecs_to_jiffies(n) (n)
#define wait_for_completion_timeout(c,t) ((c)->done)
#define test_bit(b,f) (*(f))
struct ath12k_wmi_pdev { int n; };
struct ath12k_wmi_base {struct ath12k_wmi_pdev wmi[1];};
#define ATH12K_HTC_EP_2 2
struct ath12k_base { struct {unsigned device;} id; struct ath12k_wmi_base wmi_ab; int dev_flags;
    struct {struct {int tx_credits;} endpoint[3];} htc;
};
struct ath12k_dp {unsigned htt_tgt_ver_major, htt_tgt_ver_minor;};
struct htt_srng_setup_cmd {u32 info0, info2;};
struct sk_buff {u32 data[2];};
static struct ath12k_base a,b;
static struct sk_buff payload;
static unsigned mode, sends, releases, waits;
static struct sk_buff *ath12k_wmi_alloc_skb(struct ath12k_wmi_base *ab,unsigned n){
    CHECK(ab==&a.wmi_ab && n==8);
    if (mode==4)return NULL;
    return &payload;
}
static unsigned ath12k_wmi_tlv_cmd_hdr(unsigned tag,unsigned n){return (tag<<16)|(n-4);}
static void op13_on_echo(struct ath12k_base *, const u8 *, unsigned);
static int ath12k_wmi_cmd_send_nowait(struct ath12k_wmi_pdev *w,struct sk_buff *packet,u32 id) {
    CHECK(w==a.wmi_ab.wmi && packet==&payload && id==0x1d001u);
    CHECK(payload.data[0]==0x00950004 && payload.data[1]!=0);
    ++sends;
    if(mode==2)return -EAGAIN;
    if(mode==3)return -EBUSY;
    u32 reply[2]={0x00360004,payload.data[1]};
    if(mode==1)reply[1]--;
    if(mode==5)reply[0]=0;
    op13_on_echo(&a,(u8*)reply,mode==6?7:8);
    return 0;
}
static void msleep(int t){CHECK(t==1);++waits;}
static void dev_kfree_skb(struct sk_buff *s){CHECK(s==&payload);++releases;}
"""
TEST=r"""
static void give(struct ath12k_base *ab,u32 value,unsigned n){
    op13_on_setup(ab,(u8*)&value,n);
}
void entry(void){
    struct ath12k_dp dp={3,68};
    struct htt_srng_setup_cmd cmd={0x0100020b,0x10};
    CHECK(!op13_extended_setup(&a,&dp));
    a.id.device=0x110e;
    CHECK(op13_extended_setup(&a,&dp));
    dp.htt_tgt_ver_minor=67;
    CHECK(!op13_extended_setup(&a,&dp));
    dp.htt_tgt_ver_major=4;dp.htt_tgt_ver_minor=137;
    CHECK(!op13_extended_setup(&a,&dp));
    CHECK(!op13_expect_setup(&a,&cmd)&&cmd.info2==0x80010);
    CHECK(op13_expect_setup(&b,&cmd)==-EBUSY);
    for(unsigned i=0;i<4;i++)give(&a,0x21a,i);
    give(&a,0x21a,5);give(&a,0x11a,4);give(&a,0x0001021a,4);
    give(&b,0x21a,4);give(&a,0x21b,4);
    CHECK(!op13_reply.done.done);
    give(&a,0x21a,4);give(&a,0x0100021a,4);
    CHECK(!op13_finish_setup(&a,169,0)&&op13_reply.supported==1&&!op13_reply.owner);
    CHECK(!op13_expect_setup(&a,&cmd));
    CHECK(op13_finish_setup(&a,169,0)==-ETIMEDOUT);
    give(&a,0x21a,4);CHECK(!op13_reply.done.done);
    CHECK(!op13_expect_setup(&a,&cmd));
    give(&a,0x0100021a,4);
    CHECK(op13_finish_setup(&a,169,0)==-EPROTO);
    CHECK(!op13_expect_setup(&a,&cmd));
    CHECK(op13_finish_setup(&a,169,-12)==-12&&!op13_reply.owner);
    op13_reply.supported=0;
    CHECK(!op13_expect_setup(&a,&cmd));
    CHECK(!op13_finish_setup(&a,169,0)&&op13_reply.supported==-1);
    op13_check_echo(&b,0);CHECK(!sends);
    for(mode=0;mode<7;mode++){
        sends=releases=waits=0;
        op13_check_echo(&a,0);
        CHECK(!op13_echo.owner && op13_echo.enabled==(mode==0));
        CHECK(releases==(mode==2||mode==3));
        CHECK(sends==(mode==2?100:mode==4?0:1));
        CHECK(waits==(mode==2?100:0));
        unsigned before=sends;
        op13_check_echo(&a,1);
        CHECK(sends==before+(mode==0));
    }
    u32 word[2]={0x00360004,op13_echo.value};
    op13_on_echo(&a,(u8*)word,8);
    CHECK(!op13_echo.owner&&!op13_echo.enabled);
    a.dev_flags=1;sends=releases=mode=0;
    op13_check_echo(&a,0);CHECK(!sends && releases==1 && !op13_echo.owner);
    ExitProcess(0);
}
"""
STEPS=r"""
    mode=0;a.dev_flags=0;sends=0;releases=0;
    op13_check_echo(&a,0);
    CHECK(op13_path.tried==1&&op13_path.last==0&&op13_path.first_miss==-1);
    op13_check_echo(&a,160);
    CHECK(op13_path.tried==2&&op13_path.passed==2&&op13_path.last==160);
    mode=1;
    op13_check_echo(&a,161);
    op13_check_echo(&a,169);
    CHECK(op13_path.tried==3&&op13_path.passed==2&&op13_path.last==160);
    CHECK(op13_path.first_miss==161&&op13_path.rc==-ETIMEDOUT&&sends==3);
    mode=4;
    op13_check_echo(&a,0);
    CHECK(op13_path.tried==1&&!op13_path.passed&&op13_path.first_miss==0&&op13_path.rc==-ENOMEM);
    CHECK(op13_setup_stats.requests==5&&op13_setup_stats.accepted==1&&op13_setup_stats.rejected==1);
    op13_echo_summary(&a);
    op13_setup_summary(&a);
"""

def trial(profile):
    with TemporaryDirectory() as tmp:
        d=Path(tmp)
        stage(BASE,d,profile)
        gen=d/"generated"
        def section(name,tag):
            s=(gen/name).read_text("utf8")
            return s[s.index("/* OP13 "+tag+" begin */"):s.index("/* OP13 "+tag+" end. */")]
        block=section("dp_htt.c","HTT reply")+section("wmi.c","WMI echo")
        src=(gen/"dp_htt.c").read_text("utf8")
        f=src[src.index("int ath12k_dp_tx_htt_srng_setup("):]
        assert "int len = sizeof(*cmd) + (extended ? sizeof(__le32) : 0);" in f
        assert f.index("memset(cmd, 0, len)") < f.index("op13_expect_setup(ab, cmd)") < f.index("ath12k_htc_send(")
        cc=LLVM/"clang.exe"
        includes=[ATH/"shim/include",ATH/"include",WIN/"pinned",ATH/"src",
                  WIN/"ath12k-src",WIN/"ath12k-src/wifi7",WIN/"mhi-src",WIN]
        defines=r"""
_Static_assert(WMI_ECHO_CMDID == 0x1d001 && WMI_ECHO_EVENTID == WMI_ECHO_CMDID, "WMI group");
_Static_assert(WMI_TAG_ECHO_CMD == 149 && WMI_TAG_ECHO_EVENT == 54, "WMI echo tag");
_Static_assert(HTT_SRNG_SETUP_CMD_INFO2_RESPONSE_REQUIRED == 0x80000, "HTT setup reply");
"""
        (d/"wire.c").write_bytes((src+defines).encode("utf8"))
        subprocess.run([cc,"--target=aarch64-pc-windows-msvc","-std=gnu11","-ffreestanding","-nostdinc",
                        "-isystem",ATH/"shim/libc","-isystem",run(cc,"-print-resource-dir")+"/include",
                        "-include","lx_pci.h","-DCONFIG_ATH12K_DEBUG","-w","-fsyntax-only",
                        *(x for inc in includes for x in ("-I",inc)),"wire.c"],cwd=d,check=True)
        more=""
        test=TEST
        if profile=="eachring":
            more=r"""
#define ENOMEM 12
static struct ath12k_dp dp_for_log;
#define ath12k_ab_to_dp(ab) (&dp_for_log)
#undef ath12k_info
#define ath12k_info(ab,s,...) ((void)sizeof((int[]){0,__VA_ARGS__}))
"""
            test=test.replace("    ExitProcess(0);",STEPS+"    ExitProcess(0);")
            assert "op13_check_echo(ab, ring_id);" in src and "op13_check_echo(ab, 1000 + ring_id);" in src
        (d/"ack.c").write_bytes((MODEL+more+block+test).encode("ascii"))
        subprocess.run([cc,"--target=x86_64-pc-windows-msvc","-std=c11","-ffreestanding",
                        "-O2","-Wall","-Werror","-c","ack.c","-o","ack.obj"],cwd=d,check=True)
        subprocess.run([LLVM/"lld-link.exe","/entry:entry","/nodefaultlib","/machine:x64","/subsystem:console",
                        "ack.obj",KIT/"Lib"/VER/"um/x64/kernel32.lib","/out:ack.exe"],cwd=d,check=True)
        code=subprocess.run([d/"ack.exe"],cwd=d,timeout=5).returncode
        if code:
            raise ValueError(f"Failed at ack.c line {code}")
    print("PASS:",profile,"native command values, HTT version/ACKs, late/mismatched events, WMI echo and ownership")

def main():
    trial("ringack")
    trial("eachring")

if __name__=="__main__":
    main()
