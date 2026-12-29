// Compiled against the WDK only for the opt-in PE radio profile.
#include <ntddk.h>
#include "Port.h"
#include "../nw_abi.h"

static KSPIN_LOCK gate;
static Op13Port port;
static PDEVICE_OBJECT control;
static Op13Frame sending; // sole consumer is the passive radio thread
static volatile LONG initializing;
static volatile LONG installed;

static NTSTATUS RadioRequest(PDEVICE_OBJECT dev,PIRP irp) {
    NTSTATUS result=STATUS_INVALID_DEVICE_REQUEST;
    ULONG_PTR bytes=0;
    if(irp->RequestorMode!=KernelMode || dev!=control || KeGetCurrentIrql()!=PASSIVE_LEVEL){
        result=STATUS_ACCESS_DENIED;
    }else{
        PIO_STACK_LOCATION loc=IoGetCurrentIrpStackLocation(irp);
        const ULONG op=loc->Parameters.DeviceIoControl.IoControlCode;
        const ULONG in=loc->Parameters.DeviceIoControl.InputBufferLength;
        const ULONG out=loc->Parameters.DeviceIoControl.OutputBufferLength;
        void *buffer=irp->AssociatedIrp.SystemBuffer;
        if(loc->MajorFunction==IRP_MJ_INTERNAL_DEVICE_CONTROL && buffer &&
           (irp->Flags&IRP_BUFFERED_IO) && InterlockedCompareExchange(&installed,1,1)){
            KIRQL irql;
            KeAcquireSpinLock(&gate,&irql);
            if(op==OP13_PORT_QUERY && in==0 && out==sizeof(Op13PortStatus)){
                if(port.link.version==Op13PortVersion && Op13MacValid(port.link.mac)){
                    *(Op13PortStatus*)buffer=port.link;
                    result=STATUS_SUCCESS;bytes=sizeof(Op13PortStatus);
                }else result=STATUS_DEVICE_NOT_READY;
            }else if(op==OP13_PORT_TX && in==sizeof(Op13Frame) && !out){
                result=!port.link.up?STATUS_DEVICE_NOT_CONNECTED:
                       Op13AcceptTx(&port,(const Op13Frame*)buffer)?STATUS_SUCCESS:STATUS_DATA_NOT_ACCEPTED;
            }else if(op==OP13_PORT_RX && !in && out==sizeof(Op13Frame)){
                // Only release the initialized header plus the actual frame.
                Op13Frame *frame=(Op13Frame*)buffer;
                if(Op13Pop(&port.rx,&port.link,frame)){
                    result=STATUS_SUCCESS;
                    bytes=FIELD_OFFSET(Op13Frame,data)+frame->length;
                }else result=port.link.up?STATUS_NO_MORE_ENTRIES:STATUS_DEVICE_NOT_CONNECTED;
            }
            KeReleaseSpinLock(&gate,irql);
        }
    }
    irp->IoStatus.Status=result;
    irp->IoStatus.Information=bytes;
    IoCompleteRequest(irp,IO_NO_INCREMENT);
    return result;
}

void Op13RadioInstall(PDRIVER_OBJECT driver,PDEVICE_OBJECT dev){
    if(!dev || !driver || InterlockedCompareExchange(&initializing,1,0))return;
    KeInitializeSpinLock(&gate);
    control=dev;
    driver->MajorFunction[IRP_MJ_INTERNAL_DEVICE_CONTROL]=RadioRequest;
    InterlockedExchange(&installed,1);
}

void Op13RadioReceive(const uint8_t *frame,size_t bytes){
    if(!InterlockedCompareExchange(&installed,1,1)||bytes>Op13FrameBytes)return;
    KIRQL irql;
    KeAcquireSpinLock(&gate,&irql);
    Op13AcceptRx(&port,frame,(unsigned)bytes);
    KeReleaseSpinLock(&gate,irql);
}

static void PublishSnapshot(void){
    struct nw_wifi_status status;
    nw_wifi_status_get(&status);
    KIRQL irql;
    KeAcquireSpinLock(&gate,&irql);
    Op13Publish(&port,status.mac,status.state==NW_STA_UP && status.result==NW_RES_OK);
    KeReleaseSpinLock(&gate,irql);
}

// The station engine and its allocator run solely on the existing PE worker.
// No NDIS callback invokes them at DISPATCH_LEVEL.
void Op13RadioPump(void){
    if(!InterlockedCompareExchange(&installed,1,1))return;
    PublishSnapshot();
    for(unsigned n=0;n<16;++n){
        KIRQL irql;
        KeAcquireSpinLock(&gate,&irql);
        int valid=Op13Pop(&port.tx,&port.link,&sending);
        KeReleaseSpinLock(&gate,irql);
        if(!valid)break;
        int rc=nw_wifi_tx(sending.data,sending.length);
        KeAcquireSpinLock(&gate,&irql);
        if(!rc)++port.submitted;
        else ++port.txDropped;
        KeReleaseSpinLock(&gate,irql);
    }
}

void Op13RadioClose(void){
    if(!InterlockedExchange(&installed,0))return;
    KIRQL irql;
    KeAcquireSpinLock(&gate,&irql);
    Op13Publish(&port,NULL,0);
    KeReleaseSpinLock(&gate,irql);
    RtlSecureZeroMemory(&sending,sizeof(sending));
    RtlSecureZeroMemory(port.rx.slots,sizeof(port.rx.slots));
    RtlSecureZeroMemory(port.tx.slots,sizeof(port.tx.slots));
}
