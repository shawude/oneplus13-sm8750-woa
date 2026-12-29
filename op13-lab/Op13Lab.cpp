// Local WinPE diagnostic, not an installer. All driver writes stay in X:.
#define WIN32_LEAN_AND_MEAN
#ifdef OP13_STATION
#include <winsock2.h>
#endif
#include <windows.h>
#ifdef OP13_STATION
#include <setupapi.h>
#include <newdev.h>
#include <cfgmgr32.h>
#include <iphlpapi.h>
#endif
#include <winhttp.h>
#include <bcrypt.h>
#include "FileIdentity.h"
#include "WifiSnapshot.h"
#ifndef OP13_TEST
#include "TestStick.h"
#endif
#include "../WOA-Driver-Piano/PianoWcn7860/PianoWcnIoctl.h"

extern "C" void *memset(void *d, int c, size_t n) {
    volatile BYTE *p = (BYTE *)d; while (n--) *p++ = (BYTE)c; return d;
}
extern "C" void *memcpy(void *d, const void *s, size_t n) {
    volatile BYTE *p = (BYTE *)d; const BYTE *q = (const BYTE *)s;
    while (n--) *p++ = *q++; return d;
}
struct Entry { WORD id; const WCHAR *path; DWORD size; BYTE sha[32]; };
#include "payload.h"

static const WCHAR service[] = L"PianoWcn7860";
static const WCHAR driverLog[] = L"X:\\Windows\\PianoWcn7860.log";
static const WCHAR deviceName[] = L"\\\\.\\PianoWcn7860";
static HINSTANCE instance;
static HWND frame, title, info, result, location, action, badge;
static HFONT fontTitle, fontBody, fontSmall;
static HBRUSH background;
static WCHAR folder[MAX_PATH], report[MAX_PATH], scratch[MAX_PATH];
static bool active, complete;
static char logBuffer[262145], snapshot[270000];
static DWORD length;
static int firstBlock, probes;
struct QueueEvidence {
    int firstRing, firstHead, firstTail, firstCredit;
    int ce3Head, ce3Tail, ce4Head, ce4Tail, credits;
    int filled, entries;
};
static constexpr QueueEvidence noQueues={0,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1};
static QueueEvidence queues=noQueues;
static bool hadError, haveStatus, haveCount, saved, readOnly;
static bool samples, scanLogged, startFailed, aborted, vdevFailed, staged, launched;
static char diskHash[65];
static PianoWcnStatus st;
static PianoWcnBssCount count;

static bool exists(const WCHAR *path) { return GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES; }
static bool isPE() {
    WCHAR win[MAX_PATH] = {};
    SYSTEM_INFO si;
    GetNativeSystemInfo(&si);
    return si.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_ARM64 &&
           GetWindowsDirectoryW(win, MAX_PATH) && !lstrcmpiW(win,L"X:\\Windows") &&
           exists(L"X:\\Windows\\System32\\wpeutil.exe") &&
           exists(L"X:\\Op13Touch\\Op13TouchLive.sys") && exists(L"X:\\Op13Wifi\\PianoWifi.exe");
}
static bool writeBytes(const WCHAR *path, const void *data, DWORD size) {
    HANDLE f = CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS,
                            FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    DWORD n = 0;
    bool ok = WriteFile(f, data, size, &n, nullptr) && n == size && FlushFileBuffers(f);
    CloseHandle(f); return ok;
}
static bool persist() {
    if (!report[0] || !writeBytes(scratch, snapshot, length)) return false;
    return MoveFileExW(scratch, report, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
}
static bool chooseFolder(const WCHAR *parent) {
    if (lstrlenW(parent) > MAX_PATH - 80) return false;
    wsprintfW(folder,L"%sOP13-Reports",parent);
    if (!CreateDirectoryW(folder, nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) return false;
    DWORD attrs = GetFileAttributesW(folder);
    if (attrs==INVALID_FILE_ATTRIBUTES || !(attrs & FILE_ATTRIBUTE_DIRECTORY) ||
        (attrs & FILE_ATTRIBUTE_REPARSE_POINT)) return false;
    SYSTEMTIME now;
    GetLocalTime(&now);
    wsprintfW(report, L"%s\\%04u%02u%02u-%02u%02u%02u-%03u-%08x.txt", folder,
              now.wYear,now.wMonth,now.wDay,now.wHour,now.wMinute,now.wSecond,now.wMilliseconds,
              GetTickCount());
    wsprintfW(scratch,L"%s.tmp",report);
    if (exists(report) || exists(scratch)) return false;
    length = wsprintfA(snapshot,"=== OP13 Wi-Fi / " LAB_NAME " ===\r\nBUNDLE: " DRIVER_HASH "\r\nDRIVER: pending\r\n");
    return persist();
}
static bool pickOutput() {
    WCHAR path[MAX_PATH];
    DWORD n = GetModuleFileNameW(nullptr,path,MAX_PATH);
    if (!n || n >= MAX_PATH) return false;
    while (n && path[n-1] != L'\\') --n;
    path[n] = 0;
#ifdef OP13_TEST
    return chooseFolder(path);
#else
    // X: is safe without a USB disk. Never write a report to an arbitrary UFS volume.
    WCHAR usb[] = L"D:\\OP13\\";
    if (WCHAR id=uniqueStick()) {
        usb[0]=id;
        if (chooseFolder(usb)) return true;
    }
    return chooseFolder(L"X:\\");
#endif
}
static const BYTE *resourceData(const Entry &e) {
    HRSRC r = FindResourceW(instance, MAKEINTRESOURCEW(e.id), RT_RCDATA);
    if (!r || SizeofResource(instance,r) != e.size) return nullptr;
    const BYTE *p = (const BYTE *)LockResource(LoadResource(instance,r));
    if (!p) return nullptr;
    BYTE hash[32];
    if (BCryptHash(BCRYPT_SHA256_ALG_HANDLE,nullptr,0,(PUCHAR)p,e.size,hash,sizeof(hash)) < 0)
        return nullptr;
    for (int i=0;i<32;++i) if (hash[i] != e.sha[i]) return nullptr;
    return p;
}
static DWORD stageFiles() {
    if (!isPE()) return ERROR_BAD_ENVIRONMENT;
    const WCHAR dir[] = L"X:\\Windows\\System32\\drivers\\peach";
    if (!CreateDirectoryW(dir,nullptr) && GetLastError()!=ERROR_ALREADY_EXISTS) return GetLastError();
    for (const Entry &e: payload) {
        const BYTE *p = resourceData(e);
        if (!p) return ERROR_CRC;
        WCHAR temp[MAX_PATH];
        wsprintfW(temp,L"%s.op13-part",e.path);
        if (!writeBytes(temp,p,e.size)) return ERROR_WRITE_FAULT;
        if (!MoveFileExW(temp,e.path,MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)) return GetLastError();
    }
    if (!fileDigest(wifiSysPath,diskHash) || lstrcmpA(diskHash,DRIVER_HASH)) return ERROR_CRC;
    staged=true;
    return ERROR_SUCCESS;
}
static const char *find(const char *s, const char *pattern) {
    for (;*s;++s) {
        const char *q=pattern,*p=s;
        while (*q && *p==*q) {++p;++q;}
        if (!*q) return s;
    }
    return nullptr;
}
static bool number(const char *s, const char *field, int &out) {
    auto p=find(s,field); if (!p) return false;
    p+=lstrlenA(field);
    bool neg=*p=='-'; if (neg) ++p;
    if (*p<'0' || *p>'9') return false;
    out=0;
    while (*p>='0' && *p<='9') {
        if (out>9999999) return false;
        out=out*10+(*p++-'0');
    }
    if (neg) out=-out;
    return true;
}
static void analyze() {
    firstBlock=0; probes=0; hadError=false;
    queues=noQueues;
    samples=false; scanLogged=false; startFailed=false; aborted=false; vdevFailed=false;
    static const char *tags[]={"1_refill160","2a_macbuf161","2b_macbuf169","3_errdst186",
                               "4a_mon185","4b_mon193","5_rxdma_sel"};
    char *s=logBuffer;
    while (*s) {
        char *end=s;
        while (*end && *end!='\n') ++end;
        char old=*end; *end=0;
        if (find(s,"htt_probe ")) {
            int hp,tp,rc;
            if (number(s,"hp=",hp) && number(s,"tp=",tp) && number(s,"rc=",rc)) {
                for (int i=0;i<7;++i) if (find(s,tags[i])) {
                    ++probes;
                    if (!firstBlock && (rc || hp!=tp)) firstBlock=i+1;
                    break;
                }
            }
        }
        if (find(s,"stuck: ce3 src ")==s || find(s,"stuck: ce4 src ")==s) {
            int h,t;
            if (number(s," hp ",h) && number(s," tp ",t) && h>=0 && t>=0) {
                if (find(s,"stuck: ce3 src ")==s) {queues.ce3Head=h; queues.ce3Tail=t;}
                else {queues.ce4Head=h; queues.ce4Tail=t;}
            }
        }
        if (find(s,"stuck: wmi credits ")==s) {
            int value;
            if (number(s,"credits ",value)) queues.credits=value;
        }
        if (find(s,"rx_fill ring=160 ")==s) {
            int filled,entries;
            if (number(s,"entries=",entries) && number(s,"filled=",filled)) {
                queues.filled=filled; queues.entries=entries;
            }
        }
        if (find(s,"htt_sample ")==s) {
            int hp,tp,ring,sel;
            if (number(s,"ring=",ring) && number(s,"sel=",sel) &&
                number(s,"hp=",hp) && number(s,"tp=",tp)) {
                int step=sel?(ring==161?7:ring==169?8:0):
                    ring==160?1:ring==161?2:ring==169?3:ring==186?4:ring==185?5:ring==193?6:0;
                if (step) {
                    samples=true; ++probes;
                    if (!firstBlock && hp!=tp) {
                        firstBlock=step; queues.firstRing=ring; queues.firstHead=hp;queues.firstTail=tp;
                        int cr;
                        if (number(s," cr=",cr)) queues.firstCredit=cr;
                    }
                }
            }
        }
        int rc;
        if (find(s,"[wifi] nw_wifi_start ") && number(s,"rc=",rc) && rc) startFailed=true;
        // scan_done also runs when add_interface / hw_scan failed. Aborts
        // also increment scans in nw_sta.c. Do not report either as a good scan.
        if (find(s,"wifi: scan ") && find(s," finished")) {
            aborted=!!find(s," (aborted)");
            scanLogged=true;
        }
        if (find(s,"[wifi] stat stage=6 ") || find(s,"[wifi] stat stage=5 scans=0 bss=0 err=-") ||
            find(s,"wifi: scan request failed:")) scanLogged=true;
        if (find(s,"failed to submit WMI_VDEV_CREATE_CMDID") ||
            find(s,"failed to create WMI vdev") || find(s,"wmi command 20481 timeout")) vdevFailed=true;
        if (find(s,"failed to submit WMI") || find(s,"scan request failed") ||
            find(s,"failed to create WMI vdev") || find(s,"wmi command 20481 timeout")) hadError=true;
        *end=old;
        if (!old) break;
        s=end+1;
    }
}
static void readLog(const WCHAR *path) {
    HANDLE f=CreateFileW(path,GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
                         nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    if (f==INVALID_HANDLE_VALUE) return;
    DWORD size=0;
    if (ReadFile(f,logBuffer,sizeof(logBuffer)-1,&size,nullptr)) logBuffer[size]=0;
    CloseHandle(f);
    analyze();
}
static void queryStatus() {
    HANDLE d=CreateFileW(deviceName, GENERIC_READ|GENERIC_WRITE, FILE_SHARE_READ|FILE_SHARE_WRITE,
                          nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    haveStatus=haveCount=false;
    if (d==INVALID_HANDLE_VALUE) return;
    DWORD n=0;
    if (DeviceIoControl(d,PIANO_WCN_IOCTL(PIANO_WCN_METHOD_STATUS),nullptr,0,&st,sizeof(st),&n,nullptr)
        && n==sizeof(st)) haveStatus=true;
    if (DeviceIoControl(d,PIANO_WCN_IOCTL(PIANO_WCN_METHOD_BSS_COUNT),nullptr,0,&count,sizeof(count),&n,nullptr)
        && n==sizeof(count)) haveCount=true;
    CloseHandle(d);
}
static void save(const char *step, DWORD seconds, DWORD err) {
    length=wsprintfA(snapshot,
        "=== OP13 Wi-Fi / " LAB_NAME " ===\r\nBUNDLE: " DRIVER_HASH "\r\n"
        "DRIVER: %s\r\nSYS_FILE: %s\r\n"
        "RESULT: %s elapsed=%u win32=%u probes=%d first_mismatch=%d\r\n",
        readOnly?"existing; package not loaded":launched?"bundle started":staged?"bundle staged":"not started",
        diskHash[0]?diskHash:"unknown",step,seconds,err,probes,firstBlock);
    length+=wsprintfA(snapshot+length,"DETAIL: source=%s scan_log=%d start_failed=%d vdev_error=%d aborted=%d\r\n",
                       samples?"HTT-CE":probes?"WMI":"none",(int)scanLogged,(int)startFailed,(int)vdevFailed,(int)aborted);
    if (samples || queues.ce3Head>=0 || queues.ce4Head>=0)
        length+=wsprintfA(snapshot+length,
            "QUEUES: first=%d sent=%d consumed=%d credit_then=%d ce3=%d/%d ce4=%d/%d credit_end=%d rx=%d/%d\r\n",
            queues.firstRing,queues.firstHead,queues.firstTail,queues.firstCredit,queues.ce3Head,queues.ce3Tail,
            queues.ce4Head,queues.ce4Tail,queues.credits,queues.filled,queues.entries);
    if (haveStatus) length+=wsprintfA(snapshot+length,
        "State: %u  Result: %d  Stage: %u  Scans: %u  BSS: %u  Err: %d\r\n"
        "Channels: %u Frames: %u Beacons: %u\r\n",st.state,st.result,st.stage,st.scans,
        st.bss_seen,st.last_err,st.channels,st.frames,st.beacons);
    if (haveCount) length+=wsprintfA(snapshot+length,"Visible BSS count: %d\r\n",count.count);
    length+=wsprintfA(snapshot+length,"--- LOG ---\r\n");
    // Omit the driver's human-readable hotspot list; the count suffices for bring-up.
    const char *p=logBuffer;
    while (*p) {
        const char *start=p;
        while (*p && *p!='\n') ++p;
        if (*p) ++p;
        DWORD n=(DWORD)(p-start);
        if (n>=11 && start[0]=='[' && start[1]=='w' && start[7]=='b' && start[8]=='s' && start[9]=='s' && start[10]==' ') continue;
        if (n+length>=sizeof(snapshot)) break;
        memcpy(snapshot+length,start,n); length+=n;
    }
    snapshot[length]=0;
    saved=persist();
#ifndef OP13_TEST
    // Publish a small, independent result even when service startup failed
    // before the driver could create its own text log.
    DWORD state=!lstrcmpA(step,"collecting")||!lstrcmpA(step,"before_start")?0u:
        !lstrcmpA(step,"partial_log")?3u:!lstrcmpA(step,"aborted")?4u:
        !lstrcmpA(step,"bss_seen")||!lstrcmpA(step,"no_bss")?1u:2u;
    WifiSnapshot data={wifiSnapshotMagic,readOnly?2u:launched?1u:staged?3u:0u,state,err,
        haveStatus?st.stage:0u,haveStatus?st.scans:0u,haveCount?count.count:-1,haveStatus?st.last_err:0};
    if(snapshotValid(data)&&writeBytes(L"X:\\OP13-Q4.tmp",&data,sizeof(data)))
        MoveFileExW(L"X:\\OP13-Q4.tmp",wifiSnapshotPath,MOVEFILE_REPLACE_EXISTING);
#endif
}


[[maybe_unused]] static bool upload() {
    HINTERNET h=WinHttpOpen(L"Op13Lab/1",WINHTTP_ACCESS_TYPE_NO_PROXY,nullptr,nullptr,0);
    if (!h) return false;
    WinHttpSetTimeouts(h,1200,1500,3000,3000);
    HINTERNET link=WinHttpConnect(h,L"169.254.189.90",8899,0);
    bool ok=link!=nullptr;
    // Only send a report to an OP13 receiver. Never follow redirects or execute remote data.
    for (int phase=0;ok && phase<2;++phase) {
        auto req=WinHttpOpenRequest(link,phase?L"POST":L"GET",phase?L"/report":L"/op13-ready",
                                   nullptr,nullptr,WINHTTP_DEFAULT_ACCEPT_TYPES,0);
        if (!req) {ok=false;break;}
        DWORD never=WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
        DWORD status=0, sz=sizeof(status), got=0;
        char answer[32]={};
        ok=WinHttpSetOption(req,WINHTTP_OPTION_REDIRECT_POLICY,&never,sizeof(never)) &&
           WinHttpSendRequest(req,nullptr,0,phase?snapshot:nullptr,phase?length:0,phase?length:0,0) &&
           WinHttpReceiveResponse(req,nullptr) &&
           WinHttpQueryHeaders(req,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,nullptr,&status,&sz,nullptr)
           && status==200 && WinHttpReadData(req,answer,sizeof(answer)-1,&got)
           && !lstrcmpA(answer,phase?"OK\n":"OP13-WIFI/1\n");
        WinHttpCloseHandle(req);
    }
    if (link) WinHttpCloseHandle(link);
    WinHttpCloseHandle(h);
    return ok;
}
static void show(const WCHAR *a, const WCHAR *b, const WCHAR *c) {
    if (a) SetWindowTextW(title,a);
    if (b) SetWindowTextW(info,b);
    if (c) SetWindowTextW(result,c);
}
static const UINT doneMessage=WM_APP+1;
static void queueLine(WCHAR *line) {
    WCHAR head[92],c3[40],c4[40],credit[24];
    lstrcpyW(c3,L"--");lstrcpyW(c4,L"--");lstrcpyW(credit,L"--");
    if (queues.ce3Head>=0)wsprintfW(c3,L"%d/%d",queues.ce3Head,queues.ce3Tail);
    if (queues.ce4Head>=0)wsprintfW(c4,L"%d/%d",queues.ce4Head,queues.ce4Tail);
    if (queues.credits>=0)wsprintfW(credit,L"%d",queues.credits);
    if (queues.firstRing)wsprintfW(head,L"HTT %d　%d/%d　cr %d",queues.firstRing,
        queues.firstHead,queues.firstTail,queues.firstCredit);
    else wsprintfW(head,L"HTT %d 项",probes);
    if (queues.entries>0)wsprintfW(head+lstrlenW(head),L"　RX %d/%d",queues.filled,queues.entries);
    wsprintfW(line,L"%s\r\nCE3 %s　CE4 %s　WMI %s",head,c3,c4,credit);
}
static void finish() {
    WCHAR line[480];
    if (saved && (samples || queues.ce3Head>=0 || queues.ce4Head>=0 || queues.entries>0)) queueLine(line);
    else if (saved) wsprintfW(line,L"报告已保存到  %s",folder);
    else lstrcpyW(line,L"写入报告失败，请记录上方结果。");
    SetWindowTextW(location,line);
    if (folder[0]=='X') {
        SetWindowTextW(badge,readOnly?L"本次只读已有驱动，未加载 " LAB_TAG:L"ONEPLUS 13    /    " LAB_TAG L"    ·    X: 内存盘    ·    可用 USB 直连回传");
    } else SetWindowTextW(badge,L"ONEPLUS 13    /    " LAB_TAG L"    ·    正在回传电脑");
    PostMessageW(frame,doneMessage,0,0);
#ifdef OP13_STATION
    // A user may now join a network. Never start the legacy HTTP transfer.
    return;
#else
    for (int i=0; i<30 && IsWindow(frame); ++i) {
        if (upload()) {
            SetWindowTextW(badge,L"ONEPLUS 13    /    " LAB_TAG L"    ·    已回传电脑");
            return;
        }
        Sleep(3000);
    }
    if (IsWindow(frame) && folder[0]!='X') SetWindowTextW(badge,L"ONEPLUS 13    /    " LAB_TAG L"    ·    未连上电脑");
#endif
}
// Firmware setup, status IOCTL and the flushed text log do not progress in
// lockstep. In particular a stage-5 error can arrive before any HTT logs.
static bool finalEvidence() {
    if (startFailed) return true;
    if (!haveStatus || !haveCount) return false;
    if (st.last_err && st.stage < 4) return hadError || !!find(logBuffer,"wifi: start failed:");
    return scanLogged && (st.last_err || (st.stage>=6 && st.scans>0));
}
static bool scanSucceeded() {
    return finalEvidence() && !startFailed && !aborted && !st.last_err && st.scans>0 && st.stage>=6;

}
static DWORD startOrRead() {
    if (!isPE()) return ERROR_BAD_ENVIRONMENT;
    SC_HANDLE manager=OpenSCManagerW(nullptr,nullptr,SC_MANAGER_CONNECT|SC_MANAGER_CREATE_SERVICE);
    if (!manager) return GetLastError();
    DWORD error=0;
    SC_HANDLE svc=OpenServiceW(manager,service,SERVICE_QUERY_STATUS);
    if (svc) {
        SERVICE_STATUS status={};
        if (!QueryServiceStatus(svc,&status)) error=GetLastError();
        else if (status.dwCurrentState!=SERVICE_RUNNING) error=ERROR_SERVICE_NOT_ACTIVE;
        readOnly=true;
        fileDigest(wifiSysPath,diskHash);
    } else if (GetLastError()!=ERROR_SERVICE_DOES_NOT_EXIST) error=GetLastError();
    else {
        // Never unload, retry a previous bring-up, or start a second instance.
        SC_HANDLE old=OpenServiceW(manager,L"PianoWcn2",SERVICE_QUERY_STATUS);
        if (old) {CloseServiceHandle(old); error=ERROR_SERVICE_EXISTS;}
        else if (GetLastError()!=ERROR_SERVICE_DOES_NOT_EXIST) error=GetLastError();
        else if (exists(driverLog)) error=ERROR_ALREADY_EXISTS;
        else error=stageFiles();
        if (!error) {
            svc=CreateServiceW(manager,service,service,SERVICE_START|SERVICE_QUERY_STATUS,
                SERVICE_KERNEL_DRIVER,SERVICE_DEMAND_START,SERVICE_ERROR_NORMAL,
                L"\\SystemRoot\\System32\\drivers\\PianoWcn7860.sys",nullptr,nullptr,nullptr,nullptr,nullptr);
            if (!svc) error=GetLastError();
            else {
                save("before_start",0,0);
                if (!saved) error=ERROR_WRITE_FAULT;
                else if (!fileDigest(wifiSysPath,diskHash) || lstrcmpA(diskHash,DRIVER_HASH)) error=ERROR_CRC;
                else if (!StartServiceW(svc,0,nullptr)) error=GetLastError();
                else launched=true;
            }
        }
    }
    if (svc) CloseServiceHandle(svc);
    CloseServiceHandle(manager);
    return error;
}
static DWORD WINAPI worker(void *) {
    if (!pickOutput()) {
        show(L"请检查 U 盘是否可写",L"还未启动驱动。请留出 2 MB 空间再试。",L"请直接从解压后的 OP13 文件夹运行。");
        PostMessageW(frame,doneMessage,0,0); return 0;
    }
    show(L"正在校验驱动和固件",L"只写入 Windows PE 的 X: 内存盘。",L"正在建立诊断记录…");
    DWORD error=startOrRead();
    WCHAR detail[330];
    if (error) {
        readLog(driverLog); save("start_failed",0,error);
        wsprintfW(detail,L"Windows 错误码：%u　｜　报告内有详细记录。",error);
        const WCHAR *why = (error==ERROR_SERVICE_NOT_ACTIVE || error==ERROR_ALREADY_EXISTS ||
                           error==ERROR_SERVICE_EXISTS) ? L"已有旧驱动记录。请重新进入 PE，勿重复加载。":
            error==ERROR_CRC ? L"文件校验失败。请重新复制程序至 U 盘。" :
            error==577 ? L"系统未接受驱动签名，已停止测试。" :
            L"请保留报告，先不要运行其他驱动脚本。";
        show(L"驱动尚未启动",detail,why);
        finish(); return 0;
    }
    SetWindowTextW(title,readOnly?L"正在读取已有驱动":L"正在测试 Wi-Fi");
    if (readOnly) SetWindowTextW(badge,L"已有驱动在运行，本次只读，没有加载 " LAB_TAG);
    SetWindowTextW(location,folder[0]=='X'?L"报告暂存在 X:，重启前可用 USB 直连发送摘要。":L"请保持 U 盘连接，报告会自动保存。");
    DWORD t=0, finalAt=0;
    for (; t<=75; ++t) {
        readLog(driverLog);
        if (t>=2) queryStatus();
        wsprintfW(detail,L"已用 %u 秒　　阶段 %u　　HTT 记录 %d　　热点 %d 个",
                  t,st.stage,probes,count.count);
        SetWindowTextW(info,detail);
        SetWindowTextW(result,st.last_err && !scanLogged?L"已读到错误码，正在等待驱动写完日志…":
              firstBlock?L"检测到队列进度差异，正在收集后续日志…":
              st.stage>=4?L"正在检查扫描结果…":L"等待芯片和固件准备就绪…");
        if (t==1 || t==3 || (t%5)==0) save("collecting",t,0);
        if (!finalEvidence()) finalAt=0;
        else if (!finalAt) finalAt=t+1;
        else if (t>=finalAt+2) break;
        if (t<75) Sleep(1000);
    }
    bool seen=scanSucceeded() && count.count>0;
    bool partial=!finalEvidence();
    save(startFailed?"worker_error":partial?"partial_log":seen?"bss_seen":
         aborted?"aborted":vdevFailed&&st.last_err?"vdev_error":!scanSucceeded()?"scan_error":"no_bss",t>75?75:t,0);
    wsprintfW(detail,L"阶段 %u　　扫描 %u 次　　热点 %d 个　　错误 %d",st.stage,st.scans,count.count,st.last_err);
    WCHAR note[200];
    const WCHAR *tags[]={L"",L"refill 160",L"MAC 161",L"MAC 169",L"error 186",L"monitor 185",L"monitor 193",
                          samples?L"RXDMA 161":L"RXDMA 选环",L"RXDMA 169"};
    if (startFailed) lstrcpyW(note,L"驱动初始化异常，已保留日志。");
    else if (partial) lstrcpyW(note,L"未等到完整记录。保持在 PE，稍后重新读取。");
#ifdef OP13_STATION
    else if (seen) lstrcpyW(note,L"可查看热点，手动连接兼容的 WPA2 个人网络。");
#else
    else if (seen) lstrcpyW(note,L"已发现热点。本次只检查扫描，没有连接网络。");
#endif
    else if (aborted) lstrcpyW(note,L"固件中止了扫描，不能按无热点处理。");
    else if (vdevFailed && st.last_err) lstrcpyW(note,L"WMI 创建无线接口失败。请拍下本屏。");
    else if (firstBlock) wsprintfW(note,L"首次进度不一致：第 %d 步 · %s",firstBlock,tags[firstBlock]);
    else if (!haveStatus) lstrcpyW(note,L"驱动状态未就绪。请带回日志。");
    else wsprintfW(note,L"已记录 %d 个 HTT 检查点。",probes);
    show(startFailed?L"初始化失败":partial?L"日志还不完整":seen?L"扫描已发现热点":
        !scanSucceeded()?L"扫描未完成":L"诊断结束 · 暂未发现热点",detail,note);
    finish(); return 0;
}

static int scale=100;
static int px(int n) { return MulDiv(n,scale,100); }
static HFONT face(int n,int weight) {
    return CreateFontW(-px(n),0,0,0,weight,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,
              CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Microsoft YaHei UI");
}
static HWND label(const WCHAR *text, int y, int h, HFONT f) {
    HWND hWnd=CreateWindowExW(0,L"STATIC",text,WS_CHILD|WS_VISIBLE|SS_NOPREFIX,px(32),px(y),
                      px(550),px(h),frame,nullptr,instance,nullptr);
    SendMessageW(hWnd,WM_SETFONT,(WPARAM)f,TRUE);
    return hWnd;
}
#ifdef OP13_STATION
#include "PeAdapter.h"
#endif
#ifdef OP13_NEARBY
#include "WifiNearby.h"
#endif
static LRESULT CALLBACK windowProc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp) {
    switch (msg) {
    case WM_CTLCOLORSTATIC: {
        HDC dc=(HDC)wp; HWND item=(HWND)lp;
        SetBkColor(dc,RGB(247,249,252));
        SetTextColor(dc,item==badge?RGB(0,109,97):item==title?RGB(16,37,54):RGB(49,72,89));
        return (LRESULT)background;
    }
    case WM_COMMAND:
#ifdef OP13_NEARBY
        if (Nearby::command(LOWORD(wp)))return 0;
#endif
        if (LOWORD(wp)==1 && !active) {
            if (complete) {DestroyWindow(hwnd);return 0;}
            active=true; EnableWindow(action,FALSE); SetWindowTextW(action,L"诊断进行中");
            HANDLE h=CreateThread(nullptr,0,worker,nullptr,0,nullptr);
            if (h) CloseHandle(h);
            else {active=false; EnableWindow(action,TRUE); SetWindowTextW(action,L"重试");}
        }
        return 0;
#ifdef OP13_STATION
    case Nearby::Join::prepared: Nearby::Join::setupDone((DWORD)wp);return 0;
    case WM_TIMER:
        if(wp==Nearby::Join::timer){Nearby::Join::tick();return 0;}
        break;
#endif
#ifdef OP13_RESCAN
    case Nearby::Refresh::finished: Nearby::Refresh::completeScan((DWORD)wp);return 0;
#endif
    case WM_CLOSE:
#ifdef OP13_RESCAN
        if(Nearby::Refresh::busy)return 0;
#endif
#ifdef OP13_STATION
        if(Nearby::Join::mode!=Nearby::Join::Closed){Nearby::Join::command(40);return 0;}
#endif
#ifdef OP13_NEARBY
        if(Nearby::open){Nearby::toggle(false);return 0;}
#endif
        if (active) {MessageBoxW(hwnd,L"正在保存测试日志，请等诊断结束再关闭。",L"OP13",MB_OK);return 0;}
        DestroyWindow(hwnd);return 0;
    case doneMessage:
        active=false;complete=true;EnableWindow(action,TRUE);
        SetWindowTextW(action,L"完成并关闭");
#ifdef OP13_NEARBY
        Nearby::offer();
#endif
        SetFocus(action);return 0;
    case WM_DESTROY: PostQuitMessage(0);return 0;
    }
    return DefWindowProcW(hwnd,msg,wp,lp);
}
[[maybe_unused]] static int gui() {
    SetProcessDPIAware();
    int sw=GetSystemMetrics(SM_CXSCREEN),sh=GetSystemMetrics(SM_CYSCREEN);
#ifdef OP13_DISPLAY250
    scale=250;
    if (px(380)>sh-72) scale=(sh-72)*100/380;
#else
    scale=sh*100/590;
    if (scale>230) scale=230;
    if (scale<100) scale=100;
#endif
    if (px(620)>sw-32) scale=(sw-32)*100/620;
    background=CreateSolidBrush(RGB(247,249,252));
    fontTitle=face(29,FW_BOLD);fontBody=face(19,FW_NORMAL);fontSmall=face(16,FW_MEDIUM);
    WNDCLASSW cls={};
    cls.lpfnWndProc=windowProc;cls.hInstance=instance;
    cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);cls.hbrBackground=background;
    cls.lpszClassName=L"Op13WifiLab";
    if (!RegisterClassW(&cls)) return 1;
    DWORD style=WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU|WS_MINIMIZEBOX;
    RECT rect={0,0,px(614),px(350)};
    AdjustWindowRect(&rect,style,FALSE);
    int w=rect.right-rect.left,h=rect.bottom-rect.top;
    frame=CreateWindowExW(0,cls.lpszClassName,L"一加 13  ·  Wi-Fi 诊断",style,
                           (sw-w)/2,(sh-h)/2,w,h,nullptr,nullptr,instance,nullptr);
    if (!frame) return 2;
    badge=label(L"ONEPLUS 13    /    " LAB_TAG L"    ·    包内 " DRIVER_ID,22,28,fontSmall);
    title=label(L"测试内置 Wi-Fi",61,48,fontTitle);
#ifdef OP13_NEARBY
    info=label(L"被动扫描附近的热点，名称只在手机上显示。",124,34,fontBody);
#else
    info=label(L"插网线可自动回传，也会在本地保存报告。",124,34,fontBody);
#endif
    result=label(L"实验驱动可能引发蓝屏，请先保存其他工作。",164,35,fontBody);
#ifdef OP13_NEARBY
    location=label(L"本次启动只加载一次。再次打开只读取已有状态。",213,47,fontSmall);
#else
    location=label(L"本次启动只加载一次；再次打开只读取已有状态。",213,47,fontSmall);
#endif
    action=CreateWindowExW(0,L"BUTTON",L"开始诊断",WS_CHILD|WS_VISIBLE|WS_TABSTOP|BS_DEFPUSHBUTTON,
              px(32),px(270),px(548),px(54),frame,(HMENU)1,instance,nullptr);
    SendMessageW(action,WM_SETFONT,(WPARAM)fontBody,TRUE);
#if defined(OP13_TEST) && defined(OP13_NEARBY)
    // Exercise the real controls with the parent hidden, no radio or saved names.
    SendMessageW(frame,doneMessage,0,0);
    if(!Nearby::view || !Nearby::back || !Nearby::names[3])return 31;
#ifdef OP13_RESCAN
    if(!Nearby::Refresh::button)return 61;
    PianoWcnStatus test={};
    test.state=1;test.stage=6;test.scans=1;
    if(Nearby::Refresh::classify(test,1)!=0)return 62;
    test.scans=2;if(Nearby::Refresh::classify(test,1)!=1)return 63;
    test.last_err=-125;if(Nearby::Refresh::classify(test,1)!=-1)return 64;
    test.last_err=0;test.scans=3;if(Nearby::Refresh::classify(test,1)!=-1)return 65;
    if(Nearby::Refresh::run()!=ERROR_BAD_ENVIRONMENT)return 66;
    Nearby::Refresh::busy=true;
    Nearby::Refresh::completeScan(ERROR_BUSY);
    if(Nearby::Refresh::busy||!IsWindowEnabled(Nearby::Refresh::button))return 67;
#endif
    Nearby::toggle(true);
    if(!Nearby::open || Nearby::used!=9 || Nearby::pageCount()!=3 ||
       Nearby::items[0].dbm!=-71 || IsWindowEnabled(Nearby::prev))return 32;
    WCHAR name[40]={};
    GetWindowTextW(Nearby::names[0],name,40);
    if(lstrcmpW(name,L"OP13-LAB"))return 33;
#ifdef OP13_STATION
    const BYTE linklocal[]={169,254,17,1},home[]={192,168,5,1};
    if(PeNet::usable(linklocal)||!PeNet::usable(home)||PeNet::verified()||PeNet::install()!=ERROR_BAD_ENVIRONMENT)return 41;
    if(Nearby::items[0].canJoin || !Nearby::items[1].canJoin)return 42;
    SendMessageW(frame,WM_COMMAND,30,0);
    if(Nearby::Join::mode!=Nearby::Join::Closed)return 43;
    SendMessageW(frame,WM_COMMAND,31,0);
    if(Nearby::Join::mode!=Nearby::Join::Prompt)return 44;
    if(!(GetWindowLongW(Nearby::Join::secret,GWL_STYLE)&ES_PASSWORD))return 45;
    PianoWcnConnectReq testRequest={};
    if(Nearby::Join::pack(Nearby::items[1],L"abcd",4,testRequest))return 46;
    if(!Nearby::Join::pack(Nearby::items[1],L"模拟输入",4,testRequest)||testRequest.pass_len!=12||
       testRequest.ssid_len!=8||testRequest.has_bssid!=1||testRequest.bssid[0]!=2)return 47;
    SecureZeroMemory(&testRequest,sizeof(testRequest));
    SetWindowTextW(Nearby::Join::secret,L"short");
    SendMessageW(frame,WM_COMMAND,41,0);
    if(Nearby::Join::mode!=Nearby::Join::Prompt)return 48;
    SendMessageW(frame,WM_COMMAND,40,0);
    if(Nearby::Join::mode!=Nearby::Join::Closed || GetWindowTextLengthW(Nearby::Join::secret))return 49;
    SendMessageW(frame,WM_COMMAND,31,0);
    Nearby::Join::mode=Nearby::Join::Preparing;
    SendMessageW(frame,WM_CLOSE,0,0);
    SendMessageW(frame,Nearby::Join::prepared,0,0);
    if(Nearby::Join::mode!=Nearby::Join::Closed||!Nearby::open)return 50;
#endif
    SendMessageW(frame,WM_COMMAND,4,0);
    SendMessageW(frame,WM_COMMAND,4,0);
    if(Nearby::page!=2 || IsWindowEnabled(Nearby::next))return 34;
    SendMessageW(frame,WM_COMMAND,3,0);
    if(Nearby::page!=1 || !IsWindowEnabled(Nearby::next))return 35;
    SendMessageW(frame,WM_CLOSE,0,0);
    if(Nearby::used || Nearby::open || !IsWindow(frame) || GetWindowTextLengthW(Nearby::names[0]))return 36;
    if(find(snapshot,"OP13-LAB"))return 37;
    DestroyWindow(frame);
    return 0;
#endif
    ShowWindow(frame,SW_SHOWNORMAL); UpdateWindow(frame); SetFocus(action);
    MSG m;
    while (GetMessageW(&m,nullptr,0,0)>0) {
        if (!IsDialogMessageW(frame,&m)) {TranslateMessage(&m); DispatchMessageW(&m);}
    }
    return 0;
}

extern "C" __declspec(noreturn) void entry() {
    instance=GetModuleHandleW(nullptr);
#ifdef OP13_TEST
    if (isPE()) ExitProcess(1);
    WifiSnapshot sample={wifiSnapshotMagic,1,1,0,6,1,0,0};
    if(!snapshotValid(sample)) ExitProcess(13);
    sample.scans=0;
    if(snapshotValid(sample)) ExitProcess(14);
    for (const Entry &e:payload) if (!resourceData(e)) ExitProcess(2);
    if (!pickOutput()) ExitProcess(3);
    readLog(L"sample.bin");
    if (!hadError || !find(logBuffer,"probeA(pre-pdev)") || probes) ExitProcess(4);
    lstrcpyA(logBuffer,"htt_probe 1_refill160: rc=0 cr=2 hp=56 tp=56\n"
              "htt_probe 2a_macbuf161: rc=0 cr=1 hp=60 tp=56\n[wifi] bss PRIVATE\n");
    analyze();
    if (firstBlock!=2 || probes!=2 || hadError) ExitProcess(5);
    save("host_only_test",4,0);
    if (!saved || find(snapshot,"PRIVATE") || !find(snapshot,"first_mismatch=2")) ExitProcess(6);
    haveStatus=haveCount=true; st.stage=5; st.last_err=-11;
    readLog(L"partial.bin");
    if (probes || finalEvidence()) ExitProcess(7);
    readLog(L"complete.bin");
    if (firstBlock!=3 || probes!=3 || !finalEvidence()) ExitProcess(8);
    lstrcpyA(logBuffer,"htt_sample ring=160 sel=0 ce=4 hp=16 tp=16 initial=12 early=16 cr=2\n"
                       "htt_sample ring=169 sel=1 ce=4 hp=44 tp=20 initial=20 early=20 cr=2\n"
                       "[wifi] scan_done bss_count=0\n");
    analyze();
    if (firstBlock!=8 || probes!=2 || !samples || finalEvidence() || scanSucceeded()) ExitProcess(9);
    // First three samples from v47 on this board. The CE3/CE4 end
    // lines below exercise fixtures, including cached-tp != tp.
    lstrcpyA(logBuffer,"rx_fill ring=160 entries=512 filled=511\n"
        "htt_sample ring=160 sel=0 ce=4 hp=16 tp=16 initial=12 early=16 cr=2\n"
        "htt_sample ring=161 sel=0 ce=4 hp=20 tp=20 initial=16 early=20 cr=2\n"
        "htt_sample ring=169 sel=0 ce=4 hp=24 tp=20 initial=20 early=20 cr=2\n"
        "htt_sample ring=186 sel=0 ce=4 hp=28 tp=20 initial=20 early=20 cr=2\n"
        "stuck: ce3 src sw 15 write 16 hp 64 reap 56 cached-tp 56 tp 60\n"
        "stuck: ce4 src sw 1 write 11 hp 44 reap 0 cached-tp 24 tp 20\n"
        "stuck: wmi credits 0, mhi ee 2 state 2\nwmi command 20481 timeout\n");
    analyze();
    WCHAR diagnostic[480];queueLine(diagnostic);
    if (firstBlock!=3 || queues.firstRing!=169 || queues.firstCredit!=2 ||
        queues.ce4Tail!=20 || queues.ce3Tail!=60 || queues.credits!=0 || !vdevFailed ||
        queues.filled!=511 || queues.entries!=512 || lstrcmpW(diagnostic,
        L"HTT 169　24/20　cr 2　RX 511/512\r\nCE3 64/60　CE4 44/20　WMI 0")) ExitProcess(15);
    st.stage=6; st.last_err=0; st.scans=1; count.count=1;
    lstrcpyA(logBuffer,"wifi: scan 1 finished (aborted), 1 networks\n[wifi] scan_done bss_count=1\n");
    analyze(); if (!finalEvidence() || scanSucceeded() || queues.firstRing || queues.credits!=-1) ExitProcess(10);
    lstrcpyA(logBuffer,"wifi: scan 1 finished, 1 networks\n[wifi] scan_done bss_count=1\n");
    analyze(); if (!scanSucceeded()) ExitProcess(11);
    readOnly=true; save("readonly",3,0);
    if (!find(snapshot,"DRIVER: existing; package not loaded") ||
        !find(snapshot,"SYS_FILE: unknown") || !find(snapshot,"BUNDLE: " DRIVER_HASH)) ExitProcess(12);
#ifdef OP13_NEARBY
    PianoWcnBssInfo b={};
    b.signal_dbm=-57;b.freq_mhz=2412;
    Nearby::Item item;
    if(!Nearby::decode(b,item)||lstrcmpW(item.name,L"隐藏网络"))ExitProcess(21);
    b.ssid_len=33;if(Nearby::decode(b,item))ExitProcess(22);
    b.ssid_len=1;b.ssid[0]=0xff;
    if(!Nearby::decode(b,item)||lstrcmpW(item.name,L"名称无法显示"))ExitProcess(23);
    b.ssid_len=6;memcpy(b.ssid,"\xe6\xb5\x8b\n\0&",6);
    if(!Nearby::decode(b,item)||lstrcmpW(item.name,L"测  &"))ExitProcess(24);
    b.ssid_len=32;memset(b.ssid,'x',32);
    if(!Nearby::decode(b,item)||lstrlenW(item.name)!=32)ExitProcess(25);
    for(unsigned k=0;k<Nearby::limit;k++)if(!Nearby::append(b))ExitProcess(26);
    if(Nearby::append(b))ExitProcess(27);
    Nearby::clear();
    ExitProcess(gui());
#endif
    ExitProcess(0);
#else
    if (!isPE()) {
        MessageBoxW(nullptr,L"仅用于一加 13 的 WinPE，请在手机上运行。",L"OP13",MB_ICONINFORMATION);
        ExitProcess(1);
    }
    auto guard=CreateMutexW(nullptr,FALSE,L"Local\\Op13WifiLab-Run");
    if (!guard || GetLastError()==ERROR_ALREADY_EXISTS) {
        auto existing=FindWindowW(L"Op13WifiLab",nullptr);
        if (existing) {ShowWindow(existing,SW_RESTORE);SetForegroundWindow(existing);}
        ExitProcess(0);
    }
    ExitProcess(gui());
#endif
}

