// One shot, private, cable-connected OP13 WinPE integration test.
// No remote commands, partition operations or access to driver internals.
// It starts only the two hash-pinned local test apps in this RAM image.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <bcrypt.h>
#include "FileIdentity.h"
#include "WifiSnapshot.h"
#include "run_pins.h"

extern "C" void *memset(void *s,int v,size_t n){auto p=(volatile BYTE*)s;while(n--)*p++=(BYTE)v;return s;}
extern "C" void *memcpy(void *d,const void *s,size_t n){auto p=(volatile BYTE*)d;auto q=(const BYTE*)s;while(n--)*p++=*q++;return d;}
static const WCHAR wifi[]=L"X:\\Op13Lab\\OP13-WiFi.exe";
static const WCHAR usb[]=L"X:\\OP13-Link-" USB_TAG L"\\" USB_TAG L".exe";
#ifdef OP13_RETURN_ON_FAILURE
static const WCHAR usbLog[]=L"X:\\OP13-Link-" USB_TAG L"\\status.txt";
#endif
static bool running(const WCHAR* name) {
    SC_HANDLE m=OpenSCManagerW(nullptr,nullptr,SC_MANAGER_CONNECT);
    if(!m)return false;
    SC_HANDLE s=OpenServiceW(m,name,SERVICE_QUERY_STATUS);
    SERVICE_STATUS st={};
    bool ok=s&&QueryServiceStatus(s,&st)&&st.dwCurrentState==SERVICE_RUNNING;
    if(s)CloseServiceHandle(s);
    CloseServiceHandle(m);
    return ok;
}
static bool ready(){
    SYSTEM_INFO si={}; GetNativeSystemInfo(&si);
    WCHAR dir[MAX_PATH]={},me[MAX_PATH]={};
    return si.wProcessorArchitecture==PROCESSOR_ARCHITECTURE_ARM64 &&
        GetWindowsDirectoryW(dir,MAX_PATH)&&!lstrcmpiW(dir,L"X:\\Windows")&&
        GetModuleFileNameW(nullptr,me,MAX_PATH)&&!lstrcmpiW(me,L"X:\\Op13Lab\\WifiRun.exe")&&
        GetFileAttributesW(L"X:\\Windows\\System32\\wpeutil.exe")!=INVALID_FILE_ATTRIBUTES &&
        GetFileAttributesW(L"X:\\Op13Touch\\Op13TouchLive.sys")!=INVALID_FILE_ATTRIBUTES &&
        GetFileAttributesW(wifiSnapshotPath)==INVALID_FILE_ATTRIBUTES;
}
static bool spawn(const WCHAR *exe,const char* pin,PROCESS_INFORMATION *pi){
    char actual[65];
    if(!fileDigest(exe,actual)||lstrcmpA(actual,pin))return false;
    STARTUPINFOW si={};si.cb=sizeof(si);
    if(!CreateProcessW(exe,nullptr,nullptr,nullptr,FALSE,0,nullptr,L"X:\\Op13Lab",&si,pi))return false;
    CloseHandle(pi->hThread);
    return true;
}
static bool advance(PROCESS_INFORMATION *pi,const WCHAR *cls,const WCHAR *title,unsigned limit){
    for(unsigned i=0;i<limit;i++){
        if(WaitForSingleObject(pi->hProcess,100)!=WAIT_TIMEOUT)return false;
        HWND frame=FindWindowW(cls,nullptr);
        DWORD pid=0;
        if(!frame||!GetWindowThreadProcessId(frame,&pid)||pid!=pi->dwProcessId)continue;
        HWND action=GetDlgItem(frame,1);
        WCHAR name[64]={};
        DWORD_PTR len=0;
        if(!action||!IsWindowEnabled(action)||!IsWindowVisible(action)||
           !SendMessageTimeoutW(action,WM_GETTEXT,64,(LPARAM)name,SMTO_ABORTIFHUNG,300,&len)||
           !len||lstrcmpW(name,title))continue;
        if(WaitForSingleObject(pi->hProcess,0)!=WAIT_TIMEOUT)return false;
        return !!PostMessageW(frame,WM_COMMAND,MAKEWPARAM(1,BN_CLICKED),(LPARAM)action);
    }
    return false;
}
static bool finalResult(WifiSnapshot *copy=nullptr){
    WifiSnapshot s={}; DWORD n=0;
    HANDLE h=CreateFileW(wifiSnapshotPath,GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_DELETE,
                         nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    if(h==INVALID_HANDLE_VALUE)return false;
    bool ok=GetFileSize(h,nullptr)==sizeof(s)&&ReadFile(h,&s,sizeof(s),&n,nullptr)&&
        n==sizeof(s)&&snapshotValid(s)&&s.state!=0;
    CloseHandle(h);
    if(ok&&copy)*copy=s;
    return ok;
}
#ifdef OP13_RETURN_ON_FAILURE
static bool receivedAck(){
    HANDLE h=CreateFileW(usbLog,GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,
                       nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    if(h==INVALID_HANDLE_VALUE)return false;
    static WCHAR data[65536];DWORD n=0;
    DWORD size=GetFileSize(h,nullptr);
    bool valid=size>=2&&size<sizeof(data)&&!(size&1)&&ReadFile(h,data,size,&n,nullptr)&&n==size;
    CloseHandle(h);
    if(!valid||data[0]!=0xfeff)return false;
    const WCHAR marker[]=L"] ACK verified  0x00000000\r\n";
    for(DWORD i=1;i+ARRAYSIZE(marker)-1<=n/2;i++){
        DWORD j=0;
        while(j+1<ARRAYSIZE(marker)&&data[i+j]==marker[j])++j;
        if(j+1==ARRAYSIZE(marker))return true;
    }
    return false;
}
static DWORD returnAfterTest(PROCESS_INFORMATION &link){
    WifiSnapshot snap={};
    if(!finalResult(&snap)||snap.source!=1||snap.win32||snap.count>0||
        !((snap.state==2&&snap.error!=0)||snap.state==4))return 0;
    // A manual reconnection can complete after the original two-minute
    // USB attempt. Keep watching the same process, never click Retry.
    for(int i=0;i<600;++i){
        if(WaitForSingleObject(link.hProcess,500)!=WAIT_TIMEOUT)return 0;
        if(!receivedAck())continue;
        // A bounded, local reboot only on a completed, failed scan. Close
        // the USB window to stay in PE. Never read commands from USB.
        HWND w=FindWindowW(L"Op13UsbLab",nullptr);DWORD pid=0;
        if(!w||!GetWindowThreadProcessId(w,&pid)||pid!=link.dwProcessId)return 0;
        SetWindowTextW(w,L"报告已确认。10 秒后回安卓。关掉这个窗口可取消。");
        if(WaitForSingleObject(link.hProcess,10000)!=WAIT_TIMEOUT||!IsWindow(w))return 0;
        STARTUPINFOW si={};si.cb=sizeof(si);PROCESS_INFORMATION pi={};
        WCHAR cmd[]=L"X:\\Windows\\System32\\wpeutil.exe reboot";
        if(!CreateProcessW(L"X:\\Windows\\System32\\wpeutil.exe",cmd,nullptr,nullptr,FALSE,0,
                           nullptr,L"X:\\Windows\\System32",&si,&pi))return 11;
        CloseHandle(pi.hThread);CloseHandle(pi.hProcess);
        return 0;
    }
    return 12;
}
#endif
#ifdef OP13_DISPLAY250
// Run once, from the pinned X: desktop only. Some PE shells override
// profile values at startup. Keep the display mode and orientation intact.
static void preferDesktopScale(){
    if(!SetProcessDPIAware() || GetDpiForSystem()==240)return;
    const WCHAR path[]=L"X:\\Program Files\\WinXShell\\WinXShell.exe";
    char hash[65];
    if(!fileDigest(path,hash) || lstrcmpA(hash,OP13_SHELL_PIN))return;
    WCHAR cmd[]=L"\"X:\\Program Files\\WinXShell\\WinXShell.exe\" -code \"if tonumber(Screen:Get('DPI'))~=250 then Screen:Set('DPI',250) Screen:Adjust() end\"";
    STARTUPINFOW si={};si.cb=sizeof(si);
    PROCESS_INFORMATION pi={};
    if(!CreateProcessW(path,cmd,nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,
                       L"X:\\Program Files\\WinXShell",&si,&pi))return;
    CloseHandle(pi.hThread);
    WaitForSingleObject(pi.hProcess,5000);
    CloseHandle(pi.hProcess);
}
#endif
static DWORD bench(){
    if(!ready())return 1;
    HANDLE guard=CreateFileW(L"X:\\Op13Lab\\run.once",GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(guard==INVALID_HANDLE_VALUE)return 2;
    CloseHandle(guard);
    for(unsigned i=0;i<120&&!running(L"Op13TouchLive");i++)Sleep(500);
    if(!running(L"Op13TouchLive")||running(L"PianoWcn7860"))return 3;
    Sleep(2200);
#ifdef OP13_DISPLAY250
    preferDesktopScale();
#endif
    PROCESS_INFORMATION pi={};
    if(!spawn(wifi,WIFI_PIN,&pi))return 4;
    if(!advance(&pi,L"Op13WifiLab",L"开始诊断",160))return 5;
    for(unsigned i=0;i<450&&!finalResult();i++){
        if(WaitForSingleObject(pi.hProcess,200)!=WAIT_TIMEOUT)return 6;
    }
    CloseHandle(pi.hProcess);
    if(!finalResult()||!running(L"Op13TouchLive"))return 7;
#ifdef OP13_RETURN_ON_FAILURE
    // Never use an ACK left by another instance on this RAM disk.
    if(GetFileAttributesW(usbLog)!=INVALID_FILE_ATTRIBUTES||GetLastError()!=ERROR_FILE_NOT_FOUND)return 8;
#endif
    if(!spawn(usb,USB_PIN,&pi))return 8;
    if(!advance(&pi,L"Op13UsbLab",L"切换到直连模式",300)){
        CloseHandle(pi.hProcess);
        return 9;
    }
    // Only offered after all controller, dock, touch, pipe and UFX checks.
    bool signaled=advance(&pi,L"Op13UsbLab",L"已连电脑",600);
    DWORD status=signaled?0:10;
#ifdef OP13_RETURN_ON_FAILURE
    // A user may have completed the physical handshake before the test
    // launcher observed the button. Only a local ACK can allow a reboot.
    status=returnAfterTest(pi);
#endif
    CloseHandle(pi.hProcess);
    return status;
}
extern "C" __declspec(noreturn) void entry(){ExitProcess(bench());}
