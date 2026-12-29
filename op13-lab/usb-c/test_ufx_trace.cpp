// In-memory replay. The test runner also checks the final DLL import list.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <evntrace.h>
#include <evntcons.h>
#define APP_TAG L"C5"
extern "C" void *memcpy(void *d,const void *s,size_t n){
    auto p=(volatile BYTE*)d;auto q=(const BYTE*)s;while(n--)*p++=*q++;return d;
}
extern "C" void *memset(void *d,int c,size_t n){
    auto p=(volatile BYTE*)d;while(n--)*p++=(BYTE)c;return d;
}
static bool match(const BYTE *p,const BYTE *q,DWORD n){while(n--)if(*p++!=*q++)return false;return true;}
static bool runningFromRAM=false,pe=false;
static bool isTargetPE(){return pe;}
static unsigned starts,stops,readers,closes,enables,lines,mode,rundowns;
static void logline(const WCHAR *s,DWORD=0){if(lstrlenW(s)>220)ExitProcess(__LINE__);++lines;}
#define MUST(x) do{if(!(x))ExitProcess(__LINE__);}while(false)
static ULONG fakeStart(CONTROLTRACE_ID *id,const WCHAR*,EVENT_TRACE_PROPERTIES *p){
    ++starts;
    MUST(!p->LogFileNameOffset&&p->LogFileMode==(EVENT_TRACE_REAL_TIME_MODE|EVENT_TRACE_NO_PER_PROCESSOR_BUFFERING));
    *id=mode==1?999:17;return mode==1?ERROR_ALREADY_EXISTS:0;
}
static ULONG fakeStop(CONTROLTRACE_ID id,const WCHAR *s,EVENT_TRACE_PROPERTIES*,ULONG cmd){
    MUST(id==17&&!s&&cmd==EVENT_TRACE_CONTROL_STOP);++stops;return 0;
}
static ULONG fakeEnable(CONTROLTRACE_ID id,const GUID *g,ULONG cmd,UCHAR level,ULONGLONG mask,ULONGLONG,ULONG,void*){
    if(cmd==EVENT_CONTROL_CODE_CAPTURE_STATE){
        MUST(id==17&&g->Data1==0x49b12c7c&&mask==0x81);++rundowns;return 0;
    }
    MUST(id==17&&cmd==EVENT_CONTROL_CODE_ENABLE_PROVIDER&&level==4);
    MUST((g->Data1==0xe98ebdbf&&mask==0xc5)||(g->Data1==0x49b12c7c&&mask==0x81));
    ++enables;return mode==4?ERROR_ACCESS_DENIED:0;
}
static PROCESSTRACE_HANDLE fakeOpen(EVENT_TRACE_LOGFILEW *lf){
    MUST(lf->LoggerName&&!lf->LogFileName&&lf->EventRecordCallback);
    if(mode==2)return INVALID_PROCESSTRACE_HANDLE;
    ++readers;return 23;
}
static ULONG fakeClose(PROCESSTRACE_HANDLE id){
    MUST(id==23);++closes;return ERROR_CTX_CLOSE_PENDING;
}
static ULONG fakeProcess(PROCESSTRACE_HANDLE *id,DWORD n,void*,void*){
    MUST(*id==23&&n==1);return 0;
}
static HANDLE fakeCreate(void*,SIZE_T,LPTHREAD_START_ROUTINE f,void*,DWORD,void*){
    if(mode==3)return nullptr;
    f(nullptr);return (HANDLE)1234;
}
static DWORD fakeWait(HANDLE h,DWORD){MUST(h==(HANDLE)1234);return mode==5?WAIT_TIMEOUT:WAIT_OBJECT_0;}
static BOOL fakeHandle(HANDLE h){MUST(h==(HANDLE)1234);return TRUE;}
#define StartTraceW fakeStart
#define ControlTraceW fakeStop
#define EnableTraceEx2 fakeEnable
#define OpenTraceW fakeOpen
#define CloseTrace fakeClose
#define ProcessTrace fakeProcess
#define CreateThread fakeCreate
#define WaitForSingleObject fakeWait
#define CloseHandle fakeHandle
#include "UfxTrace.h"

static void emit(const GUID &g,USHORT id,const char *data,unsigned size,BYTE version=0){
    EVENT_RECORD r={};
    r.EventHeader.ProviderId=g;r.EventHeader.EventDescriptor.Id=id;
    r.EventHeader.EventDescriptor.Version=version;
    r.UserData=(void*)data;r.UserDataLength=(USHORT)size;
    UfxTrace::consumer.EventRecordCallback(&r);
}
extern "C" __declspec(noreturn) void entry(){
    using namespace UfxTrace;
    stopUfxTrace();startUfxTrace();runningFromRAM=true;startUfxTrace();MUST(!starts);
    pe=true;
    for(mode=1;mode<=4;mode++){
        startUfxTrace();stopUfxTrace();stopUfxTrace();
        MUST(!session&&!thread&&starts==mode&&stops==mode-1&&readers==closes);
    }
    MUST(enables==2);
    mode=5;startUfxTrace();stopUfxTrace();
    MUST(thread&&closeRequested);
    mode=0;stopUfxTrace();MUST(!thread&&readers==closes);
    startUfxTrace();startUfxTrace();
    MUST(starts==6&&enables==6);
    GUID other={};
    emit(other,100,"X",1);
    emit(ufx,101,"X",1);
    emit(ufx,104,"a\0b\0",4);
    emit(syn,100,"X",1,1);
    MUST(report.events==3&&report.malformed==3&&!report.failures);
    const char step[]="Device\0Start\0WaitForFunctions";
    for(int i=0;i<140;i++)emit(ufx,109,step,sizeof(step));
    MUST(!lstrcmpW(report.state,L"WaitForFunctions"));
    const char failed[]="x:\\dir\\init.c\0\x2a\0\0\0\x34\0\0\xc0";
    emit(ufx,101,failed,sizeof(failed)-1);
    MUST(!lstrcmpW(report.fault,L"U init.c:42 C0000034"));
    emit(syn,100,failed,sizeof(failed)-1);
    const char message[]="GetConfiguration\0Missing\0\x22\0\0\xc0";
    emit(ufx,104,message,sizeof(message)-1);
    MUST(report.failures==3&&report.used==143);
    lines=0;stopUfxTrace();stopUfxTrace();
    MUST(stops==5&&readers==closes&&lines<95&&lines>=80);
    MUST(!lstrcmpW(ufxSummary(),L"ETW 146/3 S init.c:42 C0000034"));
    sampleUfxState();MUST(!rundowns);
    startUfxTrace();sampleUfxState();MUST(rundowns==1);
    const DWORD ctrl[]={0,0x80000000,0,0x00500000};
    const DWORD power[]={0,0,1,1,2,3};
    const char event[]="Bus\0in\0BusActivation\0XXXXXXXX";
    emit(syn,304,(const char*)ctrl,sizeof(ctrl));
    emit(syn,305,(const char*)power,sizeof(power));
    emit(ufx,110,event,sizeof(event)-1);
    emit(ufx,111,event,3);
    emit(syn,304,(const char*)ctrl,sizeof(ctrl)-1);
    emit(syn,305,(const char*)power,sizeof(power)-1);
    emit(syn,301,"omit",4);
    MUST(report.events==7&&report.malformed==3&&report.unknown==1&&!report.failures);
    MUST(!lstrcmpW(report.device,L"S304 run1 halt1 link4"));
    MUST(!lstrcmpW(report.activity,L"S305 conn1 port2 state3"));
    MUST(!lstrcmpW(report.last,L"BusActivation"));
    stopUfxTrace();sampleUfxState();MUST(rundowns==1);
    MUST(!lstrcmpW(ufxSummary(),L"ETW 7/0 S304 run1 halt1 link4"));
    ExitProcess(0);
}
