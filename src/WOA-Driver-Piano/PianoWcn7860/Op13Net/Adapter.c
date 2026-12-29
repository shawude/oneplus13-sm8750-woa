// WinPE-only Ethernet miniport. The station owns the radio and authentication.
// All exchanges with the radio run on one passive worker, never on an NDIS DPC.
#include <ntifs.h>
#include <ndis.h>
#include "Port.h"

#define OP13_TAG '31PO'
#define MAX_QUEUE 64u
#define MC_LIMIT 32u
#define FILTERS (NDIS_PACKET_TYPE_DIRECTED|NDIS_PACKET_TYPE_MULTICAST|NDIS_PACKET_TYPE_ALL_MULTICAST|NDIS_PACKET_TYPE_BROADCAST)
#define ADAPTER_STATS (NDIS_STATISTICS_XMIT_OK_SUPPORTED|NDIS_STATISTICS_RCV_OK_SUPPORTED|NDIS_STATISTICS_XMIT_ERROR_SUPPORTED|NDIS_STATISTICS_RCV_ERROR_SUPPORTED|NDIS_STATISTICS_BYTES_RCV_SUPPORTED|NDIS_STATISTICS_BYTES_XMIT_SUPPORTED|NDIS_STATISTICS_GEN_STATISTICS_SUPPORTED)
#define OBJECT(v,t,r,n) do { (v).Header.Type=(t);(v).Header.Revision=(r);(v).Header.Size=(n); } while(0)
#define UNREF(x) ((void)(x))

static NDIS_HANDLE driverHandle;
static volatile LONG claimed;
static NDIS_OID oids[]={
    OID_GEN_SUPPORTED_LIST, OID_GEN_HARDWARE_STATUS, OID_GEN_MEDIA_SUPPORTED, OID_GEN_MEDIA_IN_USE,
    OID_GEN_MAXIMUM_LOOKAHEAD, OID_GEN_CURRENT_LOOKAHEAD, OID_GEN_MAXIMUM_FRAME_SIZE,
    OID_GEN_MAXIMUM_TOTAL_SIZE, OID_GEN_LINK_SPEED, OID_GEN_LINK_STATE, OID_GEN_MEDIA_CONNECT_STATUS,
    OID_GEN_TRANSMIT_BUFFER_SPACE, OID_GEN_RECEIVE_BUFFER_SPACE, OID_GEN_TRANSMIT_BLOCK_SIZE,
    OID_GEN_RECEIVE_BLOCK_SIZE, OID_GEN_VENDOR_ID, OID_GEN_VENDOR_DESCRIPTION, OID_GEN_DRIVER_VERSION,
    OID_GEN_VENDOR_DRIVER_VERSION, OID_GEN_CURRENT_PACKET_FILTER, OID_GEN_MAC_OPTIONS,
    OID_GEN_PHYSICAL_MEDIUM, OID_GEN_STATISTICS, OID_GEN_XMIT_OK, OID_GEN_RCV_OK, OID_GEN_XMIT_ERROR,
    OID_GEN_RCV_ERROR, OID_GEN_RCV_NO_BUFFER, OID_GEN_TRANSMIT_QUEUE_LENGTH, OID_GEN_INTERRUPT_MODERATION,
    OID_802_3_PERMANENT_ADDRESS, OID_802_3_CURRENT_ADDRESS, OID_802_3_MULTICAST_LIST,
    OID_802_3_MAXIMUM_LIST_SIZE, OID_PNP_QUERY_POWER, OID_PNP_SET_POWER
};
typedef struct Adapter {
    NDIS_HANDLE handle,pool;
    HANDLE thread;
    PFILE_OBJECT file;
    PDEVICE_OBJECT radio;
    PMDL receiveMdl;
    KSPIN_LOCK lock;
    KEVENT wake,idle;
    volatile LONG enabled,stopping,powered,online;
    ULONG epoch,filter,lookahead,multicastBytes;
    UCHAR address[6],multicast[6*MC_LIMIT];
    PNET_BUFFER_LIST head,tail;
    ULONG queued;
    volatile LONG64 txPackets,rxPackets,txBytes,rxBytes,txErrors,rxErrors,noBuffer;
    Op13Frame tx,rx;
} Adapter;

DRIVER_INITIALIZE DriverEntry;
static MINIPORT_INITIALIZE Init;
static MINIPORT_HALT Halt;
static MINIPORT_UNLOAD Unload;
static MINIPORT_PAUSE Pause;
static MINIPORT_RESTART Restart;
static MINIPORT_OID_REQUEST Oid;
static MINIPORT_CANCEL_OID_REQUEST CancelOid;
static MINIPORT_SEND_NET_BUFFER_LISTS Send;
static MINIPORT_RETURN_NET_BUFFER_LISTS Return;
static MINIPORT_CANCEL_SEND Cancel;
static MINIPORT_DEVICE_PNP_EVENT_NOTIFY Pnp;
static MINIPORT_SHUTDOWN Shutdown;

static NTSTATUS Exchange(Adapter *a, ULONG code, void *in, ULONG n, void *out, ULONG m, ULONG_PTR *used) {
    KEVENT ev;
    IO_STATUS_BLOCK iosb={0};
    KeInitializeEvent(&ev,NotificationEvent,FALSE);
    if(used)*used=0;
    PIRP irp=IoBuildDeviceIoControlRequest(code,a->radio,in,n,out,m,TRUE,&ev,&iosb);
    if(!irp)return STATUS_INSUFFICIENT_RESOURCES;
    NTSTATUS status=IoCallDriver(a->radio,irp);
    if(status==STATUS_PENDING){
        KeWaitForSingleObject(&ev,Executive,KernelMode,FALSE,NULL);
        status=iosb.Status;
    }
    if(NT_SUCCESS(status)){
        if(iosb.Information>m)return STATUS_DATA_ERROR;
        if(used)*used=iosb.Information;
    }
    return status;
}

static BOOLEAN GetRadio(Adapter *a,Op13PortStatus *s) {
    ULONG_PTR n=0;
    return NT_SUCCESS(Exchange(a,OP13_PORT_QUERY,NULL,0,s,sizeof(*s),&n)) &&
           n==sizeof(*s) && s->version==Op13PortVersion && s->epoch && s->up<=1 && Op13MacValid(s->mac);
}

static void LinkState(NDIS_LINK_STATE *state,BOOLEAN up) {
    RtlZeroMemory(state,sizeof(*state));
    OBJECT((*state),NDIS_OBJECT_TYPE_DEFAULT,NDIS_LINK_STATE_REVISION_1,NDIS_SIZEOF_LINK_STATE_REVISION_1);
    state->MediaConnectState=up?MediaConnectStateConnected:MediaConnectStateDisconnected;
    state->MediaDuplexState=MediaDuplexStateUnknown;
    state->XmitLinkSpeed=state->RcvLinkSpeed=NDIS_LINK_SPEED_UNKNOWN;
    state->PauseFunctions=NdisPauseFunctionsUnsupported;
}
static void Indicate(Adapter *a,BOOLEAN up) {
    NDIS_LINK_STATE state;
    LinkState(&state,up);
    NDIS_STATUS_INDICATION note={0};
    OBJECT(note,NDIS_OBJECT_TYPE_STATUS_INDICATION,NDIS_STATUS_INDICATION_REVISION_1,
           NDIS_SIZEOF_STATUS_INDICATION_REVISION_1);
    note.SourceHandle=a->handle;
    note.StatusCode=NDIS_STATUS_LINK_STATE;
    note.StatusBuffer=&state;
    note.StatusBufferSize=sizeof(state);
    NdisMIndicateStatusEx(a->handle,&note);
}

static void Complete(Adapter *a,PNET_BUFFER_LIST list,NDIS_STATUS result,ULONG flags) {
    if(!list)return;
    for(PNET_BUFFER_LIST it=list;it;it=NET_BUFFER_LIST_NEXT_NBL(it))
        NET_BUFFER_LIST_STATUS(it)=result;
    NdisMSendNetBufferListsComplete(a->handle,list,flags);
}

static void Send(NDIS_HANDLE ctx,PNET_BUFFER_LIST chain,NDIS_PORT_NUMBER port,ULONG flags) {
    Adapter *a=ctx;
    ULONG n=0;
    PNET_BUFFER_LIST last=NULL;
    for(PNET_BUFFER_LIST it=chain;it;it=NET_BUFFER_LIST_NEXT_NBL(it)){last=it;n++;}
    if(!last)return;
    KIRQL q;
    NDIS_STATUS result=NDIS_STATUS_SUCCESS;
    KeAcquireSpinLock(&a->lock,&q);
    if(port!=NDIS_DEFAULT_PORT_NUMBER)result=NDIS_STATUS_INVALID_PORT;
    else if(!a->enabled || a->stopping)result=NDIS_STATUS_PAUSED;
    else if(!a->online || !a->powered)result=NDIS_STATUS_MEDIA_DISCONNECTED;
    else if(n>MAX_QUEUE-a->queued)result=NDIS_STATUS_RESOURCES;
    else{
        if(a->tail)NET_BUFFER_LIST_NEXT_NBL(a->tail)=chain;
        else a->head=chain;
        a->tail=last;
        a->queued+=n;
        KeSetEvent(&a->wake,IO_NO_INCREMENT,FALSE);
    }
    KeReleaseSpinLock(&a->lock,q);
    if(result!=NDIS_STATUS_SUCCESS)
        Complete(a,chain,result,(flags&NDIS_SEND_FLAGS_DISPATCH_LEVEL)?NDIS_SEND_COMPLETE_FLAGS_DISPATCH_LEVEL:0);
}

static void Cancel(NDIS_HANDLE ctx,PVOID id) {
    Adapter *a=ctx;
    PNET_BUFFER_LIST cancelled=NULL,previous=NULL;
    KIRQL q;
    KeAcquireSpinLock(&a->lock,&q);
    PNET_BUFFER_LIST it=a->head;
    while(it){
        PNET_BUFFER_LIST next=NET_BUFFER_LIST_NEXT_NBL(it);
        if(NDIS_GET_NET_BUFFER_LIST_CANCEL_ID(it)==id){
            if(previous)NET_BUFFER_LIST_NEXT_NBL(previous)=next;
            else a->head=next;
            if(a->tail==it)a->tail=previous;
            --a->queued;
            NET_BUFFER_LIST_NEXT_NBL(it)=cancelled;
            cancelled=it;
        }else previous=it;
        it=next;
    }
    KeReleaseSpinLock(&a->lock,q);
    Complete(a,cancelled,NDIS_STATUS_SEND_ABORTED,q==DISPATCH_LEVEL?NDIS_SEND_COMPLETE_FLAGS_DISPATCH_LEVEL:0);
}

static PNET_BUFFER_LIST Detach(Adapter *a) {
    PNET_BUFFER_LIST head=a->head;
    a->head=a->tail=NULL;
    a->queued=0;
    return head;
}

static void Refresh(Adapter *a) {
    Op13PortStatus s={0};
    BOOLEAN ok=GetRadio(a,&s) && Op13EqualMac(a->address,s.mac);
    BOOLEAN up=ok&&s.up&&a->powered&&a->enabled&&!a->stopping;
    KIRQL q;
    KeAcquireSpinLock(&a->lock,&q);
    BOOLEAN changed=(a->online!=up);
    PNET_BUFFER_LIST stale=(!up||s.epoch!=a->epoch)?Detach(a):NULL;
    a->online=up;
    a->epoch=ok?s.epoch:0;
    KeReleaseSpinLock(&a->lock,q);
    Complete(a,stale,NDIS_STATUS_MEDIA_DISCONNECTED,0);
    if(changed&&a->enabled&&!a->stopping)Indicate(a,up);
}

static void Transmit(Adapter *a) {
    for(unsigned turn=0;turn<32 && a->online&&a->enabled&&!a->stopping;++turn){
        KIRQL q;
        KeAcquireSpinLock(&a->lock,&q);
        PNET_BUFFER_LIST item=a->head;
        if(item){
            a->head=NET_BUFFER_LIST_NEXT_NBL(item);
            if(!a->head)a->tail=NULL;
            --a->queued;
            NET_BUFFER_LIST_NEXT_NBL(item)=NULL;
        }
        KeReleaseSpinLock(&a->lock,q);
        if(!item)return;
        PNET_BUFFER nb=NET_BUFFER_LIST_FIRST_NB(item);
        NDIS_STATUS result=nb?NDIS_STATUS_SUCCESS:NDIS_STATUS_INVALID_LENGTH;
        for(;nb;nb=NET_BUFFER_NEXT_NB(nb)){
            ULONG len=NET_BUFFER_DATA_LENGTH(nb);
            if(!a->enabled||!a->powered||a->stopping){result=NDIS_STATUS_PAUSED;break;}
            if(len<Op13EtherHeader||len>Op13FrameBytes){result=NDIS_STATUS_INVALID_LENGTH;break;}
            void *data=NdisGetDataBuffer(nb,len,a->tx.data,1,0);
            if(!data){result=NDIS_STATUS_RESOURCES;break;}
            if(data!=a->tx.data)RtlCopyMemory(a->tx.data,data,len);
            a->tx.version=Op13PortVersion;
            a->tx.epoch=a->epoch;
            a->tx.length=len;
            if(!Op13PayloadOk(a->tx.data,len)||!Op13EqualMac(a->tx.data+6,a->address)){
                result=NDIS_STATUS_NOT_SUPPORTED;break;
            }
            if(!NT_SUCCESS(Exchange(a,OP13_PORT_TX,&a->tx,sizeof(a->tx),NULL,0,NULL))){
                result=NDIS_STATUS_FAILURE;break;
            }
            InterlockedIncrement64(&a->txPackets);
            InterlockedAdd64(&a->txBytes,len);
        }
        if(result!=NDIS_STATUS_SUCCESS)InterlockedIncrement64(&a->txErrors);
        Complete(a,item,result,0);
    }
}

static BOOLEAN Wanted(Adapter *a,const UCHAR *mac){
    static const UCHAR broadcast[6]={255,255,255,255,255,255};
    BOOLEAN yes=FALSE;
    KIRQL q;
    KeAcquireSpinLock(&a->lock,&q);
    ULONG filter=a->filter;
    if(!(mac[0]&1))yes=(filter&NDIS_PACKET_TYPE_DIRECTED)&&Op13EqualMac(a->address,mac);
    else if(Op13EqualMac(mac,broadcast))yes=!!(filter&NDIS_PACKET_TYPE_BROADCAST);
    else if(filter&NDIS_PACKET_TYPE_ALL_MULTICAST)yes=TRUE;
    else if(filter&NDIS_PACKET_TYPE_MULTICAST)
        for(ULONG i=0;i<a->multicastBytes;i+=6)
            if(Op13EqualMac(a->multicast+i,mac)){yes=TRUE;break;}
    KeReleaseSpinLock(&a->lock,q);
    return yes;
}

static void Receive(Adapter *a){
    for(unsigned count=0;count<32 && a->enabled&&a->online&&a->powered&&!a->stopping;++count){
        ULONG_PTR bytes=0;
        NTSTATUS rc=Exchange(a,OP13_PORT_RX,NULL,0,&a->rx,sizeof(a->rx),&bytes);
        if(!NT_SUCCESS(rc)){
            if(rc!=STATUS_NO_MORE_ENTRIES)InterlockedIncrement64(&a->rxErrors);
            return;
        }
        if(bytes<FIELD_OFFSET(Op13Frame,data)||a->rx.version!=Op13PortVersion||
           a->rx.epoch!=a->epoch||bytes!=FIELD_OFFSET(Op13Frame,data)+a->rx.length||
           !Op13PayloadOk(a->rx.data,a->rx.length)){
            InterlockedIncrement64(&a->rxErrors);
            return;
        }
        if(!Wanted(a,a->rx.data))continue;
        PNET_BUFFER_LIST list=NdisAllocateNetBufferAndNetBufferList(
            a->pool,0,0,a->receiveMdl,0,a->rx.length);
        if(!list){InterlockedIncrement64(&a->noBuffer);return;}
        list->SourceHandle=a->handle;
        // RESOURCES means the stack has released the MDL before this call returns.
        NdisMIndicateReceiveNetBufferLists(a->handle,list,NDIS_DEFAULT_PORT_NUMBER,1,NDIS_RECEIVE_FLAGS_RESOURCES);
        NdisFreeNetBufferList(list);
        InterlockedIncrement64(&a->rxPackets);
        InterlockedAdd64(&a->rxBytes,a->rx.length);
    }
}

static void Return(NDIS_HANDLE ctx,PNET_BUFFER_LIST list,ULONG flags){
    UNREF(ctx);UNREF(list);UNREF(flags); // Only synchronous, resources-owned indications.
}

static void Worker(PVOID context){
    Adapter *a=context;
    for(;;){
        LARGE_INTEGER delay;
        KIRQL q;
        KeAcquireSpinLock(&a->lock,&q);
        if(!a->enabled || a->stopping){
            PNET_BUFFER_LIST waiting=Detach(a);
            KeReleaseSpinLock(&a->lock,q);
            Complete(a,waiting,NDIS_STATUS_PAUSED,0);
            KeSetEvent(&a->idle,IO_NO_INCREMENT,FALSE);
            if(a->stopping)break;
            KeWaitForSingleObject(&a->wake,Executive,KernelMode,FALSE,NULL);
            continue;
        }
        KeClearEvent(&a->idle);
        KeReleaseSpinLock(&a->lock,q);
        Refresh(a);
        Transmit(a);
        Receive(a);
        delay.QuadPart=a->online?-40000LL:-3000000LL;
        KeWaitForSingleObject(&a->wake,Executive,KernelMode,FALSE,&delay);
    }
    PsTerminateSystemThread(STATUS_SUCCESS);
}

static NDIS_STATUS Pause(NDIS_HANDLE ctx,PNDIS_MINIPORT_PAUSE_PARAMETERS parameters){
    UNREF(parameters);
    Adapter *a=ctx;
    KIRQL q;
    KeAcquireSpinLock(&a->lock,&q);
    a->enabled=0;
    KeReleaseSpinLock(&a->lock,q);
    KeSetEvent(&a->wake,IO_NO_INCREMENT,FALSE);
    KeWaitForSingleObject(&a->idle,Executive,KernelMode,FALSE,NULL);
    return NDIS_STATUS_SUCCESS;
}
static NDIS_STATUS Restart(NDIS_HANDLE ctx,PNDIS_MINIPORT_RESTART_PARAMETERS parameters){
    UNREF(parameters);
    Adapter *a=ctx;
    KIRQL q;
    KeAcquireSpinLock(&a->lock,&q);
    if(a->stopping){
        KeReleaseSpinLock(&a->lock,q);
        return NDIS_STATUS_FAILURE;
    }
    KeClearEvent(&a->idle);
    a->enabled=1;
    KeReleaseSpinLock(&a->lock,q);
    KeSetEvent(&a->wake,IO_NO_INCREMENT,FALSE);
    return NDIS_STATUS_SUCCESS;
}

static void Pnp(NDIS_HANDLE ctx,PNET_DEVICE_PNP_EVENT event){
    Adapter *a=ctx;
    if(event->DevicePnPEvent==NdisDevicePnPEventSurpriseRemoved){
        InterlockedExchange(&a->powered,0);
        KeSetEvent(&a->wake,IO_NO_INCREMENT,FALSE);
    }
}
static void Shutdown(NDIS_HANDLE ctx,NDIS_SHUTDOWN_ACTION action){
    // Bugcheck shutdown can be above DISPATCH_LEVEL. No waits or new I/O.
    Adapter *a=ctx;
    InterlockedExchange(&a->powered,0);
    if(action==NdisShutdownPowerOff && KeGetCurrentIrql()<=DISPATCH_LEVEL)
        KeSetEvent(&a->wake,IO_NO_INCREMENT,FALSE);
}

static void CancelOid(NDIS_HANDLE ctx,PVOID id){UNREF(ctx);UNREF(id);}

static NDIS_STATUS SetOid(Adapter *a,PNDIS_OID_REQUEST req){
    PVOID data=req->DATA.SET_INFORMATION.InformationBuffer;
    ULONG len=req->DATA.SET_INFORMATION.InformationBufferLength;
    NDIS_OID id=req->DATA.SET_INFORMATION.Oid;
    req->DATA.SET_INFORMATION.BytesRead=0;
    req->DATA.SET_INFORMATION.BytesNeeded=0;
    if(!data&&len)return NDIS_STATUS_INVALID_DATA;
    if(id==OID_802_3_MULTICAST_LIST){
        if(len%6)return NDIS_STATUS_INVALID_LENGTH;
        if(len>sizeof(a->multicast))return NDIS_STATUS_MULTICAST_FULL;
        KIRQL q;
        KeAcquireSpinLock(&a->lock,&q);
        if(len)RtlCopyMemory(a->multicast,data,len);
        a->multicastBytes=len;
        KeReleaseSpinLock(&a->lock,q);
    }else{
        if(id!=OID_GEN_CURRENT_PACKET_FILTER&&id!=OID_GEN_CURRENT_LOOKAHEAD&&id!=OID_PNP_SET_POWER)
            return NDIS_STATUS_NOT_SUPPORTED;
        if(len!=sizeof(ULONG)){
            req->DATA.SET_INFORMATION.BytesNeeded=sizeof(ULONG);
            return NDIS_STATUS_INVALID_LENGTH;
        }
        ULONG value=0;
        RtlCopyMemory(&value,data,sizeof(value));
        if(id==OID_PNP_SET_POWER){
            if(value<NdisDeviceStateD0||value>NdisDeviceStateD3)return NDIS_STATUS_INVALID_DATA;
            InterlockedExchange(&a->powered,value==NdisDeviceStateD0);
            KeSetEvent(&a->wake,IO_NO_INCREMENT,FALSE);
        }else{
            if(id==OID_GEN_CURRENT_PACKET_FILTER&&(value&~FILTERS))return NDIS_STATUS_NOT_SUPPORTED;
            if(id==OID_GEN_CURRENT_LOOKAHEAD&&value>Op13Mtu)return NDIS_STATUS_INVALID_DATA;
            KIRQL q;
            KeAcquireSpinLock(&a->lock,&q);
            if(id==OID_GEN_CURRENT_PACKET_FILTER)a->filter=value;
            else a->lookahead=value;
            KeReleaseSpinLock(&a->lock,q);
        }
    }
    req->DATA.SET_INFORMATION.BytesRead=len;
    return NDIS_STATUS_SUCCESS;
}

static NDIS_STATUS Oid(NDIS_HANDLE ctx,PNDIS_OID_REQUEST req){
    Adapter *a=ctx;
    if(req->RequestType==NdisRequestSetInformation)return SetOid(a,req);
    if(req->RequestType!=NdisRequestQueryInformation&&req->RequestType!=NdisRequestQueryStatistics)
        return NDIS_STATUS_NOT_SUPPORTED;
    NDIS_OID id=req->DATA.QUERY_INFORMATION.Oid;
    void *buffer=req->DATA.QUERY_INFORMATION.InformationBuffer;
    ULONG len=req->DATA.QUERY_INFORMATION.InformationBufferLength;
    req->DATA.QUERY_INFORMATION.BytesWritten=0;
    req->DATA.QUERY_INFORMATION.BytesNeeded=0;
    ULONG word=0,size=sizeof(word);
    const void *source=&word;
    ULONG64 total=0;
    USHORT driver=(6u<<8)|30u;
    static const char vendor[]="OP13 WinPE Network";
    NDIS_LINK_STATE link;
    NDIS_INTERRUPT_MODERATION_PARAMETERS moderation={0};
    NDIS_STATISTICS_INFO stats={0};
    UCHAR list[MC_LIMIT*6];
    KIRQL q;
    switch(id){
    case OID_GEN_SUPPORTED_LIST: source=oids;size=sizeof(oids);break;
    case OID_GEN_HARDWARE_STATUS: word=NdisHardwareStatusReady;break;
    case OID_GEN_MEDIA_SUPPORTED: case OID_GEN_MEDIA_IN_USE:word=NdisMedium802_3;break;
    case OID_GEN_PHYSICAL_MEDIUM:word=NdisPhysicalMediumUnspecified;break;
    case OID_GEN_MAXIMUM_LOOKAHEAD:case OID_GEN_MAXIMUM_FRAME_SIZE:word=Op13Mtu;break;
    case OID_GEN_CURRENT_LOOKAHEAD:word=a->lookahead;break;
    case OID_GEN_MAXIMUM_TOTAL_SIZE:case OID_GEN_TRANSMIT_BLOCK_SIZE:case OID_GEN_RECEIVE_BLOCK_SIZE:
        word=Op13FrameBytes;break;
    case OID_GEN_TRANSMIT_BUFFER_SPACE:case OID_GEN_RECEIVE_BUFFER_SPACE:word=Op13QueueLimit*Op13FrameBytes;break;
    case OID_GEN_LINK_SPEED:word=0xffffffffu;break;
    case OID_GEN_LINK_STATE:
        LinkState(&link,!!a->online);source=&link;size=link.Header.Size;break;
    case OID_GEN_MEDIA_CONNECT_STATUS:word=a->online?NdisMediaStateConnected:NdisMediaStateDisconnected;break;
    case OID_GEN_MAC_OPTIONS:word=NDIS_MAC_OPTION_NO_LOOPBACK|NDIS_MAC_OPTION_COPY_LOOKAHEAD_DATA;break;
    case OID_GEN_VENDOR_ID:word=0x00ffffffu;break;
    case OID_GEN_VENDOR_DESCRIPTION:source=vendor;size=sizeof(vendor);break;
    case OID_GEN_DRIVER_VERSION:source=&driver;size=sizeof(driver);break;
    case OID_GEN_VENDOR_DRIVER_VERSION:word=0x00010000;break;
    case OID_GEN_CURRENT_PACKET_FILTER:word=a->filter;break;
    case OID_GEN_TRANSMIT_QUEUE_LENGTH:word=a->queued;break;
    case OID_802_3_CURRENT_ADDRESS:case OID_802_3_PERMANENT_ADDRESS:source=a->address;size=6;break;
    case OID_802_3_MAXIMUM_LIST_SIZE:word=MC_LIMIT;break;
    case OID_802_3_MULTICAST_LIST:
        KeAcquireSpinLock(&a->lock,&q);
        size=a->multicastBytes;RtlCopyMemory(list,a->multicast,size);
        KeReleaseSpinLock(&a->lock,q);
        source=list;
        break;
    case OID_GEN_XMIT_OK:case OID_GEN_RCV_OK:case OID_GEN_XMIT_ERROR:case OID_GEN_RCV_ERROR:case OID_GEN_RCV_NO_BUFFER:
        total=id==OID_GEN_XMIT_OK?a->txPackets:id==OID_GEN_RCV_OK?a->rxPackets:
              id==OID_GEN_XMIT_ERROR?a->txErrors:id==OID_GEN_RCV_ERROR?a->rxErrors:a->noBuffer;
        source=&total;size=len>=8?8:4;
        req->DATA.QUERY_INFORMATION.BytesNeeded=8;
        break;
    case OID_GEN_STATISTICS:
        OBJECT(stats,NDIS_OBJECT_TYPE_DEFAULT,NDIS_STATISTICS_INFO_REVISION_1,NDIS_SIZEOF_STATISTICS_INFO_REVISION_1);
        stats.SupportedStatistics=NDIS_STATISTICS_FLAGS_VALID_BYTES_RCV|NDIS_STATISTICS_FLAGS_VALID_BYTES_XMIT|
           NDIS_STATISTICS_FLAGS_VALID_RCV_ERROR|NDIS_STATISTICS_FLAGS_VALID_XMIT_ERROR;
        stats.ifHCInOctets=a->rxBytes;stats.ifHCOutOctets=a->txBytes;
        stats.ifInErrors=a->rxErrors;stats.ifOutErrors=a->txErrors;
        source=&stats;size=stats.Header.Size;break;
    case OID_GEN_INTERRUPT_MODERATION:
        OBJECT(moderation,NDIS_OBJECT_TYPE_DEFAULT,NDIS_INTERRUPT_MODERATION_PARAMETERS_REVISION_1,
               NDIS_SIZEOF_INTERRUPT_MODERATION_PARAMETERS_REVISION_1);
        moderation.InterruptModeration=NdisInterruptModerationNotSupported;
        source=&moderation;size=moderation.Header.Size;break;
    case OID_PNP_QUERY_POWER:return NDIS_STATUS_SUCCESS;
    default:return NDIS_STATUS_NOT_SUPPORTED;
    }
    if(len<size||(!buffer&&size)){
        if(req->DATA.QUERY_INFORMATION.BytesNeeded<size)req->DATA.QUERY_INFORMATION.BytesNeeded=size;
        return NDIS_STATUS_BUFFER_TOO_SHORT;
    }
    if(size)RtlCopyMemory(buffer,source,size);
    req->DATA.QUERY_INFORMATION.BytesWritten=size;
    return NDIS_STATUS_SUCCESS;
}

static void FreeAdapter(Adapter *a){
    if(a){
        if(a->thread){
            InterlockedExchange(&a->stopping,1);
            KeSetEvent(&a->wake,IO_NO_INCREMENT,FALSE);
            ZwWaitForSingleObject(a->thread,FALSE,NULL);
            ZwClose(a->thread);
        }
        if(a->receiveMdl)IoFreeMdl(a->receiveMdl);
        if(a->pool)NdisFreeNetBufferListPool(a->pool);
        if(a->file)ObDereferenceObject(a->file);
        RtlSecureZeroMemory(a,sizeof(*a));
        NdisFreeMemory(a,sizeof(*a),0);
    }
    InterlockedExchange(&claimed,0);
}

static void Halt(NDIS_HANDLE ctx,NDIS_HALT_ACTION action){
    UNREF(action);
    FreeAdapter((Adapter*)ctx);
}

static NDIS_STATUS Attributes(Adapter *a){
    NDIS_MINIPORT_ADAPTER_REGISTRATION_ATTRIBUTES reg={0};
    OBJECT(reg,NDIS_OBJECT_TYPE_MINIPORT_ADAPTER_REGISTRATION_ATTRIBUTES,
           NDIS_MINIPORT_ADAPTER_REGISTRATION_ATTRIBUTES_REVISION_2,
           NDIS_SIZEOF_MINIPORT_ADAPTER_REGISTRATION_ATTRIBUTES_REVISION_2);
    reg.MiniportAdapterContext=a;
    reg.AttributeFlags=NDIS_MINIPORT_ATTRIBUTES_SURPRISE_REMOVE_OK;
    reg.InterfaceType=NdisInterfaceInternal;
    NDIS_STATUS result=NdisMSetMiniportAttributes(a->handle,(PNDIS_MINIPORT_ADAPTER_ATTRIBUTES)&reg);
    if(result!=NDIS_STATUS_SUCCESS)return result;
    NDIS_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES gen={0};
    OBJECT(gen,NDIS_OBJECT_TYPE_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES,
           NDIS_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES_REVISION_2,
           NDIS_SIZEOF_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES_REVISION_2);
    gen.MediaType=NdisMedium802_3;
    gen.PhysicalMediumType=NdisPhysicalMediumUnspecified;
    gen.MtuSize=Op13Mtu;
    gen.MaxXmitLinkSpeed=gen.MaxRcvLinkSpeed=NDIS_LINK_SPEED_UNKNOWN;
    gen.XmitLinkSpeed=gen.RcvLinkSpeed=NDIS_LINK_SPEED_UNKNOWN;
    gen.MediaConnectState=MediaConnectStateDisconnected;
    gen.MediaDuplexState=MediaDuplexStateUnknown;
    gen.LookaheadSize=Op13Mtu;
    gen.MacOptions=NDIS_MAC_OPTION_NO_LOOPBACK|NDIS_MAC_OPTION_COPY_LOOKAHEAD_DATA;
    gen.SupportedPacketFilters=FILTERS;
    gen.MaxMulticastListSize=MC_LIMIT;
    gen.MacAddressLength=6;
    RtlCopyMemory(gen.PermanentMacAddress,a->address,6);
    RtlCopyMemory(gen.CurrentMacAddress,a->address,6);
    gen.AccessType=NET_IF_ACCESS_BROADCAST;
    gen.DirectionType=NET_IF_DIRECTION_SENDRECEIVE;
    gen.ConnectionType=NET_IF_CONNECTION_DEDICATED;
    gen.IfType=IF_TYPE_ETHERNET_CSMACD;
    gen.IfConnectorPresent=FALSE;
    gen.SupportedStatistics=ADAPTER_STATS;
    gen.SupportedPauseFunctions=NdisPauseFunctionsUnsupported;
    gen.SupportedOidList=oids;
    gen.SupportedOidListLength=sizeof(oids);
    return NdisMSetMiniportAttributes(a->handle,(PNDIS_MINIPORT_ADAPTER_ATTRIBUTES)&gen);
}

static NDIS_STATUS Init(NDIS_HANDLE miniport, NDIS_HANDLE context,PNDIS_MINIPORT_INIT_PARAMETERS params){
    UNREF(context);UNREF(params);
    if(InterlockedCompareExchange(&claimed,1,0))return NDIS_STATUS_FAILURE;
    Adapter *a=NdisAllocateMemoryWithTagPriority(miniport,sizeof(Adapter),OP13_TAG,NormalPoolPriority);
    if(!a){InterlockedExchange(&claimed,0);return NDIS_STATUS_RESOURCES;}
    RtlZeroMemory(a,sizeof(*a));
    a->handle=miniport;
    a->powered=1;
    a->lookahead=Op13Mtu;
    KeInitializeSpinLock(&a->lock);
    KeInitializeEvent(&a->wake,SynchronizationEvent,FALSE);
    KeInitializeEvent(&a->idle,NotificationEvent,TRUE);

    UNICODE_STRING target;
    RtlInitUnicodeString(&target,L"\\Device\\PianoWcn7860");
    Op13PortStatus status={0};
    if(!NT_SUCCESS(IoGetDeviceObjectPointer(&target,FILE_READ_DATA,&a->file,&a->radio)) ||
       !GetRadio(a,&status)){
        FreeAdapter(a);return NDIS_STATUS_ADAPTER_NOT_FOUND;
    }
    RtlCopyMemory(a->address,status.mac,6);
    NDIS_STATUS rc=Attributes(a);
    if(rc!=NDIS_STATUS_SUCCESS){FreeAdapter(a);return rc;}
    NET_BUFFER_LIST_POOL_PARAMETERS pool={0};
    OBJECT(pool,NDIS_OBJECT_TYPE_DEFAULT,NET_BUFFER_LIST_POOL_PARAMETERS_REVISION_1,
           NDIS_SIZEOF_NET_BUFFER_LIST_POOL_PARAMETERS_REVISION_1);
    pool.ProtocolId=NDIS_PROTOCOL_ID_DEFAULT;
    pool.fAllocateNetBuffer=TRUE;
    pool.PoolTag=OP13_TAG;
    a->pool=NdisAllocateNetBufferListPool(miniport,&pool);
    if(!a->pool){FreeAdapter(a);return NDIS_STATUS_RESOURCES;}
    a->receiveMdl=IoAllocateMdl(a->rx.data,Op13FrameBytes,FALSE,FALSE,NULL);
    if(!a->receiveMdl){FreeAdapter(a);return NDIS_STATUS_RESOURCES;}
    MmBuildMdlForNonPagedPool(a->receiveMdl);
    OBJECT_ATTRIBUTES attrs;
    InitializeObjectAttributes(&attrs,NULL,OBJ_KERNEL_HANDLE,NULL,NULL);
    if(!NT_SUCCESS(PsCreateSystemThread(&a->thread,SYNCHRONIZE,&attrs,NULL,NULL,Worker,a))){
        a->thread=NULL;FreeAdapter(a);return NDIS_STATUS_RESOURCES;
    }
    return NDIS_STATUS_SUCCESS;
}

static void Unload(PDRIVER_OBJECT driver){
    UNREF(driver);
    NdisMDeregisterMiniportDriver(driverHandle);
    driverHandle=NULL;
}

#ifndef OP13_PORT_MODEL
NTSTATUS DriverEntry(PDRIVER_OBJECT driver,PUNICODE_STRING registry){
    NDIS_MINIPORT_DRIVER_CHARACTERISTICS c={0};
    OBJECT(c,NDIS_OBJECT_TYPE_MINIPORT_DRIVER_CHARACTERISTICS,
           NDIS_MINIPORT_DRIVER_CHARACTERISTICS_REVISION_2,NDIS_SIZEOF_MINIPORT_DRIVER_CHARACTERISTICS_REVISION_2);
    c.MajorNdisVersion=6;c.MinorNdisVersion=30;c.MajorDriverVersion=1;
    c.InitializeHandlerEx=Init;c.HaltHandlerEx=Halt;c.UnloadHandler=Unload;
    c.PauseHandler=Pause;c.RestartHandler=Restart;
    c.OidRequestHandler=Oid;c.CancelOidRequestHandler=CancelOid;
    c.SendNetBufferListsHandler=Send;c.ReturnNetBufferListsHandler=Return;c.CancelSendHandler=Cancel;
    c.DevicePnPEventNotifyHandler=Pnp;c.ShutdownHandlerEx=Shutdown;
    return NdisMRegisterMiniportDriver(driver,registry,NULL,&c,&driverHandle);
}
#endif
