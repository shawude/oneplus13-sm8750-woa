"""x64 Windows host-only adaptation of Ath12kWifi/tests/stack_sim.c.
Uses synthetic ROM & QMI responses only, never a hardware device or real FW.
This simulator ends before WMI/HTT, not a test of a successful scan.
"""
from build_win import BASE, ATH, WIN, LLVM, KIT, VER, run, linker, sources
import argparse
import concurrent.futures
import os
import subprocess
from pathlib import Path
from lab_profiles import stage, PROFILES, replace

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("--profile",default="quiet",choices=PROFILES)
    a=p.parse_args()
    root=BASE/"out"/("sim-"+a.profile)
    root.mkdir(exist_ok=True,parents=True)
    # Use generated copies, never rewrite pinned checkout headers.
    import tempfile
    with tempfile.TemporaryDirectory(dir=root) as temp:
        edits=stage(BASE,Path(temp),a.profile)
        src=(ATH/"tests/stack_sim.c").read_text(encoding="utf-8")
        src=replace(src,'#include "../out/ath12k-src/qmi.c"','#include "qmi.c"')
        src=replace(src,'aligned_alloc(4096, n)','_aligned_malloc(n, 4096)')
        src=replace(src,'g_mem[i].p = 0; free(p);','g_mem[i].p = 0; _aligned_free(p);')
        test=root/"stack_sim_win.c"
        support=r'''
#include <stddef.h>
void *malloc(size_t);
void *calloc(size_t, size_t);
void free(void *);
void *_aligned_malloc(size_t, size_t);
void _aligned_free(void *);
void abort(void);
char *getenv(const char *);
int printf(const char *, ...);
int fprintf(void *, const char *, ...);
int fflush(void *);
void *__acrt_iob_func(unsigned);
int setvbuf(void *, char *, int, size_t);
#define stderr __acrt_iob_func(2)
#define stdout __acrt_iob_func(1)
#define _IONBF 4
'''
        test.write_bytes((support+src).encode("utf-8"))
        cc=LLVM/"clang.exe"
        flags=["--target=x86_64-pc-windows-msvc","-ffreestanding","-fno-stack-protector",
               "-O1","-c","-nostdinc","-isystem",ATH/"shim/libc","-isystem",
               run(cc,"-print-resource-dir")+"/include","-std=gnu11","-DCONFIG_ATH12K_DEBUG",
               "-include","lx_pci.h","-Wno-pointer-to-int-cast","-Wno-visibility",
               "-Wno-microsoft-enum-forward-reference","-Wno-macro-redefined"]
        for d in (ATH/"shim/include", ATH/"include",WIN/"pinned",ATH/"src",WIN/"ath12k-src",
                  WIN/"ath12k-src/wifi7", WIN/"mhi-src", WIN):
            flags += ["-I",d]
        jobs=[(edits.get(f,f),name) for f,name in sources() if name!="ath_qmi"]
        jobs.append((test,"stack_sim_win"))
        def compile(job):
            f,name=job
            obj=root/(name+".obj")
            proc=subprocess.run([cc,*flags,f,"-o",obj],cwd=BASE,capture_output=True)
            (root/(name+".log")).write_bytes(proc.stderr)
            if proc.returncode:
                print("\n".join(s for s in proc.stderr.decode("utf-8","replace").splitlines()
                                if "error:" in s)[:900])
                raise SystemExit("Host compile failed: "+name)
            return obj
        with concurrent.futures.ThreadPoolExecutor(8) as pool:
            objs=list(pool.map(compile,jobs))
        vc=linker().parents[3]/"lib/x64"
        sdk=KIT/"Lib"/VER
        exe=root/"sim.exe"
        subprocess.run([linker(),"/nologo","/machine:x64","/subsystem:console","/stack:8388608",
                        "/out:"+str(exe),*objs,"/libpath:"+str(vc),"/libpath:"+str(sdk/"um/x64"),
                        "/libpath:"+str(sdk/"ucrt/x64"),"kernel32.lib","msvcrt.lib",
                        "vcruntime.lib","ucrt.lib","legacy_stdio_definitions.lib","oldnames.lib"],
                        cwd=root,check=True)
        failed=[]
        for case in ("wcn7850","host","self","late","stuck","dead","nocal"):
            env=os.environ.copy()
            for var in ("V","T","PEACH"): env.pop(var,None)
            if case!="wcn7850": env["PEACH"]=case
            proc=subprocess.run([exe],cwd=root,env=env,timeout=25,stdout=subprocess.PIPE,stderr=subprocess.STDOUT)
            output=proc.stdout.decode("utf-8","replace")
            (root/(case+".txt")).write_bytes(proc.stdout)
            marker="after run: stage=2 scans=0 err=0 dev-stage=4" if case=="wcn7850" else "PASS peach "+case
            if proc.returncode or marker not in output:
                failed.append(case)
                print("FAIL",case,proc.returncode,output[-400:])
            else:
                print("PASS",case)
        if failed: raise SystemExit("Check logs for "+str(failed))

if __name__=="__main__":
    main()
