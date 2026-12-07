/* SPDX-License-Identifier: GPL-2.0-only */
#include "nx_touch.h"

/* Best-effort diagnostics at PASSIVE_LEVEL; never change hardware outcomes.
 * PE can read these values even when PnP reports only a generic Code 10. */
void
NxDiagValue(_In_ NxDeviceContext *Context, _In_ PCWSTR Name, _In_ ULONG Value)
{
    UNREFERENCED_PARAMETER(Context);
    UNREFERENCED_PARAMETER(Name);
    UNREFERENCED_PARAMETER(Value);
}

void
NxDiagStage(_In_ NxDeviceContext *Context, _In_ ULONG Stage, _In_ NTSTATUS Status)
{
    UNREFERENCED_PARAMETER(Context);
    UNREFERENCED_PARAMETER(Stage);
    UNREFERENCED_PARAMETER(Status);
}

static void
NxReadDeviceSettings(_In_ WDFDEVICE Device, _Inout_ NxDeviceContext *Context)
{
    WDFKEY key;
    UNICODE_STRING name;
    ULONG value;

    Context->ProgramTlmm = FALSE;
    Context->GeniClockSelect = 0u;
    Context->GeniClockDivider = 2u;
    Context->SelfTestEnabled = FALSE;

    if (!NT_SUCCESS(WdfDeviceOpenRegistryKey(Device,
                                              PLUGPLAY_REGKEY_DEVICE,
                                              KEY_READ,
                                              WDF_NO_OBJECT_ATTRIBUTES,
                                              &key))) {
        return;
    }

    RtlInitUnicodeString(&name, L"SelfTest");
    if (NT_SUCCESS(WdfRegistryQueryULong(key, &name, &value))) {
        Context->SelfTestEnabled = value != 0u;
    }
    RtlInitUnicodeString(&name, L"ProgramTlmm");
    if (NT_SUCCESS(WdfRegistryQueryULong(key, &name, &value))) {
        Context->ProgramTlmm = value != 0u;
    }
    RtlInitUnicodeString(&name, L"PollingMode");
    if (NT_SUCCESS(WdfRegistryQueryULong(key, &name, &value))) {
        Context->PollingMode = value == 1u;
    }
    RtlInitUnicodeString(&name, L"GeniClockSelect");
    if (NT_SUCCESS(WdfRegistryQueryULong(key, &name, &value)) && value <= 7u) {
        Context->GeniClockSelect = value;
    }
    RtlInitUnicodeString(&name, L"GeniClockDivider");
    if (NT_SUCCESS(WdfRegistryQueryULong(key, &name, &value)) &&
        value >= 1u && value <= 0xFFFu) {
        Context->GeniClockDivider = value;
    }
    WdfRegistryClose(key);
}

static NTSTATUS
NxCreateDeviceObjects(_In_ WDFDEVICE Device, _Inout_ NxDeviceContext *Context)
{
    WDF_OBJECT_ATTRIBUTES attributes;
    WDF_INTERRUPT_CONFIG interrupt_config;
    WDF_TIMER_CONFIG timer_config;
    NTSTATUS status;

    WDF_OBJECT_ATTRIBUTES_INIT(&attributes);
    attributes.ParentObject = Device;

    status = WdfWaitLockCreate(&attributes, &Context->IoLock);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    status = WdfSpinLockCreate(&attributes, &Context->StateLock);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    /* Expose \\.\Op13Touch for user-mode Op13TouchAgent.exe */
    {
        DECLARE_CONST_UNICODE_STRING(sym_name, L"\\DosDevices\\Op13Touch");
        WDF_IO_QUEUE_CONFIG queue_config;

        status = WdfDeviceCreateSymbolicLink(Device, &sym_name);
        if (!NT_SUCCESS(status)) {
            return status;
        }
        WDF_IO_QUEUE_CONFIG_INIT_DEFAULT_QUEUE(&queue_config, WdfIoQueueDispatchParallel);
        queue_config.EvtIoRead = NxEvtIoRead;
        status = WdfIoQueueCreate(Device, &queue_config, WDF_NO_OBJECT_ATTRIBUTES, WDF_NO_HANDLE);
        if (!NT_SUCCESS(status)) {
            return status;
        }
    }

    status = WdfIoTargetCreate(Device, &attributes, &Context->SpbTarget);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    /* Synthetic HID self-test timer: independent proof that VHF -> HIDClass ->
     * Win32k input delivery works, with the touch controller out of the loop. */
    {
        WDF_OBJECT_ATTRIBUTES timer_attributes;
        WDF_TIMER_CONFIG self_test_config;

        WDF_OBJECT_ATTRIBUTES_INIT(&timer_attributes);
        timer_attributes.ParentObject = Device;
        timer_attributes.ExecutionLevel = WdfExecutionLevelPassive;
        WDF_TIMER_CONFIG_INIT(&self_test_config, NxEvtSelfTestTimer);
        self_test_config.AutomaticSerialization = FALSE;
        status = WdfTimerCreate(&self_test_config, &timer_attributes,
                                &Context->SelfTestTimer);
        if (!NT_SUCCESS(status)) {
            return status;
        }
    }

    if (Context->PollingMode) {
        WDF_TIMER_CONFIG_INIT(&timer_config, NxEvtPollTimer);
        timer_config.AutomaticSerialization = FALSE;
        attributes.ExecutionLevel = WdfExecutionLevelPassive;
        return WdfTimerCreate(&timer_config, &attributes, &Context->PollTimer);
    }
    status = WdfIoTargetCreate(Device, &attributes, &Context->ResetTarget);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    WDF_INTERRUPT_CONFIG_INIT(&interrupt_config, NxEvtInterruptIsr, NULL);
    interrupt_config.PassiveHandling = TRUE;
    return WdfInterruptCreate(Device, &interrupt_config,
                              WDF_NO_OBJECT_ATTRIBUTES, &Context->Interrupt);
}

static void
NxUnmapRegisters(_Inout_ NxDeviceContext *Context)
{
    if (Context->IrqPinBase != NULL) {
        MmUnmapIoSpace(Context->IrqPinBase, NX809J_PIN_PAGE_SIZE);
        Context->IrqPinBase = NULL;
    }
    if (Context->ResetPinBase != NULL) {
        MmUnmapIoSpace(Context->ResetPinBase, NX809J_PIN_PAGE_SIZE);
        Context->ResetPinBase = NULL;
    }
    if (Context->WrapperBase != NULL) {
        MmUnmapIoSpace(Context->WrapperBase, Context->WrapperLength);
        Context->WrapperBase = NULL;
    }
    if (Context->SeBase != NULL) {
        MmUnmapIoSpace(Context->SeBase, Context->SeLength);
        Context->SeBase = NULL;
    }
}

static void
NxCloseHardware(_Inout_ NxDeviceContext *Context)
{
    NxControllerStop(Context);
    NxVhfDelete(Context);
    if (Context->ResetTargetOpen) {
        WdfIoTargetClose(Context->ResetTarget);
        Context->ResetTargetOpen = FALSE;
    }
    if (Context->SpbTargetOpen) {
        WdfIoTargetClose(Context->SpbTarget);
        Context->SpbTargetOpen = FALSE;
    }
    if (Context->BusBackend == NxBusBackendGeniMmio) {
        NxGeniShutdown(Context);
    }
    Context->BusBackend = NxBusBackendNone;
    NxUnmapRegisters(Context);
}

NTSTATUS
DriverEntry(_In_ PDRIVER_OBJECT DriverObject,
            _In_ PUNICODE_STRING RegistryPath)
{
    WDF_DRIVER_CONFIG config;

    WDF_DRIVER_CONFIG_INIT(&config, NxEvtDeviceAdd);
    return WdfDriverCreate(DriverObject, RegistryPath,
                           WDF_NO_OBJECT_ATTRIBUTES, &config, WDF_NO_HANDLE);
}

NTSTATUS
NxEvtDeviceAdd(_In_ WDFDRIVER Driver, _Inout_ PWDFDEVICE_INIT DeviceInit)
{
    WDF_PNPPOWER_EVENT_CALLBACKS pnp_callbacks;
    WDF_OBJECT_ATTRIBUTES attributes;
    WDF_DEVICE_POWER_POLICY_IDLE_SETTINGS idle_settings;
    NxDeviceContext *context;
    WDFDEVICE device;
    NTSTATUS status;

    UNREFERENCED_PARAMETER(Driver);

    WDF_PNPPOWER_EVENT_CALLBACKS_INIT(&pnp_callbacks);
    pnp_callbacks.EvtDevicePrepareHardware = NxEvtDevicePrepareHardware;
    pnp_callbacks.EvtDeviceReleaseHardware = NxEvtDeviceReleaseHardware;
    pnp_callbacks.EvtDeviceD0Entry = NxEvtDeviceD0Entry;
    pnp_callbacks.EvtDeviceD0Exit = NxEvtDeviceD0Exit;
    WdfDeviceInitSetPnpPowerEventCallbacks(DeviceInit, &pnp_callbacks);
    WdfDeviceInitSetDeviceType(DeviceInit, FILE_DEVICE_UNKNOWN);
    WdfDeviceInitSetIoType(DeviceInit, WdfDeviceIoBuffered);

    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&attributes, NxDeviceContext);
    status = WdfDeviceCreate(&DeviceInit, &attributes, &device);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    context = NxGetDeviceContext(device);
    RtlZeroMemory(context, sizeof(*context));
    context->Device = device;
    NxReadDeviceSettings(device, context);
    NxDiagValue(context, L"NXDiagnosticVersion", 3u);
    NxDiagValue(context, L"NXPollingMode", context->PollingMode);
    NxDiagStage(context, 1u, STATUS_SUCCESS);

    /* There is no Windows clock/rail provider for SE19 yet: stay in D0. */
    WDF_DEVICE_POWER_POLICY_IDLE_SETTINGS_INIT(&idle_settings,
                                                IdleCannotWakeFromS0);
    idle_settings.Enabled = WdfFalse;
    status = WdfDeviceAssignS0IdleSettings(device, &idle_settings);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    status = NxCreateDeviceObjects(device, context);
    NxDiagStage(context, 2u, status);
    return status;
}

NTSTATUS
NxEvtDevicePrepareHardware(_In_ WDFDEVICE Device,
                           _In_ WDFCMRESLIST ResourcesRaw,
                           _In_ WDFCMRESLIST ResourcesTranslated)
{
    NxDeviceContext *context = NxGetDeviceContext(Device);
    ULONG count;
    ULONG index;
    NTSTATUS status;
    PHYSICAL_ADDRESS reset_pin = { 0 };
    PHYSICAL_ADDRESS irq_pin = { 0 };

    UNREFERENCED_PARAMETER(ResourcesRaw);

    context->HasSpbConnection = FALSE;
    context->HasResetConnection = FALSE;
    context->SeLength = 0u;
    context->WrapperLength = 0u;
    count = WdfCmResourceListGetCount(ResourcesTranslated);
    for (index = 0; index < count; ++index) {
        PCM_PARTIAL_RESOURCE_DESCRIPTOR descriptor =
            WdfCmResourceListGetDescriptor(ResourcesTranslated, index);

        if (descriptor == NULL) {
            continue;
        }
        if (descriptor->Type == CmResourceTypeMemory) {
            ULONGLONG start =
                (ULONGLONG)descriptor->u.Memory.Start.QuadPart;
            if (start == NX809J_SE19_PHYSICAL_BASE &&
                descriptor->u.Memory.Length >= NX809J_SE19_MINIMUM_SIZE) {
                context->SePhysicalAddress = descriptor->u.Memory.Start;
                context->SeLength = descriptor->u.Memory.Length;
            } else if (start == NX809J_QUP4_PHYSICAL_BASE &&
                       descriptor->u.Memory.Length >=
                           NX809J_QUP4_MINIMUM_SIZE) {
                context->WrapperPhysicalAddress = descriptor->u.Memory.Start;
                context->WrapperLength = descriptor->u.Memory.Length;
            } else if (context->PollingMode &&
                       descriptor->u.Memory.Length == NX809J_PIN_PAGE_SIZE) {
                if (start == NX809J_RESET_PIN_BASE) {
                    reset_pin = descriptor->u.Memory.Start;
                } else if (start == NX809J_IRQ_PIN_BASE) {
                    irq_pin = descriptor->u.Memory.Start;
                }
            }
            continue;
        }
        if (descriptor->Type == CmResourceTypeConnection) {
            UCHAR connection_class = descriptor->u.Connection.Class;
            UCHAR connection_type = descriptor->u.Connection.Type;

            if (connection_class == CM_RESOURCE_CONNECTION_CLASS_SERIAL &&
                connection_type == CM_RESOURCE_CONNECTION_TYPE_SERIAL_SPI &&
                !context->HasSpbConnection) {
                context->SpbConnectionId.LowPart =
                    descriptor->u.Connection.IdLowPart;
                context->SpbConnectionId.HighPart =
                    descriptor->u.Connection.IdHighPart;
                context->HasSpbConnection = TRUE;
            } else if (connection_class == CM_RESOURCE_CONNECTION_CLASS_GPIO &&
                       connection_type == CM_RESOURCE_CONNECTION_TYPE_GPIO_IO &&
                       !context->HasResetConnection) {
                context->ResetConnectionId.LowPart =
                    descriptor->u.Connection.IdLowPart;
                context->ResetConnectionId.HighPart =
                    descriptor->u.Connection.IdHighPart;
                context->HasResetConnection = TRUE;
            }
        }
    }

    NxDiagValue(context, L"NXSeLength", context->SeLength);
    NxDiagValue(context, L"NXWrapperLength", context->WrapperLength);
    NxDiagStage(context, 3u, STATUS_DEVICE_CONFIGURATION_ERROR);
    if (context->PollingMode) {
        if (reset_pin.QuadPart == 0 || irq_pin.QuadPart == 0 || context->SeLength == 0u) {
            return STATUS_DEVICE_CONFIGURATION_ERROR;
        }
    } else if (!context->HasResetConnection ||
               (context->SeLength == 0u && !context->HasSpbConnection)) {
        return STATUS_DEVICE_CONFIGURATION_ERROR;
    }

    if (context->SeLength != 0u) {
        context->SeBase = (PUCHAR)MmMapIoSpaceEx(
            context->SePhysicalAddress, context->SeLength,
            PAGE_READWRITE | PAGE_NOCACHE);
        if (context->SeBase == NULL) {
            return STATUS_INSUFFICIENT_RESOURCES;
        }
        if (context->WrapperLength != 0u) {
            context->WrapperBase = (PUCHAR)MmMapIoSpaceEx(
                context->WrapperPhysicalAddress, context->WrapperLength,
                PAGE_READWRITE | PAGE_NOCACHE);
            if (context->WrapperBase == NULL) {
                NxUnmapRegisters(context);
                return STATUS_INSUFFICIENT_RESOURCES;
            }
        }
        context->BusBackend = NxBusBackendGeniMmio;
    } else {
        context->BusBackend = NxBusBackendSpb;
        status = NxOpenResourceTarget(context->SpbTarget,
                                      context->SpbConnectionId);
        if (!NT_SUCCESS(status)) {
            context->BusBackend = NxBusBackendNone;
            return status;
        }
        context->SpbTargetOpen = TRUE;
    }

    if (context->PollingMode) {
        context->ResetPinBase = (PUCHAR)MmMapIoSpaceEx(reset_pin, NX809J_PIN_PAGE_SIZE,
                                                      PAGE_READWRITE | PAGE_NOCACHE);
        context->IrqPinBase = (PUCHAR)MmMapIoSpaceEx(irq_pin, NX809J_PIN_PAGE_SIZE,
                                                    PAGE_READWRITE | PAGE_NOCACHE);
        if (context->ResetPinBase == NULL || context->IrqPinBase == NULL) {
            NxCloseHardware(context);
            return STATUS_INSUFFICIENT_RESOURCES;
        }
    } else {
        status = NxOpenResourceTarget(context->ResetTarget, context->ResetConnectionId);
        if (!NT_SUCCESS(status)) {
            NxCloseHardware(context);
            return status;
        }
        context->ResetTargetOpen = TRUE;
    }

    NxDiagStage(context, 4u, STATUS_SUCCESS);
    status = NxVhfCreate(context);
    NxDiagStage(context, 5u, status);
    if (!NT_SUCCESS(status)) {
        NxCloseHardware(context);
    }
    return status;
}

NTSTATUS
NxEvtDeviceReleaseHardware(_In_ WDFDEVICE Device,
                           _In_ WDFCMRESLIST ResourcesTranslated)
{
    NxDeviceContext *context = NxGetDeviceContext(Device);

    UNREFERENCED_PARAMETER(ResourcesTranslated);
    NxCloseHardware(context);
    return STATUS_SUCCESS;
}

NTSTATUS
NxEvtDeviceD0Entry(_In_ WDFDEVICE Device,
                   _In_ WDF_POWER_DEVICE_STATE PreviousState)
{
    NxDeviceContext *context = NxGetDeviceContext(Device);
    NTSTATUS status;

    UNREFERENCED_PARAMETER(PreviousState);
    if (context->BusBackend == NxBusBackendGeniMmio) {
        NxDiagStage(context, 10u, STATUS_SUCCESS);
        status = NxGeniInitialize(context);
        NxDiagStage(context, 11u, status);
        if (!NT_SUCCESS(status)) {
            return status;
        }
    }
    if (context->PollingMode) {
        NxConfigurePollingPins(context);
    }
    status = NxControllerStart(context);
    if (!NT_SUCCESS(status)) {
        context->SharedState.ready = (ULONG)status;
        NxDiagValue(context, L"NXStatus", (ULONG)status);
    } else {
        context->SharedState.ready = 0x10000001u;
    }
    context->Powered = NT_SUCCESS(status);
    if (!NT_SUCCESS(status)) {
        KdPrintEx((DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL,
            "NxSynaTouch: controller start failed, status %#lx\n", status));
    }
    if (!NT_SUCCESS(status) && context->BusBackend == NxBusBackendGeniMmio) {
        NxGeniShutdown(context);
    }
    if (context->Powered && context->PollingMode) {
        WdfTimerStart(context->PollTimer, WDF_REL_TIMEOUT_IN_MS(NX_TOUCH_POLL_MS));
    }
    if (context->SelfTestEnabled) {
        NxDiagValue(context, L"NXSelfTestArmed", 1u);
        WdfTimerStart(context->SelfTestTimer,
                      WDF_REL_TIMEOUT_IN_MS(NX_SELFTEST_START_MS));
    }
    if (NT_SUCCESS(status)) { NxDiagStage(context, 100u, status); }
    return status;
}

NTSTATUS
NxEvtDeviceD0Exit(_In_ WDFDEVICE Device,
                  _In_ WDF_POWER_DEVICE_STATE TargetState)
{
    NxDeviceContext *context = NxGetDeviceContext(Device);

    UNREFERENCED_PARAMETER(TargetState);
    WdfTimerStop(context->SelfTestTimer, TRUE);
    if (context->PollingMode) {
        WdfWaitLockAcquire(context->IoLock, NULL);
    }
    context->Powered = FALSE;
    if (context->PollingMode) {
        WdfWaitLockRelease(context->IoLock);
        WdfTimerStop(context->PollTimer, TRUE);
    }
    NxControllerStop(context);
    (void)NxVhfSubmitRelease(context);
    if (context->BusBackend == NxBusBackendGeniMmio) {
        NxGeniShutdown(context);
    }
    return STATUS_SUCCESS;
}

BOOLEAN
NxEvtInterruptIsr(_In_ WDFINTERRUPT Interrupt, _In_ ULONG MessageId)
{
    WDFDEVICE device = WdfInterruptGetDevice(Interrupt);
    NxDeviceContext *context = NxGetDeviceContext(device);
    SynaTcmMessage message;
    NTSTATUS status;

    UNREFERENCED_PARAMETER(MessageId);
    if (!context->Powered || !context->ControllerReady) {
        return FALSE;
    }

    /* Drain the report while the passive GPIO interrupt is masked. */
    WdfWaitLockAcquire(context->IoLock, NULL);
    status = NxReadWireMessage(context, &message);
    if (NT_SUCCESS(status)) {
        NxProcessMessage(context, &message);
    }
    WdfWaitLockRelease(context->IoLock);
    return TRUE;
}

VOID
NxEvtPollTimer(_In_ WDFTIMER Timer)
{
    WDFDEVICE device = (WDFDEVICE)WdfTimerGetParentObject(Timer);
    NxDeviceContext *context = NxGetDeviceContext(device);
    ULONG delay = NX_TOUCH_POLL_MS;
    ULONG i;
    static ULONG s_ticks = 0;
    static ULONG s_irq_hits = 0;

    WdfWaitLockAcquire(context->IoLock, NULL);
    if (context->Powered && context->ControllerReady) {
        BOOLEAN irq_low = NxPollIrqAsserted(context);
        ++s_ticks;
        if ((s_ticks & 0x3Fu) == 1u) {
            NxDiagValue(context, L"NXPollTicks", s_ticks);
            NxDiagValue(context, L"NXIrqLow", irq_low ? 1u : 0u);
        }

        /* Read whenever IRQ is low, AND also actively poll every tick so we never miss reports */
        for (i = 0; i < (irq_low ? 4u : 1u); ++i) {
            SynaTcmMessage message;
            NTSTATUS st;
            if (irq_low) {
                ++s_irq_hits;
                if ((s_irq_hits & 0xFu) == 1u) {
                    NxDiagValue(context, L"NXPollIrqHits", s_irq_hits);
                }
            }
            st = NxReadWireMessage(context, &message);
            if (!NT_SUCCESS(st)) {
                if (irq_low) {
                    NxDiagValue(context, L"NXPollReadErr", (ULONG)st);
                }
                break;
            }
            if (message.code != SYNA_STATUS_IDLE) {
                static ULONG s_any = 0;
                ++s_any;
                if ((context->SharedState.ready & 0xF0000000u) != 0x20000000u) {
                    context->SharedState.ready = 0x10000000u | ((s_ticks & 0xFFFu) << 16) | (((ULONG)message.code & 0xFFu) << 8) | (irq_low ? 1u : 0u);
                }
                NxProcessMessage(context, &message);
            } else if ((context->SharedState.ready & 0xF0000000u) != 0x20000000u) {
                context->SharedState.ready = 0x10000000u | ((s_ticks & 0xFFFu) << 16) | (irq_low ? 1u : 0u);
            }
            if (!NxPollIrqAsserted(context)) {
                break;
            }
            irq_low = TRUE;
        }
        WdfTimerStart(Timer, WDF_REL_TIMEOUT_IN_MS(delay));
    }
    WdfWaitLockRelease(context->IoLock);
}

/*
 * Synthetic input sweep.
 *
 * Runs unconditionally for ~10 s after power-on (registry "SelfTest" = 0
 * disables it). Every step pushes one absolute pointer report and one
 * single-finger touch report, so the two consumers can be told apart:
 *   - pointer moves, no touch  -> VHF/HID transport fine, digitizer rejected
 *   - neither moves            -> VHF/HID child or input stack broken
 *   - both move                -> HID pipe proven, controller is the only gap
 */
VOID
NxEvtIoRead(_In_ WDFQUEUE Queue,
            _In_ WDFREQUEST Request,
            _In_ size_t Length)
{
    WDFDEVICE device = WdfIoQueueGetDevice(Queue);
    NxDeviceContext *context = NxGetDeviceContext(device);
    PVOID out_buf = NULL;
    size_t out_len = 0;
    NTSTATUS status;

    if (Length < sizeof(OP13_TOUCH_STATE)) {
        WdfRequestCompleteWithInformation(Request, STATUS_BUFFER_TOO_SMALL, 0);
        return;
    }
    status = WdfRequestRetrieveOutputBuffer(Request, sizeof(OP13_TOUCH_STATE), &out_buf, &out_len);
    if (!NT_SUCCESS(status)) {
        WdfRequestCompleteWithInformation(Request, status, 0);
        return;
    }
    WdfSpinLockAcquire(context->StateLock);
    RtlCopyMemory(out_buf, &context->SharedState, sizeof(OP13_TOUCH_STATE));
    WdfSpinLockRelease(context->StateLock);
    WdfRequestCompleteWithInformation(Request, STATUS_SUCCESS, sizeof(OP13_TOUCH_STATE));
}

VOID
NxEvtSelfTestTimer(_In_ WDFTIMER Timer)
{
    WDFDEVICE device = (WDFDEVICE)WdfTimerGetParentObject(Timer);
    NxDeviceContext *context = NxGetDeviceContext(device);
    ULONG tick = context->SelfTestTick;

    if (!context->SelfTestEnabled || context->SelfTestDone) {
        return;
    }
    if (tick >= NX_SELFTEST_TICKS) {
        context->SelfTestDone = TRUE;
        (void)NxVhfSubmitPoint(context, 0u, 0u, 0u, FALSE);
        NxDiagValue(context, L"NXSelfTestDone", 1u);
        NxDiagValue(context, L"NXSelfTouchOk", context->SelfTestTouchOk);
        NxDiagValue(context, L"NXSelfMouseOk", context->SelfTestMouseOk);
        return;
    }
    context->SelfTestTick = tick + 1u;
    (void)NxSelfTestStep(context, tick);
    WdfTimerStart(Timer, WDF_REL_TIMEOUT_IN_MS(NX_SELFTEST_INTERVAL_MS));
}
