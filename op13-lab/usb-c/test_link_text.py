"""Measure the current USB instructions using Windows GDI without opening a window."""
import ctypes as c
from ctypes import wintypes as w
from pathlib import Path
import re

def messages():
    src=Path(__file__).with_name("Link.cpp").read_text("utf-8")
    for name,h,weight in [("phase",29,700),("body",19,400),("foot",16,500)]:
        match=re.search(name+r'=label\(L"(.*?)",\d+,(\d+),',src)
        assert match,name
        yield name,match[1],h,weight,576,int(match[2])
    success=re.search(r'show\(L"(USB-C 双向通信已通过)",line,L"(.*?)"\)',src)
    assert success
    yield "success",success[1],29,700,576,49
    yield "end",success[2],16,500,576,59
    for i,text in enumerate(re.findall(r'SetWindowTextW\(body,L"(.+?)"\);',src)):
        yield f"wait{i}",text,19,400,576,102
    for title in ("切换到直连模式","已连电脑","再次发送报告","重试直连","恢复扩展坞","导出日志到 U 盘"):
        assert title in src
        yield "button",title,19,400,165,48

def check():
    g=c.WinDLL("gdi32")
    g.CreateCompatibleDC.argtypes=[w.HDC]
    g.CreateCompatibleDC.restype=w.HDC
    g.CreateFontW.argtypes=[c.c_int]*5+[w.DWORD]*8+[w.LPCWSTR]
    g.CreateFontW.restype=w.HFONT
    g.SelectObject.argtypes=[w.HDC,w.HANDLE]
    g.SelectObject.restype=w.HANDLE
    g.GetTextExtentPoint32W.argtypes=[w.HDC,w.LPCWSTR,c.c_int,c.POINTER(w.SIZE)]
    g.DeleteObject.argtypes=[w.HANDLE]
    g.DeleteDC.argtypes=[w.HDC]
    dc=g.CreateCompatibleDC(None)
    assert dc
    try:
        tests=list(messages())
        for scale in (95,100,125,150,175,200,230):
            def px(v):return (v*scale+50)//100
            assert px(32)+px(183)<=px(225) and px(225)+px(181)<=px(416)
            assert px(416)+px(192)<=px(640)
            for name,text,size,weight,width,height in tests:
                font=g.CreateFontW(-px(size),0,0,0,weight,0,0,0,1,0,0,5,0,"Microsoft YaHei UI")
                assert font
                old=g.SelectObject(dc,font)
                try:
                    total=0
                    for row in text.split(r"\r\n"):
                        extent=w.SIZE()
                        assert g.GetTextExtentPoint32W(dc,row,len(row),c.byref(extent))
                        assert extent.cx<=px(width),(name,scale,extent.cx,px(width))
                        total+=extent.cy
                    assert total<=px(height),(name,scale,total,px(height))
                finally:
                    g.SelectObject(dc,old)
                    g.DeleteObject(font)
    finally:
        g.DeleteDC(dc)
    print("PASS: USB labels and button bounds,",len(tests),"strings at 7 scales")

if __name__=="__main__":check()
