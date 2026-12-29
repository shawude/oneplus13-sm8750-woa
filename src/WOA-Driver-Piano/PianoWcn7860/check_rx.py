"""Build and run the Windows PC RX regression against the actual shim and DMA code."""
from build_win import BASE, ATH, WIN, LLVM, KIT, VER, run
import subprocess

def run_rx(large):
    out = BASE / "out" / ("host_rx_poll" if large else "host_rx")
    out.mkdir(parents=True, exist_ok=True)
    cc = LLVM / "clang.exe"
    inc = [BASE, ATH / "shim/include", ATH / "include", WIN / "pinned",
           ATH / "src", WIN / "ath12k-src", WIN / "ath12k-src/wifi7", WIN / "mhi-src", WIN]
    flags = ["--target=x86_64-pc-windows-msvc", "-O2", "-std=gnu11", "-ffreestanding",
             "-ffunction-sections", "-fdata-sections", "-fno-stack-protector", "-nostdinc",
             "-isystem", ATH / "shim/libc", "-isystem", run(cc, "-print-resource-dir") + "/include",
             "-Wno-pointer-to-int-cast", "-Wno-macro-redefined", "-Wno-visibility",
             "-Wno-microsoft-enum-forward-reference"]
    if large:
        flags.append("-DOP13_RX_POLL=1")
    for d in inc:
        flags += ["-I", d]
    # Extract exactly the allocation/free functions, not the network stack.
    src = (ATH/"src/nw_net.c").read_bytes()
    part = src[:src.index(b"struct sk_buff *skb_copy(")]
    if b"void kfree_skb(" not in part:
        raise RuntimeError("Unexpected shim source")
    (out/"nw_net.c").write_bytes(part)
    for file in (BASE/"host_rx.c", BASE/"WifiDma.c", out/"nw_net.c"):
        subprocess.run([cc, *flags, "-c", file, "-o", out/(file.stem+".obj")], cwd=BASE, check=True)
    subprocess.run([LLVM/"lld-link.exe", "/nodefaultlib", "/entry:entry", "/subsystem:console,6.02",
                    "/machine:x64", "/opt:ref", "/libpath:"+str(KIT/"Lib"/VER/"um/x64"),
                    "host_rx.obj", "WifiDma.obj", "nw_net.obj", "kernel32.lib", "user32.lib",
                    "/out:host_rx.exe"], cwd=out, check=True)
    subprocess.run([out/"host_rx.exe"], cwd=out, timeout=10, check=True)

if __name__ == "__main__":
    run_rx(False)
    run_rx(True)
