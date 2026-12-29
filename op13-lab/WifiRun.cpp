// One shot, private, cable-connected OP13 WinPE integration test.
// This program has no command-line interface, network, disk or driver API.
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
static const WCHAR usb[]=L"X:\\OP13-Link-C8\\C8.exe";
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
static bool finalResult(){
    WifiSnapshot s={}; DWORD n=0;
    HANDLE h=CreateFileW(wifiSnapshotPath,GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_DELETE,
                         nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    if(h==INVALID_HANDLE_VALUE)return false;
    bool ok=GetFileSize(h,nullptr)==sizeof(s)&&ReadFile(h,&s,sizeof(s),&n,nullptr)&&
        n==sizeof(s)&&snapshotValid(s)&&s.state!=0;
    CloseHandle(h);
    return ok;
}
static DWORD bench(){
    if(!ready())return 1;
    HANDLE guard=CreateFileW(L"X:\\Op13Lab\\run.once",GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(guard==INVALID_HANDLE_VALUE)return 2;
    CloseHandle(guard);
    for(unsigned i=0;i<120&&!running(L"Op13TouchLive");i++)Sleep(500);
    if(!running(L"Op13TouchLive")||running(L"PianoWcn7860"))return 3;
    Sleep(2200);
    PROCESS_INFORMATION pi={};
    if(!spawn(wifi,WIFI_PIN,&pi))return 4;
    if(!advance(&pi,L"Op13WifiLab",L"开始诊断",160))return 5;
    for(unsigned i=0;i<450&&!finalResult();i++){
        if(WaitForSingleObject(pi.hProcess,200)!=WAIT_TIMEOUT)return 6;
    }
    CloseHandle(pi.hProcess);
    if(!finalResult()||!running(L"Op13TouchLive"))return 7;
    if(!spawn(usb,USB_PIN,&pi))return 8;
    if(!advance(&pi,L"Op13UsbLab",L"切换到直连模式",180))return 9;
    // Only offered after all C8 controller, dock, touch, pipe and UFX checks.
    if(!advance(&pi,L"Op13UsbLab",L"已连电脑",600))return 10;
    CloseHandle(pi.hProcess);
    return 0;
}
extern "C" __declspec(noreturn) void entry(){ExitProcess(bench());}
