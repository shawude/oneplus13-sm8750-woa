// Optional, live-only diagnostics for the OP13 PE worker. No ETL, manifest
// registration, WPP, registry change, or dependency on a trace service/tool.
#pragma once
#include <evntrace.h>
#include <evntcons.h>

namespace UfxTrace {
// GUIDs and version-0 payloads from the WEVT_TEMPLATE resources in the two
// hash-pinned ARM64 26100 drivers. Only decode known fields. In particular do
// not record pointers, payloads, per-access traces or raw register words.
static const GUID ufx={0xe98ebdbf,0x3058,0x4784,{0x85,0x21,0x47,0x86,0x0b,0x1d,0x2b,0x8e}};
static const GUID syn={0x49b12c7c,0x4bd5,0x4f93,{0xbb,0x75,0x30,0xfc,0xe7,0x39,0x60,0x0b}};
static WCHAR name[]=L"OP13-Link-" APP_TAG L"-UFX";
static struct Properties {
    EVENT_TRACE_PROPERTIES p;
    WCHAR logger[128];
} props;
static EVENT_TRACE_LOGFILEW consumer;
static CONTROLTRACE_ID session;
static PROCESSTRACE_HANDLE reader=INVALID_PROCESSTRACE_HANDLE;
static bool closeRequested;
static HANDLE thread;
static WCHAR summary[60]=L"ETW 未运行";

// Only the consumer writes report. The worker reads it after the thread exits.
// Keep startup and the most recent events even if a state starts looping.
struct Record { WCHAR text[208]; DWORD value; };
static struct Report {
    DWORD events, failures, malformed, used, processError;
    Record records[80];
    WCHAR fault[80], state[80], last[80], device[52], activity[52];
    DWORD unknown;
} report;
static Record& append(DWORD v){
    DWORD n=report.used++;
    Record &r=report.records[n<16?n:16+(n-16)%64];
    r.value=v;
    return r;
}
struct Data {
    const BYTE *p;
    ULONG n;
    template<unsigned N> bool ascii(WCHAR (&s)[N],bool basename=false){
        ULONG i=0;
        while(n){
            BYTE c=*p++;--n;
            if(!c){s[i]=0;return true;}
            if(basename&&(c=='/'||c=='\\'))i=0;
            else if(i+1<N)s[i++]=(c>=32&&c<=126)?c:'?';
        }
        return false;
    }
    bool u32(DWORD &v){
        if(n<4)return false;
        memcpy(&v,p,4);p+=4;n-=4;return true;
    }
};
static bool decode(bool isSyn,USHORT id,Data d){
    WCHAR a[64],b[90],c[72],shortName[21];
    DWORD line=0,v=0;
    if(id==(isSyn?100:101)){
        if(!d.ascii(a,true)||!d.u32(line)||!d.u32(v)||d.n)return false;
        const WCHAR *src=isSyn?L"S":L"U";
        ++report.failures;
        wsprintfW(append(v).text,L"ETW %s%u %s:%u",src,id,a,line);
        lstrcpynW(shortName,a,ARRAYSIZE(shortName));
        wsprintfW(report.fault,L"%s %s:%u %08X",src,shortName,line,v);
    }else if(isSyn){
        if(id==304){
            // Synopsys device register rundown. Decode only the standard
            // DWC3 RunStop, DevCtrlHlt and USBLnkSt bits.
            DWORD cfg,control,enabled,status;
            if(!d.u32(cfg)||!d.u32(control)||!d.u32(enabled)||!d.u32(status)||d.n)return false;
            wsprintfW(report.device,L"S304 run%u halt%u link%u",control>>31,(status>>22)&1,(status>>18)&15);
            lstrcpynW(append(0).text,report.device,52);
        }else if(id==305){
            DWORD cs,idle,power,connected,port,state;
            if(!d.u32(cs)||!d.u32(idle)||!d.u32(power)||!d.u32(connected)||
               !d.u32(port)||!d.u32(state)||d.n||connected>1)return false;
            wsprintfW(report.activity,L"S305 conn%u port%u state%u",connected,port,state);
            wsprintfW(append(power).text,L"%s power",report.activity);
        }else if(id==302||id==303){
            // ARM64 WDFDEVICE followed by Status, optional register snapshot.
            if(d.n!=(id==302?24u:12u))return false;
            d.p+=8;d.n-=8;
            if(!d.u32(v))return false;
            ++report.failures;
            const WCHAR *label=id==302?L"Charger":L"PortType";
            wsprintfW(append(v).text,L"ETW S%u %s",id,label);
            if(!report.fault[0])wsprintfW(report.fault,L"S %s %08X",label,v);
        }else{
            ++report.unknown;
            wsprintfW(append(d.n).text,L"ETW S%u bytes",id);
        }
    }else if(id==110||id==111){
        if(!d.ascii(a)||(id==110&&!d.ascii(b))||!d.ascii(c)||d.n!=8)return false;
        // The last eight bytes are a pointer. Do not read them.
        wsprintfW(append(id).text,L"ETW U%u %s %s",id,a,c);
        lstrcpynW(report.last,c,ARRAYSIZE(report.last));
    }else if(id==108||id==112||id==115||id==116){
        if(!d.ascii(a)||((id==112||id==116)&&!d.ascii(b))||(id==115&&!d.u32(v))||d.n)return false;
        wsprintfW(append(v).text,L"ETW U%u %s %s",id,a,(id==112||id==116)?b:L"");
    }else if(id==109||id==113){
        if(!d.ascii(a)||!d.ascii(b)||!d.ascii(c)||d.n)return false;
        wsprintfW(append(id).text,L"ETW U %s %s",a,c);
        if(id==109)lstrcpynW(report.state,c,ARRAYSIZE(report.state));
    }else if(id==100||id==114||id==118||id==119){
        if(!d.ascii(a)||(id!=118&&!d.u32(v))||d.n)return false;
        wsprintfW(append(v).text,L"ETW U%u %s",id,a);
        if(id==100||id==114){
            ++report.failures;
            lstrcpynW(shortName,a,ARRAYSIZE(shortName));
            if(!report.fault[0])wsprintfW(report.fault,L"U%u %s %08X",id,shortName,v);
        }else lstrcpynW(report.last,a,ARRAYSIZE(report.last));
    }else if(id==104||id==106||id==117){
        if(!d.ascii(a)||!d.ascii(b)||(id!=106&&!d.u32(v))||d.n)return false;
        wsprintfW(append(v).text,L"ETW U%u %s %s",id,a,b);
        if(id==104){
            ++report.failures;
            lstrcpynW(shortName,a,ARRAYSIZE(shortName));
            if(!report.fault[0])wsprintfW(report.fault,L"U %s %08X",shortName,v);
        }else lstrcpynW(report.last,b,ARRAYSIZE(report.last));
    }else{
        ++report.unknown;
        wsprintfW(append(d.n).text,L"ETW U%u bytes",id);
    }
    return true;
}
static void WINAPI onRecord(PEVENT_RECORD r){
    const auto &h=r->EventHeader;
    const BYTE *provider=(const BYTE*)&h.ProviderId;
    bool isSyn=match(provider,(const BYTE*)&syn,sizeof(GUID));
    if(!isSyn&&!match(provider,(const BYTE*)&ufx,sizeof(GUID)))return;
    ++report.events;
    if(h.EventDescriptor.Version!=0||!r->UserData||
       !decode(isSyn,h.EventDescriptor.Id,{(const BYTE*)r->UserData,r->UserDataLength}))
        ++report.malformed;
}
static DWORD WINAPI consume(void*){
    report.processError=ProcessTrace(&reader,1,nullptr,nullptr);
    return 0;
}
static void problem(const WCHAR *step,DWORD status){
    wsprintfW(summary,L"ETW %s %08X",step,status);
    logline(summary,status);
}
static DWORD ufxError,synError;
static void publish(){
    DWORD n=report.used;
    for(DWORD i=0;i<n;++i){
        if(i==16&&n>80){logline(L"ETW omitted",n-80);i=n-64;}
        const auto &r=report.records[i<16?i:16+(i-16)%64];
        logline(r.text,r.value);
    }
    logline(L"ETW provider events",report.events);
    logline(L"ETW errors",report.failures);
    if(report.malformed)logline(L"ETW unexpected schema",report.malformed);
    if(report.processError)logline(L"ETW ProcessTrace",report.processError);
    if(report.state[0])logline(report.state);
    if(report.fault[0])logline(report.fault);
    WCHAR line[136];
    if(report.device[0])logline(report.device);
    if(report.activity[0])logline(report.activity);
    if(report.fault[0]||report.state[0]||report.last[0]||report.device[0]||report.activity[0]){
        const WCHAR *info=report.fault[0]?report.fault:report.device[0]?report.device:
            report.activity[0]?report.activity:report.state[0]?report.state:report.last;
        wsprintfW(line,L"ETW %u/%u %s",report.events,report.failures,info);
    }else{
        DWORD error=ufxError?ufxError:synError?synError:report.processError;
        if(error){problem(ufxError?L"UFX":synError?L"Syn":L"读取",error);return;}
        wsprintfW(line,L"ETW %u 条，未解码 %u，格式异常 %u",report.events,report.unknown,report.malformed);
    }
    lstrcpynW(summary,line,ARRAYSIZE(summary));
}
} // namespace UfxTrace

static const WCHAR *ufxSummary(){return UfxTrace::summary;}
static void sampleUfxState(){
    using namespace UfxTrace;
    // Ask only our already-enabled provider for its supported rundown.
    // A missing callback is not a USB failure.
    if(session&&thread&&!synError&&!closeRequested){
        DWORD r=EnableTraceEx2(session,&syn,EVENT_CONTROL_CODE_CAPTURE_STATE,
                               TRACE_LEVEL_INFORMATION,0x81,0,500,nullptr);
        logline(L"ETW Synopsys rundown request",r);
    }
}
static void stopUfxTrace(){
    using namespace UfxTrace;
    if(!session&&!thread&&reader==INVALID_PROCESSTRACE_HANDLE)return;
    if(session){
        // Only stop a session we successfully started, always by its ID.
        props.p.Wnode.Flags=WNODE_FLAG_TRACED_GUID;
        props.p.LogFileNameOffset=0;
        DWORD e=ControlTraceW(session,nullptr,&props.p,EVENT_TRACE_CONTROL_STOP);
        if(e)logline(L"ETW stop",e);
        if(!e||e==ERROR_MORE_DATA||e==ERROR_WMI_INSTANCE_NOT_FOUND)session=0;
        if(props.p.EventsLost)logline(L"ETW events lost",props.p.EventsLost);
        if(props.p.RealTimeBuffersLost)logline(L"ETW buffers lost",props.p.RealTimeBuffersLost);
    }
    if(reader!=INVALID_PROCESSTRACE_HANDLE&&!closeRequested){
        // A real-time reader drains already queued buffers before returning.
        DWORD e=CloseTrace(reader);
        if(e&&e!=ERROR_CTX_CLOSE_PENDING)logline(L"ETW close",e);
        closeRequested=true;
    }
    // Keep the handle storage stable until ProcessTrace has returned. A second
    // stop after a timeout must only wait, never close a recycled handle.
    if(thread&&WaitForSingleObject(thread,2500)!=WAIT_OBJECT_0){
        problem(L"收尾超时",WAIT_TIMEOUT);return;
    }
    reader=INVALID_PROCESSTRACE_HANDLE;
    closeRequested=false;
    if(thread){
        CloseHandle(thread);thread=nullptr;
        publish();
    }
}
static void startUfxTrace(){
    using namespace UfxTrace;
    if(!runningFromRAM||!isTargetPE()||session||thread||reader!=INVALID_PROCESSTRACE_HANDLE)return;
    lstrcpynW(summary,L"ETW 等待数据",ARRAYSIZE(summary));
    memset(&props,0,sizeof(props));memset(&consumer,0,sizeof(consumer));memset(&report,0,sizeof(report));
    auto &p=props.p;
    p.Wnode.BufferSize=sizeof(props);p.Wnode.Flags=WNODE_FLAG_TRACED_GUID;
    p.Wnode.ClientContext=1; // QPC
    p.LoggerNameOffset=sizeof(EVENT_TRACE_PROPERTIES);
    p.BufferSize=16;p.MinimumBuffers=4;p.MaximumBuffers=12;p.FlushTimer=1;
    p.LogFileMode=EVENT_TRACE_REAL_TIME_MODE|EVENT_TRACE_NO_PER_PROCESSOR_BUFFERING;
    CONTROLTRACE_ID own=0;
    DWORD e=StartTraceW(&own,name,&p);
    if(e||!own){problem(L"启动",e?e:ERROR_INVALID_HANDLE);return;}
    session=own;
    consumer.LoggerName=name;
    consumer.ProcessTraceMode=PROCESS_TRACE_MODE_REAL_TIME|PROCESS_TRACE_MODE_EVENT_RECORD;
    consumer.EventRecordCallback=onRecord;
    reader=OpenTraceW(&consumer);
    if(reader==INVALID_PROCESSTRACE_HANDLE){problem(L"打开",GetLastError());stopUfxTrace();return;}
    thread=CreateThread(nullptr,0,consume,nullptr,0,nullptr);
    if(!thread){problem(L"线程",GetLastError());stopUfxTrace();return;}
    // Errors, debug messages, state machine, notifications. Exclude transfers,
    // register I/O and setup packet keywords, even when the link succeeds.
    ufxError=EnableTraceEx2(session,&ufx,EVENT_CONTROL_CODE_ENABLE_PROVIDER,TRACE_LEVEL_INFORMATION,0xc5,0,1500,nullptr);
    synError=EnableTraceEx2(session,&syn,EVENT_CONTROL_CODE_ENABLE_PROVIDER,TRACE_LEVEL_INFORMATION,0x81,0,1500,nullptr);
    logline(L"ETW UFX enable",ufxError);logline(L"ETW Synopsys enable",synError);
    if(ufxError&&synError)stopUfxTrace();
}
