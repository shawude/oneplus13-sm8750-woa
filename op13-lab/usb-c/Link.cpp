// OnePlus 13 experimental WinPE-only USB function-mode test.
// Microsoft UFX + GenericUsbFn + fixed-purpose OP13 session filter. No disk export.
// 1209:0001 is a non-unique private test PID; never deploy or redistribute.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winioctl.h>
#include <cfgmgr32.h>
#include <devguid.h>
#include <setupapi.h>
#include <newdev.h>
#include <bcrypt.h>
#include <usb.h>
#include <uusbfn.h>
#include <GenericUsbFnIoctl.h>
extern "C" void *memset(void *d,int c,size_t n){volatile BYTE *q=(BYTE*)d;while(n--)*q++=(BYTE)c;return d;}
extern "C" void *memcpy(void *d,const void *s,size_t n){volatile BYTE *q=(BYTE*)d;auto p=(const BYTE*)s;while(n--)*q++=*p++;return d;}
struct Payload{WORD id;const WCHAR *name;DWORD size;BYTE hash[32];};
#include "link_payload.h"
#include "../FileIdentity.h"
#include "../WifiSnapshot.h"

static HINSTANCE app;
static const WCHAR dir[]=L"X:\\OP13-Link-" APP_TAG;
static const WCHAR image[]=L"X:\\OP13-Link-" APP_TAG L"\\" APP_TAG L".exe";
static const WCHAR trace[]=L"X:\\OP13-Link-" APP_TAG L"\\status.txt";
static const WCHAR fnKey[]=L"SYSTEM\\CurrentControlSet\\Control\\USBFN";
static const WCHAR controllerId[]=L"ACPI\\PNP0D10";
static const WCHAR title[]=L"一加 13   /   USB-C 直连测试   " APP_TAG;
static const WCHAR ufxpath[]=L"X:\\Windows\\System32\\drivers\\ufx01000.sys";
static const WCHAR infpath[]=L"X:\\OP13-Link-" APP_TAG L"\\Op13Link.inf";
static HWND frame,phase,body,foot,button,badge,recover,exportBtn;
static const WCHAR hostInf[]=L"X:\\Windows\\INF\\usbxhci.inf";
static const WCHAR kmdfKey[]=L"SYSTEM\\CurrentControlSet\\Control\\Wdf\\Kmdf";
static const WCHAR ufxVersion[]=L"UFX\\Versions\\1\\1";
static bool offeredRecovery=false;
static bool canRetry=false;
static HFONT largeFont,bodyFont,smallFont;
static HBRUSH background;
static bool active,ended;
static constexpr UINT complete=WM_APP+3;
static WCHAR ids[65536], devPath[512],controller[MAX_DEVICE_ID_LEN];
static BYTE raw[512*1024];
static DWORD err=0;
static bool runningFromRAM=false;
static DWORD resultCode=0;
static bool match(const BYTE* a,const BYTE* b,DWORD n) {
    for (DWORD i=0;i<n;i++) if (a[i]!=b[i]) return false; return true;
}
static bool prefix(const char* s,const char* key) {
    for (;*key;key++,s++) if (*s!=*key) return false; return true;
}
static bool starts(const WCHAR *s,const WCHAR *key) {
    for (;*key;key++,s++) {
        WCHAR c=*s; if (c>=L'a' && c<=L'z') c-=32;
        if (c!=*key) return false;
    }
    return true;
}
static bool exists(const WCHAR *path) {
    DWORD a=GetFileAttributesW(path);
    return a!=INVALID_FILE_ATTRIBUTES && !(a&FILE_ATTRIBUTE_REPARSE_POINT);
}
static bool isTargetPE() {
    SYSTEM_INFO si={};GetNativeSystemInfo(&si);
    WCHAR win[MAX_PATH]={};
    if (si.wProcessorArchitecture!=PROCESSOR_ARCHITECTURE_ARM64 ||
        !GetWindowsDirectoryW(win,MAX_PATH) || lstrcmpiW(win,L"X:\\Windows") ||
        !exists(L"X:\\Op13Touch\\Op13TouchLive.sys") ||
        !exists(L"X:\\Windows\\System32\\wpeutil.exe") ||
        !exists(L"X:\\Op13Wifi\\PianoWifi.exe") ||
        !exists(L"X:\\Op13Lab\\OP13-WiFi.exe")) return false;
    HKEY key{};
    if (!RegOpenKeyExW(HKEY_LOCAL_MACHINE,L"SYSTEM\\CurrentControlSet\\Control\\MiniNT",0,KEY_READ,&key)){
        RegCloseKey(key);return true;
    }
    WCHAR target[256]={};
    return QueryDosDeviceW(L"X:",target,ARRAYSIZE(target)) && starts(target,L"\\DEVICE\\RAMDISK");
}
static bool shaOK(const BYTE *p,DWORD n,const BYTE *hash){
    BYTE result[32];
    return p && BCryptHash(BCRYPT_SHA256_ALG_HANDLE,nullptr,0,(PUCHAR)p,n,result,32)>=0 &&
           match(result,hash,32);
}
static DWORD readFile(const WCHAR *path,BYTE *p,DWORD cap){
    HANDLE h=CreateFileW(path,GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,0,nullptr);
    if (h==INVALID_HANDLE_VALUE) return 0;
    DWORD n=0;
    if (!ReadFile(h,p,cap,&n,nullptr)) n=0;
    CloseHandle(h);
    return n;
}
static bool fileOK(const WCHAR *path,const BYTE *hash){
    DWORD n=readFile(path,raw,sizeof(raw));
    return n && n<sizeof(raw) && shaOK(raw,n,hash);
}
static const BYTE *resource(const Payload& item){
    HRSRC r=FindResourceW(app,MAKEINTRESOURCEW(item.id),RT_RCDATA);
    if (!r || SizeofResource(app,r)!=item.size) return nullptr;
    auto p=(const BYTE*)LockResource(LoadResource(app,r));
    return shaOK(p,item.size,item.hash)?p:nullptr;
}
static void logline(const WCHAR *s,DWORD value=0){
    if (!runningFromRAM) return;
    HANDLE h=CreateFileW(trace,FILE_APPEND_DATA|FILE_READ_ATTRIBUTES,FILE_SHARE_READ,nullptr,OPEN_ALWAYS,0,nullptr);
    if(h==INVALID_HANDLE_VALUE) return;
    WCHAR line[600];DWORD n;
    if(!GetFileSize(h,nullptr))WriteFile(h,L"\xFEFF",2,&n,nullptr);
    int k=wsprintfW(line,L"[%u] %s  0x%08X\r\n",GetTickCount(),s,value);
    WriteFile(h,line,k*2,&n,nullptr);CloseHandle(h);
}
static void show(const WCHAR *a,const WCHAR *b,const WCHAR *c){
    SetWindowTextW(phase,a);SetWindowTextW(body,b);SetWindowTextW(foot,c);
    logline(a);logline(b);
}
static bool fail(const WCHAR *what,DWORD code){
    WCHAR line[300];wsprintfW(line,L"%s　·　0x%08X",what,code);resultCode=code;
    show(L"本轮已停止",line,offeredRecovery?L"请拍下本屏。拔掉数据线后，可点「恢复扩展坞」。":
         L"请拍下这一屏。若外设失效，可重新启动原测试环境。");return false;
}
static bool writeVerified(const Payload& e,const WCHAR *path){
    const BYTE *data=resource(e);
    if (!data) {err=ERROR_CRC;return false;}
    if (exists(path)){err=ERROR_FILE_EXISTS;return fileOK(path,e.hash);}
    HANDLE f=CreateFileW(path,GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(f==INVALID_HANDLE_VALUE){err=GetLastError();return false;}
    DWORD n=0;bool ok=WriteFile(f,data,e.size,&n,nullptr)&&n==e.size&&FlushFileBuffers(f);
    err=ok?ERROR_CRC:GetLastError();CloseHandle(f);
    return ok&&fileOK(path,e.hash);
}
static DWORD readRecentWifi(BYTE *dest,DWORD cap){
    HANDLE f=CreateFileW(L"X:\\Windows\\PianoWcn7860.log",GENERIC_READ,
        FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,0,nullptr);
    if(f==INVALID_HANDLE_VALUE)return 0;
    LARGE_INTEGER size={},offset={};
    DWORD n=0;
    if(GetFileSizeEx(f,&size)){
        offset.QuadPart=size.QuadPart>cap?size.QuadPart-cap:0;
        if(SetFilePointerEx(f,offset,nullptr,FILE_BEGIN) && ReadFile(f,dest,cap,&n,nullptr)){
            if(offset.QuadPart){
                // The first bytes may be the tail of a private or incomplete line.
                for(DWORD i=0;i<n && dest[i]!='\n';++i)dest[i]=' ';
            }
        }else n=0;
    }
    CloseHandle(f);
    return n;
}
static bool serviceOK(const WCHAR *name){
    SC_HANDLE m=OpenSCManagerW(nullptr,nullptr,SC_MANAGER_CONNECT);if(!m)return false;
    SC_HANDLE s=OpenServiceW(m,name,SERVICE_QUERY_STATUS);
    SERVICE_STATUS st={};bool pass=s&&QueryServiceStatus(s,&st)&&st.dwCurrentState==SERVICE_RUNNING;
    if (s) CloseServiceHandle(s);
    CloseServiceHandle(m);return pass;
}
static bool scanPnp(bool requireDetached,WCHAR* service,ULONG* problem){
    // Fail closed: exactly one ACPI DWC3 with this board's touch node.
    if(!isTargetPE()){err=ERROR_BAD_ENVIRONMENT;return false;}
    CONFIGRET c=CM_Get_Device_ID_ListW(nullptr,ids,ARRAYSIZE(ids),CM_GETIDLIST_FILTER_PRESENT);
    if(c!=CR_SUCCESS){err=c;return false;}
    unsigned nHost=0,nTouch=0,nChild=0;
    for(WCHAR *p=ids; *p; p+=lstrlenW(p)+1){
        if(starts(p,L"ACPI\\PNP0D10\\")){
            ++nHost; lstrcpynW(controller,p,ARRAYSIZE(controller));
        }
        if(starts(p,L"ACPI\\OP13T001\\"))++nTouch;
        if(starts(p,L"USB\\VID_")||starts(p,L"USBSTOR\\")||starts(p,L"UASPSTOR\\"))++nChild;
    }
    if(nHost!=1||nTouch!=1){err=ERROR_NOT_FOUND;return false;}
    if(requireDetached && nChild){err=ERROR_BUSY;return false;}
    DEVINST d{}; ULONG dn=0;
    c=CM_Locate_DevNodeW(&d,controller,CM_LOCATE_DEVNODE_NORMAL);
    if(c!=CR_SUCCESS){err=c;return false;}
    c=CM_Get_DevNode_Status(&dn,problem,d,0);
    if(c!=CR_SUCCESS){err=c;return false;}
    ULONG bytes=64*sizeof(WCHAR),type=0;
    c=CM_Get_DevNode_Registry_PropertyW(d,CM_DRP_SERVICE,&type,service,&bytes,0);
    if(c!=CR_SUCCESS||type!=REG_SZ){err=c;return false;}
    service[63]=0;
    return true;
}
// QueryServiceConfigW accepts at most 8192 bytes. Never reuse the 512K I/O buffer.
// Always inspect a created OR existing service and distinguish transport errors
// from a real configuration mismatch. Never rewrite an existing service.
static WCHAR serviceStep[140]=L"P3 · UFX 服务";
static const WCHAR serviceBin[]=L"\\SystemRoot\\System32\\drivers\\ufx01000.sys";
static bool validBin(const WCHAR *path){
    return path&&(!lstrcmpiW(path,serviceBin)||
         !lstrcmpiW(path,L"System32\\drivers\\ufx01000.sys")||
         !lstrcmpiW(path,ufxpath)||
         !lstrcmpiW(path,L"\\??\\X:\\Windows\\System32\\drivers\\ufx01000.sys")||
         !lstrcmpiW(path,L"%SystemRoot%\\System32\\drivers\\ufx01000.sys"));
}
static bool readConfig(SC_HANDLE svc){
    alignas(QUERY_SERVICE_CONFIGW) static BYTE configBytes[8192];
    auto cfg=(QUERY_SERVICE_CONFIGW*)configBytes;
    DWORD need=0;
    if(!QueryServiceConfigW(svc,cfg,sizeof(configBytes),&need)){
        err=GetLastError();wsprintfW(serviceStep,L"P3Q · 查询服务，所需 %u 字节",need);
        return false;
    }
    if(cfg->dwServiceType!=SERVICE_KERNEL_DRIVER||cfg->dwStartType!=SERVICE_DEMAND_START){
        wsprintfW(serviceStep,L"P3T · 服务类型 %u　启动 %u",cfg->dwServiceType,cfg->dwStartType);
        err=ERROR_INVALID_DATA;return false;
    }
    if(!validBin(cfg->lpBinaryPathName)){
        lstrcpyW(serviceStep,L"P3B · 已有 UFX 路径不同，已保留");
        err=ERROR_BAD_PATHNAME;return false;
    }
    err=ERROR_SUCCESS;return true;
}
static bool ensureService(){
    if(!runningFromRAM||!isTargetPE()||!fileOK(ufxpath,payloads[0].hash)){
        err=ERROR_BAD_ENVIRONMENT;return false;
    }
    SC_HANDLE m=OpenSCManagerW(nullptr,nullptr,SC_MANAGER_CONNECT|SC_MANAGER_CREATE_SERVICE);
    if(!m){err=GetLastError();lstrcpyW(serviceStep,L"P3M · 打开服务管理器");return false;}
    SC_HANDLE svc=OpenServiceW(m,L"Ufx01000",SERVICE_QUERY_CONFIG);
    err=svc?ERROR_SUCCESS:GetLastError();
    if(!svc&&err==ERROR_SERVICE_DOES_NOT_EXIST){
        svc=CreateServiceW(m,L"Ufx01000",L"USB Function Class Extension",SERVICE_QUERY_CONFIG,
             SERVICE_KERNEL_DRIVER,SERVICE_DEMAND_START,SERVICE_ERROR_NORMAL,serviceBin,
             L"System Bus Extender",nullptr,nullptr,nullptr,nullptr);
        err=svc?ERROR_SUCCESS:GetLastError();
        if(!svc&&err==ERROR_SERVICE_EXISTS){
            svc=OpenServiceW(m,L"Ufx01000",SERVICE_QUERY_CONFIG);
            err=svc?ERROR_SUCCESS:GetLastError();
        }
        logline(L"SCM create",err);
    }else logline(L"SCM reuse",err);
    bool ok=svc&&readConfig(svc);
    if(!svc)lstrcpyW(serviceStep,L"P3O · 打开或创建 UFX 服务");
    if(svc)CloseServiceHandle(svc);
    CloseServiceHandle(m);return ok;
}
static bool put(HKEY k,const WCHAR *name,DWORD type,const void *value,DWORD length){
    err=RegSetValueExW(k,name,0,type,(const BYTE*)value,length);return err==ERROR_SUCCESS;
}
static bool num(HKEY k,const WCHAR *name,DWORD n){return put(k,name,REG_DWORD,&n,sizeof(n));}
static bool str(HKEY k,const WCHAR *name,const WCHAR *v){return put(k,name,REG_SZ,v,(lstrlenW(v)+1)*2);}
// UFX is a KMDF class extension. SCM registration alone leaves
// DriverEntry with STATUS_OBJECT_NAME_NOT_FOUND on this PE (C1: code 37).
static bool kmdfMapping(bool create){
    if(!runningFromRAM||!isTargetPE()){err=ERROR_BAD_ENVIRONMENT;return false;}
    HKEY k={};
    err=RegOpenKeyExW(HKEY_LOCAL_MACHINE,kmdfKey,0,KEY_READ|(create?KEY_CREATE_SUB_KEY:0),&k);
    if(err)return false;
    static const WCHAR *parts[]={L"UFX",L"Versions",L"1",L"1"};
    for(unsigned i=0;i<ARRAYSIZE(parts);i++){
        HKEY child{};
        if(create){
            REGSAM access=KEY_READ|(i==3?KEY_SET_VALUE:KEY_CREATE_SUB_KEY);
            err=RegCreateKeyExW(k,parts[i],0,nullptr,REG_OPTION_VOLATILE,access,nullptr,&child,nullptr);
        }else err=RegOpenKeyExW(k,parts[i],0,KEY_READ,&child);
        RegCloseKey(k);
        if(err)return false;
        k=child;
    }
    WCHAR value[64]={}; DWORD bytes=sizeof(value);
    err=RegGetValueW(k,nullptr,L"Service",RRF_RT_REG_SZ,nullptr,value,&bytes);
    if(err==ERROR_FILE_NOT_FOUND&&create) {
        str(k,L"Service",L"Ufx01000");
        if(!err){
            bytes=sizeof(value);
            err=RegGetValueW(k,nullptr,L"Service",RRF_RT_REG_SZ,nullptr,value,&bytes);
        }
    }
    RegCloseKey(k);
    if(!err&&(bytes!=sizeof(L"Ufx01000")||lstrcmpiW(value,L"Ufx01000")))err=ERROR_INVALID_DATA;
    logline(ufxVersion,err);
    return !err;
}
// On 26100 UFX opens USBFN\Default before applying OEM overrides. It also
// validates the named AND Default configurations even with IncludeDefaultCfg=0.
// Never append a second function or replace a conflicting PE installation.
static const WCHAR interfaceList[]=L"GENERICUSBFN\0";
static const WCHAR defaultCfg[]=L"Configurations\\Default";
static const WCHAR namedCfg[]=L"Configurations\\OP13Lab";
static const WCHAR fnInterface[]=L"Interfaces\\GENERICUSBFN";
static bool exactValue(HKEY k,const WCHAR *path,const WCHAR *name,DWORD flags,
                       const void *want,DWORD size){
    BYTE bytes[192]={};DWORD n=sizeof(bytes);
    return size<=sizeof(bytes)&&!RegGetValueW(k,path,name,flags,nullptr,bytes,&n)
        &&n==size&&match(bytes,(const BYTE*)want,n);
}
static bool exactNum(HKEY k,const WCHAR *path,const WCHAR *name,DWORD n){
    return exactValue(k,path,name,RRF_RT_REG_DWORD,&n,sizeof(n));
}
static bool exactString(HKEY k,const WCHAR *path,const WCHAR *name,const WCHAR *v){
    return exactValue(k,path,name,RRF_RT_REG_SZ,v,(lstrlenW(v)+1)*sizeof(WCHAR));
}
static bool writeList(HKEY cfg){
    return put(cfg,L"InterfaceList",REG_MULTI_SZ,interfaceList,sizeof(interfaceList))&&
           put(cfg,L"MSOSCompatIdDescriptor",REG_BINARY,osCompat,sizeof(osCompat));
}
static bool listMatches(HKEY root,const WCHAR *path){
    return exactValue(root,path,L"InterfaceList",RRF_RT_REG_MULTI_SZ,interfaceList,sizeof(interfaceList))&&
           exactValue(root,path,L"MSOSCompatIdDescriptor",RRF_RT_REG_BINARY,osCompat,sizeof(osCompat));
}
static bool configMatch(HKEY root){
    const WCHAR *product=nullptr;
    if(exactString(root,nullptr,L"OP13LabPrepared",APP_TAG))product=L"OP13 Link " APP_TAG;
    else if(exactString(root,nullptr,L"OP13LabPrepared",L"C7"))product=L"OP13 Link C7";
    else if(exactString(root,nullptr,L"OP13LabPrepared",L"C6"))product=L"OP13 Link C6";
    else if(exactString(root,nullptr,L"OP13LabPrepared",L"C5"))product=L"OP13 Link C5";
    else if(exactString(root,nullptr,L"OP13LabPrepared",L"C4"))product=L"OP13 Link C4";
    else if(exactString(root,nullptr,L"OP13LabPrepared",L"C3"))product=L"OP13 Link C3";
    else if(exactString(root,nullptr,L"OP13LabPrepared",L"C2"))product=L"OP13 Link C2";
    else if(exactString(root,nullptr,L"OP13LabPrepared",L"C1"))product=L"OP13 Link C1";
    return product&&exactString(root,nullptr,L"ProductString",product)&&
        exactString(root,nullptr,L"ManufacturerString",L"OP13 WinPE Lab")&&
        exactString(root,nullptr,L"CurrentConfiguration",L"OP13Lab")&&
        exactNum(root,nullptr,L"IncludeDefaultCfg",0)&&exactNum(root,nullptr,L"iSerialNumber",0)&&
        exactNum(root,nullptr,L"idVendor",0x1209)&&exactNum(root,nullptr,L"idProduct",testPid)&&
        listMatches(root,namedCfg)&&exactString(root,fnInterface,L"InterfaceGUID",DEV_GUID)&&
        exactValue(root,fnInterface,L"InterfaceDescriptor",RRF_RT_REG_BINARY,usbDescriptor,sizeof(usbDescriptor))&&
        exactValue(root,fnInterface,L"MSOSExtendedPropertyDescriptor",RRF_RT_REG_BINARY,osExt,sizeof(osExt));
}
static bool defaultsMatch(HKEY root){
    return exactNum(root,L"Default",L"bcdDevice",0x0100)&&
           exactNum(root,L"Default",L"bDeviceClass",0)&&
           exactNum(root,L"Default",L"bDeviceSubClass",0)&&
           exactNum(root,L"Default",L"bDeviceProtocol",0)&&listMatches(root,defaultCfg);
}
static bool finishConfig(HKEY root,bool allowCreate){
    if(!configMatch(root)){err=ERROR_ALREADY_EXISTS;return false;}
    if(defaultsMatch(root)){err=ERROR_SUCCESS;return true;}
    if(!allowCreate){err=ERROR_NOT_READY;return false;}
    // C1-C3 left both keys absent. Preflight BOTH before adding either one.
    const WCHAR *paths[]={L"Default",defaultCfg};
    for(auto path:paths){
        HKEY k{};
        err=RegOpenKeyExW(root,path,0,KEY_READ,&k);
        if(!err){RegCloseKey(k);err=ERROR_ALREADY_EXISTS;return false;}
        if(err!=ERROR_FILE_NOT_FOUND)return false;
    }
    for(auto path:paths){
        HKEY k{};DWORD disposition=0;
        err=RegCreateKeyExW(root,path,0,nullptr,REG_OPTION_VOLATILE,KEY_SET_VALUE,nullptr,&k,&disposition);
        if(err)return false;
        if(disposition!=REG_CREATED_NEW_KEY)err=ERROR_ALREADY_EXISTS;
        else if(path==defaultCfg)writeList(k);
        else if(num(k,L"bcdDevice",0x0100)&&num(k,L"bDeviceClass",0)&&num(k,L"bDeviceSubClass",0))
            num(k,L"bDeviceProtocol",0);
        RegCloseKey(k);
        if(err)return false;
    }
    err=defaultsMatch(root)?ERROR_SUCCESS:ERROR_INVALID_DATA;
    return !err;
}
static bool prepared(){
    HKEY root{};
    err=RegOpenKeyExW(HKEY_LOCAL_MACHINE,fnKey,0,KEY_READ,&root);
    if(err)return false;
    bool ok=finishConfig(root,false);
    RegCloseKey(root);return ok;
}
static bool configure(){
    if(!runningFromRAM||!isTargetPE()){err=ERROR_BAD_ENVIRONMENT;return false;}
    HKEY root{},iface{},cfg{};DWORD disposition=0;
    err=RegCreateKeyExW(HKEY_LOCAL_MACHINE,fnKey,0,nullptr,REG_OPTION_VOLATILE,
                        KEY_READ|KEY_WRITE,nullptr,&root,&disposition);
    if(err)return false;
    if(disposition!=REG_CREATED_NEW_KEY){
        // A second attempt in the same RAM disk may follow a failed PnP start.
        // Never edit an unknown existing USBFN tree, including one from another tool.
        bool ours=finishConfig(root,true);
        RegCloseKey(root);return ours;
    }
    static const WCHAR *subkeys[]={L"Interfaces",L"Configurations"};
    for (auto name:subkeys) {
        HKEY branch{};
        err=RegCreateKeyExW(root,name,0,nullptr,REG_OPTION_VOLATILE,KEY_WRITE,nullptr,&branch,nullptr);
        if(err){RegCloseKey(root);return false;}
        RegCloseKey(branch);
    }
    err=RegCreateKeyExW(root,fnInterface,0,nullptr,REG_OPTION_VOLATILE,
                        KEY_WRITE,nullptr,&iface,nullptr);
    if(!err) err=RegCreateKeyExW(root,namedCfg,0,nullptr,REG_OPTION_VOLATILE,
                               KEY_WRITE,nullptr,&cfg,nullptr);
    bool ok=!err&&
        str(iface,L"InterfaceGUID",DEV_GUID)&&
        put(iface,L"InterfaceDescriptor",REG_BINARY,usbDescriptor,sizeof(usbDescriptor))&&
        put(iface,L"MSOSExtendedPropertyDescriptor",REG_BINARY,osExt,sizeof(osExt))&&
        writeList(cfg)&&
        num(root,L"IncludeDefaultCfg",0)&&num(root,L"idVendor",0x1209)&&num(root,L"idProduct",testPid)&&
        num(root,L"iSerialNumber",0)&&str(root,L"ManufacturerString",L"OP13 WinPE Lab")&&
        str(root,L"ProductString",L"OP13 Link " APP_TAG)&&str(root,L"CurrentConfiguration",L"OP13Lab")&&
        str(root,L"OP13LabPrepared",APP_TAG);
    if(cfg) RegCloseKey(cfg);if(iface) RegCloseKey(iface);
    if(ok)ok=finishConfig(root,true);
    RegCloseKey(root);
    return ok;
}
static BYTE tx[4095],ack[1024]; // always end on a short USB packet
static const char response[]="OP13-ACK/1\n";
static bool goodAck(DWORD n){
    return n==sizeof(response)-1 && match(ack,(const BYTE*)response,n);
}
static bool nextRequest(DWORD n,DWORD &nonce){
    static const char request[]="OP13-NEXT/1 ";
    constexpr unsigned start=sizeof(request)-1;
    if(n!=start+9||ack[n-1]!='\n'||!match(ack,(const BYTE*)request,start))return false;
    DWORD value=0;
    for(unsigned i=start;i<start+8;++i){
        BYTE c=ack[i];
        if(c>='0'&&c<='9')value=value*16+(c-'0');
        else if(c>='A'&&c<='F')value=value*16+(c-'A'+10);
        else return false;
    }
    if(!value||value==nonce)return false;
    nonce=value;
    return true;
}
#ifdef OP13_SESSION_RETRY
#include "SessionRetry.h"
static SessionRetry retrySession;
#ifdef OP13_SESSION_GATE
#include "SessionGate.h"
static SessionGate cableGate;
#ifdef OP13_SESSION_WATCH
#define OP13_PROTOCOL "usb_c11"
#define OP13_RETRY_TEST " retry=0 gate=0 seen=0 final=0 changes=0 watch=0 delay=0"
static DWORD lastProgress, confirmDelay;
#else
#define OP13_PROTOCOL "usb_c10"
#define OP13_RETRY_TEST " retry=0 gate=0 seen=0 final=0 changes=0"
#endif
#else
#define OP13_PROTOCOL "usb_c9"
#define OP13_RETRY_TEST " retry=0"
#endif
#else
#define OP13_PROTOCOL "usb_c8"
#define OP13_RETRY_TEST ""
#endif
#ifdef OP13_DISPLAY250
static UINT systemDpi,windowDpi;
static int reportedScale;
#endif
static WifiSnapshot currentWifi;
static char wifiSys[65];
static bool wifiService;
struct SampleLine { const char *data; DWORD len; };
static void packet(const char *s,DWORD round,DWORD echo,DWORD speed,DWORD events) {
    memset(tx,0,sizeof(tx));
    DWORD n=wsprintfA((char*)tx,"OP13-LINK/1\nDEVICE: OP13 WinPE ARM64\n"
        OP13_PROTOCOL " round=%u echo=%08X speed=%u events=%u sys=%s running=%u",round,echo,speed,events,
        wifiSys[0]?wifiSys:"unknown",(DWORD)wifiService);
#ifdef OP13_SESSION_RETRY
    n+=wsprintfA((char*)tx+n," retry=%u",retrySession.phase);
#endif
#ifdef OP13_SESSION_GATE
    n+=wsprintfA((char*)tx+n," gate=%u seen=%u final=%u changes=%u",
                 cableGate.phase,cableGate.seen,cableGate.latest,cableGate.changes);
#ifdef OP13_SESSION_WATCH
    n+=wsprintfA((char*)tx+n," watch=%u delay=%u",lastProgress,confirmDelay);
#endif
#endif
    tx[n++]='\n';
    if(snapshotValid(currentWifi)){
        const auto &q=currentWifi;
        n+=wsprintfA((char*)tx+n,"wifi_q4 source=%u state=%u win32=%u stage=%u scans=%u bss=%d err=%d\n",
                     q.source,q.state,q.win32,q.stage,q.scans,q.count,q.error);
    }
#ifdef OP13_DISPLAY250
    if (systemDpi && windowDpi && reportedScale > 0)
        n+=wsprintfA((char*)tx+n,"display dpi=%u window=%u ui=%d\n",systemDpi,windowDpi,reportedScale);
#endif
    // Scan to the end even when early repeated records would fill a frame.
    // Keep the last complete record per status key, then the HTT timeline.
    static const char *keys[]={"[wifi] stat stage=","[wifi] scan_done ","[wifi] stage4_scan ",
        "[wifi] lab profile=","stuck: ce3 src ","stuck: ce4 src ","stuck: wmi credits ",
        "wifi: scan request failed:","wmi command ","failed to submit WMI_VDEV_CREATE_CMDID",
        "wifi: add interface failed:","failed to create WMI vdev ","[wifi] nw_wifi_start rc="};
    static const char *history[]={"htt_probe ","htt_sample ","htt_cfg ","htt_sel ","rx_fill "};
    SampleLine latest[ARRAYSIZE(keys)]={};
    static SampleLine recent[32];
    unsigned total=0;
    while(*s){
        const char *end=s;
        while(*end&&*end!='\n'&&*end!='\r')++end;
        if(!*end)break; // driver may still be appending an in-progress line
        DWORD len=(DWORD)(end-s);
        bool valid=len>0&&len<=180;
        for(DWORD i=0;valid&&i<len;++i)if(s[i]<32||s[i]>126)valid=false;
        if(valid){
            for(unsigned i=0;i<ARRAYSIZE(keys);++i){
                if(!prefix(s,keys[i]))continue;
                if(i==0 && (len<=18||s[18]<'0'||s[18]>'9'))break;
                latest[i]={s,len};break;
            }
            for(auto key:history)if(prefix(s,key)){
                recent[total++%ARRAYSIZE(recent)]={s,len};break;
            }
        }
        while(*end=='\r'||*end=='\n')++end;
        s=end;
    }
    auto append=[&](const SampleLine &l){
        if(!l.len || n+l.len+1+4>=sizeof(tx))return;
        memcpy(tx+n,l.data,l.len);n+=l.len;tx[n++]='\n';
    };
    for(const auto &l:latest)append(l);
    unsigned first=total>ARRAYSIZE(recent)?total-ARRAYSIZE(recent):0;
    // Drop the oldest history first when space is tight.
    DWORD space=(DWORD)sizeof(tx)-n-5;
    unsigned start=total;
    while(start>first){
        DWORD need=recent[(start-1)%ARRAYSIZE(recent)].len+1;
        if(need>space)break;
        space-=need;--start;
    }
    for(unsigned i=start;i<total;++i)append(recent[i%ARRAYSIZE(recent)]);
    memcpy(tx+n,"END\n",4);
}
static HANDLE stopEvent;
#include "SessionClient.h"
#ifdef OP13_SESSION_RETRY
static void retryTick(HANDLE notice,DWORD state) {
    ULONGLONG now=GetTickCount64();
    bool pending=confirmed && runningFromRAM && sessionKey &&
        WaitForSingleObject(stopEvent,0)==WAIT_TIMEOUT &&
        WaitForSingleObject(notice,0)==WAIT_TIMEOUT;
    unsigned action=retrySession.tick(now,state,pending);
    if(action==RetryNone)return;
    ULONGLONG stamp=0;
    DWORD bytes=sizeof(stamp);
    bool ok=isTargetPE() && serviceOK(L"Op13Session") &&
        !RegGetValueW(sessionKey,nullptr,L"ConnectedAt",RRF_RT_REG_QWORD,nullptr,&stamp,&bytes) &&
        bytes==sizeof(stamp) && stamp==(action==RetryRelease?retrySession.original:0) &&
        sessionStatus()==state && WaitForSingleObject(stopEvent,0)==WAIT_TIMEOUT &&
        WaitForSingleObject(notice,0)==WAIT_TIMEOUT &&
        sessionTime(action==RetryRelease?0:retrySession.original);
    retrySession.finish(action,now,ok);
#ifdef OP13_SESSION_GATE
    if(ok)cableGate.changes|=1u<<(action==RetryRelease?0:1);
#endif
    logline(L"session retry",retrySession.phase);
    if(ok && action==RetryRelease)
        SetWindowTextW(foot,L"电脑还没复位，正在重试一次。先保持连接。");
    if(ok && action==RetryRearm)
        SetWindowTextW(foot,L"正在重新连接。若仍未识别，请拔插一次手机端的数据线。");
}
#endif
static DWORD ioctl(HANDLE h,DWORD code,void *in,DWORD ins,void *out,DWORD outs,DWORD *size,DWORD timeout){
    OVERLAPPED o={};o.hEvent=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    if(!o.hEvent) return GetLastError();
    DWORD n=0;
    bool ok=!!DeviceIoControl(h,code,in,ins,out,outs,&n,&o);
    DWORD e=ok?ERROR_SUCCESS:GetLastError();
    if(e==ERROR_IO_PENDING){
        // Keep the one notification IRP outstanding on confirmation. Do
        // not lose Attach/Reset by cancelling it or extending its deadline.
        HANDLE events[]={o.hEvent,stopEvent,connectedEvent};
        DWORD r,lastState=MAXDWORD;
        const bool bus=code==IOCTL_GENERICUSBFN_BUS_EVENT_NOTIFICATION;
        ULONGLONG end=GetTickCount64()+timeout;
        for(;;){
            ULONGLONG now=GetTickCount64();
            DWORD left=now<end?(DWORD)(end-now):0;
            DWORD wait=bus&&confirmed&&left>300?300:left;
#ifdef OP13_SESSION_GATE
            if(bus && cableGate.phase==GatePending && left>100)wait=100;
#endif
            r=WaitForMultipleObjects(bus&&offerConnection?3:2,events,FALSE,wait);
            if(r==WAIT_OBJECT_0+2){
                if(!left){r=WAIT_TIMEOUT;break;}
#ifdef OP13_SESSION_GATE
                if(!gateRequest(o.hEvent)){
#else
                if(!armSession()){
#endif
                    logline(L"signal not armed",sessionStatus());
                    SetWindowTextW(foot,L"未启用辅助信号，仍在等电脑复位。");
                }
                continue;
            }
            if(r==WAIT_TIMEOUT && wait<left){
#ifdef OP13_SESSION_GATE
                if(bus && cableGate.phase==GatePending){
                    gateProgress(o.hEvent);
                    if(!confirmed)continue;
                }
#endif
                DWORD v=sessionStatus();
#ifdef OP13_SESSION_GATE
                cableGate.observe(v);
#endif
                if(v!=lastState){lastState=v;sessionHint(v);}
#ifdef OP13_SESSION_RETRY
                retryTick(o.hEvent,v);
#endif
                continue;
            }
            break;
        }
        if(r==WAIT_OBJECT_0) {
            if(GetOverlappedResult(h,&o,&n,FALSE)) e=0;else e=GetLastError();
        } else {
            CancelIoEx(h,&o);GetOverlappedResult(h,&o,&n,TRUE);
            e=r==WAIT_TIMEOUT?WAIT_TIMEOUT:ERROR_CANCELLED;
        }
    }
    if(size)*size=n;CloseHandle(o.hEvent);return e;
}
static USBFN_CLASS_INFORMATION_PACKET classes;
static USBFN_CLASS_INFORMATION_PACKET_EX extended;
static_assert(sizeof(USBFN_CLASS_INTERFACE_EX)==196 && sizeof(USBFN_NOTIFICATION)==12);
static USBFNPIPEID inPipe=0,outPipe=0;
template<class T> static bool usePipes(const T *ci){
    inPipe=0;outPipe=0;
    unsigned n=ci->PipeCount;
    if(n<2||n>ARRAYSIZE(ci->PipeArr))return false;
    // Some implementations include EP0 in PipeCount, others prefix it.
    if(n==2 && !ci->PipeArr[0].PipeId && !ci->PipeArr[0].EpDesc.bEndpointAddress)++n;
    for(unsigned i=0;i<n;i++){
        auto &a=ci->PipeArr[i];
        BYTE addr=a.EpDesc.bEndpointAddress;
        if(!i && !addr && !a.PipeId)continue;
        if(!a.PipeId||a.PipeId==0xffffffff||!(addr&15)||(addr&0x70)||(a.EpDesc.bmAttributes&3)!=2)return false;
        auto &pipe=(addr&0x80)?inPipe:outPipe;
        if(pipe)return false;
        pipe=a.PipeId;
    }
    return inPipe!=0&&outPipe!=0&&inPipe!=outPipe;
}
static bool useExtended;
template<class T> static bool selectPair(USBFN_BUS_SPEED speed,const T &full,const T &high,const T &super){
    if(speed==UsbfnBusSpeedFull)return usePipes(&full);
    if(speed==UsbfnBusSpeedHigh)return usePipes(&high);
    if(speed==UsbfnBusSpeedSuper)return usePipes(&super);
    return speed==UsbfnBusSpeedMaximum && (usePipes(&high)||usePipes(&full)||usePipes(&super));
}
static bool selectPipes(USBFN_BUS_SPEED speed){
    if(useExtended)return selectPair(speed,extended.FullSpeedClassInterfaceEx,
        extended.HighSpeedClassInterfaceEx,extended.SuperSpeedClassInterfaceEx);
    return selectPair(speed,classes.FullSpeedClassInterface,classes.HighSpeedClassInterface,classes.SuperSpeedClassInterface);
}
static bool readPipes(HANDLE h){
    // The 26100 UFX control paths can fill the direct output buffer but
    // complete with zero Information. Never accept a stale or empty buffer.
    memset(&extended,0,sizeof(extended));memset(&classes,0,sizeof(classes));
    DWORD got=0;
    useExtended=true;
    err=ioctl(h,IOCTL_GENERICUSBFN_GET_CLASS_INFO_EX,nullptr,0,&extended,sizeof(extended),&got,6000);
    logline(L"U3 EX status",err);logline(L"U3 EX bytes",got);
    if(err==ERROR_INVALID_FUNCTION||err==ERROR_NOT_SUPPORTED||err==ERROR_INVALID_PARAMETER){
        useExtended=false;got=0;
        err=ioctl(h,IOCTL_GENERICUSBFN_GET_CLASS_INFO,nullptr,0,&classes,sizeof(classes),&got,6000);
        logline(L"U3 legacy status",err);logline(L"U3 legacy bytes",got);
    }
    if(err)return fail(L"U3 · 读取端点",err);
    DWORD minimum=useExtended?3*sizeof(USBFN_CLASS_INTERFACE_EX):2*sizeof(USBFN_CLASS_INTERFACE);
    if(got && (got<minimum || got>(useExtended?sizeof(extended):sizeof(classes))))
        return fail(L"U3L · 端点数据长度",got);
    if(!useExtended&&got&&got<sizeof(classes))memset(&classes.SuperSpeedClassInterface,0,sizeof(classes.SuperSpeedClassInterface));
    if(!selectPipes(UsbfnBusSpeedMaximum))return fail(L"U3P · 缺少有效的双向端点",ERROR_INVALID_DATA);
    return true;
}
static bool exchange(HANDLE h,USBFN_BUS_SPEED speed,DWORD events){
    DWORD echo=0;
    for(DWORD round=0;round<20;++round){
        DWORD got=0;
        DWORD count=readRecentWifi(raw,sizeof(raw)-1);raw[count]=0;
        BYTE view[sizeof(currentWifi)+1];
        currentWifi.magic=0;
        if(readFile(wifiSnapshotPath,view,sizeof(view))==sizeof(currentWifi))
            memcpy(&currentWifi,view,sizeof(currentWifi));
        fileDigest(wifiSysPath,wifiSys);
        wifiService=serviceOK(L"PianoWcn7860");
        packet((char*)raw,round,echo,(DWORD)speed,events);
        if(!round)show(L"正在发送测试报告",L"电脑已配置 USB，等待电脑发回随机校验值。",L"只接受再次采样和最终确认，不开放磁盘或控制台。");
        else if(round==1)show(L"已收到电脑校验值",L"正在回传新样本，等电脑校验并保存。",L"请保持连接，最多连续采样 20 次。");
        err=ioctl(h,IOCTL_GENERICUSBFN_TRANSFER_IN,&inPipe,sizeof(inPipe),tx,sizeof(tx),&got,round?12000:90000);
        if(err)return fail(L"U6 · USB 发送",err);
        if(got!=sizeof(tx))return fail(L"U6L · 未完整发送，字节数",got);
        logline(L"U6 sample sent",round);
        memset(ack,0,sizeof(ack));got=0;
        err=ioctl(h,IOCTL_GENERICUSBFN_TRANSFER_OUT,&outPipe,sizeof(outPipe),ack,sizeof(ack),&got,20000);
        if(err)return fail(L"U7 · 接收电脑回复",err);
        if(round && goodAck(got)){
            WCHAR line[128];
            wsprintfW(line,L"已回传 %u 次采样，收到电脑最终确认。",round+1);
            show(L"USB-C 双向通信已通过",line,L"报告已送达，可以关闭窗口。\r\n需要接回键鼠时，先拔线，再点「恢复扩展坞」。");
            return true;
        }
        if(!nextRequest(got,echo))return fail(L"U7A · 回复不符，请用新版调试台，字节数",got);
    }
    return fail(L"U7N · 采样超出 20 次",ERROR_INVALID_DATA);
}
static bool listen(HANDLE h){
#ifdef OP13_SESSION_RETRY
    retrySession.begin(0);
#endif
#ifdef OP13_SESSION_GATE
    cableGate.begin();
#ifdef OP13_SESSION_WATCH
    lastProgress=0;confirmDelay=0;
#endif
#endif
    DWORD got=0;
    if(!readPipes(h))return false;
    err=ioctl(h,IOCTL_GENERICUSBFN_ACTIVATE_USB_BUS,nullptr,0,nullptr,0,nullptr,12000);
    if(err)return fail(L"U4 · 激活 USB 总线",err);
    logline(L"U4 bus activated",0);
    connectionOffer(true);
    show(L"U5 · 等电脑识别手机",L"用数据线直连电脑后，点下方「已连电脑」。\r\n不要接扩展坞、充电器或其他手机。",L"只用于电脑直连，最长等 120 秒。");
    USBFN_BUS_SPEED speed=UsbfnBusSpeedMaximum;
    ULONGLONG end=GetTickCount64()+120000;
    USBFN_EVENT last=UsbfnEventMinimum;
    DWORD events=0;
    while(GetTickCount64()<end) {
        USBFN_NOTIFICATION event={};got=0;
        DWORD remain=(DWORD)(end-GetTickCount64());
        if(remain>120000)break;
        err=ioctl(h,IOCTL_GENERICUSBFN_BUS_EVENT_NOTIFICATION,nullptr,0,&event,sizeof(event),&got,remain);
        if(err==WAIT_TIMEOUT)break;
        if(err)return fail(L"U5 · 设备事件",err);
        if(got && got!=sizeof(event))return fail(L"U5L · 事件长度",got);
        last=event.Event;
        if(last<=UsbfnEventMinimum||last>=UsbfnEventMaximum)return fail(L"U5E · 无效总线事件",last);
        events|=1u<<(unsigned)last;
        logline(L"bus event",last);
#ifdef OP13_SESSION_RETRY
        // Retire the timer once any progress, disconnection or setup is seen.
        if(last!=UsbfnEventAttach)retrySession.stop();
#ifdef OP13_SESSION_GATE
        if(last!=UsbfnEventAttach)cableGate.stop();
#endif
#endif
        if(last==UsbfnEventBusTearDown)return fail(L"U5T · 总线已关闭",ERROR_DEVICE_NOT_CONNECTED);
        if(last==UsbfnEventDetach){speed=UsbfnBusSpeedMaximum;
            show(L"U5 · 已断开",L"手机收到断开通知，等待重新连接。",L"请保持手机和电脑直连。");continue;}
        if(last==UsbfnEventUnConfigured)continue;
        if(last==UsbfnEventAttach){
            if(!confirmed)show(L"U5 · 已收到 Attach",L"用数据线直连电脑后，点下方「已连电脑」。\r\n不要接扩展坞、充电器或其他手机。",L"手机端已就绪，正在等电脑发出 USB 复位。");
        }
        if(last==UsbfnEventReset){
#ifdef OP13_SESSION_WATCH
            if(!confirmDelay && cableGate.requested){
                ULONGLONG t=GetTickCount64();
                if(t>cableGate.requested && t-cableGate.requested<=OP13_LEASE_MS)
                    confirmDelay=(DWORD)(t-cableGate.requested);
            }
#endif
            connectionOffer(false);
            speed=event.u.BusSpeed;
            if(speed<UsbfnBusSpeedFull||speed>=UsbfnBusSpeedMaximum)return fail(L"U5S · 不支持的速率",speed);
            show(L"已收到 USB 复位",L"请保持数据线连接，等待电脑分配接口。",L"未写入手机分区。");
        }
        if(last==UsbfnEventSetupPacket){
            // No custom control protocol is implemented by this test.
            return fail(L"U5 · 意外控制请求",event.u.SetupPacket.bRequest);
        }
        if(last==UsbfnEventConfigured){
#ifdef OP13_SESSION_WATCH
            lastProgress=readProgress();
            logline(L"session milestones",lastProgress);
            logline(L"confirm to reset ms",confirmDelay);
#endif
            if(!selectPipes(speed))return fail(L"U5P · 当前速率无有效收发端点",speed);
            return exchange(h,speed,events);
        }
    }
    wchar_t note[180];
    const WCHAR *why=(events&(1u<<UsbfnEventReset))?L"U5C · 已复位，未配置":
        (events&(1u<<UsbfnEventAttach))?L"U5R · 有 Attach，未收到复位":L"U5A · 未收到连接或复位";
    wsprintfW(note,L"%s\r\n末次事件 %u　速率 %u　事件掩码 %X",why,(unsigned)last,(unsigned)speed,events);
    return fail(note,WAIT_TIMEOUT);
}
static ULONG problemStatus(const WCHAR *instance){
    static const DEVPROPKEY key={{0x4340a6c5,0x93fa,0x4706,{0x97,0x2c,0x7b,0x64,0x80,0x08,0xa5,0xa7}},12};
    DEVINST dev; DEVPROPTYPE type=0; ULONG value=0,len=sizeof(value);
    if(!CM_Locate_DevNodeW(&dev,(DEVINSTID_W)instance,0) &&
       !CM_Get_DevNode_PropertyW(dev,&key,&type,(BYTE*)&value,&len,0) && len==sizeof(value)) return value;
    return 0;
}
#include "LinkPnp.h"
#include "UfxTrace.h"
static bool tryLink(){
    canRetry=false;
    WCHAR svc[64]={};ULONG problem=0;
    if(!scanPnp(true,svc,&problem))return fail(L"P0 · 检查板型及下游设备",err);
    if(!lstrcmpiW(svc,L"ufxsynopsys"))offeredRecovery=true;
    if(!serviceOK(L"Op13TouchLive"))return fail(L"P0 · 请先确认触控驱动已启动",ERROR_SERVICE_NOT_ACTIVE);
    if(lstrcmpiW(svc,L"USBXHCI") && lstrcmpiW(svc,L"ufxsynopsys"))return fail(L"P0 · 控制器不符",ERROR_BAD_DRIVER);
    if(problem)return fail(L"P0 · 原始控制器异常",problem);
    bool switching=!lstrcmpiW(svc,L"USBXHCI");
    if(!switching&&(!prepared()||!kmdfMapping(false))){
        // A live C3 controller has already consumed its registry snapshot.
        // Changing it underneath UFX and then polling again cannot restart it.
        return fail(L"P4R · 请先恢复扩展坞，再点切换",err);
    }
    logline(switching?L"attempt: host -> function":L"attempt: existing UFX");
    if(!switching&&(!serviceOK(L"Op13Session")||!prepareSession(false)))
        return fail(L"P4R · 先拔线并恢复扩展坞，再重新切换",ERROR_NOT_READY);
    if(!switching){
        LinkPnp prior=inspectLinkPnp();
        if(previousLinkEmpty(prior)){
            // A fresh Link.exe cannot recreate an absent child just by
            // asking CM again. Do not silently rebind with a cable attached.
            startUfxTrace();sampleUfxState();stopUfxTrace();
            logline(L"previous UFX controller has no child");
            resultCode=ERROR_NOT_READY;
            show(L"U1P · 上轮直连已结束",L"上次切换后，通信子设备已经不在了。\r\n拔掉数据线，点「恢复扩展坞」，再重新切换。",ufxSummary());
            return false;
        }
    }
    if(switching){
        show(L"正在准备设备模式",L"核对微软驱动、测试包和触控状态。",L"请等接线提示。电脑已直连时先保持连接。");
        if (!fileOK(L"X:\\Windows\\System32\\drivers\\ufxsynopsys.sys",synHash))
            return fail(L"P1 · PE 驱动版本不同",ERROR_CRC);
        for(const auto &p:payloads) if(!resource(p))return fail(L"P1 · 程序完整性",ERROR_CRC);
        for(const auto &p:payloads){
            WCHAR dest[MAX_PATH];wsprintfW(dest,L"%s\\%s",dir,p.name);
            if(!writeVerified(p,p.id==201?ufxpath:dest))return fail(L"P2 · X: 文件",err);
        }
        if(!fileOK(hostInf,hostInfHash))return fail(L"P2 · 主机恢复文件不同",ERROR_CRC);
        if(!ensureService())return fail(serviceStep,err);
        if(!kmdfMapping(true)||!kmdfMapping(false))return fail(L"P3K · KMDF 版本映射",err);
        if(!configure()||!prepared())return fail(L"P4 · USBFN 默认及当前配置",err);
        if(!prepareSession(true))return fail(L"P4S · 本轮 USB 配置",ERROR_INVALID_DATA);
        logline(L"USBFN Default + OP13Lab verified");
        if(!scanPnp(true,svc,&problem))return fail(L"P5 · 设备状态已变",err);
        if(lstrcmpiW(svc,L"USBXHCI")||problem)return fail(L"P5 · 主机状态已变",problem?problem:ERROR_INVALID_STATE);
        show(L"正在切换 USB 角色",L"仅本轮 PE 切换，扩展坞会暂时停用。",L"请保持 USB-C 口空置。");
        startUfxTrace();
        if(WaitForSingleObject(stopEvent,0)!=WAIT_TIMEOUT)return fail(L"P5 · 本轮取消",ERROR_CANCELLED);
        if(!scanPnp(true,svc,&problem)||lstrcmpiW(svc,L"USBXHCI")||problem)
            return fail(L"P5 · 切换前设备状态已变",ERROR_INVALID_STATE);
        BOOL reboot=FALSE;
        offeredRecovery=true;
        BOOL ok=UpdateDriverForPlugAndPlayDevicesW(nullptr,controllerId,infpath,
                    INSTALLFLAG_FORCE|INSTALLFLAG_NONINTERACTIVE,&reboot);
        DWORD installError=ok?0:GetLastError();
        logline(L"UpdateDriver",installError);
        if(!ok){
            if(scanPnp(false,svc,&problem)&&problem){
                WCHAR msg[220];wsprintfW(msg,L"P6 · 绑定 0x%08X\r\n%s　PnP 代码 %u",installError,svc,problem);
                return fail(msg,problemStatus(controller));
            }
            SYSTEMTIME time={}; GetLocalTime(&time);
            WCHAR line[200];
            wsprintfW(line,L"P6 · 设备驱动绑定\r\nPE 日期 %04u-%02u-%02u",time.wYear,time.wMonth,time.wDay);
            return fail(line,installError);
        }
        if(reboot)return fail(L"P7 · 系统要求重启，未执行",ERROR_SUCCESS_REBOOT_REQUIRED);
    }else startUfxTrace();
    offeredRecovery=true;
    show(L"等待设备端接口",L"检查 DWC3 控制器及 USBFN 子设备。",L"电脑已直连时先保持连接，等界面提示。");
    DWORD finalStatus=0; ULONG lastProblem=0;
    LinkPnp pn={}; ULONG previous=0,steady=0;
    CONFIGRET interfaceQuery=CR_SUCCESS;
    bool refreshed=false;
    CONFIGRET refreshResult=CR_SUCCESS;
    for (int i=0;i<45;++i){
        if(WaitForSingleObject(stopEvent,600)!=WAIT_TIMEOUT)return fail(L"U1 · 本轮取消",ERROR_CANCELLED);
        ULONG len=ARRAYSIZE(devPath); devPath[0]=0;
        interfaceQuery=CM_Get_Device_Interface_ListW((LPGUID)&deviceGuid,nullptr,devPath,len,CM_GET_DEVICE_INTERFACE_LIST_PRESENT);
        if(interfaceQuery==CR_SUCCESS&&devPath[0]){
            if(devPath[lstrlenW(devPath)+1])return fail(L"U1D · 多个测试接口",ERROR_DUP_NAME);
            break;
        }
        devPath[0]=0;
        pn={};finalStatus=0;lastProblem=0;
        if(scanPnp(false,svc,&problem)){
            finalStatus=!lstrcmpiW(svc,L"ufxsynopsys")?1:2;
            if(finalStatus==1)pn=inspectLinkPnp();
            if(i>=5&&!problem&&!interfaceQuery&&refreshEmptyController(pn,refreshed,refreshResult))
                logline(L"U1 empty UFX controller rescan",refreshResult);
            lastProblem=pn.childProblem?pn.childProblem:problem;
            if(lastProblem && previous==lastProblem)++steady;else steady=0;
            previous=lastProblem;
            if(steady>=10 && (lastProblem==10||lastProblem==37||lastProblem==39||lastProblem==52))break;
        }else pn.query=err;
    }
    if(!devPath[0]){
        sampleUfxState();stopUfxTrace();
        DWORD status=pn.childProblem?pn.childNt:problemStatus(controller);
        logline(L"U1 controller started",pn.controllerStarted);
        logline(L"U1 direct children",pn.children);logline(L"U1 generic child",pn.child);
        logline(L"U1 child started",pn.childStarted);logline(L"U1 problem",lastProblem);
        logline(L"U1 status",status);
        logline(L"U1 children query",pn.query);logline(L"U1 GUID query",interfaceQuery);
        logline(L"U1 KMDF",kmdfMapping(false));logline(L"U1 UFX",serviceOK(L"Ufx01000"));
        logline(L"U1 Synopsys",serviceOK(L"ufxsynopsys"));logline(L"U1 Fn",serviceOK(L"genericusbfn"));
        const WCHAR *why=pn.query||interfaceQuery?L"U1Q · 查询 USB 设备失败":
            !pn.controllerStarted?L"U1C · 控制器未启动，先别接线":
            !pn.child?L"U1A · 未发现通信子设备":
            !pn.childStarted?L"U1B · 通信子设备未启动":L"U1G · 子设备已启动，未发布接口";
        WCHAR detail[320],diagnostic[140];
        DWORD role=sessionStatus();
        BOOL driver=serviceOK(L"Op13Session");
        logline(L"U1 OP13 filter service",driver);
        logline(L"U1 OP13 role state",role);
        if(lastProblem==39 || !pn.controllerStarted)
            wsprintfW(diagnostic,L"UFX %u   Syn %u   Filter %u   S%u",
                      (DWORD)serviceOK(L"Ufx01000"),(DWORD)serviceOK(L"ufxsynopsys"),(DWORD)driver,role);
        else lstrcpynW(diagnostic,ufxSummary(),ARRAYSIZE(diagnostic));
        wsprintfW(detail,L"%s　子设备 %u　Fn %s　代码 %u\r\n状态 %08X　查询 %X / %X　扫描 %s%X\r\n%s",
            finalStatus==1?(pn.controllerStarted?L"UFX 已启动":L"UFX 未启动"):finalStatus==2?L"未切换":L"未识别",
            pn.children,pn.childStarted?L"开":pn.child?L"停":L"无",lastProblem,status,pn.query,interfaceQuery,
            refreshed?L"R":L"-",refreshResult,diagnostic);
        resultCode=status?status:ERROR_TIMEOUT;
        show(why,detail,L"请拍下本屏。保持 USB 口空置，点「恢复扩展坞」。\r\n详细记录在 X:\\OP13-Link-" APP_TAG L"\\status.txt");
        return false;
    }
    canRetry=true;
    HANDLE h=CreateFileW(devPath,GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,
                       nullptr,OPEN_EXISTING,FILE_FLAG_OVERLAPPED,nullptr);
    if(h==INVALID_HANDLE_VALUE)return fail(L"U2 · 打开设备端接口",GetLastError());
    logline(L"U2 GenericUsbFn interface open");
    bool ok=listen(h);
    DWORD finalSignal=sessionStatus();
    sampleUfxState();
    releaseSession();
    DWORD down=ioctl(h,IOCTL_GENERICUSBFN_DEACTIVATE_USB_BUS,nullptr,0,nullptr,0,nullptr,2000);
    logline(L"deactivate",down);
    CloseHandle(h);
    LinkPnp after=inspectLinkPnp();
    logline(L"after close children",after.children);
    logline(L"after close query",after.query);
    canRetry=!down&&!after.query&&after.controllerStarted&&after.childStarted;
    stopUfxTrace();
    if(!ok){
        WCHAR info[144];
        wsprintfW(info,L"S%u   %s\r\n%s",finalSignal,ufxSummary(),canRetry?L"拔掉数据线后点「重试直连」，等提示再接线。":
            L"请先拔线，点「恢复扩展坞」重置主机模式，再试。");
        SetWindowTextW(foot,info);
    }
    return ok;
}

#ifdef HOST_TEST
static DWORD selfTest(){
    if(isTargetPE()||runningFromRAM||kmdfMapping(true)||kmdfMapping(false)||configure()||ensureService())return 1;
    if(!validBin(serviceBin)||!validBin(L"system32\\drivers\\Ufx01000.sys")||
        validBin(nullptr)||validBin(L"D:\\Windows\\System32\\drivers\\ufx01000.sys")||
        validBin(L"X:\\Windows\\System32\\drivers\\ufx01000.sys.old"))return 12;
    // Test precisely the same read-only SCM call on the host if UFX is installed.
    SC_HANDLE m=OpenSCManagerW(nullptr,nullptr,SC_MANAGER_CONNECT);
    if(!m)return 13;
    SC_HANDLE svc=OpenServiceW(m,L"Ufx01000",SERVICE_QUERY_CONFIG);
    if(!svc&&GetLastError()!=ERROR_SERVICE_DOES_NOT_EXIST)return 14;
    if(svc){
        if(!readConfig(svc))return 15;
        CloseServiceHandle(svc);
    }
    CloseServiceHandle(m);
    for (auto &e:payloads) if(!resource(e))return 2;
    if(sizeof(usbDescriptor)!=23||sizeof(osCompat)!=40||sizeof(osExt)!=146||
       !match(osCompat+18,(const BYTE*)"WINUSB",6))return 3;
    packet("[wifi] bss PRIVATE\r\n[wifi] stat stage=0 x=1\r\nhtt_probe 1_refill160: rc=0 cr=2 hp=56 tp=56\n[wifi] stat stage=5 scans=0\n[wifi] stat stage=6 more\n",0,0,2,134);
    if(lstrcmpA((char*)tx,"OP13-LINK/1\nDEVICE: OP13 WinPE ARM64\n" OP13_PROTOCOL " round=0 echo=00000000 speed=2 events=134 sys=unknown running=0" OP13_RETRY_TEST "\n[wifi] stat stage=6 more\nhtt_probe 1_refill160: rc=0 cr=2 hp=56 tp=56\nEND\n"))return 4;
    packet("[wifi] stat stage=",1,0xfe15,2,134);
    if(lstrcmpA((char*)tx,"OP13-LINK/1\nDEVICE: OP13 WinPE ARM64\n" OP13_PROTOCOL " round=1 echo=0000FE15 speed=2 events=134 sys=unknown running=0" OP13_RETRY_TEST "\nEND\n"))return 5;
#ifdef OP13_DISPLAY250
    systemDpi=240;windowDpi=240;reportedScale=250;
    packet("",0,0,3,134);
    if(lstrcmpA((char*)tx,"OP13-LINK/1\nDEVICE: OP13 WinPE ARM64\n" OP13_PROTOCOL " round=0 echo=00000000 speed=3 events=134 sys=unknown running=0" OP13_RETRY_TEST "\ndisplay dpi=240 window=240 ui=250\nEND\n"))return 102;
    systemDpi=windowDpi=reportedScale=0;
#endif
    memcpy(ack,response,sizeof(response));
    if(!goodAck(11)||goodAck(10)||goodAck(12))return 6;
    ack[0]='1'; if(goodAck(11))return 7;
    auto &ci=classes.HighSpeedClassInterface;
    ci.PipeCount=2;
    if(usePipes(&ci))return 8;
    ci.PipeArr[1].EpDesc.bmAttributes=ci.PipeArr[2].EpDesc.bmAttributes=2;
    ci.PipeArr[1].EpDesc.bEndpointAddress=0x81;ci.PipeArr[2].EpDesc.bEndpointAddress=0x02;
    ci.PipeArr[1].PipeId=8;ci.PipeArr[2].PipeId=3;
    if(!usePipes(&ci)||inPipe!=8||outPipe!=3)return 9;
    ci.PipeArr[0]=ci.PipeArr[2];ci.PipeArr[2].PipeId=0;
    if(!usePipes(&ci)||inPipe!=8||outPipe!=3)return 10;
    ci.PipeCount=255;
    if(usePipes(&ci))return 11;
    return 0;
}
#else
static bool sameExe(const WCHAR *a,const WCHAR *b){
    DWORD n=readFile(a,raw,sizeof(raw));BYTE hash[32];
    if (!n||n==sizeof(raw)||BCryptHash(BCRYPT_SHA256_ALG_HANDLE,nullptr,0,raw,n,hash,32)<0)return false;
    return fileOK(b,hash);
}
// Returns 1 for the process running on X:, 0 for its parent, -1 if staging failed.
static int stage(){
    WCHAR path[MAX_PATH]={};DWORD len=GetModuleFileNameW(nullptr,path,MAX_PATH);
    if(!len||len>=MAX_PATH||!isTargetPE())return -1;
    for(const auto &e:payloads)if(!resource(e))return -1;
    if(!CreateDirectoryW(dir,nullptr)&&GetLastError()!=ERROR_ALREADY_EXISTS)return -1;
    if(!exists(dir)||!(GetFileAttributesW(dir)&FILE_ATTRIBUTE_DIRECTORY))return -1;
    if(!lstrcmpiW(path,image))return SetCurrentDirectoryW(dir)?1:-1;
    if(!CopyFileW(path,image,TRUE)&&GetLastError()!=ERROR_FILE_EXISTS)return -1;
    if(!exists(image)||!sameExe(path,image))return -1;
    STARTUPINFOW si={};si.cb=sizeof(si);PROCESS_INFORMATION pi={};
    if(!CreateProcessW(image,nullptr,nullptr,nullptr,FALSE,0,nullptr,dir,&si,&pi))return -1;
    CloseHandle(pi.hThread);CloseHandle(pi.hProcess);return 0;
}
static int scale=100;
static int px(int v){return MulDiv(v,scale,100);}
static HFONT font(int height,int weight){
    return CreateFontW(-px(height),0,0,0,weight,FALSE,FALSE,FALSE,DEFAULT_CHARSET,
                      OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Microsoft YaHei UI");
}
static HWND label(const WCHAR *text,int y,int h,HFONT font){
    HWND item=CreateWindowExW(0,L"STATIC",text,WS_CHILD|WS_VISIBLE|SS_NOPREFIX,px(32),px(y),px(576),px(h),
                        frame,nullptr,app,nullptr);
    SendMessageW(item,WM_SETFONT,(WPARAM)font,TRUE);return item;
}
static constexpr UINT readyRetry=WM_APP+4,restored=WM_APP+5;
static bool inRecovery=false,pressedConnection=false;
static bool restoreHost(){
    WCHAR svc[64]={};ULONG problem=0;
    if(!runningFromRAM||!isTargetPE()||!offeredRecovery)return fail(L"R0 · 环境不符",ERROR_BAD_ENVIRONMENT);
    if(!scanPnp(true,svc,&problem))return fail(L"R0 · 请拔掉 USB 外设",err);
    if(lstrcmpiW(svc,L"ufxsynopsys")&&lstrcmpiW(svc,L"USBXHCI"))return fail(L"R0 · 非本轮驱动",ERROR_BAD_DRIVER);
    if(!fileOK(hostInf,hostInfHash))return fail(L"R1 · 主机驱动校验",ERROR_CRC);
    show(L"正在恢复原来的主机模式",L"正在核对微软 USBXHCI 控制器及根集线器。",L"保持 USB 口空置，等恢复完成再接扩展坞。");
    if(lstrcmpiW(svc,L"USBXHCI")||problem){
        BOOL reboot=FALSE;
        if(!UpdateDriverForPlugAndPlayDevicesW(nullptr,controllerId,hostInf,
                          INSTALLFLAG_FORCE|INSTALLFLAG_NONINTERACTIVE,&reboot)){
            DWORD code=GetLastError();
            logline(L"recover inbox INF",code);
            return fail(L"R2 · 恢复主机，请重新引导 v43",code);
        }
        if(reboot)return fail(L"R2 · 请重新引导 v43",ERROR_SUCCESS_REBOOT_REQUIRED);
    }
    for(int i=0;i<32;i++){
        Sleep(500);
        if(!scanPnp(false,svc,&problem)||lstrcmpiW(svc,L"USBXHCI")||problem)continue;
        for(WCHAR *p=ids;*p;p+=lstrlenW(p)+1){
            if(!starts(p,L"USB\\ROOT_HUB30\\"))continue;
            ULONG status=0,bad=0;DEVINST hub;
            if(!CM_Locate_DevNodeW(&hub,p,0)&&!CM_Get_DevNode_Status(&status,&bad,hub,0)&&
               !bad && (status&DN_STARTED)){
                show(L"USB 主机及根集线器已启动",L"现在可插上带供电的扩展坞，检查 U 盘。",L"若外设仍未出现，请保存工作并重新引导 v43。");
                return true;
            }
        }
    }
    return fail(L"R3 · 恢复未确认，请重新引导 v43",problem?problem:WAIT_TIMEOUT);
}
static DWORD WINAPI recoverWorker(void*){
    bool ok=restoreHost();
    logline(ok?L"host root hub ready":L"host recovery unconfirmed",ok?0:resultCode);
    PostMessageW(frame,restored,ok,0);return 0;
}
static DWORD WINAPI worker(void*){
    ULONG problem=0;WCHAR svc[64]={};
    if(!scanPnp(true,svc,&problem)&&err==ERROR_BUSY){
        show(L"仍检测到 USB 外设",L"请先安全弹出 U 盘，拔掉整个扩展坞。\r\n等待几秒后再点下方按钮。",L"尚未切换。请先保持手机 USB-C 口空置。");
        PostMessageW(frame,readyRetry,0,0);return 0;
    }
    resultCode=0;
    bool ok=tryLink();
    closeSession();
    stopUfxTrace();
    logline(ok?L"ACK verified":L"stopped",resultCode);
    logline(L"---- end of attempt ----");
    PostMessageW(frame,complete,ok,0);return 0;
}
#include "LinkExport.h"
static LRESULT CALLBACK proc(HWND w,UINT msg,WPARAM wp,LPARAM lp){
    switch(msg){
    case WM_CTLCOLORSTATIC:{
        HDC dc=(HDC)wp;HWND item=(HWND)lp;
        SetBkColor(dc,RGB(247,249,252));
        SetTextColor(dc,item==badge?RGB(0,104,93):item==phase?RGB(20,41,58):RGB(47,72,91));
        return (LRESULT)background;
    }
    case connectionUi:
        allowConfirmation=wp&&active&&!inRecovery;
        if(active&&!inRecovery){
            EnableWindow(button,allowConfirmation);
            if(allowConfirmation)SetWindowTextW(button,L"已连电脑");
            else if(!pressedConnection)SetWindowTextW(button,L"正在检测");
        }
        return 0;
    case WM_COMMAND:
        if(LOWORD(wp)==1&&active&&allowConfirmation&&!inRecovery){
            allowConfirmation=false;EnableWindow(button,FALSE);
            pressedConnection=true;
            SetWindowTextW(button,L"等待复位");
            SetWindowTextW(body,L"保持手机和电脑直连。\r\n若电脑报端口重置失败，请等重试结束后重插线。");
            SetEvent(connectedEvent);
            return 0;
        }
        if(LOWORD(wp)==3&&!active){offerExport(w);return 0;}
        if(LOWORD(wp)==2&&!active&&offeredRecovery){
            if(MessageBoxW(w,L"请拔掉数据线和扩展坞，确认手机 USB-C 口空置。\r\n现在恢复原来的 USB 主机驱动？",
                title,MB_YESNO|MB_ICONQUESTION|MB_DEFBUTTON2)!=IDYES)return 0;
            active=true;inRecovery=true;
            EnableWindow(exportBtn,FALSE);
            EnableWindow(recover,FALSE);EnableWindow(button,FALSE);
            HANDLE thread=CreateThread(nullptr,0,recoverWorker,nullptr,0,nullptr);
            if(thread)CloseHandle(thread);
            else {active=false;inRecovery=false;EnableWindow(exportBtn,TRUE);EnableWindow(recover,TRUE);EnableWindow(button,TRUE);}
            return 0;
        }
        if(LOWORD(wp)==1 && !active){
            if(ended){DestroyWindow(w);return 0;}
            pressedConnection=false;
            active=true;EnableWindow(button,FALSE);EnableWindow(recover,FALSE);EnableWindow(exportBtn,FALSE);SetWindowTextW(button,L"正在检测");
            ResetEvent(stopEvent);
            HANDLE thread=CreateThread(nullptr,0,worker,nullptr,0,nullptr);
            if(thread)CloseHandle(thread);
            else {active=false;EnableWindow(exportBtn,TRUE);EnableWindow(button,TRUE);SetWindowTextW(button,L"重试");}
        }
        return 0;
    case restored:
        EnableWindow(exportBtn,TRUE);
        active=false;inRecovery=false;ended=!wp;offeredRecovery=false;
        ShowWindow(recover,SW_HIDE);EnableWindow(button,TRUE);
        MoveWindow(button,px(32),px(297),px(374),px(56),TRUE);
        SetWindowTextW(button,wp?L"切换到直连模式":L"完成并关闭");SetFocus(button);return 0;
    case readyRetry:
    case complete:
        allowConfirmation=false;
        EnableWindow(exportBtn,TRUE);
        active=false;ended=msg==complete&&!canRetry;EnableWindow(button,TRUE);
        SetWindowTextW(button,ended?L"完成并关闭":msg==readyRetry?L"切换到直连模式":wp?L"再次发送报告":L"重试直连");
        if(offeredRecovery){
            MoveWindow(button,px(32),px(297),px(183),px(56),TRUE);
            ShowWindow(recover,SW_SHOW);EnableWindow(recover,TRUE);
        }
        SetFocus(button);return 0;
    case WM_CLOSE:
        if(inRecovery)return 0;
        if(active){
            if(MessageBoxW(w,L"停止等待连接？如正在切换驱动，会先等切换结束。",title,
                           MB_YESNO|MB_ICONQUESTION|MB_DEFBUTTON2)==IDYES)SetEvent(stopEvent);
            return 0;
        }
        DestroyWindow(w);return 0;
    case WM_DESTROY:PostQuitMessage(0);return 0;
    }
    return DefWindowProcW(w,msg,wp,lp);
}
static int gui(){
    SetProcessDPIAware();
    int sw=GetSystemMetrics(SM_CXSCREEN),sh=GetSystemMetrics(SM_CYSCREEN);
#ifdef OP13_DISPLAY250
    scale=250;
#else
    scale=sh*100/580;if(scale>230)scale=230;if(scale<100)scale=100;
#endif
    if(px(650)>sw-24)scale=(sw-24)*100/650;
    if(px(400)>sh-62)scale=(sh-62)*100/400;
    background=CreateSolidBrush(RGB(247,249,252));largeFont=font(29,FW_BOLD);
    bodyFont=font(19,FW_NORMAL);smallFont=font(16,FW_MEDIUM);
    WNDCLASSW c={};c.lpfnWndProc=proc;c.hInstance=app;c.hCursor=LoadCursorW(nullptr,IDC_ARROW);
    c.hbrBackground=background;c.lpszClassName=L"Op13UsbLab";
    if(!RegisterClassW(&c))return 1;
    DWORD style=WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU|WS_MINIMIZEBOX;
    RECT r={0,0,px(640),px(378)};AdjustWindowRect(&r,style,FALSE);
    int w=r.right-r.left,h=r.bottom-r.top;
    frame=CreateWindowExW(0,c.lpszClassName,title,style,(sw-w)/2,(sh-h)/2,w,h,nullptr,nullptr,app,nullptr);
    if(!frame)return 2;
#ifdef OP13_DISPLAY250
    systemDpi=GetDpiForSystem();
    windowDpi=GetDpiForWindow(frame);
    reportedScale=scale;
#endif
    badge=label(L"ONEPLUS 13   /   " APP_TAG L"    ·    仅本次 WinPE    ·    X: 内存盘",22,31,smallFont);
    phase=label(L"准备向电脑发送报告",61,49,largeFont);
    body=label(L"确认触屏可用，点「切换到直连模式」。\r\n只用数据线时，无需扩展坞。\r\n已接外设时，先弹出 U 盘，再拔掉扩展坞。",121,102,bodyFont);
    foot=label(L"切换后 USB 键鼠会暂时失效。请先保存工作。\r\n实验驱动可能导致蓝屏。本次仅发送诊断报告。",228,59,smallFont);
    button=CreateWindowExW(0,L"BUTTON",L"切换到直连模式",WS_CHILD|WS_VISIBLE|WS_TABSTOP|BS_DEFPUSHBUTTON,
                         px(32),px(297),px(374),px(56),frame,(HMENU)1,app,nullptr);
    SendMessageW(button,WM_SETFONT,(WPARAM)bodyFont,TRUE);
    recover=CreateWindowExW(0,L"BUTTON",L"恢复扩展坞",WS_CHILD|WS_TABSTOP|BS_PUSHBUTTON,
                px(225),px(297),px(181),px(56),frame,(HMENU)2,app,nullptr);
    SendMessageW(recover,WM_SETFONT,(WPARAM)bodyFont,TRUE);
    exportBtn=CreateWindowExW(0,L"BUTTON",L"导出日志到 U 盘",WS_CHILD|WS_VISIBLE|WS_TABSTOP|BS_PUSHBUTTON,
                px(416),px(297),px(192),px(56),frame,(HMENU)3,app,nullptr);
    SendMessageW(exportBtn,WM_SETFONT,(WPARAM)bodyFont,TRUE);
    ShowWindow(frame,SW_SHOWNORMAL);UpdateWindow(frame);SetFocus(button);
    MSG m;while(GetMessageW(&m,nullptr,0,0)>0)if(!IsDialogMessageW(frame,&m)){TranslateMessage(&m);DispatchMessageW(&m);}
    return 0;
}
#endif
extern "C" __declspec(noreturn) void entry(){
    app=GetModuleHandleW(nullptr);
#ifdef HOST_TEST
    ExitProcess(selfTest());
#else
    if(!isTargetPE()){
        MessageBoxW(nullptr,L"仅供一加 13 的专用 ARM64 WinPE 使用，未做任何更改。",title,MB_ICONINFORMATION);
        ExitProcess(1);
    }
    int state=stage();
    if(state<0){MessageBoxW(nullptr,L"X0 · 内存盘复制或校验失败。尚未切换 USB 模式。",title,MB_ICONWARNING);ExitProcess(2);}
    if(!state)ExitProcess(0);
    HANDLE guard=CreateMutexW(nullptr,FALSE,L"Local\\Op13UsbLab-Run");
    if(!guard||GetLastError()==ERROR_ALREADY_EXISTS){
        HWND previous=FindWindowW(L"Op13UsbLab",nullptr);
        if(previous){ShowWindow(previous,SW_RESTORE);SetForegroundWindow(previous);}
        ExitProcess(0);
    }
    stopEvent=CreateEventW(nullptr,TRUE,FALSE,nullptr);if(!stopEvent)ExitProcess(3);
    connectedEvent=CreateEventW(nullptr,FALSE,FALSE,nullptr);if(!connectedEvent)ExitProcess(3);
    runningFromRAM=true;
    logline(L"RAM copy ready " APP_TAG);
    ExitProcess(gui());
#endif
}
