"""Replay actual UEFI menu logic, draw calls and bundled glyph bitmaps on x64."""
import argparse
import ctypes as c
from pathlib import Path
import re
import subprocess
import tempfile
from build import LLVM,ROOT

MU=ROOT.parent/"Mu-Silicium"/"Mu_Basecore"
UI=MU/"MdeModulePkg/Application/UiApp"
FONT=MU/"MdeModulePkg/Universal/Console/GraphicsConsoleDxe"
C=r'''
#include <Uefi.h>
static VOID *SetMem32(VOID *Dst,UINTN n,UINT32 color){
    UINT32 *p=Dst;while(n){*p++=color;n-=4;}return Dst;
}
#include <Library/Op13Keys.h>
#include "DodgeMenu.h"
__declspec(dllexport) int bounced(int action,int delay){
    OP13_KEYS k={0};
    EFI_INPUT_KEY p={0,CHAR_CARRIAGE_RETURN},vol={SCAN_DOWN,0},blank={0,0};
    if(!Op13KeyAccepted(&k,p,0))return -1;
    if(action==1&&!Op13KeyAccepted(&k,vol,35))return -1;
    if(action==2&&Op13KeyAccepted(&k,blank,42))return -1;
    if(action==3)for(int i=100;i<=1200;i+=100)if(Op13KeyAccepted(&k,p,i))return -1;
    return Op13KeyAccepted(&k,p,delay);
}
#include "DodgeDraw.h"
static VOID *CopyMem(VOID *dst,CONST VOID *src,UINTN n){
    UINT32 *d=dst;CONST UINT32 *s=src;while(n){*d++=*s++;n-=4;}return dst;
}
#include "DodgeMotion.h"
__declspec(dllexport) int tween(UINT32 *out,UINT32 *src,UINT32 *dst,OP13_NAV *a,OP13_NAV *b,int time){
    UINTN m=a->Page==b->Page?OP13_ROW_MS:OP13_PAGE_MS;
    Op13Tween(out,src,dst,a,b,Op13Ease(time,m));
    return (int)m;
}
__declspec(dllexport) void render(UINT32 *dst,UINT32 *src,int scale,int portrait){
    Op13Raster(dst,(portrait?290:900)*scale,src,portrait,scale,48,83,900,290);
}
typedef VOID (*DRAW)(UINTN,UINTN,UINTN,UINT32,CONST CHAR16 *);
static DRAW text;
static VOID OpText(UINTN x,UINTN y,UINTN s,UINT32 color,CONST CHAR16 *label){
    text(x,y,s,color,label);
}
__declspec(dllexport) void paint(OP13_NAV *n,UINT32 *p,DRAW fn){
    text=fn;mOpPixels=p;OpPaint(n);
}
__declspec(dllexport) int step(OP13_NAV *n,int key){
    EFI_INPUT_KEY k={0,0};
    if(key=='U')k.ScanCode=SCAN_UP;
    if(key=='D')k.ScanCode=SCAN_DOWN;
    if(key=='P')k.UnicodeChar=CHAR_CARRIAGE_RETURN;
    if(key=='E')k.ScanCode=SCAN_ESC;
    return (int)Op13Step(n,k);
}
'''

def replay(tmp,out,ram):
    from PIL import Image
    (tmp/"test.c").write_text(C,"ascii")
    inc=MU/"MdePkg/Include"
    subprocess.run([LLVM/"clang.exe","--target=x86_64-pc-windows-msvc","-ffreestanding",
        "-fno-builtin","-fno-stack-protector","-O2","-Wall","-Werror","-fshort-wchar",
        "-DOP13_RAM_PE="+str(int(ram)),"-isystem",inc/"X64","-isystem",inc,"-isystem",UI,"-isystem",MU/"MdeModulePkg/Include",
        "-c","test.c","-o","test.obj"],cwd=tmp,check=True)
    subprocess.run([LLVM/"lld-link.exe","/dll","/noentry","/nodefaultlib","/machine:x64",
                    "/out:test.dll","test.obj"],cwd=tmp,check=True)
    lib=c.CDLL(str(tmp/"test.dll"))
    u=c.c_size_t
    Nav=u*4
    draw=c.CFUNCTYPE(None,u,u,u,c.c_uint32,c.c_wchar_p)
    lib.step.argtypes=[c.POINTER(Nav),c.c_int]
    lib.step.restype=c.c_int
    lib.paint.argtypes=[c.POINTER(Nav),c.c_void_p,draw]
    lib.paint.restype=None
    w,h=1000,448
    buf=(c.c_uint32*(w*h))()
    glyphs={}
    for f in ("LaffStd.c","ZhFont.c"):
        for line in (FONT/f).read_text("utf8").splitlines():
            if not re.match(r"\s*\{\s*0x[0-9a-fA-F]{4}\s*,",line):continue
            a=[int(v,16) for v in re.findall(r"0x([0-9a-fA-F]+)",line)]
            glyphs[chr(a[0])]=a[2:]
    errors=[]
    @draw
    def label(x,y,scale,color,s):
        width=sum(8 if ord(v)<0x2e80 else 16 for v in s)*scale
        if x+width>w or y+19*scale>h:errors.append(("clip",x,y,s));return
        for v in s:
            a=glyphs.get(v)
            cols=1 if ord(v)<0x2e80 else 2
            if not a or len(a)<19*cols:
                errors.append(("glyph",v,s))
                continue
            for group in range(cols):
                for j,bits in enumerate(a[group*19:(group+1)*19]):
                    for k in range(8):
                        if not bits&(128>>k):continue
                        for r in range(scale):
                            pos=(y+j*scale+r)*w+x+k*scale
                            for q in range(scale):buf[pos+q]=color
                x+=scale*8
    def sequence(keys):
        n=Nav()
        actions=[]
        for ch in keys:
            action=lib.step(c.byref(n),ord(ch))
            if action:actions.append(action)
        return n,actions
    try:
        for i in (1,21,148,300,469):
            assert lib.bounced(0,i)==0 and lib.bounced(2,i)==0
        assert lib.bounced(0,470)==1 and lib.bounced(3,1670)==1 and lib.bounced(3,1399)==0
        assert lib.bounced(1,70)==1
        sub="D"*(3 if ram else 2)+"P"
        assert sequence("P")[1]==[1]
        if ram:assert sequence("DP")[1]==[2]
        assert sequence(sub+"P")[0][0]==sequence(sub+"U")[0][0]==0
        assert sequence(sub+"DP")[1]==[7]
        assert sequence(sub+"E")[0][0]==0
        assert sequence(sub+"DDP")[1]==[13]
        assert sequence(sub+"DDDDP")[1]==[14]
        for row,tool in ((3,8),(5,9),(6,10),(7,11)):
            path=sub+"D"*row+"P"
            for tail in ("","P","U","E","PP"):
                assert not sequence(path+tail)[1]
            assert sequence(path+"DP")[1]==[tool]
        pages={0:6 if ram else 5,1:8,2:2}
        for page,count in pages.items():
            for row in range(count):
                for selected in ((3,5,6,7) if page==2 else [0]):
                    nav=Nav(page,row,3,selected)
                    lib.paint(c.byref(nav),buf,label)
                    if out and ram and ((page,row,selected) in ((0,1,0),(1,0,0),(2,0,3))):
                        out.mkdir(parents=True,exist_ok=True)
                        Image.frombytes("RGB",(w,h),bytes(buf),"raw","BGRX").save(out/f"uefi-{page}.png")
        lib.tween.argtypes=[c.c_void_p]*5+[c.c_int]
        lib.render.argtypes=[c.c_void_p,c.c_void_p,c.c_int,c.c_int]
        def drawnav(n):
            lib.paint(c.byref(n),buf,label)
            return type(buf).from_buffer_copy(buf)
        def rgb(data):
            return Image.frombytes("RGB",(w,h),bytes(data),"raw","BGRX")
        movie=[];timing=[]
        nav=Nav()
        source=drawnav(nav)
        if out and ram:
            movie.append(rgb(source));timing.append(560)
        # Home -> Tools -> Shell confirmation -> cancel -> back -> Home.
        # No tool is launched, at any point, even in the model.
        for key in sub+"DDDPPU"+"U"*(3 if ram else 2):
            last=Nav(*nav)
            assert lib.step(c.byref(nav),ord(key))==0
            target=drawnav(nav)
            ms=lib.tween(buf,source,target,last,nav,0)
            assert bytes(buf)==bytes(source)
            for at in range(20,ms+20,20):
                lib.tween(buf,source,target,last,nav,at)
                if out and ram:
                    movie.append(rgb(buf));timing.append(20 if at<ms else 420)
            assert bytes(buf)==bytes(target)
            source=target
        for portrait in (0,1):
            for scale in (1,2,3):
                v=(c.c_uint32*(900*290*scale**2))()
                lib.render(v,source,scale,portrait)
                want=rgb(source).crop((48,83,948,373))
                if portrait:want=want.transpose(Image.Transpose.ROTATE_270)
                want=want.resize((want.width*scale,want.height*scale),Image.Resampling.NEAREST)
                assert Image.frombytes("RGB",want.size,bytes(v),"raw","BGRX").tobytes()==want.tobytes()
        assert tuple(nav)[:2]==(0,0)
        if movie:
            movie[0].save(out/"uefi-motion.gif",save_all=True,append_images=movie[1:],
                          duration=timing,loop=0,optimize=True)
        if errors:raise ValueError(errors[:6])
    finally:
        import _ctypes
        _ctypes.FreeLibrary(lib._handle)
    print("PASS", "RAM" if ram else "standard", "menu, debounce/hold, Power/Volume/ESC, confirmations, fonts, bounds, tween endpoints, 1x-3x rotation")

if __name__=="__main__":
    ap=argparse.ArgumentParser()
    ap.add_argument("--preview",type=Path)
    dest=ap.parse_args().preview
    for flag in (True,False):
        with tempfile.TemporaryDirectory() as tmp:
            replay(Path(tmp),dest,flag)
