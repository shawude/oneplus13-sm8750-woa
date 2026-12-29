"""Replay the exact ordered-profile startup gate. No driver is loaded."""
from pathlib import Path
import tempfile
import subprocess
from build_win import BASE,ATH,WIN,LLVM,KIT,VER
from lab_profiles import stage

def main():
    with tempfile.TemporaryDirectory() as t:
        dst=Path(t)
        files=stage(BASE,dst,"ordered")
        mac=files[ATH/"src/nw_mac80211.c"].read_text("utf8")
        core=files[WIN/"ath12k-src/core.c"].read_text("utf8")
        wifi=files[ATH/"src/nw_wifi.c"].read_text("utf8")
        group=core.split("static int ath12k_core_hw_group_start(",1)[1].split("\n}",1)[0]
        assert group.index("ath12k_mac_register(")<group.index("ath12k_core_pdev_create(")<group.index("ath12k_hif_irq_enable(")
        start=core.index("ret = ath12k_core_hw_group_start(ag);")
        assert start<core.index("goto err_core_stop;",start)<core.index("op13_group_complete();",start)
        assert "if (op13_dispatch_station()) { wmi_stuck(); return 1; }" in wifi
        assert "op13_cancel_hw(hw); lx_free" in mac
        assert "unregister_hw(struct ieee80211_hw *hw) { op13_cancel_hw(hw);" in mac
        actual=mac[mac.index("/* OP13 ordered begin"):mac.index("/* OP13 ordered end.")]
        source=r'''
__declspec(dllimport) void __stdcall ExitProcess(unsigned);
struct ieee80211_hw { int id; };
static struct ieee80211_hw *g_hw;
static struct {void (*registered)(struct ieee80211_hw *);} g_hooks;
#define lx_log(a,b) ((void)0)
#define MUST(c) do { if (!(c)) ExitProcess(__LINE__); } while (0)
''' + actual + r'''
static unsigned calls;
static void callback(struct ieee80211_hw *hw) {
    MUST(hw==g_hw && !op13_dispatch_station());
    calls++;
}
void entry(void) {
    struct ieee80211_hw a={1},b={2};
    g_hw=&a;g_hooks.registered=callback;
    op13_group_complete();
    op13_queue_hw(&a);
    MUST(!op13_dispatch_station() && calls==0);
    op13_group_complete();
    MUST(!calls && op13_dispatch_station() && calls==1);
    MUST(!op13_dispatch_station());
    op13_group_complete();MUST(!op13_dispatch_station());
    op13_queue_hw(&a);op13_group_complete();op13_cancel_hw(&a);
    MUST(!op13_dispatch_station() && calls==1);
    op13_queue_hw(&a);op13_group_complete();g_hw=&b;
    MUST(!op13_dispatch_station());
    op13_queue_hw(&b);op13_cancel_hw(&a);op13_group_complete();
    MUST(op13_dispatch_station() && calls==2);
    g_hooks.registered=0;op13_queue_hw(&b);op13_group_complete();
    MUST(!op13_dispatch_station() && !op13_queued);
    ExitProcess(0);
}
'''
        (dst/"order.c").write_text(source,encoding="ascii")
        subprocess.run([LLVM/"clang.exe","--target=x86_64-pc-windows-msvc","-std=c11","-ffreestanding",
                        "-Wall","-Werror","-O2","-c","order.c","-o","order.obj"],cwd=dst,check=True)
        subprocess.run([LLVM/"lld-link.exe","/entry:entry","/nodefaultlib","/subsystem:console",
                        "/machine:x64","order.obj",KIT/"Lib"/VER/"um/x64/kernel32.lib","/out:order.exe"],
                       cwd=dst,check=True)
        status=subprocess.run([dst/"order.exe"],timeout=5).returncode
        if status:raise ValueError(f"order.c failed at {status}")
    print("PASS: group ready before station, once-only dispatch, cancellation and re-registration")
if __name__=="__main__":main()
