// SPDX-License-Identifier: BSD-2-Clause-Patent
// OP13 preboot USB diagnostics. No block devices or shell protocols.
#include <Uefi.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/TimerLib.h>
#include <Library/PrintLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>
#include <Protocol/UsbFunctionIo.h>
#include <Protocol/GraphicsOutput.h>
#include "PhoneIo.h"

STATIC UINT64
NowMs (VOID)
{
  return GetTimeInNanoSecond (GetPerformanceCounter ())/1000000;
}

STATIC VOID
Line (UINTN Y,UINTN Color, CONST CHAR16 *Text)
{
  gST->ConOut->SetAttribute (gST->ConOut,Color);
  gST->ConOut->SetCursorPosition (gST->ConOut,3,Y);
  Print (L"%-68s",Text);
}

STATIC VOID
DisplayState (PHONE_LINK *L)
{
  CHAR16 Text[88];
  UnicodeSPrint (Text,sizeof (Text),L"Reset %u    Setup %u    Last %08x    Speed %u",
                 L->Wire.Resets,L->Setups,L->LastRequest,(UINT32)L->Wire.Speed);
  Line (10,EFI_LIGHTGRAY,Text);
  UnicodeSPrint (Text,sizeof (Text),L"Requests %u    Completed %u    Unsupported %u",
                 L->Packets,L->Wire.Completed,L->Rejects);
  Line (12,EFI_LIGHTGRAY,Text);
  Line (7,EFI_LIGHTCYAN,!L->Configured ? L"U1  Connect the PC directly. Waiting for configuration." :
      L->Wire.Completed ? L"U4  PC round trip OK. You may retry or exit." :
      L->Wire.Pending || L->Wire.Finishing ? L"U3  PC challenge received. Waiting for final ACK." :
      L"U2  Configured. Run the UEFI Link client on your PC.");
}

STATIC EFI_STATUS
StartLink (PHONE_LINK *L, CONST CHAR16 **Step)
{
  EFI_STATUS S;
  EFI_USBFN_IO_PROTOCOL *Io;
  *Step=L"USB function protocol";
  S=gBS->LocateProtocol (&gEfiUsbFunctionIoProtocolGuid,NULL,(VOID **)&Io);
  if (EFI_ERROR (S)) { return S; }
  if (Io==NULL || Io->Revision<EFI_USBFN_IO_PROTOCOL_REVISION ||
      !Io->StartController || !Io->StopController || !Io->Transfer || !Io->AbortTransfer ||
      !Io->ConfigureEnableEndpoints || !Io->SetEndpointStallState ||
      !Io->AllocateTransferBuffer || !Io->FreeTransferBuffer || !Io->EventHandler) {
    return EFI_UNSUPPORTED;
  }
  L->Io=Io;
  *Step=L"start controller";
  S=Io->StartController (Io);
  if (EFI_ERROR (S)) { return S; }
  L->Active=TRUE;
  *Step=L"allocate transfers";
  S=Io->AllocateTransferBuffer (Io,WIRE_DMA,(VOID **)&L->Control);
  if (!EFI_ERROR (S)) { S=Io->AllocateTransferBuffer (Io,WIRE_DMA,(VOID **)&L->Receive); }
  if (!EFI_ERROR (S)) { S=Io->AllocateTransferBuffer (Io,WIRE_DMA,(VOID **)&L->Send); }
  if (EFI_ERROR (S)) { return S; }
  L->Packet=512;
  if (L->ManualStatus && Io->Revision==0x10003 && ((OP13_FN_EX *)Io)->ConfigureEx) {
    *Step=L"configure USB 2/3";
    L->Extended=TRUE;
    return ((OP13_FN_EX *)Io)->ConfigureEx (Io,&mDeviceInfo,&mSsDeviceInfo);
  }
  *Step=L"configure USB 2.0 endpoints";
  return Io->ConfigureEnableEndpoints (Io,&mDeviceInfo);
}
STATIC EFI_STATUS
CloseLink (PHONE_LINK *L)
{
  EFI_STATUS Status;
  if (!L->Active) { return EFI_SUCCESS; }
  EFI_USBFN_IO_PROTOCOL *Io=L->Io;
  if (L->RxBusy) { Io->AbortTransfer (Io,1,RX); }
  if (L->TxBusy) { Io->AbortTransfer (Io,1,TX); }
  if (L->DataIn) { Io->AbortTransfer (Io,0,TX); }
  if (L->ExpectSel) { Io->AbortTransfer (Io,0,RX); }
  Status=Io->StopController (Io);
  // Keep DMA buffers allocated if the controller cannot be quiesced.
  if (EFI_ERROR (Status) && Status!=EFI_NOT_STARTED) { return Status; }
  if (L->Control) { Io->FreeTransferBuffer (Io,L->Control); }
  if (L->Receive) { Io->FreeTransferBuffer (Io,L->Receive); }
  if (L->Send) { Io->FreeTransferBuffer (Io,L->Send); }
  L->Active=FALSE;
  return EFI_SUCCESS;
}

EFI_STATUS EFIAPI
UefiMain (IN EFI_HANDLE ImageHandle, IN EFI_SYSTEM_TABLE *SystemTable)
{
  PHONE_LINK L={0};
  UINTN Attr=gST->ConOut->Mode->Attribute;
  BOOLEAN Cursor=gST->ConOut->Mode->CursorVisible;
  EFI_GRAPHICS_OUTPUT_PROTOCOL *Gop;
  EFI_USBFN_MESSAGE Msg;
  // Also reserve space for the Qualcomm-specific event payload extensions.
  union { EFI_USBFN_MESSAGE_PAYLOAD Msg; UINT8 Bytes[512]; } Payload;
  EFI_INPUT_KEY Key;
  EFI_STATUS Status,End;
  UINTN Size,Index;
  UINT64 Next,Start;
  CONST CHAR16 *Step;
  BOOLEAN Manual=TRUE,Again;
  CHAR16 Text[100];

  gST->ConOut->EnableCursor (gST->ConOut,FALSE);
  gST->ConOut->ClearScreen (gST->ConOut);
  Line (2,EFI_LIGHTCYAN,L"ONEPLUS 13    /    UEFI LINK    /    WinUSB  1209:0002");
  Line (4,EFI_WHITE,L"Status and echo only. No disk, files or shell.");
  Line (6,EFI_YELLOW,L"Remove any dock. Power: start    Vol +/-: back");
  do {
    Status=gBS->WaitForEvent (1,&gST->ConIn->WaitForKey,&Index);
    if (EFI_ERROR (Status)) { goto Exit; }
    if (EFI_ERROR (gST->ConIn->ReadKeyStroke (gST->ConIn,&Key))) { continue; }
    if (Key.ScanCode==SCAN_UP || Key.ScanCode==SCAN_DOWN || Key.ScanCode==SCAN_ESC) {
      Status=EFI_SUCCESS;goto Exit;
    }
    if (Key.UnicodeChar==CHAR_CARRIAGE_RETURN) { break; }
  } while (TRUE);
  do {
    Again=FALSE;
    ZeroMem (&L,sizeof (L));
    L.ManualStatus=Manual;
    if (!EFI_ERROR (gBS->HandleProtocol (gST->ConsoleOutHandle,&gEfiGraphicsOutputProtocolGuid,(VOID **)&Gop)) &&
        Gop && Gop->Mode && Gop->Mode->Info) {
      L.Wire.Width=(UINT16)Gop->Mode->Info->HorizontalResolution;
      L.Wire.Height=(UINT16)Gop->Mode->Info->VerticalResolution;
    }
    Line (6,EFI_LIGHTGRAY,Manual ? L"EP0 A   /   explicit status" : L"EP0 B   /   controller status");
    Line (7,EFI_LIGHTGRAY,L"Starting, please wait...");
    Line (14,EFI_WHITE,L"Volume Up: back     Volume Down: retry other EP0 mode");
    Line (16,EFI_LIGHTGRAY,L"");
    Line (18,EFI_LIGHTGRAY,L"");
    Status=StartLink (&L,&Step);
    Start=Next=NowMs ();
    while (!EFI_ERROR (Status)) {
      if (!EFI_ERROR (gST->ConIn->ReadKeyStroke (gST->ConIn,&Key))) {
        if (Key.ScanCode==SCAN_UP || Key.ScanCode==SCAN_ESC) { break; }
        if (Key.ScanCode==SCAN_DOWN) { Again=TRUE;break; }
        if (Key.UnicodeChar==CHAR_CARRIAGE_RETURN && NowMs ()-Start>750) { break; }
      }
      UINT64 Now=NowMs ();
      if (Now>=Next) {
        DisplayState (&L);
        Next=Now+500;
      }
      if (Now-Start>=300000) { Status=EFI_TIMEOUT;Step=L"5 minute session";break; }
      L.Wire.Uptime=(UINT32)((Now-Start)/1000);
      Step=L"poll";
      Msg=EfiUsbMsgNone;
      Size=sizeof (Payload);
      Status=L.Io->EventHandler (L.Io,&Msg,&Size,&Payload.Msg);
      if (Status==EFI_NOT_READY || (!EFI_ERROR (Status) && Msg==EfiUsbMsgNone)) {
        Status=EFI_SUCCESS;
        gBS->Stall (100);
        continue;
      }
      if (!EFI_ERROR (Status)) {
        Step=L"USB event";
        Status=LinkEvent (&L,Msg,&Payload.Msg,Size);
      }
    }
    if (EFI_ERROR (Status)) {
      // Preserve the last event before teardown, even on very early errors.
      DisplayState (&L);
      UnicodeSPrint (Text,sizeof (Text),L"Event %u   SpeedRaw %u   Rev %x   SS %u",
        L.LastEvent,L.RawSpeed,L.Io?L.Io->Revision:0,(UINT32)L.Extended);
      Line (18,EFI_WHITE,Text);
    }
    End=CloseLink (&L);
    if (EFI_ERROR (End)) { Status=End;Step=L"stop controller";Again=FALSE; }
    if (EFI_ERROR (Status)) {
      UnicodeSPrint (Text,sizeof (Text),L"%s: %r (%lx)",Step,Status,(UINT64)Status);
      Line (16,EFI_YELLOW,Text);
      Line (14,EFI_WHITE,EFI_ERROR (End) ? L"Volume Up: return" : L"Volume Up: return    Volume Down: retry");
      while (!EFI_ERROR (gBS->WaitForEvent (1,&gST->ConIn->WaitForKey,&Index))) {
        if (EFI_ERROR (gST->ConIn->ReadKeyStroke (gST->ConIn,&Key))) { continue; }
        if (Key.ScanCode==SCAN_DOWN && !EFI_ERROR (End)) { Again=TRUE;break; }
        if (Key.ScanCode==SCAN_UP || Key.ScanCode==SCAN_ESC ||
            Key.UnicodeChar==CHAR_CARRIAGE_RETURN) { break; }
      }
      Status=EFI_SUCCESS; // Error has already been displayed and acknowledged.
    }
    Manual=!Manual;
  } while (Again);
Exit:
  gST->ConOut->SetAttribute (gST->ConOut,Attr);
  gST->ConOut->EnableCursor (gST->ConOut,Cursor);
  return Status;
}
