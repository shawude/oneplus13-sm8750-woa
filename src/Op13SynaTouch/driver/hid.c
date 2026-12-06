/* SPDX-License-Identifier: GPL-2.0-only */
#include "nx_touch.h"

/*
 * Direct shared-state touch transport (replaces VHF to avoid WinPE HIDClass/VHF
 * routing issues and BSODs). User-mode Op13TouchAgent.exe reads OP13_TOUCH_STATE
 * from \\.\Op13Touch and injects multi-touch via InjectTouchInput (with SendInput
 * absolute mouse fallback).
 */

NTSTATUS
NxVhfCreate(_In_ NxDeviceContext *Context)
{
    WdfSpinLockAcquire(Context->StateLock);
    RtlZeroMemory(&Context->SharedState, sizeof(Context->SharedState));
    Context->SharedState.magic = OP13_TOUCH_MAGIC;
    Context->SharedState.ready = 1u;
    Context->SharedState.seq = 1u;
    WdfSpinLockRelease(Context->StateLock);
    Context->VhfHandle = NULL;
    Context->VhfPointerHandle = NULL;
    return STATUS_SUCCESS;
}

void
NxVhfDelete(_In_ NxDeviceContext *Context)
{
    WdfSpinLockAcquire(Context->StateLock);
    Context->SharedState.ready = 0u;
    Context->SharedState.count = 0u;
    Context->SharedState.seq++;
    WdfSpinLockRelease(Context->StateLock);
    Context->VhfHandle = NULL;
    Context->VhfPointerHandle = NULL;
}

VOID
NxEvtVhfGetFeature(_In_ PVOID VhfClientContext,
                   _In_ VHFOPERATIONHANDLE VhfOperationHandle,
                   _In_opt_ PVOID VhfOperationContext,
                   _In_ PHID_XFER_PACKET HidTransferPacket)
{
    UNREFERENCED_PARAMETER(VhfClientContext);
    UNREFERENCED_PARAMETER(VhfOperationHandle);
    UNREFERENCED_PARAMETER(VhfOperationContext);
    UNREFERENCED_PARAMETER(HidTransferPacket);
}

NTSTATUS
NxVhfSubmitFrame(_In_ NxDeviceContext *Context,
                 _In_ const SynaTouchFrame *Frame)
{
    ULONG idx;
    ULONG out_cnt = 0u;
    ULONG max_x = Context->ApplicationInfo.max_x;
    ULONG max_y = Context->ApplicationInfo.max_y;

    WdfSpinLockAcquire(Context->StateLock);
    Context->SharedState.magic = OP13_TOUCH_MAGIC;
    Context->SharedState.ready = 1u;
    RtlZeroMemory(Context->SharedState.contacts, sizeof(Context->SharedState.contacts));

    for (idx = 0; idx < Frame->parsed_contacts && idx < SYNA_TCM_MAX_CONTACTS && out_cnt < OP13_MAX_CONTACTS; ++idx) {
        const SynaContact *c = &Frame->contacts[idx];
        uint32_t sx = c->x;
        uint32_t sy = c->y;
        if (c->classification == 0u) {
            continue;
        }
        if (max_x > NX809J_LOGICAL_MAX_X && max_y > NX809J_LOGICAL_MAX_Y) {
            sx = (uint32_t)(((ULONGLONG)sx * NX809J_LOGICAL_MAX_X) / max_x);
            sy = (uint32_t)(((ULONGLONG)sy * NX809J_LOGICAL_MAX_Y) / max_y);
        }
        if (sx > NX809J_LOGICAL_MAX_X) sx = NX809J_LOGICAL_MAX_X;
        if (sy > NX809J_LOGICAL_MAX_Y) sy = NX809J_LOGICAL_MAX_Y;

        Context->SharedState.contacts[out_cnt].x = (uint16_t)sx;
        Context->SharedState.contacts[out_cnt].y = (uint16_t)sy;
        Context->SharedState.contacts[out_cnt].slot = (uint8_t)(c->index % OP13_MAX_CONTACTS);
        Context->SharedState.contacts[out_cnt].active = 1u;
        ++out_cnt;
    }

    Context->SharedState.count = out_cnt;
    Context->SharedState.seq++;
    WdfSpinLockRelease(Context->StateLock);
    return STATUS_SUCCESS;
}

NTSTATUS
NxVhfSubmitRelease(_In_ NxDeviceContext *Context)
{
    WdfSpinLockAcquire(Context->StateLock);
    Context->SharedState.magic = OP13_TOUCH_MAGIC;
    Context->SharedState.ready = 1u;
    Context->SharedState.count = 0u;
    RtlZeroMemory(Context->SharedState.contacts, sizeof(Context->SharedState.contacts));
    Context->SharedState.seq++;
    WdfSpinLockRelease(Context->StateLock);
    return STATUS_SUCCESS;
}

NTSTATUS
NxVhfSubmitPoint(_In_ NxDeviceContext *Context,
                 _In_ uint16_t X,
                 _In_ uint16_t Y,
                 _In_ uint8_t ContactId,
                 _In_ BOOLEAN TipDown)
{
    UNREFERENCED_PARAMETER(Context);
    UNREFERENCED_PARAMETER(X);
    UNREFERENCED_PARAMETER(Y);
    UNREFERENCED_PARAMETER(ContactId);
    UNREFERENCED_PARAMETER(TipDown);
    return STATUS_SUCCESS;
}

NTSTATUS
NxVhfSubmitMouse(_In_ NxDeviceContext *Context,
                 _In_ uint16_t X,
                 _In_ uint16_t Y,
                 _In_ uint8_t Buttons)
{
    UNREFERENCED_PARAMETER(Context);
    UNREFERENCED_PARAMETER(X);
    UNREFERENCED_PARAMETER(Y);
    UNREFERENCED_PARAMETER(Buttons);
    return STATUS_SUCCESS;
}

NTSTATUS
NxSelfTestStep(_In_ NxDeviceContext *Context, _In_ ULONG Tick)
{
    UNREFERENCED_PARAMETER(Context);
    UNREFERENCED_PARAMETER(Tick);
    return STATUS_SUCCESS;
}
