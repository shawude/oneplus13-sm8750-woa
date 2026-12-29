// SPDX-License-Identifier: BSD-2-Clause
// Private ARM64 WinPE UFX upper filter for the OnePlus 13, SM8750 only.
// No device interface, I/O queue, request forwarding code or arbitrary access.
// References: Linux dwc3-qcom.c, dwc3_qcom_vbus_override_enable;
// devnotcc/nx789j-woa ui/usbc/nxucm.c, same SoC, device role only.
#include <ntddk.h>
// Clang puts the const WDF type record in a second, read-only .data by
// default. Give it an ordinary read-only subsection instead (LNK4078).
#define WDF_TYPE_DEFAULT_SECTION_NAME ".rdata$OP13CTX"
#include <wdf.h>
#include "SessionState.h"

static unsigned Op13Read(void *io,unsigned offset) {
    return READ_REGISTER_ULONG((volatile ULONG *)((UCHAR *)io+offset));
}
static void Op13Write(void *io,unsigned offset,unsigned value) {
    WRITE_REGISTER_ULONG((volatile ULONG *)((UCHAR *)io+offset),value);
}
#include "SessionSignal.h"

typedef struct {
    WDFTIMER Timer;
    WDFWAITLOCK Lock;
    WDFKEY Key;
    PVOID Base;
    OP13_SIGNAL Signal;
    ULONG Last;
    BOOLEAN D0,Removed;
} SESSION;
WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(SESSION,Session)

DRIVER_INITIALIZE DriverEntry;
EVT_WDF_DRIVER_DEVICE_ADD Add;
EVT_WDF_DEVICE_PREPARE_HARDWARE Prepare;
EVT_WDF_DEVICE_RELEASE_HARDWARE Release;
EVT_WDF_DEVICE_D0_ENTRY Enter;
EVT_WDF_DEVICE_D0_EXIT Leave;
EVT_WDF_DEVICE_SURPRISE_REMOVAL Removed;
EVT_WDF_TIMER Poll;

static void Publish(SESSION *s,ULONG state) {
    UNICODE_STRING name;RtlInitUnicodeString(&name,L"State");
    if(s->Key && s->Last!=state && NT_SUCCESS(WdfRegistryAssignULong(s->Key,&name,state)))
        s->Last=state;
}
static ULONGLONG Requested(SESSION *s) {
    UNICODE_STRING name;RtlInitUnicodeString(&name,L"ConnectedAt");
    ULONG bytes=0,type=0;
    ULONGLONG stamp=0;
    if(!s->Key || !NT_SUCCESS(WdfRegistryQueryValue(s->Key,&name,sizeof(stamp),
          &stamp,&bytes,&type)) || type!=REG_QWORD || bytes!=sizeof(stamp))return 0;
    return stamp;
}
static BOOLEAN InLab(SESSION *s) {
    UNICODE_STRING touch;RtlInitUnicodeString(&touch,L"\\Registry\\Machine\\SYSTEM\\CurrentControlSet\\Enum\\ACPI\\OP13T001");
    UNICODE_STRING path;RtlInitUnicodeString(&path,L"\\Registry\\Machine\\" OP13_SESSION_KEY);
    UNICODE_STRING magic;RtlInitUnicodeString(&magic,L"Board");
    WDFKEY check;
    ULONG value=0;
    if(!NT_SUCCESS(WdfRegistryOpenKey(NULL,&touch,KEY_QUERY_VALUE,WDF_NO_OBJECT_ATTRIBUTES,&check)))
        return FALSE;
    WdfRegistryClose(check);
    if(!NT_SUCCESS(WdfRegistryOpenKey(NULL,&path,KEY_QUERY_VALUE|KEY_SET_VALUE,
                                      WDF_NO_OBJECT_ATTRIBUTES,&s->Key)))return FALSE;
    if(!NT_SUCCESS(WdfRegistryQueryULong(s->Key,&magic,&value)) || value!=OP13_SESSION_MAGIC){
        WdfRegistryClose(s->Key);s->Key=NULL;
        return FALSE;
    }
    return TRUE;
}

NTSTATUS Prepare(WDFDEVICE dev,WDFCMRESLIST raw,WDFCMRESLIST translated) {
    SESSION *s=Session(dev);
    UNREFERENCED_PARAMETER(raw);
    // An unrecognized resource list leaves the Microsoft driver untouched.
    s->Removed=FALSE;s->Last=0;
    RtlZeroMemory(&s->Signal,sizeof(s->Signal));
    if(!InLab(s))return STATUS_SUCCESS;
    PHYSICAL_ADDRESS start={0};
    ULONG memories=0;
    for(ULONG i=0;i<WdfCmResourceListGetCount(translated);i++){
        PCM_PARTIAL_RESOURCE_DESCRIPTOR r=WdfCmResourceListGetDescriptor(translated,i);
        if(r && r->Type==CmResourceTypeMemory){
            ++memories;
            if(Op13ControllerRange(r->u.Memory.Start.QuadPart,r->u.Memory.Length))
                start=r->u.Memory.Start;
        }
    }
    if(memories==1 && start.QuadPart==OP13_DWC_BASE)
        s->Base=MmMapIoSpaceEx(start,OP13_DWC_SIZE,PAGE_READWRITE|PAGE_NOCACHE);
    Publish(s,s->Base?SignalIdle:SignalNoResource);
    return STATUS_SUCCESS;
}
VOID Poll(WDFTIMER timer) {
    SESSION *s=Session((WDFDEVICE)WdfTimerGetParentObject(timer));
    WdfWaitLockAcquire(s->Lock,NULL);
    if(s->D0 && !s->Removed && s->Base){
        ULONGLONG stamp=Requested(s);
        unsigned r=Op13Tick(&s->Signal,s->Base,KeQueryInterruptTime()/10000ull,stamp);
        Publish(s,r);
        WdfTimerStart(timer,WDF_REL_TIMEOUT_IN_MS(150));
    }
    WdfWaitLockRelease(s->Lock);
}
NTSTATUS Enter(WDFDEVICE dev,WDF_POWER_DEVICE_STATE old) {
    SESSION *s=Session(dev);
    UNREFERENCED_PARAMETER(old);
    WdfWaitLockAcquire(s->Lock,NULL);
    if(!s->Removed && s->Base && s->Key){
        s->D0=TRUE;
        WdfTimerStart(s->Timer,WDF_REL_TIMEOUT_IN_MS(100));
    }
    WdfWaitLockRelease(s->Lock);
    return STATUS_SUCCESS;
}
VOID Removed(WDFDEVICE dev) {
    SESSION *s=Session(dev);
    WdfWaitLockAcquire(s->Lock,NULL);
    s->Removed=TRUE;s->D0=FALSE;
    WdfWaitLockRelease(s->Lock);
    WdfTimerStop(s->Timer,TRUE);
}
NTSTATUS Leave(WDFDEVICE dev,WDF_POWER_DEVICE_STATE next) {
    SESSION *s=Session(dev);
    UNREFERENCED_PARAMETER(next);
    WdfWaitLockAcquire(s->Lock,NULL);
    s->D0=FALSE;
    if(!s->Removed && s->Base){
        unsigned r=Op13Release(&s->Signal,s->Base);
        Publish(s,r==SignalRestoreError?r:SignalPowerDown);
    }
    WdfWaitLockRelease(s->Lock);
    WdfTimerStop(s->Timer,TRUE);
    return STATUS_SUCCESS;
}
NTSTATUS Release(WDFDEVICE dev,WDFCMRESLIST translated) {
    SESSION *s=Session(dev);
    UNREFERENCED_PARAMETER(translated);
    WdfWaitLockAcquire(s->Lock,NULL);
    s->D0=FALSE;
    WdfWaitLockRelease(s->Lock);
    WdfTimerStop(s->Timer,TRUE);
    if(s->Base){MmUnmapIoSpace(s->Base,OP13_DWC_SIZE);s->Base=NULL;}
    if(s->Key){WdfRegistryClose(s->Key);s->Key=NULL;}
    return STATUS_SUCCESS;
}
NTSTATUS Add(WDFDRIVER driver,PWDFDEVICE_INIT init) {
    UNREFERENCED_PARAMETER(driver);
    WDF_PNPPOWER_EVENT_CALLBACKS cb;
    WDF_OBJECT_ATTRIBUTES attr;
    WDFDEVICE dev;
    WDF_TIMER_CONFIG timer;
    NTSTATUS status;
    WdfFdoInitSetFilter(init);
    WDF_PNPPOWER_EVENT_CALLBACKS_INIT(&cb);
    cb.EvtDevicePrepareHardware=Prepare;cb.EvtDeviceReleaseHardware=Release;
    cb.EvtDeviceD0Entry=Enter;cb.EvtDeviceD0Exit=Leave;
    cb.EvtDeviceSurpriseRemoval=Removed;
    WdfDeviceInitSetPnpPowerEventCallbacks(init,&cb);
    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&attr,SESSION);
    status=WdfDeviceCreate(&init,&attr,&dev);
    if(!NT_SUCCESS(status))return status;
    WDF_OBJECT_ATTRIBUTES_INIT(&attr);
    attr.ParentObject=dev;
    status=WdfWaitLockCreate(&attr,&Session(dev)->Lock);
    if(!NT_SUCCESS(status))return status;
    WDF_TIMER_CONFIG_INIT(&timer,Poll);
    timer.AutomaticSerialization=FALSE;
    attr.ExecutionLevel=WdfExecutionLevelPassive;
    return WdfTimerCreate(&timer,&attr,&Session(dev)->Timer);
}
NTSTATUS DriverEntry(PDRIVER_OBJECT object,PUNICODE_STRING path) {
    WDF_DRIVER_CONFIG config;
    WDF_DRIVER_CONFIG_INIT(&config,Add);
    return WdfDriverCreate(object,path,WDF_NO_OBJECT_ATTRIBUTES,&config,WDF_NO_HANDLE);
}
