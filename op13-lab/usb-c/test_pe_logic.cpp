// In-memory contract tests for Link.cpp. Built by test_pe_logic.py only.
// No registry, device setup, file, driver or hardware APIs in the test executable.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cfgmgr32.h>
#include <newdev.h>
#include <setupapi.h>
extern "C" void *memset(void *d,int c,size_t n){volatile BYTE *q=(BYTE*)d;while(n--)*q++=(BYTE)c;return d;}
extern "C" void *memcpy(void *d,const void *s,size_t n){volatile BYTE *q=(BYTE*)d;const BYTE* p=(const BYTE*)s;while(n--)*q++=*p++;return d;}
struct Payload{WORD id;const WCHAR *name;DWORD size;BYTE hash[32];};
#include "link_payload.h"
#include "constants.inl"
static bool simulatedPE=true, runningFromRAM=true, offeredRecovery=false;
static DWORD err=0;
static WCHAR ids[4096],controller[MAX_DEVICE_ID_LEN];
static WCHAR currentService[64]=L"USBXHCI";
static ULONG cmProblem=0;
static bool isTargetPE(){return simulatedPE;}
static void logline(const WCHAR*,DWORD){}
static void show(const WCHAR*,const WCHAR*,const WCHAR*){}
static bool fail(const WCHAR*,DWORD why){err=why;return false;}
static bool infOK=true,rebootRequested=false,bindFailed=false,rootHubOK=true;
static int hostRequests=0;
static bool fileOK(const WCHAR *path,const BYTE *hash){
    return infOK && !lstrcmpW(path,L"X:\\Windows\\INF\\usbxhci.inf") && hash==hostInfHash;
}
static bool mockUpdate(HWND,const WCHAR *id,const WCHAR *path,DWORD flags,BOOL *reboot){
    if(lstrcmpW(id,L"ACPI\\PNP0D10") || lstrcmpW(path,hostInf) ||
       flags!=(INSTALLFLAG_FORCE|INSTALLFLAG_NONINTERACTIVE)) ExitProcess(60);
    hostRequests++;
    *reboot=rebootRequested;
    if(!bindFailed&&!rebootRequested){lstrcpyW(currentService,L"USBXHCI");cmProblem=0;}
    return !bindFailed;
}
static void mockSleep(DWORD){}
static const WCHAR standard[]={L"ACPI\\PNP0D10\\0\0ACPI\\OP13T001\\0\0USB\\ROOT_HUB30\\4\0"};
static const WCHAR dock[]={L"ACPI\\PNP0D10\\0\0ACPI\\OP13T001\\0\0USB\\VID_1234&PID_0001\\9\0"};
static const WCHAR extra[]={L"ACPI\\PNP0D10\\0\0ACPI\\OP13T001\\0\0ACPI\\PNP0D10\\1\0"};
static const WCHAR other[]={L"ACPI\\PNP0D10\\0\0ACPI\\OTHERT01\\0\0"};
static const WCHAR disk[]={L"ACPI\\PNP0D10\\0\0ACPI\\OP13T001\\0\0USBSTOR\\DISK&TEST\\1\0"};
static const WCHAR *input=standard;
static CONFIGRET mockList(const WCHAR*,WCHAR* out,ULONG n,ULONG flags){
    if(flags!=CM_GETIDLIST_FILTER_PRESENT)ExitProcess(61);
    const WCHAR *p=input;
    while(*p)p+=lstrlenW(p)+1;
    auto len=(ULONG)(p-input+1);
    if(len>n)return CR_BUFFER_SMALL;
    memcpy(out,input,len*sizeof(WCHAR));return CR_SUCCESS;
}
static CONFIGRET mockLocate(DEVINST *d,const WCHAR *id,ULONG){
    if(!lstrcmpW(id,L"ACPI\\PNP0D10\\0"))*d=1;
    else if(!lstrcmpW(id,L"USB\\ROOT_HUB30\\4"))*d=2;
    else return CR_NO_SUCH_DEVNODE;
    return CR_SUCCESS;
}
static CONFIGRET mockStatus(ULONG *dn,ULONG *p,DEVINST d,ULONG){
    *p=d==1?cmProblem:(rootHubOK?0:10); *dn=*p?0:DN_STARTED;return CR_SUCCESS;
}
static CONFIGRET mockProp(DEVINST d,ULONG prop,ULONG *type,void *v,ULONG *n,ULONG){
    if(d!=1||prop!=CM_DRP_SERVICE)return CR_INVALID_PROPERTY;
    DWORD need=(lstrlenW(currentService)+1)*2;
    if(*n<need)return CR_BUFFER_SMALL; *type=REG_SZ;*n=need;memcpy(v,currentService,need);return CR_SUCCESS;
}
struct Node{WCHAR path[180];};
struct Value{Node* parent;WCHAR key[70];DWORD type,size;BYTE data[384];};
static Node nodes[28];
static Value values[56];
static unsigned nNodes=0,nValues=0,writes=0;
static bool denyWdf=false;
static Node *locate(HKEY h,const WCHAR *leaf,bool add=false,DWORD *why=nullptr){
    if(!leaf)return (Node*)h;
    WCHAR path[180]={};
    if(h!=HKEY_LOCAL_MACHINE){lstrcpyW(path,((Node*)h)->path);lstrcatW(path,L"\\");}
    if(lstrlenW(path)+lstrlenW(leaf)>=180)ExitProcess(62);
    lstrcatW(path,leaf);
    for(unsigned i=0;i<nNodes;i++)if(!lstrcmpiW(path,nodes[i].path)){
        if(why)*why=REG_OPENED_EXISTING_KEY;return &nodes[i];
    }
    if(!add)return nullptr;
    if(nNodes>=ARRAYSIZE(nodes))ExitProcess(63);
    lstrcpyW(nodes[nNodes].path,path);
    if(why)*why=REG_CREATED_NEW_KEY;
    return &nodes[nNodes++];
}
static Value *lookup(Node *p,const WCHAR *key){
    for(unsigned i=0;i<nValues;i++)if(values[i].parent==p&&!lstrcmpiW(values[i].key,key))return &values[i];
    return nullptr;
}
static LONG mockOpen(HKEY h,const WCHAR *path,DWORD,REGSAM rights,HKEY *out){
    if(denyWdf && (rights&KEY_CREATE_SUB_KEY))return ERROR_ACCESS_DENIED;
    *out=(HKEY)locate(h,path);return *out?ERROR_SUCCESS:ERROR_FILE_NOT_FOUND;
}
static LONG mockCreate(HKEY h,const WCHAR *path,DWORD,void*,DWORD opts,REGSAM,void*,HKEY *out,DWORD *why){
    if(opts!=REG_OPTION_VOLATILE)ExitProcess(64);
    *out=(HKEY)locate(h,path,true,why);return 0;
}
static LONG mockClose(HKEY){return 0;}
static LONG mockSet(HKEY h,const WCHAR *name,DWORD,DWORD type,const BYTE *v,DWORD len){
    if(!h||len>sizeof(Value::data)||lstrlenW(name)>=70)ExitProcess(65);
    auto *item=lookup((Node*)h,name);
    if(!item){
        if(nValues>=ARRAYSIZE(values))ExitProcess(66);
        item=values+nValues++;lstrcpyW(item->key,name);item->parent=(Node*)h;
    }
    item->type=type;item->size=len;memcpy(item->data,v,len);++writes;
    return 0;
}
static LONG mockGet(HKEY h,const WCHAR *path,const WCHAR *name,DWORD flags,DWORD*,void *data,DWORD *len){
    Node *key=locate(h,path);
    Value *v=key?lookup(key,name):nullptr;
    if(!v)return ERROR_FILE_NOT_FOUND;
    DWORD must=v->type==REG_SZ?RRF_RT_REG_SZ:v->type==REG_DWORD?RRF_RT_REG_DWORD:
               v->type==REG_MULTI_SZ?RRF_RT_REG_MULTI_SZ:RRF_RT_REG_BINARY;
    if(flags!=must)return ERROR_UNSUPPORTED_TYPE;
    if(*len<v->size)return ERROR_MORE_DATA;
    *len=v->size;memcpy(data,v->data,*len);return 0;
}
#include "logic.inl"
#define CHECK(expr) do{ if(!(expr))ExitProcess(__LINE__); }while(0)
extern "C" __declspec(noreturn) void entry(){
    locate(HKEY_LOCAL_MACHINE,L"SYSTEM\\CurrentControlSet\\Control\\Wdf\\Kmdf",true);
    CHECK(!kmdfMapping(false)&&err==ERROR_FILE_NOT_FOUND);
    simulatedPE=false;
    CHECK(!kmdfMapping(true)&&!configure()&&!writes);
    simulatedPE=true;runningFromRAM=false;
    CHECK(!kmdfMapping(true)&&!configure()&&!writes);
    runningFromRAM=true;denyWdf=true;
    CHECK(!kmdfMapping(true)&&err==ERROR_ACCESS_DENIED&&!writes);
    denyWdf=false;
    CHECK(kmdfMapping(true)&&kmdfMapping(false)&&writes==1);
    Node *k=locate(HKEY_LOCAL_MACHINE,L"SYSTEM\\CurrentControlSet\\Control\\Wdf\\Kmdf\\UFX\\Versions\\1\\1");
    CHECK(k);
    Value *service=lookup(k,L"Service");
    CHECK(service&&service->type==REG_SZ&&!lstrcmpW((WCHAR*)service->data,L"Ufx01000"));
    CHECK(kmdfMapping(true)&&writes==1);
    service->data[0]='Q';
    CHECK(!kmdfMapping(true)&&err==ERROR_INVALID_DATA&&writes==1);
    service->data[0]='U';
    CHECK(configure());
    Node *cfg=locate(HKEY_LOCAL_MACHINE,L"SYSTEM\\CurrentControlSet\\Control\\USBFN");
    CHECK(cfg&&configMatch((HKEY)cfg)&&defaultsMatch((HKEY)cfg)&&prepared());
    Node *def=locate((HKEY)cfg,L"Default"),*defCfg=locate((HKEY)cfg,L"Configurations\\Default");
    Node *named=locate((HKEY)cfg,L"Configurations\\OP13Lab");
    CHECK(def&&defCfg&&named&&def==nodes+nNodes-2&&defCfg==nodes+nNodes-1);
    CHECK(lookup(def,L"bcdDevice")&&lookup(def,L"bDeviceClass")&&
          lookup(def,L"bDeviceProtocol")&&lookup(def,L"bDeviceSubClass"));
    for(Node *key=named;;key=defCfg){
        auto list=lookup(key,L"InterfaceList");
        CHECK(list&&list->type==REG_MULTI_SZ&&list->size==sizeof(L"GENERICUSBFN\0"));
        CHECK(match(list->data,(const BYTE*)L"GENERICUSBFN\0",list->size));
        CHECK(lookup(key,L"MSOSCompatIdDescriptor")->size==40);
        if(key==defCfg)break;
    }
    unsigned start=writes;
    CHECK(configure()&&writes==start);
    auto owner=lookup(cfg,L"OP13LabPrepared");
    auto product=lookup(cfg,L"ProductString");
    CHECK(owner&&owner->size==sizeof(APP_TAG)&&product&&product->size==sizeof(L"OP13 Link " APP_TAG));
    CHECK(!lstrcmpW((WCHAR*)owner->data,L"C8"));
    owner->data[2]='7';
    CHECK(!prepared()&&!configure()&&writes==start);
    product->data[sizeof(L"OP13 Link C7")-4]='7';
    CHECK(prepared()&&configure()&&writes==start);
    owner->data[2]='6';
    CHECK(!prepared()&&!configure()&&writes==start);
    product->data[sizeof(L"OP13 Link C6")-4]='6';
    CHECK(prepared()&&configure()&&writes==start);
    owner->data[2]='5';
    CHECK(!prepared()&&!configure()&&writes==start);
    product->data[sizeof(L"OP13 Link C5")-4]='5';
    CHECK(prepared()&&configure()&&writes==start);
    // C4 already has both defaults. Verify it and reuse it without writing.
    owner->data[2]='4';
    CHECK(!prepared()&&!configure()&&writes==start);
    product->data[sizeof(L"OP13 Link C4")-4]='4';
    CHECK(prepared()&&configure()&&writes==start);
    auto names=lookup(named,L"InterfaceList");
    auto defList=lookup(defCfg,L"InterfaceList");
    defList->data[0]^=1;
    CHECK(!prepared()&&!configure()&&writes==start);
    defList->data[0]^=1;
    // Remove the two new branches to replay each earlier RAM-disk layout.
    // The already running controller must never be silently "upgraded".
    for(BYTE tag='1';tag<='3';++tag){
        nNodes-=2;nValues-=6;
        owner->data[2]=tag;
        product->data[sizeof(L"OP13 Link C4")-4]=tag;
        CHECK(!prepared()&&err==ERROR_NOT_READY&&writes==start);
        CHECK(configure()&&prepared()&&writes==start+6);
        CHECK(owner->data[2]==tag);
        start=writes;
        CHECK(configure()&&writes==start);
    }
    nNodes-=2;nValues-=6;
    locate((HKEY)cfg,L"Configurations\\Default",true);
    CHECK(!configure()&&err==ERROR_ALREADY_EXISTS&&writes==start&&!locate((HKEY)cfg,L"Default"));
    --nNodes;
    names->size-=2;
    CHECK(!configure()&&writes==start);
    names->size+=2;
    lookup(cfg,L"IncludeDefaultCfg")->data[0]=1;
    CHECK(!configure()&&writes==start);
    lookup(cfg,L"IncludeDefaultCfg")->data[0]=0;
    owner->data[2]='X';
    CHECK(!configure()&&err==ERROR_ALREADY_EXISTS&&writes==start);
    owner->data[2]='3';
    CHECK(configMatch((HKEY)cfg));
    lookup(cfg,L"idVendor")->data[0]^=1;
    CHECK(!configure()&&writes==start);
    WCHAR svc[64]={};ULONG pr=0;
    CHECK(scanPnp(true,svc,&pr)&&!lstrcmpW(svc,L"USBXHCI")&&!pr);
    input=dock;
    CHECK(!scanPnp(true,svc,&pr)&&err==ERROR_BUSY);
    CHECK(scanPnp(false,svc,&pr));
    input=extra;CHECK(!scanPnp(true,svc,&pr)&&err==ERROR_NOT_FOUND);
    input=other;CHECK(!scanPnp(true,svc,&pr)&&err==ERROR_NOT_FOUND);
    input=disk;CHECK(!scanPnp(true,svc,&pr)&&err==ERROR_BUSY);
    input=standard;
    CHECK(!restoreHost()&&!hostRequests);
    offeredRecovery=true;
    CHECK(restoreHost()&&!hostRequests);
    lstrcpyW(currentService,L"ufxsynopsys"); cmProblem=37;
    input=dock;
    CHECK(!restoreHost()&&!hostRequests);
    input=standard;infOK=false;
    CHECK(!restoreHost()&&!hostRequests);
    infOK=true;bindFailed=true;
    CHECK(!restoreHost()&&hostRequests==1);
    bindFailed=false;rebootRequested=true;
    CHECK(!restoreHost()&&hostRequests==2&&err==ERROR_SUCCESS_REBOOT_REQUIRED);
    rebootRequested=false;rootHubOK=false;
    CHECK(!restoreHost()&&hostRequests==3);
    rootHubOK=true;lstrcpyW(currentService,L"ufxsynopsys");cmProblem=37;
    CHECK(restoreHost()&&hostRequests==4&&!lstrcmpW(currentService,L"USBXHCI"));
    ExitProcess(0);
}
