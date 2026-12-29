// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <Uefi.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PrintLib.h>
#include <Library/Op13Keys.h>
#include <Library/TimerLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>
#include <Protocol/Usb2HostController.h>
#include <Protocol/UsbIo.h>
#include <Protocol/EFIChargerEx.h>
#include "PortStatus.h"

STATIC EFI_GUID mPowerGuid =
  { 0xe07df17e, 0xe79e, 0x4150, { 0x93, 0x78, 0x50, 0x62, 0x3a, 0x14, 0x99, 0x4a } };

STATIC CONST CHAR16 *
Flag (EFI_STATUS Status, BOOLEAN Value)
{
  return EFI_ERROR (Status) ? L"--" : Value ? L"yes" : L"no";
}

STATIC VOID
Line (UINTN Y, UINTN Color, CONST CHAR16 *Format, ...)
{
  VA_LIST Args;
  CHAR16 Buffer[71];
  UINTN I;
  VA_START (Args, Format);
  UnicodeVSPrint (Buffer, sizeof (Buffer), Format, Args);
  VA_END (Args);
  for (I = StrLen (Buffer); I < ARRAY_SIZE (Buffer)-1; ++I) {
    Buffer[I] = L' ';
  }
  Buffer[I] = 0;
  gST->ConOut->SetAttribute (gST->ConOut, Color);
  gST->ConOut->SetCursorPosition (gST->ConOut, 4, Y);
  gST->ConOut->OutputString (gST->ConOut, Buffer);
}

#if OP13_DRP_TEST == 1
#include "Drp.h"
STATIC BOOLEAN mConfirm, mTried;
STATIC EFI_GUID mPmicGuid={0x7429eb07,0xf2e3,0x4a6b,{0xaa,0x96,0xc9,0x09,0xcd,0x95,0x6e,0xf7}};
STATIC EFI_GUID mTransportGuid={0x3bfcf64d,0x00cd,0x41cb,{0xbe,0xa5,0xa7,0x6c,0x3a,0x24,0x3d,0xed}};

STATIC BOOLEAN
NoPartner (VOID)
{
  DODGE_POWER *Power;
  EFI_CHARGER_EX_PROTOCOL *Charge;
  DODGE_SAMPLE S;
  BOOLEAN Charging=TRUE;
  if (EFI_ERROR (gBS->LocateProtocol (&mPowerGuid,NULL,(VOID **)&Power)) ||
      EFI_ERROR (gBS->LocateProtocol (&gChargerExProtocolGuid,NULL,(VOID **)&Charge)) ||
      !Charge || Charge->Revision!=CHARGER_EX_REVISION || !Charge->GetChargerPresence ||
      EFI_ERROR (Charge->GetChargerPresence (&Charging)) || Charging) { return FALSE; }
  ReadPort (Power,&S);
  return !EFI_ERROR (S.PortStatus) && !EFI_ERROR (S.VbusStatus) &&
         !S.Port.Attached && !S.Vbus;
}
STATIC VOID PauseForPort (VOID) { gBS->Stall (50000); }
STATIC VOID
DrpTest (VOID)
{
  OP13_DRP D={0};
  VOID *Transport=NULL;
  D.Detached=NoPartner;
  D.Pause=PauseForPort;
  Line (20,EFI_YELLOW,L"Negotiating DRP. Keep the port empty. Driver may take time.");
  EFI_STATUS Status=gBS->LocateProtocol (&mTransportGuid,NULL,&Transport);
  if (!EFI_ERROR (Status) && Transport) {
    Status=gBS->LocateProtocol (&mPmicGuid,NULL,(VOID **)&D.Pm);
    if (!EFI_ERROR (Status)) { Status=TryDualRole (&D); }
  } else { Status=EFI_NOT_FOUND; }
  if (EFI_ERROR (Status)) {
    Line (20,EFI_YELLOW,L"DRP stage %u: %r  CCI %08x",(UINT32)D.Stage,Status,D.LastCci);
  } else {
    Line (20,EFI_LIGHTCYAN,L"DRP accepted. Attach a passive hub. Check Hub/HID above.");
  }
}
#endif

STATIC VOID
Update (UINTN Tick)
{
  EFI_CHARGER_EX_PROTOCOL *Charge;
  DODGE_POWER *Power;
  DODGE_SAMPLE Sample;
  EFI_STATUS Provider, ChargerState, BatteryState, Status;
  EFI_HANDLE *Handles;
  UINTN Count, Hc, Usb, Hub, Hid, I;
  EFI_USB_IO_PROTOCOL *Io;
  EFI_USB_INTERFACE_DESCRIPTOR Desc;
  UINT32 Mv;
  BOOLEAN Charging;

  Power = NULL;
  Provider = gBS->LocateProtocol (&mPowerGuid, NULL, (VOID **)&Power);
  ReadPort (EFI_ERROR (Provider) ? NULL : Power, &Sample);
  Mv = 0;
  Charging = FALSE;
  ChargerState = BatteryState = EFI_UNSUPPORTED;
  Status = gBS->LocateProtocol (&gChargerExProtocolGuid, NULL, (VOID **)&Charge);
  if (!EFI_ERROR (Status) && Charge && Charge->Revision == CHARGER_EX_REVISION) {
    if (Charge->GetChargerPresence) {
      ChargerState = Charge->GetChargerPresence (&Charging);
    }
    if (Charge->GetBatteryVoltage) {
      BatteryState = Charge->GetBatteryVoltage (&Mv);
    }
  }
  Hc = Usb = Hub = Hid = 0;
  if (!EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &gEfiUsb2HcProtocolGuid, NULL, &Count, &Handles))) {
    Hc = Count;
    FreePool (Handles);
  }
  if (!EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &gEfiUsbIoProtocolGuid, NULL, &Count, &Handles))) {
    Usb = Count;
    for (I = 0; I < Count; ++I) {
      Status = gBS->HandleProtocol (Handles[I], &gEfiUsbIoProtocolGuid, (VOID **)&Io);
      if (EFI_ERROR (Status) || EFI_ERROR (Io->UsbGetInterfaceDescriptor (Io, &Desc))) {
        continue;
      }
      if (Desc.InterfaceClass == 9) { ++Hub; }
      if (Desc.InterfaceClass == 3) { ++Hid; }
    }
    FreePool (Handles);
  }
  Line (2, EFI_LIGHTCYAN, L"ONEPLUS 13    /    USB-C STATUS                       #%u", (UINT32)Tick);
  Line (4, EFI_LIGHTGRAY, L"Power protocol     %r     rev %lx", Provider,
        (!EFI_ERROR (Provider) && Power) ? Power->Revision : 0ULL);
  if (EFI_ERROR (Sample.PortStatus)) {
    Line (6, EFI_WHITE, L"Type-C             %r", Sample.PortStatus);
    Line (7, EFI_LIGHTGRAY, L"Port data          --");
  } else {
    Line (6, EFI_WHITE, L"Type-C             %s      data %s (%u)    power role %u",
        Sample.Port.Attached ? L"attached" : L"detached",
        !Sample.Port.Attached ? L"--" : Sample.Port.DataRole == 2 ? L"DFP" :
        Sample.Port.DataRole == 1 ? L"UFP" : L"--", Sample.Port.DataRole, Sample.Port.PowerRole);
    Line (7, EFI_LIGHTGRAY, L"Port data          %08x   %08x   %08x",
          Sample.Port.Vendor[0], Sample.Port.Vendor[1], Sample.Port.Vendor[2]);
  }
  Line (9, EFI_WHITE, L"VBUS detected      %s      %r", Flag (Sample.VbusStatus, Sample.Vbus), Sample.VbusStatus);
  Line (10, EFI_WHITE, L"Source ready       %s      %r", Flag (Sample.SourceStatus, Sample.SourceReady), Sample.SourceStatus);
  Line (11, EFI_LIGHTGRAY, L"Charger present    %s      %r", Flag (ChargerState, Charging), ChargerState);
  if (EFI_ERROR (BatteryState)) {
    Line (12, EFI_LIGHTGRAY, L"Battery            %r", BatteryState);
  } else {
    Line (12, EFI_LIGHTGRAY, L"Battery            %u mV", Mv);
  }
  Line (14, EFI_LIGHTCYAN, L"USB interfaces     HC %u     USB %u     Hub %u     HID %u",
        (UINT32)Hc, (UINT32)Usb, (UINT32)Hub, (UINT32)Hid);
#if OP13_DRP_TEST == 1
  Line (16,EFI_YELLOW,L"DRP lab: no forced VBUS. Leave cable and hub disconnected.");
  Line (18,EFI_WHITE,mConfirm ? L"Power: request dual role now    Volume +/-: cancel" :
        mTried ? L"Volume +/- or Power: back" : L"Vol Down: prepare DRP test    Volume Up or Power: back");
#else
  Line (16, EFI_YELLOW, L"Read only. Source ready does not mean the phone is sourcing.");
  Line (18, EFI_WHITE, L"Volume +/- or Power: back to menu");
#endif
}

EFI_STATUS
EFIAPI
UefiMain (IN EFI_HANDLE ImageHandle, IN EFI_SYSTEM_TABLE *SystemTable)
{
  EFI_EVENT Events[2];
  EFI_STATUS Status;
  EFI_INPUT_KEY Key;
  UINTN Index, Count, Tick;
  UINTN Attribute = gST->ConOut->Mode->Attribute;
  BOOLEAN Cursor = gST->ConOut->Mode->CursorVisible;

  gST->ConOut->SetAttribute (gST->ConOut, EFI_WHITE);
  gST->ConOut->ClearScreen (gST->ConOut);
  gST->ConOut->EnableCursor (gST->ConOut, FALSE);
  OP13_KEYS Keys = {GetTimeInNanoSecond (GetPerformanceCounter ())/1000000, TRUE};
  Events[0] = gST->ConIn->WaitForKey;
  Count = 1;
  if (!EFI_ERROR (gBS->CreateEvent (EVT_TIMER, 0, NULL, NULL, &Events[1]))) {
    if (!EFI_ERROR (gBS->SetTimer (Events[1], TimerPeriodic, 15000000))) {
      Count = 2;
    } else {
      gBS->CloseEvent (Events[1]);
    }
  }
  Tick = 0;
  Update (++Tick);
  for (;;) {
    Status = gBS->WaitForEvent (Count, Events, &Index);
    if (EFI_ERROR (Status)) {
      break;
    }
    if (Index != 0) {
      Update (++Tick);
      continue;
    }
    if (!EFI_ERROR (gST->ConIn->ReadKeyStroke (gST->ConIn, &Key)) &&
        Op13KeyAccepted (&Keys, Key, GetTimeInNanoSecond (GetPerformanceCounter ())/1000000)) {
#if OP13_DRP_TEST == 1
      if (!mTried && !mConfirm && Key.ScanCode==SCAN_DOWN) {
        mConfirm=TRUE;
        Update (++Tick);
        continue;
      }
      if (mConfirm && Key.UnicodeChar==CHAR_CARRIAGE_RETURN) {
        mConfirm=FALSE;
        mTried=TRUE;
        DrpTest ();
        Update (++Tick);
        continue;
      }
#endif
      break;
    }
  }
  if (Count == 2) {
    gBS->CloseEvent (Events[1]);
  }
  gST->ConOut->SetAttribute (gST->ConOut, Attribute);
  gST->ConOut->EnableCursor (gST->ConOut, Cursor);
  gST->ConOut->ClearScreen (gST->ConOut);
  return Status;
}
