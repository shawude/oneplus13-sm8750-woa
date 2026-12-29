// x64 offline test only. Use the real WDK layouts and actual adapter callbacks.
// Fake the OS, IRP transport and one station. Never create a device or open a network.
#include <ntifs.h>
#include <ndis.h>
#include "Port.h"
#include "../nw_abi.h"
__declspec(dllimport) void __stdcall ExitProcess(unsigned);
#define CHECK(x) do { if(!(x))ExitProcess(__LINE__); }while(0)
void *memcpy(void *d,const void *s,size_t n){
    volatile unsigned char *p=d;
    const unsigned char *q=s;
    for(size_t i=0;i<n;i++)p[i]=q[i];
    return d;
}
void *memset(void *d,int x,size_t n){
    volatile unsigned char *p=d;
    for(size_t i=0;i<n;i++)p[i]=(unsigned char)x;
    return d;
}

static int locked,transfers,up=1,completed,received,returned,changes,allocationFailure;
static ULONG sendFlags;
static NDIS_STATUS lastStatus;
static IRP irp;
static IO_STACK_LOCATION stack;
static IO_STATUS_BLOCK *completion;
static Op13Frame exchangeBuffer;
static void *copyTo;
static DEVICE_OBJECT fakeDevice;
static DRIVER_OBJECT fakeDriver;
static NET_BUFFER_LIST rxList;
static UCHAR pending[Op13FrameBytes];
static const uint8_t mac[6]={0x02,0x11,0x22,0x33,0x44,0x55};
static void CheckLock(void){CHECK(!locked);locked=1;}
static void ReleaseLock(void){CHECK(locked);locked=0;}
static void Finished(PIRP i){CHECK(!locked);*completion=i->IoStatus;}
static void ReceiveList(NDIS_HANDLE h,PNET_BUFFER_LIST list,NDIS_PORT_NUMBER p,ULONG n,ULONG flags);
static void CompleteList(NDIS_HANDLE h,PNET_BUFFER_LIST list,ULONG flags){
    CHECK(h==(PVOID)1 && !locked);
    sendFlags=flags;
    while(list){
        ++completed;
        lastStatus=NET_BUFFER_LIST_STATUS(list);
        list=NET_BUFFER_LIST_NEXT_NBL(list);
    }
}
static void StatusChange(NDIS_HANDLE h,PNDIS_STATUS_INDICATION note){
    CHECK(h==(PVOID)1 && !locked && note->StatusCode==NDIS_STATUS_LINK_STATE);
    CHECK(((PNDIS_LINK_STATE)note->StatusBuffer)->MediaConnectState==
          (up?MediaConnectStateConnected:MediaConnectStateDisconnected));
    ++changes;
}
static PIRP BuildRequest(ULONG op, PDEVICE_OBJECT dev, PVOID in,ULONG n,PVOID out,ULONG m,
                         BOOLEAN internal, PKEVENT e,PIO_STATUS_BLOCK iosb){
    CHECK(internal && !locked && dev==&fakeDevice);
    CHECK(n<=sizeof(exchangeBuffer)&&m<=sizeof(exchangeBuffer));
    irp.Flags=IRP_BUFFERED_IO;
    irp.RequestorMode=KernelMode;
    irp.AssociatedIrp.SystemBuffer=&exchangeBuffer;
    memset(&exchangeBuffer,0x55,sizeof(exchangeBuffer));
    if(n)memcpy(&exchangeBuffer,in,n);
    copyTo=out;
    stack.MajorFunction=IRP_MJ_INTERNAL_DEVICE_CONTROL;
    stack.Parameters.DeviceIoControl.IoControlCode=op;
    stack.Parameters.DeviceIoControl.InputBufferLength=n;
    stack.Parameters.DeviceIoControl.OutputBufferLength=m;
    completion=iosb;
    return &irp;
}
static NTSTATUS Call(PDEVICE_OBJECT dev,PIRP i);
static void *Fetch(PNET_BUFFER b,ULONG n,void *storage){
    CHECK(n<=Op13FrameBytes);
    if(b->DataOffset==1){memcpy(storage,pending,n);return storage;}
    if(b->DataOffset==2)return NULL;
    return pending;
}
static PNET_BUFFER_LIST Allocate(PMDL mdl,ULONG size){
    CHECK(mdl!=NULL&&size==60);
    if(allocationFailure)return NULL;
    return &rxList;
}
void nw_wifi_status_get(struct nw_wifi_status *s){
    memset(s,0,sizeof(*s));
    s->state=up?NW_STA_UP:NW_STA_IDLE;
    memcpy(s->mac,mac,6);
}
int nw_wifi_tx(const uint8_t *data,size_t size){
    CHECK(!locked&&up&&size==60&&Op13EqualMac(data+6,mac)&&data[59]==0x77);
    transfers++;
    return 0;
}
#undef KeInitializeSpinLock
#undef KeAcquireSpinLock
#undef KeReleaseSpinLock
#undef KeGetCurrentIrql
#undef KeSetEvent
#undef KeClearEvent
#undef KeInitializeEvent
#undef KeWaitForSingleObject
#undef IoGetCurrentIrpStackLocation
#undef IoCompleteRequest
#undef IoCallDriver
#undef NdisGetDataBuffer
#undef NdisMIndicateStatusEx
#undef NdisMSendNetBufferListsComplete
#undef NdisMIndicateReceiveNetBufferLists
#undef NdisAllocateNetBufferAndNetBufferList
#undef NdisFreeNetBufferList
#define KeGetCurrentIrql() PASSIVE_LEVEL
#define KeInitializeSpinLock(x) ((void)0)
#define KeAcquireSpinLock(x,y) do { *(y)=PASSIVE_LEVEL;CheckLock(); }while(0)
#define KeReleaseSpinLock(x,y) do { (void)(y);ReleaseLock(); }while(0)
#define KeInitializeEvent(a,b,c) ((void)0)
#define KeSetEvent(a,b,c) ((void)0)
#define KeClearEvent(a) ((void)0)
#define KeWaitForSingleObject(a,b,c,d,e) ((void)0)
#define IoGetCurrentIrpStackLocation(i) (&stack)
#define IoCompleteRequest(i,p) Finished(i)
#define IoCallDriver(dev,i) Call(dev,i)
#define IoBuildDeviceIoControlRequest BuildRequest
#define NdisGetDataBuffer(nb,n,out,x,y) Fetch(nb,n,out)
#define NdisMIndicateStatusEx StatusChange
#define NdisMSendNetBufferListsComplete CompleteList
#define NdisMIndicateReceiveNetBufferLists ReceiveList
#define NdisAllocateNetBufferAndNetBufferList(a,b,c,m,o,n) Allocate(m,n)
#define NdisFreeNetBufferList(a) ((void)(++returned))
#include "RadioPort.c"
#define OP13_PORT_MODEL
#include "Adapter.c"

static Adapter device;
static NTSTATUS Call(PDEVICE_OBJECT dev,PIRP i){
    CHECK(!locked && i==&irp);
    NTSTATUS rc=RadioRequest(dev,i);
    CHECK(rc==completion->Status);
    CHECK(completion->Information<=stack.Parameters.DeviceIoControl.OutputBufferLength);
    if(completion->Information)memcpy(copyTo,&exchangeBuffer,completion->Information);
    return rc;
}
static void ReceiveList(NDIS_HANDLE h,PNET_BUFFER_LIST list,NDIS_PORT_NUMBER p,ULONG n,ULONG flags){
    CHECK(!locked&&h==(PVOID)1&&p==0&&n==1&&flags==NDIS_RECEIVE_FLAGS_RESOURCES);
    CHECK(list==&rxList&&list->SourceHandle==h&&device.rx.length==60&&device.rx.data[59]==0x77);
    received++;
}
static NDIS_OID_REQUEST req;
static NDIS_STATUS Set(ULONG oid,PVOID data,ULONG length){
    req.RequestType=NdisRequestSetInformation;
    req.DATA.SET_INFORMATION.Oid=oid;
    req.DATA.SET_INFORMATION.InformationBuffer=data;
    req.DATA.SET_INFORMATION.InformationBufferLength=length;
    return Oid(&device,&req);
}
static NDIS_STATUS Query(ULONG oid,PVOID data,ULONG length){
    req.RequestType=NdisRequestQueryInformation;
    req.DATA.QUERY_INFORMATION.Oid=oid;
    req.DATA.QUERY_INFORMATION.InformationBuffer=data;
    req.DATA.QUERY_INFORMATION.InformationBufferLength=length;
    return Oid(&device,&req);
}

static NET_BUFFER_LIST packets[3];
static NET_BUFFER fragments[3];

void entry(void){
    Adapter *a=&device;
    a->handle=(PVOID)1;
    a->receiveMdl=(PMDL)1;
    a->radio=&fakeDevice;
    a->powered=1;
    memcpy(a->address,mac,6);
    Op13RadioInstall(&fakeDriver,&fakeDevice);
    CHECK(fakeDriver.MajorFunction[IRP_MJ_INTERNAL_DEVICE_CONTROL]==RadioRequest);
    Op13RadioPump();
    CHECK(!Restart(a,NULL));Refresh(a);
    CHECK(a->online&&changes==1&&a->epoch==1);
    IO_STATUS_BLOCK iosb;
    Op13PortStatus info;
    BuildRequest(OP13_PORT_QUERY,&fakeDevice,0,0,&info,sizeof(info),TRUE,NULL,&iosb);
    irp.RequestorMode=UserMode;CHECK(Call(&fakeDevice,&irp)==STATUS_ACCESS_DENIED);
    irp.RequestorMode=KernelMode;stack.MajorFunction=IRP_MJ_DEVICE_CONTROL;
    CHECK(Call(&fakeDevice,&irp)==STATUS_INVALID_DEVICE_REQUEST);
    stack.MajorFunction=IRP_MJ_INTERNAL_DEVICE_CONTROL;
    stack.Parameters.DeviceIoControl.OutputBufferLength--;CHECK(Call(&fakeDevice,&irp)==STATUS_INVALID_DEVICE_REQUEST);
    ULONG filter=NDIS_PACKET_TYPE_DIRECTED|NDIS_PACKET_TYPE_BROADCAST;
    ULONG bad=NDIS_PACKET_TYPE_PROMISCUOUS;
    CHECK(Set(OID_GEN_CURRENT_PACKET_FILTER,&filter,3)==NDIS_STATUS_INVALID_LENGTH);
    CHECK(Set(OID_GEN_CURRENT_PACKET_FILTER,&bad,4)==NDIS_STATUS_NOT_SUPPORTED);
    CHECK(Set(OID_GEN_CURRENT_PACKET_FILTER,&filter,4)==NDIS_STATUS_SUCCESS);
    CHECK(Query(OID_GEN_CURRENT_PACKET_FILTER,&bad,3)==NDIS_STATUS_BUFFER_TOO_SHORT);
    CHECK(!Query(OID_GEN_CURRENT_PACKET_FILTER,&bad,4)&&bad==filter);
    CHECK(Query(OID_802_3_CURRENT_ADDRESS,pending,5)==NDIS_STATUS_BUFFER_TOO_SHORT);
    CHECK(!Query(OID_802_3_CURRENT_ADDRESS,pending,6)&&Op13EqualMac(pending,mac));
    for(int i=0;i<3;i++){packets[i].FirstNetBuffer=&fragments[i];fragments[i].DataLength=60;}
    memcpy(pending+6,mac,6);pending[12]=8;pending[13]=0;pending[59]=0x77;
    // Two NET_BUFFERs, one requiring a contiguous copy.
    fragments[0].Next=&fragments[1];fragments[1].DataOffset=1;
    Send(a,packets,0,0);CHECK(!completed && a->queued==1);
    Transmit(a);CHECK(completed==1 && lastStatus==0 && port.tx.count==2);
    Op13RadioPump();CHECK(transfers==2&&port.submitted==2);
    fragments[0].Next=NULL;
    fragments[0].DataLength=13;Send(a,packets,0,0);Transmit(a);
    CHECK(lastStatus==NDIS_STATUS_INVALID_LENGTH&&!port.tx.count);
    fragments[0].DataLength=60;pending[12]=0x88;pending[13]=0x8e; // radio-local only
    Send(a,packets,0,0);Transmit(a);CHECK(lastStatus==NDIS_STATUS_NOT_SUPPORTED&&!port.tx.count);
    pending[12]=8;pending[13]=6;
    for(unsigned k=0;k<128;k++){Op13RadioReceive(pending,60);Receive(a);}
    CHECK(received==128 && received==returned);
    memset(pending,255,6);Op13RadioReceive(pending,60);Receive(a);CHECK(received==129);
    allocationFailure=1;Op13RadioReceive(pending,60);Receive(a);CHECK(received==129&&a->noBuffer==1);
    allocationFailure=0;
    pending[0]=1;Op13RadioReceive(pending,60);Receive(a);CHECK(received==129);
    filter|=NDIS_PACKET_TYPE_MULTICAST;
    CHECK(!Set(OID_GEN_CURRENT_PACKET_FILTER,&filter,4));
    CHECK(!Set(OID_802_3_MULTICAST_LIST,pending,6));
    Op13RadioReceive(pending,60);Receive(a);CHECK(received==130);
    pending[0]=2;Op13RadioReceive(pending,60);CHECK(!port.rx.count);
    memcpy(pending,mac,6);
    for(unsigned k=0;k<=Op13QueueLimit;k++)Op13RadioReceive(pending,60);
    CHECK(port.rxFull==1&&port.rx.count==Op13QueueLimit);
    packets[0].Next=&packets[1];packets[1].Next=&packets[2];
    NDIS_SET_NET_BUFFER_LIST_CANCEL_ID(&packets[1],(PVOID)1);
    Send(a,packets,0,0);Cancel(a,(PVOID)1);CHECK(a->queued==2&&lastStatus==NDIS_STATUS_SEND_ABORTED);
    Transmit(a);CHECK(port.tx.count==2 && !a->queued);
    Send(a,packets,0,0);
    up=0;Op13RadioPump();Refresh(a);
    CHECK(!a->online&&changes==2&&!a->queued&&!port.tx.count&&!port.rx.count);
    CHECK(port.txDropped==2&&port.rxDropped==Op13QueueLimit);
    Send(a,packets,0,NDIS_SEND_FLAGS_DISPATCH_LEVEL);
    CHECK(lastStatus==NDIS_STATUS_MEDIA_DISCONNECTED&&sendFlags==NDIS_SEND_COMPLETE_FLAGS_DISPATCH_LEVEL);
    up=1;Op13RadioPump();Refresh(a);
    CHECK(a->online&&changes==3&&transfers==2);
    CHECK(!NT_SUCCESS(Exchange(a,OP13_PORT_TX,&a->tx,sizeof(a->tx),NULL,0,NULL))); // stale generation
    Receive(a);CHECK(received==130);
    CHECK(!Pause(a,NULL));Send(a,packets,0,0);CHECK(lastStatus==NDIS_STATUS_PAUSED);
    Op13RadioClose();CHECK(!GetRadio(a,&info));
    CHECK(!locked);
    ExitProcess(0);
}
