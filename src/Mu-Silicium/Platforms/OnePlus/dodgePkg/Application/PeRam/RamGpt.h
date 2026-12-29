// SPDX-License-Identifier: BSD-2-Clause-Patent
// Both GPTs live in padding around the RAM copy. The verified FAT volume
// and the physical phone disk are never partitioned or resized.
#pragma once
#define PE_PAD      0x100000U
#define PE_TOTAL    (PE_SIZE + 2*PE_PAD)
#define PE_FIRST    (PE_PAD/PE_BLOCK)
#define PE_LAST     (PE_TOTAL/PE_BLOCK-1)
#define PE_ENTRIES  128U
#define PE_TABLE    (PE_ENTRIES*sizeof (EFI_PARTITION_ENTRY))
STATIC_ASSERT (sizeof (EFI_PARTITION_TABLE_HEADER) == 92, "GPT header");
STATIC_ASSERT (sizeof (EFI_PARTITION_ENTRY) == 128, "GPT entry");
STATIC_ASSERT (PE_PAD >= (2*PE_BLOCK+PE_TABLE), "GPT padding");
STATIC CONST EFI_GUID mRamGuid =
  { 0x4ad9172c, 0x8ff2, 0x4ffe, { 0xba, 0x76, 0xa3, 0xbf, 0x48, 0x51, 0x25, 0xd4 } };
STATIC CONST EFI_GUID mEspGuid =
  { 0x863c79c5, 0xd4c0, 0x4037, { 0x9d, 0x90, 0xb8, 0xcc, 0x71, 0xd4, 0xb5, 0xe4 } };

STATIC VOID
BuildRamGpt (UINT8 *Disk)
{
  MASTER_BOOT_RECORD *Mbr;
  EFI_PARTITION_TABLE_HEADER *Head, *Back;
  EFI_PARTITION_ENTRY *Part;
  UINT32 Blocks;

  ZeroMem (Disk, PE_PAD);
  ZeroMem (Disk+PE_TOTAL-PE_PAD, PE_PAD);
  Mbr = (MASTER_BOOT_RECORD *)Disk;
  Mbr->Signature = MBR_SIGNATURE;
  Mbr->Partition[0].StartSector = 2;
  Mbr->Partition[0].OSIndicator = PMBR_GPT_PARTITION;
  Mbr->Partition[0].EndHead = Mbr->Partition[0].EndSector = Mbr->Partition[0].EndTrack = 0xff;
  Mbr->Partition[0].StartingLBA[0] = 1;
  Blocks = PE_LAST;
  CopyMem (Mbr->Partition[0].SizeInLBA, &Blocks, sizeof (Blocks));

  Part = (EFI_PARTITION_ENTRY *)(Disk+2*PE_BLOCK);
  CopyGuid (&Part->PartitionTypeGUID, &gEfiPartTypeSystemPartGuid);
  CopyGuid (&Part->UniquePartitionGUID, &mEspGuid);
  Part->StartingLBA = PE_FIRST;
  Part->EndingLBA = PE_FIRST+PE_SIZE/PE_BLOCK-1;
  CopyMem (Part->PartitionName, L"OP13 RAM PE", sizeof (L"OP13 RAM PE"));
  CopyMem (Disk+PE_LAST*PE_BLOCK-PE_TABLE, Part, PE_TABLE);
  Head = (EFI_PARTITION_TABLE_HEADER *)(Disk+PE_BLOCK);
  Head->Header.Signature = EFI_PTAB_HEADER_ID;
  Head->Header.Revision = 0x00010000;
  Head->Header.HeaderSize = sizeof (*Head);
  Head->MyLBA = 1;
  Head->AlternateLBA = PE_LAST;
  Head->FirstUsableLBA = 2+PE_TABLE/PE_BLOCK;
  Head->LastUsableLBA = PE_LAST-1-PE_TABLE/PE_BLOCK;
  CopyGuid (&Head->DiskGUID, &mRamGuid);
  Head->PartitionEntryLBA = 2;
  Head->NumberOfPartitionEntries = PE_ENTRIES;
  Head->SizeOfPartitionEntry = sizeof (*Part);
  Head->PartitionEntryArrayCRC32 = CalculateCrc32 (Part, PE_TABLE);
  Back = (EFI_PARTITION_TABLE_HEADER *)(Disk+PE_LAST*PE_BLOCK);
  CopyMem (Back, Head, sizeof (*Head));
  Back->MyLBA = PE_LAST;
  Back->AlternateLBA = 1;
  Back->PartitionEntryLBA = PE_LAST-PE_TABLE/PE_BLOCK;
  Head->Header.CRC32 = CalculateCrc32 (Head, sizeof (*Head));
  Back->Header.CRC32 = CalculateCrc32 (Back, sizeof (*Back));
}
