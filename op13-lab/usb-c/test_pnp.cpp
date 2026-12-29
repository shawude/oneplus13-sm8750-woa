// A single fake controller with zero or more direct siblings. No CM imports.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cfgmgr32.h>
#define CHECK(x) do { if (!(x)) ExitProcess(__LINE__); } while (0)
extern "C" void *memset(void *p,int value,size_t n) {
    volatile BYTE *out=(BYTE*)p; while(n--) *out++=(BYTE)value; return p;
}
extern "C" void *memcpy(void *p,const void *src,size_t n) {
    volatile BYTE *out=(BYTE*)p; const BYTE *in=(const BYTE*)src; while(n--) *out++=*in++; return p;
}
#include "pnp_helpers.inl"
static WCHAR controller[MAX_DEVICE_ID_LEN]=L"ACPI\\PNP0D10\\0";
static const WCHAR instance[]=L"USBFN\\DifferentInstance\\002";
static ULONG problemStatus(const WCHAR *id) {
    CHECK(!lstrcmpW(id,instance)); return 0xC0000034;
}

static const WCHAR exact[]=L"OTHER\0usbfn\\GenericUsbFn\0";
static const WCHAR nearMiss[]=L"USBFN\\GENERICUSBFN_2\0";
struct Node {
    const WCHAR *service;
    const WCHAR *hardware;
    const WCHAR *compatible;
    ULONG flags;
    ULONG problem;
};
static Node nodes[5];
static DEVINST last=1;
static CONFIGRET locateError, statusError, childError, siblingError, idError;
enum BadProperty { Valid, WrongType, NoTerminator, OddBytes, Oversized, Denied };
static BadProperty bad;
static bool cycle;
static CONFIGRET mockLocate(DEVINST *d, WCHAR *name, ULONG flags) {
    CHECK(!flags && name==controller); *d=1; return locateError;
}
static CONFIGRET mockChild(DEVINST *d, DEVINST parent, ULONG flags) {
    CHECK(parent==1 && !flags && !lstrcmpiW(nodes[1].service,L"ufxsynopsys"));
    if(childError) return childError;
    *d=2; return last<2?CR_NO_SUCH_DEVNODE:CR_SUCCESS;
}
static CONFIGRET mockSibling(DEVINST *next, DEVINST current, ULONG flags) {
    CHECK(current>=2 && current<=last && !flags);
    if(siblingError) return siblingError;
    *next=cycle?current:current+1; return *next>last?CR_NO_SUCH_DEVNODE:CR_SUCCESS;
}
static CONFIGRET mockStatus(ULONG *flags, ULONG *problem, DEVINST d, ULONG opts) {
    CHECK(d>=1 && d<=last && !opts);
    if(d>1 && statusError)return statusError;
    *flags=nodes[d].flags; *problem=nodes[d].problem; return CR_SUCCESS;
}
static CONFIGRET mockId(DEVINST d, WCHAR *out, ULONG size, ULONG flags) {
    CHECK(d==3 && !flags && size>=ARRAYSIZE(instance));
    if(idError)return idError;
    memcpy(out,instance,sizeof(instance)); return CR_SUCCESS;
}
static CONFIGRET mockProperty(DEVINST d, ULONG property, ULONG *type, void *out, ULONG *bytes, ULONG flags) {
    CHECK(d>=1 && d<=last && !flags);
    const Node &node=nodes[d];
    const WCHAR *p=nullptr;
    if(property==CM_DRP_HARDWAREID)p=node.hardware;
    else if(property==CM_DRP_COMPATIBLEIDS)p=node.compatible;
    else if(property==CM_DRP_SERVICE)p=node.service;
    else ExitProcess(__LINE__);
    if(!p)return CR_NO_SUCH_VALUE;
    *type=property==CM_DRP_SERVICE?REG_SZ:REG_MULTI_SZ;
    ULONG len=(lstrlenW(p)+1)*sizeof(WCHAR);
    if(*type==REG_MULTI_SZ)len=p==exact?sizeof(exact):sizeof(nearMiss);
    CHECK(len<=*bytes);
    memcpy(out,p,len); *bytes=len;
    if(d==3 && property==CM_DRP_HARDWAREID){
        if(bad==WrongType)*type=REG_SZ;
        if(bad==NoTerminator)*bytes-=sizeof(WCHAR);
        if(bad==OddBytes)--*bytes;
        if(bad==Oversized){*bytes=0x20000;return CR_BUFFER_SMALL;}
        if(bad==Denied)return CR_ACCESS_DENIED;
    }
    return CR_SUCCESS;
}
#define CM_Locate_DevNodeW mockLocate
#define CM_Get_Child mockChild
#define CM_Get_Sibling mockSibling
#define CM_Get_DevNode_Status mockStatus
#define CM_Get_Device_IDW mockId
#define CM_Get_DevNode_Registry_PropertyW mockProperty
static unsigned refreshCount;
static CONFIGRET mockRefresh(DEVINST d,ULONG flags){
    CHECK(d==1&&flags==CM_REENUMERATE_ASYNCHRONOUS);++refreshCount;return CR_ACCESS_DENIED;
}
#define CM_Reenumerate_DevNode mockRefresh
#include "LinkPnp.h"

extern "C" __declspec(noreturn) void entry(){
    nodes[1]={L"USBXHCI",nullptr,nullptr,DN_STARTED,0};
    nodes[2]={L"genericusbfnOther",nearMiss,nullptr,DN_STARTED,0};
    nodes[3]={nullptr,exact,nullptr,DN_STARTED,0};
    controller[0]=L'X';
    CHECK(inspectLinkPnp().query==CR_INVALID_DEVICE_ID);
    controller[0]=L'A';
    CHECK(inspectLinkPnp().query==CR_INVALID_DATA);
    bool attempted=false;
    CONFIGRET rc=0;
    CHECK(!refreshEmptyController(inspectLinkPnp(),attempted,rc));
    nodes[1].service=L"UfxSynopsys";
    locateError=CR_NO_SUCH_DEVNODE;
    CHECK(inspectLinkPnp().query==locateError);
    locateError=0;
    auto s=inspectLinkPnp();
    CHECK(s.controllerStarted && !s.children && !s.query && !s.child);
    CHECK(refreshEmptyController(s,attempted,rc)&&attempted&&rc==CR_ACCESS_DENIED&&refreshCount==1);
    CHECK(!refreshEmptyController(s,attempted,rc));
    attempted=false;
    childError=CR_FAILURE;
    CHECK(!refreshEmptyController(inspectLinkPnp(),attempted,rc));
    childError=0;
    nodes[1].flags=DN_STARTED|DN_HAS_PROBLEM;
    CHECK(!refreshEmptyController(inspectLinkPnp(),attempted,rc));
    nodes[1].flags=0;
    CHECK(!inspectLinkPnp().controllerStarted);
    nodes[1].flags=DN_STARTED;
    last=2;
    s=inspectLinkPnp();
    CHECK(!s.child && s.children==1 && !s.query);
    CHECK(!refreshEmptyController(s,attempted,rc));
    last=3;
    s=inspectLinkPnp();
    CHECK(s.child && s.childStarted && s.children==2 && !s.childProblem && !s.query);
    CHECK(!refreshEmptyController(s,attempted,rc)&&refreshCount==1);
    nodes[3]={nullptr,nearMiss,exact,0,0};
    s=inspectLinkPnp();
    CHECK(s.child && !s.childStarted && !s.childProblem && !s.query);
    nodes[3]={L"GenericUsbFn",nullptr,nullptr,DN_HAS_PROBLEM,37};
    s=inspectLinkPnp();
    CHECK(s.child && !s.childStarted && s.childProblem==37 && s.childNt==0xC0000034 && !s.query);
    nodes[2].hardware=exact;
    s=inspectLinkPnp();
    CHECK(s.children==2 && s.childProblem==37 && !s.childStarted);
    nodes[2].hardware=nearMiss;
    idError=CR_NO_SUCH_DEVNODE;
    s=inspectLinkPnp();
    CHECK(s.childProblem==37 && !s.childNt && s.query==idError);
    idError=0;
    statusError=CR_NO_SUCH_DEVNODE;
    s=inspectLinkPnp();
    CHECK(s.child && !s.childStarted && !s.childProblem && s.query==statusError);
    statusError=0;
    nodes[3]={nullptr,exact,nullptr,DN_STARTED,0};
    for(int i=WrongType;i<=Denied;++i){
        bad=(BadProperty)i;
        s=inspectLinkPnp();
        CHECK(!s.child && s.query==(i==Denied?CR_ACCESS_DENIED:i==Oversized?CR_BUFFER_SMALL:CR_INVALID_DATA));
    }
    nodes[3].service=L"genericusbfn";
    s=inspectLinkPnp();
    CHECK(s.child && s.childStarted && s.query==CR_ACCESS_DENIED);
    bad=Valid;
    childError=CR_FAILURE;
    CHECK(inspectLinkPnp().query==childError);
    childError=0;
    siblingError=CR_ACCESS_DENIED;
    s=inspectLinkPnp();
    CHECK(s.query==siblingError && !s.child && s.children==1);
    siblingError=0;
    LinkPnp empty={};
    CHECK(!previousLinkEmpty(empty));
    empty.parent=1;empty.controllerStarted=true;
    CHECK(previousLinkEmpty(empty));
    empty.query=CR_FAILURE;CHECK(!previousLinkEmpty(empty));
    empty.query=0;empty.children=1;CHECK(!previousLinkEmpty(empty));
    empty.children=0;empty.child=true;CHECK(!previousLinkEmpty(empty));
    cycle=true;
    CHECK(inspectLinkPnp().query==CR_INVALID_NODELIST);
    ExitProcess(0);
}
