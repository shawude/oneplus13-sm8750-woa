// SPDX-License-Identifier: BSD-2-Clause-Patent
// Read-only subset of dodge UsbPwrCtrlDxe 0x10003. ABI reference:
// https://github.com/skb8/bootmenu-dodge/blob/main/firmware/Usb.c
// DataRole describes the USB data path. Do not infer a power role from it.
#pragma once
typedef struct {
  UINT8 Attached;
  UINT8 Reserved[3];
  UINT32 PowerRole;
  UINT32 DataRole;
  UINT32 Vendor[3];
} DODGE_PORT;

typedef EFI_STATUS (EFIAPI *DODGE_FLAG_QUERY)(UINT8, BOOLEAN *);
typedef EFI_STATUS (EFIAPI *DODGE_PORT_QUERY)(UINT8, DODGE_PORT *);

typedef struct {
  UINT64 Revision;
  VOID *Reserved1;
  DODGE_FLAG_QUERY Detect;
  DODGE_FLAG_QUERY SourceReady;
  VOID *Reserved2[2];
  DODGE_PORT_QUERY Query;
} DODGE_POWER;

STATIC_ASSERT (sizeof (DODGE_PORT) == 24 && OFFSET_OF (DODGE_PORT, DataRole) == 8, "dodge port ABI");
STATIC_ASSERT (OFFSET_OF (DODGE_POWER, Detect) == 16 && OFFSET_OF (DODGE_POWER, SourceReady) == 24 &&
               OFFSET_OF (DODGE_POWER, Query) == 48, "dodge power ABI");

typedef struct {
  DODGE_PORT Port;
  BOOLEAN Vbus;
  BOOLEAN SourceReady;
  EFI_STATUS PortStatus;
  EFI_STATUS VbusStatus;
  EFI_STATUS SourceStatus;
} DODGE_SAMPLE;

STATIC VOID
ReadPort (CONST DODGE_POWER *Power, DODGE_SAMPLE *Sample)
{
  ZeroMem (Sample, sizeof (*Sample));
  Sample->PortStatus = Sample->VbusStatus = Sample->SourceStatus = EFI_UNSUPPORTED;
  if (Power == NULL || Power->Revision != 0x10003 || Power->Query == NULL ||
      Power->Detect == NULL || Power->SourceReady == NULL) {
    return;
  }
  Sample->PortStatus = Power->Query (0, &Sample->Port);
  Sample->VbusStatus = Power->Detect (0, &Sample->Vbus);
  Sample->SourceStatus = Power->SourceReady (0, &Sample->SourceReady);
  if (Sample->Port.Attached > 1) {
    Sample->PortStatus = EFI_COMPROMISED_DATA;
  }
  if (Sample->Vbus > 1) {
    Sample->VbusStatus = EFI_COMPROMISED_DATA;
  }
  if (Sample->SourceReady > 1) {
    Sample->SourceStatus = EFI_COMPROMISED_DATA;
  }
}
