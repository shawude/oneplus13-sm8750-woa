// SPDX-License-Identifier: BSD-2-Clause-Patent
// Shared by the dodge application and the host replay. All ranges are offsets
// into a private RAM copy. No disk handle is available to this code.
#pragma once
#define PE_SIZE         0x40000000U
#define PE_BLOCK        4096U
#define PE_WIM          37433344U
#define PE_WIM_END      (PE_WIM+963479725U)
#define PE_DELTA_LIMIT  (1500U*1024U)
#define PE_HEADER       112U

STATIC UINT32
PeU32 (CONST UINT8 *P)
{
  return (UINT32)P[0] | ((UINT32)P[1]<<8) | ((UINT32)P[2]<<16) | ((UINT32)P[3]<<24);
}

STATIC BOOLEAN
PeMatches (CONST UINT8 *Data, UINTN Size, CONST UINT8 *Expected)
{
  UINT8 Hash[32];
  return Sha256HashAll (Data, Size, Hash) && (CompareMem (Hash, Expected, sizeof Hash) == 0);
}

STATIC BOOLEAN
PeValidHeader (CONST UINT8 *D, UINTN Size)
{
  return (D != NULL) && (Size >= PE_HEADER) && (Size <= PE_DELTA_LIMIT) &&
         (CompareMem (D, "OP13PE02", 8) == 0) && (PeU32 (D+8) > 0) &&
         (PeU32 (D+8) <= 256) && (PeU32 (D+12) == PE_SIZE);
}

typedef struct {
  UINT32 Sector;
  UINT32 Bytes;
  CONST UINT8 *Data;
} PE_METADATA;
#include "Pe01Meta.h"

// Rebuild the known presentation of PE 01 only inside private memory.
// Contents of boot.wim, BCD, boot loaders and all other files are retained.
// Both full disk digests remain mandatory, even on the recovery path.
STATIC VOID
PeRestoreLayout (UINT8 *Ram)
{
  UINT32 *Fat = (UINT32 *)(Ram+32*PE_BLOCK);
  UINTN I;
  ZeroMem (Fat, 256*PE_BLOCK);
  Fat[0]=0x0FFFFFF8U;
  Fat[1]=0x0FFFFFFFU;
  for (I=2; I<=243821; ++I) {
    Fat[I]=(UINT32)(I+1);
  }
  Fat[3]=0;
  for (I=0; I<sizeof (mEnds)/sizeof (mEnds[0]); ++I) {
    Fat[mEnds[I]]=0x0FFFFFFFU;
  }
  CopyMem (Ram+288*PE_BLOCK, Ram+32*PE_BLOCK, 256*PE_BLOCK);
  for (I=0; I<sizeof (mMetadata)/sizeof (mMetadata[0]); ++I) {
    UINT8 *Out=Ram+mMetadata[I].Sector*PE_BLOCK;
    ZeroMem (Out, PE_BLOCK);
    CopyMem (Out, mMetadata[I].Data, mMetadata[I].Bytes);
  }
  ZeroMem (Ram+545*PE_BLOCK, PE_BLOCK);
  ZeroMem (Ram+PE_WIM_END, PE_SIZE-PE_WIM_END);
}

STATIC EFI_STATUS
PeUpdateRam (UINT8 *Ram, UINTN Capacity, CONST UINT8 *D, UINTN Size)
{
  UINTN  I, Cursor, Last, Dst, Src, N;
  if ((Ram == NULL) || (Capacity != PE_SIZE) || !PeValidHeader (D, Size)) {
    return EFI_INVALID_PARAMETER;
  }

  if (!PeMatches (Ram, PE_BLOCK, D+16) || CompareMem (mBaseHash, D+48, 32) != 0) {
    return EFI_INCOMPATIBLE_VERSION;
  }
  if (!PeMatches (Ram, PE_SIZE, mBaseHash)) {
    PeRestoreLayout (Ram);
    if (!PeMatches (Ram, PE_SIZE, mBaseHash)) {
      return EFI_INCOMPATIBLE_VERSION;
    }
  }

  Cursor = PE_HEADER;
  Last = 0;
  for (I = 0; I < PeU32 (D+8); ++I) {
    if (Size-Cursor < 12) {
      return EFI_BAD_BUFFER_SIZE;
    }
    Dst = PeU32 (D+Cursor);
    Src = PeU32 (D+Cursor+4);
    N   = PeU32 (D+Cursor+8);
    Cursor += 12;
    if ((N == 0) || (Dst < Last) || (Dst >= PE_SIZE) || (N > PE_SIZE-Dst)) {
      return EFI_BAD_BUFFER_SIZE;
    }
    if (Src == 0xFFFFFFFFU) {
      if (N > Size-Cursor) {
        return EFI_BAD_BUFFER_SIZE;
      }
      CopyMem (Ram+Dst, D+Cursor, N);
      Cursor += N;
    } else {
      if ((Src < PE_WIM+PE_BLOCK) || (Src >= PE_WIM_END) ||
          (N > PE_WIM_END-Src) || (Dst < PE_WIM_END)) {
        return EFI_BAD_BUFFER_SIZE;
      }
      CopyMem (Ram+Dst, Ram+Src, N);
    }
    Last = Dst+N;
  }
  if ((Cursor != Size) || !PeMatches (Ram, PE_SIZE, D+80)) {
    return EFI_CRC_ERROR;
  }
  return EFI_SUCCESS;
}
