// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <Uefi.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DevicePathLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>
#include <Protocol/EFICardInfo.h>
#include "CardSummary.h"

extern EFI_GUID gEfiUfsRPMBGuid;

STATIC BOOLEAN
HasRpmbPath (VOID)
{
  EFI_HANDLE *Handles;
  EFI_DEVICE_PATH_PROTOCOL *Node;
  UINTN Count,I;
  BOOLEAN Found=FALSE;
  if (EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol,&gEfiDevicePathProtocolGuid,NULL,&Count,&Handles))) {
    return FALSE;
  }
  for (I=0; I<Count && !Found; ++I) {
    Node=DevicePathFromHandle (Handles[I]);
    if (!Node || !IsDevicePathValid (Node,4096)) { continue; }
    for (; !IsDevicePathEnd (Node); Node=NextDevicePathNode (Node)) {
      if (DevicePathType (Node)==HARDWARE_DEVICE_PATH && DevicePathSubType (Node)==HW_VENDOR_DP &&
          DevicePathNodeLength (Node)>=sizeof (VENDOR_DEVICE_PATH) &&
          CompareMem ((UINT8 *)Node+sizeof (EFI_DEVICE_PATH_PROTOCOL),&gEfiUfsRPMBGuid,sizeof (EFI_GUID))==0) {
        Found=TRUE;
        break;
      }
    }
  }
  FreePool (Handles);
  return Found;
}

EFI_STATUS EFIAPI
UefiMain (IN EFI_HANDLE ImageHandle, IN EFI_SYSTEM_TABLE *Table)
{
  EFI_HANDLE *Handles;
  EFI_MEM_CARDINFO_PROTOCOL *Info;
  EFI_INPUT_KEY Key;
  OP13_CARD_SUMMARY S={0};
  UINTN I,Count,Attr=gST->ConOut->Mode->Attribute;
  EFI_STATUS Status;
  S.Last=EFI_NOT_FOUND;
  Status=gBS->LocateHandleBuffer (ByProtocol,&gEfiMemCardInfoProtocolGuid,NULL,&Count,&Handles);
  if (!EFI_ERROR (Status)) {
    for (I=0; I<Count; ++I) {
      if (!EFI_ERROR (gBS->HandleProtocol (Handles[I],&gEfiMemCardInfoProtocolGuid,(VOID **)&Info))) {
        ReadCardSummary (Info,&S);
      }
    }
    FreePool (Handles);
  }
  gST->ConOut->ClearScreen (gST->ConOut);
  gST->ConOut->SetAttribute (gST->ConOut,EFI_LIGHTCYAN);
  Print (L"\r\n   ONEPLUS 13    /    UFS + RPMB    /    READ ONLY\r\n\r\n");
  gST->ConOut->SetAttribute (gST->ConOut,EFI_WHITE);
  Print (L"   Card info handles    %u     UFS %u\r\n",S.Seen,S.Ufs);
  Print (L"   RPMB device path     %s\r\n",HasRpmbPath ()?L"reported":L"not reported");
  if (S.Conflict) {
    Print (L"   RPMB capacity        inconsistent UFS reports\r\n");
  } else if (S.Size) {
    Print (L"   RPMB capacity        %u bytes\r\n",S.Size);
    if (S.Reliable) { Print (L"   Reliable write count %u (device capability)\r\n",S.Reliable); }
  } else {
    Print (L"   RPMB capacity        not reported\r\n   CardInfo status      %r\r\n", S.Last);
  }
  Print (L"\r\n   No protected data, keys or counter accessed.\r\n");
  Print (L"   Not reported does not establish absence.\r\n\r\n");
  gST->ConOut->SetAttribute (gST->ConOut,EFI_LIGHTCYAN);
  Print (L"   Volume +/- or Power to return\r\n");
  while (!EFI_ERROR (gBS->WaitForEvent (1,&gST->ConIn->WaitForKey,&I))) {
    if (!EFI_ERROR (gST->ConIn->ReadKeyStroke (gST->ConIn,&Key)) &&
        (Key.ScanCode==SCAN_UP || Key.ScanCode==SCAN_DOWN || Key.ScanCode==SCAN_ESC ||
         Key.UnicodeChar==CHAR_CARRIAGE_RETURN)) { break; }
  }
  gST->ConOut->SetAttribute (gST->ConOut,Attr);
  return EFI_SUCCESS;
}
