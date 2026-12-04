/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * OnePlus 13 (SM8750 / dodge) TLMM GPIO 48-51 Bit-Bang SPI Mode 0 transport
 * for Synaptics S3910 (bypasses QUP1 SE4 FIFO_IF_DISABLE=1 GPI-only lock).
 *
 * SeBase maps 0x0F130000 (size 0x4000):
 *   +0x0000 : GPIO 48 (MISO, input pull-up)
 *   +0x1000 : GPIO 49 (MOSI, output)
 *   +0x2000 : GPIO 50 (SCLK, output)
 *   +0x3000 : GPIO 51 (CS_N, output, active low)
 */
#include "nx_touch.h"

#define OP13_PIN_MISO_CFG   0x0000u
#define OP13_PIN_MISO_IO    0x0004u
#define OP13_PIN_MOSI_CFG   0x1000u
#define OP13_PIN_MOSI_IO    0x1004u
#define OP13_PIN_SCLK_CFG   0x2000u
#define OP13_PIN_SCLK_IO    0x2004u
#define OP13_PIN_CS_CFG     0x3000u
#define OP13_PIN_CS_IO      0x3004u

static inline void
Op13WriteReg(_In_ PUCHAR Base, _In_ ULONG Offset, _In_ ULONG Value)
{
    WRITE_REGISTER_ULONG((PULONG)(Base + Offset), Value);
}

static inline ULONG
Op13ReadReg(_In_ PUCHAR Base, _In_ ULONG Offset)
{
    return READ_REGISTER_ULONG((PULONG)(Base + Offset));
}

static uint8_t
Op13SpiByte(_In_ PUCHAR Base, _In_ uint8_t Tx)
{
    uint8_t rx = 0u;
    int bit;

    for (bit = 7; bit >= 0; --bit) {
        Op13WriteReg(Base, OP13_PIN_MOSI_IO, ((Tx >> bit) & 1u) ? 2u : 0u);
        (void)Op13ReadReg(Base, OP13_PIN_MOSI_IO); /* ~150ns setup barrier */
        Op13WriteReg(Base, OP13_PIN_SCLK_IO, 2u);
        (void)Op13ReadReg(Base, OP13_PIN_SCLK_IO); /* ~150ns clock high barrier (~2 MHz SPI) */
        if (Op13ReadReg(Base, OP13_PIN_MISO_IO) & 1u) {
            rx |= (uint8_t)(1u << bit);
        }
        Op13WriteReg(Base, OP13_PIN_SCLK_IO, 0u);
    }
    return rx;
}

NTSTATUS
NxGeniInitialize(_Inout_ NxDeviceContext *Context)
{
    if (Context->SeBase == NULL || Context->SeLength < NX809J_SE19_MINIMUM_SIZE) {
        return STATUS_DEVICE_CONFIGURATION_ERROR;
    }

    /* Configure GPIO 48..51 as func=0 GPIO bit-bang SPI Mode 0 */
    Op13WriteReg(Context->SeBase, OP13_PIN_MISO_CFG, 0x0003u); /* input pull-up */
    Op13WriteReg(Context->SeBase, OP13_PIN_MOSI_CFG, 0x0200u); /* output */
    Op13WriteReg(Context->SeBase, OP13_PIN_SCLK_CFG, 0x0200u); /* output */
    Op13WriteReg(Context->SeBase, OP13_PIN_CS_CFG,   0x0200u); /* output */
    Op13WriteReg(Context->SeBase, OP13_PIN_MOSI_IO,  0u);
    Op13WriteReg(Context->SeBase, OP13_PIN_SCLK_IO,  0u);      /* CPOL=0 */
    Op13WriteReg(Context->SeBase, OP13_PIN_CS_IO,    2u);      /* CS idle high */

    Context->GeniReady = TRUE;
    NxDiagValue(Context, L"NXGeniReady", 1u);
    return STATUS_SUCCESS;
}

void
NxGeniShutdown(_Inout_ NxDeviceContext *Context)
{
    if (Context->SeBase != NULL && Context->GeniReady) {
        Op13WriteReg(Context->SeBase, OP13_PIN_SCLK_IO, 0u);
        Op13WriteReg(Context->SeBase, OP13_PIN_CS_IO,   2u);
    }
    Context->GeniReady = FALSE;
}

NTSTATUS
NxGeniWrite(_In_ NxDeviceContext *Context,
            _In_reads_bytes_(Length) const uint8_t *Buffer,
            _In_ size_t Length)
{
    size_t i;

    if (!Context->GeniReady || Context->SeBase == NULL) {
        return STATUS_DEVICE_NOT_READY;
    }
    if (Length == 0u) {
        return STATUS_SUCCESS;
    }

    Op13WriteReg(Context->SeBase, OP13_PIN_CS_IO, 0u);
    KeStallExecutionProcessor(2u);
    for (i = 0; i < Length; ++i) {
        (void)Op13SpiByte(Context->SeBase, Buffer[i]);
    }
    KeStallExecutionProcessor(2u);
    Op13WriteReg(Context->SeBase, OP13_PIN_CS_IO, 2u);
    return STATUS_SUCCESS;
}

NTSTATUS
NxGeniRead(_In_ NxDeviceContext *Context,
           _Out_writes_bytes_(Length) uint8_t *Buffer,
           _In_ size_t Length)
{
    size_t i;

    if (!Context->GeniReady || Context->SeBase == NULL) {
        return STATUS_DEVICE_NOT_READY;
    }
    if (Length == 0u) {
        return STATUS_SUCCESS;
    }

    Op13WriteReg(Context->SeBase, OP13_PIN_CS_IO, 0u);
    KeStallExecutionProcessor(2u);
    for (i = 0; i < Length; ++i) {
        Buffer[i] = Op13SpiByte(Context->SeBase, 0x00u);
    }
    KeStallExecutionProcessor(2u);
    Op13WriteReg(Context->SeBase, OP13_PIN_CS_IO, 2u);
    return STATUS_SUCCESS;
}

/* Single-CS TouchComm v1 message read: keeps CS asserted across header + payload + 0x5A tail */
NTSTATUS
NxGeniReadMessage(_In_ NxDeviceContext *Context,
                  _Out_writes_bytes_(Capacity) uint8_t *Buffer,
                  _In_ size_t Capacity,
                  _Out_ size_t *TotalLength)
{
    size_t i;
    uint16_t payload_length;
    size_t need;

    *TotalLength = 0u;
    if (!Context->GeniReady || Context->SeBase == NULL) {
        return STATUS_DEVICE_NOT_READY;
    }
    if (Capacity < SYNA_TCM_MESSAGE_HEADER_SIZE + 1u) {
        return STATUS_BUFFER_TOO_SMALL;
    }

    Op13WriteReg(Context->SeBase, OP13_PIN_CS_IO, 0u);
    KeStallExecutionProcessor(5u);

    for (i = 0; i < SYNA_TCM_MESSAGE_HEADER_SIZE; ++i) {
        Buffer[i] = Op13SpiByte(Context->SeBase, 0x00u);
    }

    if (Buffer[0] != SYNA_TCM_MESSAGE_MARKER) {
        KeStallExecutionProcessor(2u);
        Op13WriteReg(Context->SeBase, OP13_PIN_CS_IO, 2u);
        *TotalLength = SYNA_TCM_MESSAGE_HEADER_SIZE;
        return STATUS_DEVICE_PROTOCOL_ERROR;
    }

    payload_length = (uint16_t)((uint16_t)Buffer[2] | ((uint16_t)Buffer[3] << 8));
    if (payload_length > SYNA_TCM_MAX_PAYLOAD_SIZE ||
        SYNA_TCM_MESSAGE_HEADER_SIZE + (size_t)payload_length + 1u > Capacity) {
        KeStallExecutionProcessor(2u);
        Op13WriteReg(Context->SeBase, OP13_PIN_CS_IO, 2u);
        return STATUS_BUFFER_OVERFLOW;
    }

    if (payload_length == 0u) {
        Buffer[SYNA_TCM_MESSAGE_HEADER_SIZE] = SYNA_TCM_MESSAGE_PADDING;
        need = SYNA_TCM_MESSAGE_HEADER_SIZE + 1u;
    } else {
        need = SYNA_TCM_MESSAGE_HEADER_SIZE + (size_t)payload_length + 1u;
        for (i = SYNA_TCM_MESSAGE_HEADER_SIZE; i < need; ++i) {
            Buffer[i] = Op13SpiByte(Context->SeBase, 0x00u);
        }
    }

    KeStallExecutionProcessor(2u);
    Op13WriteReg(Context->SeBase, OP13_PIN_CS_IO, 2u);
    *TotalLength = need;
    return STATUS_SUCCESS;
}
