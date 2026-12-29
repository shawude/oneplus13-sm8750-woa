// SPDX-License-Identifier: BSD-2-Clause-Patent
// Temporary, opt-in test. Only the registered RAM disk is a boot target.
#include <PiDxe.h>
#include <Library/BaseCryptLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/BaseLib.h>
#include <Library/DevicePathLib.h>
#include <Library/DxeServicesLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/UefiBootManagerLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>
#include <Protocol/BlockIo.h>
#include <Protocol/LoadedImage.h>
#include <Protocol/PartitionInfo.h>
#include <Protocol/RamDisk.h>
#include <Protocol/SimpleFileSystem.h>
#include <Protocol/DevicePath.h>
#include <Guid/Gpt.h>
#include <IndustryStandard/Mbr.h>
#include "Delta.h"
#include "RamGpt.h"

STATIC CONST EFI_GUID mPeDeltaGuid =
  { 0xc63a81e6, 0xff96, 0x457c, { 0xa7, 0x41, 0x4f, 0xb3, 0xe9, 0x5f, 0x8d, 0xb4 } };

STATIC EFI_STATUS
ReadOriginal (UINT8 *Ram, CONST UINT8 *BootHash)
{
  EFI_BLOCK_IO_PROTOCOL        *Io, *Match;
  EFI_PARTITION_INFO_PROTOCOL  *Info;
  EFI_HANDLE                   *Handles;
  UINTN                        Count, I, Pos;
  UINT32                       MediaId;
  EFI_STATUS                   Status;

  Match = NULL;
  MediaId = 0;
  EfiBootManagerConnectAll ();
  Status = gBS->LocateHandleBuffer (ByProtocol, &gEfiBlockIoProtocolGuid, NULL, &Count, &Handles);
  if (EFI_ERROR (Status)) {
    return Status;
  }
  for (I = 0; I < Count; ++I) {
    Status = gBS->HandleProtocol (Handles[I], &gEfiBlockIoProtocolGuid, (VOID **)&Io);
    if (EFI_ERROR (Status) || Io->Media->RemovableMedia || !Io->Media->MediaPresent ||
        !Io->Media->LogicalPartition || Io->Media->BlockSize != PE_BLOCK ||
        Io->Media->LastBlock != PE_SIZE/PE_BLOCK-1 || Io->Media->IoAlign > EFI_PAGE_SIZE) {
      continue;
    }
    // Some Qualcomm PartitionDxe builds do not install PartitionInfo. The
    // boot-sector fingerprint and full PE 01 hash remain mandatory either way.
    Status = gBS->HandleProtocol (Handles[I], &gEfiPartitionInfoProtocolGuid, (VOID **)&Info);
    if (!EFI_ERROR (Status) && ((Info->Type != PARTITION_TYPE_GPT) ||
        (CompareMem (Info->Info.Gpt.PartitionName, L"hybridswap", sizeof (L"hybridswap")) != 0))) {
      continue;
    }
    Status = Io->ReadBlocks (Io, Io->Media->MediaId, 0, PE_BLOCK, Ram);
    if (EFI_ERROR (Status) || !PeMatches (Ram, PE_BLOCK, BootHash)) {
      continue;
    }
    if (Match != NULL) {
      FreePool (Handles);
      return EFI_NO_MAPPING;
    }
    Match = Io;
    MediaId = Io->Media->MediaId;
  }
  FreePool (Handles);
  if (Match == NULL) {
    return EFI_NOT_FOUND;
  }
  for (Pos = 0; Pos < PE_SIZE; Pos += SIZE_1MB) {
    Status = Match->ReadBlocks (Match, MediaId, Pos/PE_BLOCK, SIZE_1MB, Ram+Pos);
    if (EFI_ERROR (Status)) {
      return Status;
    }
    if (Pos % (SIZE_1MB*256) == 0) {
      Print (L".");
    }
  }
  return EFI_SUCCESS;
}

STATIC EFI_STATUS
BootRam (EFI_HANDLE Parent, EFI_DEVICE_PATH_PROTOCOL *DiskPath, CONST CHAR16 **Step)
{
  EFI_DEVICE_PATH_PROTOCOL   *Path, *Tail, *Partition;
  EFI_LOADED_IMAGE_PROTOCOL  *Image;
  EFI_BLOCK_IO_PROTOCOL      *Io;
  HARDDRIVE_DEVICE_PATH      Hd;
  EFI_HANDLE                 Disk, Child;
  EFI_STATUS                 Status;
  EFI_HANDLE                 Root;

  *Step = L"R1: RAM GPT controller";
  Tail = DiskPath;
  Status = gBS->LocateDevicePath (&gEfiBlockIoProtocolGuid, &Tail, &Root);
  if (EFI_ERROR (Status) || !IsDevicePathEnd (Tail)) {
    return EFI_NO_MEDIA;
  }
  gBS->ConnectController (Root, NULL, NULL, TRUE);
  ZeroMem (&Hd, sizeof (Hd));
  Hd.Header.Type = MEDIA_DEVICE_PATH;
  Hd.Header.SubType = MEDIA_HARDDRIVE_DP;
  SetDevicePathNodeLength (&Hd.Header, sizeof (Hd));
  Hd.PartitionNumber = 1;
  Hd.PartitionStart = PE_FIRST;
  Hd.PartitionSize = PE_SIZE/PE_BLOCK;
  Hd.MBRType = MBR_TYPE_EFI_PARTITION_TABLE_HEADER;
  Hd.SignatureType = SIGNATURE_TYPE_GUID;
  CopyMem (Hd.Signature, &mEspGuid, sizeof (mEspGuid));
  Partition = AppendDevicePathNode (DiskPath, &Hd.Header);
  if (Partition == NULL) {
    return EFI_OUT_OF_RESOURCES;
  }
  *Step = L"R2: FAT32 on RAM GPT";
  Tail = Partition;
  Status = gBS->LocateDevicePath (&gEfiSimpleFileSystemProtocolGuid, &Tail, &Disk);
  if (!EFI_ERROR (Status) && !IsDevicePathEnd (Tail)) {
    Status = EFI_NOT_FOUND;
  }
  FreePool (Partition);
  if (EFI_ERROR (Status)) {
    return Status;
  }
  Status = gBS->HandleProtocol (Disk, &gEfiBlockIoProtocolGuid, (VOID **)&Io);
  if (EFI_ERROR (Status) || !Io->Media->LogicalPartition || Io->Media->BlockSize != PE_BLOCK ||
      Io->Media->LastBlock+1 != PE_SIZE/PE_BLOCK) {
    return EFI_NO_MAPPING;
  }
  *Step = L"R3: load EFI boot file";
  Path = FileDevicePath (Disk, EFI_REMOVABLE_MEDIA_FILE_NAME_AARCH64);
  if (Path == NULL) {
    return EFI_OUT_OF_RESOURCES;
  }
  Child = NULL;
  Status = gBS->LoadImage (TRUE, Parent, Path, NULL, 0, &Child);
  FreePool (Path);
  if (EFI_ERROR (Status)) {
    if (Child != NULL) {
      gBS->UnloadImage (Child);
    }
    return Status;
  }
  *Step = L"R4: verify RAM volume handle";
  Status = gBS->HandleProtocol (Child, &gEfiLoadedImageProtocolGuid, (VOID **)&Image);
  if (EFI_ERROR (Status) || Image->DeviceHandle != Disk) {
    gBS->UnloadImage (Child);
    return EFI_NO_MAPPING;
  }
  Print (L"Launching RAM PE. Choose OP13-WiFi first, then USB-C.\r\n");
  *Step = L"R5: Windows Boot Manager returned";
  return gBS->StartImage (Child, NULL, NULL);
}

EFI_STATUS
EFIAPI
UefiMain (IN EFI_HANDLE ImageHandle, IN EFI_SYSTEM_TABLE *SystemTable)
{
  EFI_STATUS                Status;
  EFI_RAM_DISK_PROTOCOL     *RamDisk;
  EFI_DEVICE_PATH_PROTOCOL  *Path, *Tail;
  EFI_HANDLE                Device;
  UINTN                     Bytes;
  UINT8                     *Ram, *Delta, *Disk;
  CONST CHAR16              *Step;
  EFI_INPUT_KEY             Key;
  UINTN                     Index;
  BOOLEAN                   Registered;

  gST->ConOut->ClearScreen (gST->ConOut);
  Print (L"OnePlus 13  |  v51 GPT  |  WinPE  Wi-Fi + USB-C  |  temporary RAM boot\r\n");
  Print (L"Reading the original 1 GiB PE. No partition update.\r\n");
  Disk = Delta = NULL;
  Registered = FALSE;
  Step = L"RAM disk driver";
  Status = gBS->LocateProtocol (&gEfiRamDiskProtocolGuid, NULL, (VOID **)&RamDisk);
  if (EFI_ERROR (Status)) {
    goto Exit;
  }
  Step = L"PE delta";
  Status = GetSectionFromAnyFv (&mPeDeltaGuid, EFI_SECTION_RAW, 0, (VOID **)&Delta, &Bytes);
  if (EFI_ERROR (Status)) {
    goto Exit;
  }
  if (!PeValidHeader (Delta, Bytes)) {
    Status = EFI_COMPROMISED_DATA;
    goto Exit;
  }
  Disk = AllocatePages (EFI_SIZE_TO_PAGES (PE_TOTAL));
  if (Disk == NULL) {
    Step = L"contiguous 1 GiB RAM";
    Status = EFI_OUT_OF_RESOURCES;
    goto Exit;
  }
  Ram = Disk+PE_PAD;
  Step = L"find / read PE 01";
  Status = ReadOriginal (Ram, Delta+16);
  if (EFI_ERROR (Status)) {
    goto Exit;
  }
  Print (L"\r\nVerifying PE 01 and RAM copy. Please wait.\r\n");
  Step = L"verify PE 01 and RAM image";
  Status = PeUpdateRam (Ram, PE_SIZE, Delta, Bytes);
  if (EFI_ERROR (Status)) {
    goto Exit;
  }
  Step = L"register RAM GPT";
  BuildRamGpt (Disk);
  Status = RamDisk->Register ((UINTN)Disk, PE_TOTAL, &gEfiVirtualDiskGuid, NULL, &Path);
  if (EFI_ERROR (Status)) {
    goto Exit;
  }
  Registered = TRUE;
  Status = BootRam (ImageHandle, Path, &Step);
  Tail = Path;
  // Do not free a live disk's backing pages if disconnect fails.
  if (!EFI_ERROR (gBS->LocateDevicePath (&gEfiBlockIoProtocolGuid, &Tail, &Device)) &&
      IsDevicePathEnd (Tail) && !EFI_ERROR (gBS->DisconnectController (Device, NULL, NULL)) &&
      !EFI_ERROR (RamDisk->Unregister (Path))) {
    Registered = FALSE;
  }
Exit:
  if (Delta != NULL) {
    FreePool (Delta);
  }
  Print (L"\r\nStopped at %s: %r (%lx).\r\n", Step, Status, (UINT64)Status);
  if (Status == EFI_INCOMPATIBLE_VERSION) {
    Print (L"PE 01 mismatch after RAM-only FAT recovery: %s. No write.\r\n",
      (Disk != NULL && PeMatches (Disk+PE_PAD+PE_WIM, PE_WIM_END-PE_WIM, mWimHash)) ?
      L"outside boot.wim" : L"boot.wim");
  }
  if ((Disk != NULL) && !Registered) {
    FreePages (Disk, EFI_SIZE_TO_PAGES (PE_TOTAL));
  }
  Print (L"Volume +/- or Power: back to menu.\r\n");
  while (!EFI_ERROR (gBS->WaitForEvent (1, &gST->ConIn->WaitForKey, &Index))) {
    if (!EFI_ERROR (gST->ConIn->ReadKeyStroke (gST->ConIn, &Key)) &&
        (Key.UnicodeChar != CHAR_NULL || Key.ScanCode != SCAN_NULL)) {
      break;
    }
  }
  return Status;
}
