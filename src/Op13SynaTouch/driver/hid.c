/* SPDX-License-Identifier: GPL-2.0-only */
#include "nx_touch.h"

#define NX_FINGER_COLLECTION \
    0x05, 0x0D,                         /* Usage Page (Digitizers) */ \
    0x09, 0x22,                         /* Usage (Finger) */ \
    0xA1, 0x02,                         /* Collection (Logical) */ \
    0x09, 0x42,                         /* Usage (Tip Switch) */ \
    0x09, 0x47,                         /* Usage (Confidence) */ \
    0x15, 0x00,                         /* Logical Minimum (0) */ \
    0x25, 0x01,                         /* Logical Maximum (1) */ \
    0x75, 0x01,                         /* Report Size (1) */ \
    0x95, 0x02,                         /* Report Count (2) */ \
    0x81, 0x02,                         /* Input (Data,Var,Abs) */ \
    0x75, 0x06,                         /* Report Size (6) */ \
    0x95, 0x01,                         /* Report Count (1) */ \
    0x81, 0x03,                         /* Input (Const,Var,Abs) */ \
    0x75, 0x08,                         /* Report Size (8) */ \
    0x09, 0x51,                         /* Usage (Contact Identifier) */ \
    0x25, 0x0A,                         /* Logical Maximum (10) */ \
    0x95, 0x01,                         /* Report Count (1) */ \
    0x81, 0x02,                         /* Input (Data,Var,Abs) */ \
    0x05, 0x01,                         /* Usage Page (Generic Desktop) */ \
    0x09, 0x30,                         /* Usage (X) */ \
    0x16, 0x00, 0x00,                   /* Logical Minimum (0) */ \
    0x26, 0x9F, 0x05,                   /* Logical Maximum (1439) */ \
    0x35, 0x00,                         /* Physical Minimum (0) */ \
    0x46, 0xC8, 0x02,                   /* Approximate width (712 x 0.1 mm) */ \
    0x55, 0x0E,                         /* Unit Exponent (-2) */ \
    0x65, 0x11,                         /* Unit (cm, SI Linear) */ \
    0x75, 0x10,                         /* Report Size (16) */ \
    0x95, 0x01,                         /* Report Count (1) */ \
    0x81, 0x02,                         /* Input (Data,Var,Abs) */ \
    0x09, 0x31,                         /* Usage (Y) */ \
    0x26, 0x5F, 0x0C,                   /* Logical Maximum (3167) */ \
    0x46, 0x1D, 0x06,                   /* Approximate height (1565 x 0.1 mm) */ \
    0x81, 0x02,                         /* Input (Data,Var,Abs) */ \
    0x45, 0x00,                         /* Clear physical maximum */ \
    0x55, 0x00,                         /* Clear unit exponent */ \
    0x65, 0x00,                         /* Clear unit */ \
    0xC0                                /* End Collection */

static UCHAR NxTouchReportDescriptor[] = {
    0x05, 0x0D,                         /* Usage Page (Digitizers) */
    0x09, 0x04,                         /* Usage (Touch Screen) */
    0xA1, 0x01,                         /* Collection (Application) */
    0x85, NX809J_TOUCH_REPORT_ID,       /* Report ID (Touch) */
    NX_FINGER_COLLECTION,
    NX_FINGER_COLLECTION,
    NX_FINGER_COLLECTION,
    NX_FINGER_COLLECTION,
    NX_FINGER_COLLECTION,
    NX_FINGER_COLLECTION,
    NX_FINGER_COLLECTION,
    NX_FINGER_COLLECTION,
    NX_FINGER_COLLECTION,
    NX_FINGER_COLLECTION,
    0x05, 0x0D,                         /* Usage Page (Digitizers) */
    0x09, 0x56,                         /* Usage (Scan Time) */
    0x16, 0x00, 0x00,                   /* Logical Minimum (0) */
    0x26, 0xFF, 0xFF,                   /* Logical Maximum (65535) */
    0x75, 0x10,                         /* Report Size (16) */
    0x95, 0x01,                         /* Report Count (1) */
    0x81, 0x02,                         /* Input (Data,Var,Abs) */
    0x09, 0x54,                         /* Usage (Contact Count) */
    0x15, 0x00,                         /* Logical Minimum (0) */
    0x25, 0x0A,                         /* Logical Maximum (10) */
    0x75, 0x08,                         /* Report Size (8) */
    0x95, 0x01,                         /* Report Count (1) */
    0x81, 0x02,                         /* Input (Data,Var,Abs) */
    0x85, NX809J_MAX_COUNT_REPORT_ID,   /* Report ID (Maximum Count) */
    0x09, 0x55,                         /* Usage (Contact Count Maximum) */
    0x25, 0x0A,                         /* Logical Maximum (10) */
    0xB1, 0x02,                         /* Feature (Data,Var,Abs) */
    0xC0                                /* End Collection (Touch Screen) */
};

/* Separate single-collection device for the synthetic pointer. VHF/HDCLASS
 * could not interpret a combined descriptor that carries two top level
 * collections (VhfCreate -> STATUS_COULD_NOT_INTERPRET), so each virtual
 * device carries exactly one application collection. */
static UCHAR NxPointerReportDescriptor[] = {
    0x05, 0x01,                         /* Usage Page (Generic Desktop) */
    0x09, 0x02,                         /* Usage (Mouse) */
    0xA1, 0x01,                         /* Collection (Application) */
    0x85, NX809J_POINTER_REPORT_ID,     /* Report ID (Pointer) */
    0x09, 0x01,                         /* Usage (Pointer) */
    0xA1, 0x00,                         /* Collection (Physical) */
    0x05, 0x09,                         /* Usage Page (Buttons) */
    0x19, 0x01,                         /* Usage Minimum (1) */
    0x29, 0x03,                         /* Usage Maximum (3) */
    0x15, 0x00,                         /* Logical Minimum (0) */
    0x25, 0x01,                         /* Logical Maximum (1) */
    0x95, 0x03,                         /* Report Count (3) */
    0x75, 0x01,                         /* Report Size (1) */
    0x81, 0x02,                         /* Input (Data,Var,Abs) */
    0x95, 0x01,                         /* Report Count (1) */
    0x75, 0x05,                         /* Report Size (5) */
    0x81, 0x03,                         /* Input (Const,Var,Abs) */
    0x05, 0x01,                         /* Usage Page (Generic Desktop) */
    0x09, 0x30,                         /* Usage (X) */
    0x09, 0x31,                         /* Usage (Y) */
    0x15, 0x00,                         /* Logical Minimum (0) */
    0x26, 0x9F, 0x05,                   /* Logical Maximum (1439) */
    0x75, 0x10,                         /* Report Size (16) */
    0x95, 0x01,                         /* Report Count (1) */
    0x81, 0x02,                         /* Input (Data,Var,Abs) */
    0x26, 0x5F, 0x0C,                   /* Logical Maximum (3167) */
    0x81, 0x02,                         /* Input (Data,Var,Abs) */
    0xC0,                               /* End Collection (Physical) */
    0xC0                                /* End Collection (Application) */
};

static NTSTATUS
NxVhfCreateOne(_In_ NxDeviceContext *Context,
               _In_ UCHAR *Descriptor,
               _In_ ULONG DescriptorLength,
               _Out_ VHFHANDLE *Handle)
{
    VHF_CONFIG config;
    NTSTATUS status;

    *Handle = NULL;
    VHF_CONFIG_INIT(&config,
                    WdfDeviceWdmGetDeviceObject(Context->Device),
                    (USHORT)DescriptorLength,
                    Descriptor);
    config.VhfClientContext = Context;
    config.VendorID = 0x2C17; /* ZTE */
    config.ProductID = 0x8091;
    config.VersionNumber = 0x0001;
    config.EvtVhfAsyncOperationGetFeature = NxEvtVhfGetFeature;

    status = VhfCreate(&config, Handle);
    if (!NT_SUCCESS(status)) {
        *Handle = NULL;
        return status;
    }
    status = VhfStart(*Handle);
    if (!NT_SUCCESS(status)) {
        VhfDelete(*Handle, TRUE);
        *Handle = NULL;
    }
    return status;
}

NTSTATUS
NxVhfCreate(_In_ NxDeviceContext *Context)
{
    NTSTATUS touch_status;
    NTSTATUS pointer_status;

    touch_status = NxVhfCreateOne(Context, NxTouchReportDescriptor,
                                  sizeof(NxTouchReportDescriptor),
                                  &Context->VhfHandle);
    pointer_status = NxVhfCreateOne(Context, NxPointerReportDescriptor,
                                    sizeof(NxPointerReportDescriptor),
                                    &Context->VhfPointerHandle);
    NxDiagValue(Context, L"NXVhfTouchStatus", (ULONG)touch_status);
    NxDiagValue(Context, L"NXVhfPointerStatus", (ULONG)pointer_status);
    /* Stay alive even when a virtual device cannot be created so that the
     * controller diagnostics keep flowing. */
    return STATUS_SUCCESS;
}

void
NxVhfDelete(_In_ NxDeviceContext *Context)
{
    if (Context->VhfPointerHandle != NULL) {
        VhfDelete(Context->VhfPointerHandle, TRUE);
        Context->VhfPointerHandle = NULL;
    }
    if (Context->VhfHandle != NULL) {
        VhfDelete(Context->VhfHandle, TRUE);
        Context->VhfHandle = NULL;
    }
}

VOID
NxEvtVhfGetFeature(_In_ PVOID VhfClientContext,
                   _In_ VHFOPERATIONHANDLE VhfOperationHandle,
                   _In_opt_ PVOID VhfOperationContext,
                   _In_ PHID_XFER_PACKET HidTransferPacket)
{
    NTSTATUS status = STATUS_INVALID_DEVICE_REQUEST;

    UNREFERENCED_PARAMETER(VhfClientContext);
    UNREFERENCED_PARAMETER(VhfOperationContext);

    if (HidTransferPacket != NULL &&
        HidTransferPacket->reportId == NX809J_MAX_COUNT_REPORT_ID &&
        HidTransferPacket->reportBuffer != NULL &&
        HidTransferPacket->reportBufferLen >= sizeof(NxHidMaximumCountReport)) {
        NxHidMaximumCountReport *report =
            (NxHidMaximumCountReport *)HidTransferPacket->reportBuffer;
        report->report_id = NX809J_MAX_COUNT_REPORT_ID;
        report->maximum_count = SYNA_TCM_MAX_CONTACTS;
        status = STATUS_SUCCESS;
    }

    (void)VhfAsyncOperationComplete(VhfOperationHandle, status);
}

static NTSTATUS
NxVhfSubmitPacket(_In_ NxDeviceContext *Context,
                  _In_ VHFHANDLE Handle,
                  _In_ UCHAR ReportId,
                  _In_ const void *Buffer,
                  _In_ ULONG Length)
{
    HID_XFER_PACKET packet;

    UNREFERENCED_PARAMETER(Context);
    if (Handle == NULL) {
        return STATUS_DEVICE_NOT_READY;
    }
    packet.reportBuffer = (PUCHAR)Buffer;
    packet.reportBufferLen = Length;
    packet.reportId = ReportId;
    return VhfReadReportSubmit(Handle, &packet);
}

NTSTATUS
NxVhfSubmitFrame(_In_ NxDeviceContext *Context,
                 _In_ const SynaTouchFrame *Frame)
{
    NxHidTouchReport active;
    NxHidTouchReport report;
    NTSTATUS status;

    if (Context->VhfHandle == NULL) {
        return STATUS_DEVICE_NOT_READY;
    }
    SynaTouchFrame scaled = *Frame;
    if (Context->ApplicationInfo.max_x > NX809J_LOGICAL_MAX_X &&
        Context->ApplicationInfo.max_y > NX809J_LOGICAL_MAX_Y) {
        ULONG idx;
        for (idx = 0; idx < SYNA_TCM_MAX_CONTACTS; ++idx) {
            scaled.contacts[idx].x = (uint32_t)(((ULONGLONG)scaled.contacts[idx].x * NX809J_LOGICAL_MAX_X) /
                                                Context->ApplicationInfo.max_x);
            scaled.contacts[idx].y = (uint32_t)(((ULONGLONG)scaled.contacts[idx].y * NX809J_LOGICAL_MAX_Y) /
                                                Context->ApplicationInfo.max_y);
        }
    }
    SynaHidBuildTouchReport(&scaled,
                            NX809J_LOGICAL_MAX_X,
                            NX809J_LOGICAL_MAX_Y,
                            &active);
    active.scan_time = (uint16_t)(KeQueryInterruptTime() / 1000u);
    report = active;
    SynaHidAppendReleases(&Context->LastTouchReport, &report);
    status = NxVhfSubmitPacket(Context, Context->VhfHandle,
                               NX809J_TOUCH_REPORT_ID,
                               &report,
                               sizeof(report));
    if (NT_SUCCESS(status)) {
        Context->LastTouchReport = active;
    }
    return status;
}

NTSTATUS
NxVhfSubmitRelease(_In_ NxDeviceContext *Context)
{
    SynaTouchFrame empty_frame;
    RtlZeroMemory(&empty_frame, sizeof(empty_frame));
    return NxVhfSubmitFrame(Context, &empty_frame);
}

NTSTATUS
NxVhfSubmitPoint(_In_ NxDeviceContext *Context,
                 _In_ uint16_t X,
                 _In_ uint16_t Y,
                 _In_ uint8_t ContactId,
                 _In_ BOOLEAN TipDown)
{
    NxHidTouchReport report;

    RtlZeroMemory(&report, sizeof(report));
    report.report_id = NX809J_TOUCH_REPORT_ID;
    report.scan_time = (uint16_t)(KeQueryInterruptTime() / 1000u);
    if (TipDown) {
        report.contact_count = 1u;
        report.contacts[0].flags = NX_TOUCH_FLAG_TIP_SWITCH |
                                   NX_TOUCH_FLAG_CONFIDENCE;
        report.contacts[0].contact_id = ContactId;
        report.contacts[0].x = X > NX809J_LOGICAL_MAX_X ? NX809J_LOGICAL_MAX_X : X;
        report.contacts[0].y = Y > NX809J_LOGICAL_MAX_Y ? NX809J_LOGICAL_MAX_Y : Y;
    }
    return NxVhfSubmitPacket(Context, Context->VhfHandle,
                             NX809J_TOUCH_REPORT_ID,
                             &report,
                             sizeof(report));
}

NTSTATUS
NxVhfSubmitMouse(_In_ NxDeviceContext *Context,
                 _In_ uint16_t X,
                 _In_ uint16_t Y,
                 _In_ uint8_t Buttons)
{
    NxHidPointerReport report;

    report.report_id = NX809J_POINTER_REPORT_ID;
    report.buttons = (uint8_t)(Buttons & 0x07u);
    report.x = X > NX809J_LOGICAL_MAX_X ? NX809J_LOGICAL_MAX_X : X;
    report.y = Y > NX809J_LOGICAL_MAX_Y ? NX809J_LOGICAL_MAX_Y : Y;
    return NxVhfSubmitPacket(Context, Context->VhfPointerHandle,
                             NX809J_POINTER_REPORT_ID,
                             &report,
                             sizeof(report));
}

/* Deterministic circular sweep used to prove the HID pipe end to end.
 * Coordinates are already in the touch descriptor's logical space. */
NTSTATUS
NxSelfTestStep(_In_ NxDeviceContext *Context, _In_ ULONG Tick)
{
    static const int16_t kSin[64] = {
        0, 98, 195, 290, 383, 471, 556, 634,
        707, 773, 831, 882, 924, 957, 981, 995,
        1000, 995, 981, 957, 924, 882, 831, 773,
        707, 634, 556, 471, 383, 290, 195, 98,
        0, -98, -195, -290, -383, -471, -556, -634,
        -707, -773, -831, -882, -924, -957, -981, -995,
        -1000, -995, -981, -957, -924, -882, -831, -773,
        -707, -634, -556, -471, -383, -290, -195, -98
    };
    ULONG phase = Tick & 0x3Fu;
    int32_t cx = kSin[phase];
    int32_t cy = kSin[(phase + 16u) & 0x3Fu];
    uint16_t x = (uint16_t)(int32_t)(720 + (cx * 5) / 10);
    uint16_t y = (uint16_t)(int32_t)(1580 + (cy * 9) / 10);
    NTSTATUS touch_status;
    NTSTATUS mouse_status;

    touch_status = NxVhfSubmitPoint(Context, x, y, 0u, TRUE);
    mouse_status = NxVhfSubmitMouse(Context, x, y, 0u);

    Context->SelfTestX = x;
    Context->SelfTestY = y;
    Context->SelfTestTouchStatus = (ULONG)touch_status;
    Context->SelfTestMouseStatus = (ULONG)mouse_status;
    if (NT_SUCCESS(touch_status)) {
        ++Context->SelfTestTouchOk;
    }
    if (NT_SUCCESS(mouse_status)) {
        ++Context->SelfTestMouseOk;
    }
    if ((Tick & 0x1Fu) == 1u) {
        NxDiagValue(Context, L"NXSelfTick", Tick);
        NxDiagValue(Context, L"NXSelfX", x);
        NxDiagValue(Context, L"NXSelfY", y);
        NxDiagValue(Context, L"NXSelfTouchStatus", (ULONG)touch_status);
        NxDiagValue(Context, L"NXSelfMouseStatus", (ULONG)mouse_status);
        NxDiagValue(Context, L"NXSelfTouchOk", Context->SelfTestTouchOk);
        NxDiagValue(Context, L"NXSelfMouseOk", Context->SelfTestMouseOk);
    }
    return touch_status;
}
