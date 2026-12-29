// Optional manual export after USBXHCI is back. Never persist to the phone's
// own disks, the first drive letter found, a link, or an existing file.
#include "../TestStick.h"

static bool exportStatus(WCHAR drive,const WCHAR *dest){
    char before[65],after[65];
    if(!drive||uniqueStick()!=drive||!fileDigest(trace,before))return false;
    return CopyFileW(trace,dest,TRUE) && fileDigest(dest,after) && !lstrcmpA(before,after);
}

static void offerExport(HWND w){
    WCHAR svc[64]={},dest[96],msg[260];
    ULONG problem=0;
    if(!runningFromRAM||!scanPnp(false,svc,&problem)||lstrcmpiW(svc,L"USBXHCI")||problem){
        MessageBoxW(w,L"先拔掉数据线，点「恢复扩展坞」，等主机和根集线器启动后再接 U 盘。",
                    title,MB_ICONINFORMATION);
        return;
    }
    WCHAR drive=uniqueStick();
    if(!drive){
        MessageBoxW(w,L"请接入原来的测试 U 盘。找不到唯一匹配的盘，没有写入。",title,MB_ICONWARNING);
        return;
    }
    SYSTEMTIME t;
    GetLocalTime(&t);
    wsprintfW(dest,L"%c:\\OP13\\USB-" APP_TAG L"-%04u%02u%02u-%02u%02u%02u-%08x.txt",
        drive,t.wYear,t.wMonth,t.wDay,t.wHour,t.wMinute,t.wSecond,GetTickCount());
    wsprintfW(msg,L"只导出本次 PE 的 USB 状态、错误码和事件摘要到\r\n%s\r\n继续吗？",dest);
    if(MessageBoxW(w,msg,title,MB_YESNO|MB_ICONQUESTION|MB_DEFBUTTON2)!=IDYES)return;
    if(!exportStatus(drive,dest)){
        MessageBoxW(w,L"导出或回读校验失败。请保留 X: 上的 status.txt，检查 U 盘后重试。",title,MB_ICONWARNING);
        return;
    }
    wsprintfW(msg,L"已导出并回读核对\r\n%s\r\n请安全弹出 U 盘。",dest);
    MessageBoxW(w,msg,title,MB_ICONINFORMATION);
}
