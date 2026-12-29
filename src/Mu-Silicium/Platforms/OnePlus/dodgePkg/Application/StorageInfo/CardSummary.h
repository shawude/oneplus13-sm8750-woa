// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
// CardInfo is the ordinary UFS metadata protocol. Never open the protected
// logical unit. A reliable write limit is not an RPMB write counter.
typedef struct {
  UINT32 Seen;
  UINT32 Ufs;
  UINT32 Size;
  UINT32 Reliable;
  BOOLEAN Conflict;
  EFI_STATUS Last;
} OP13_CARD_SUMMARY;

STATIC VOID
ReadCardSummary (EFI_MEM_CARDINFO_PROTOCOL *Info, OP13_CARD_SUMMARY *S)
{
  MEM_CARD_INFO Card;
  ++S->Seen;
  if (Info==NULL || Info->Revision!=EFI_MEM_CARD_INFO_PROTOCOL_REVISION || Info->GetCardInfo==NULL) {
    S->Last=EFI_UNSUPPORTED;
    return;
  }
  ZeroMem (&Card,sizeof (Card));
  S->Last=Info->GetCardInfo (Info,&Card);
  if (!EFI_ERROR (S->Last) && CompareMem (Card.card_type,"UFS",3)==0) {
    ++S->Ufs;
    if (Card.rpmb_size_in_byte!=0) {
      if (S->Size && S->Size!=Card.rpmb_size_in_byte) { S->Conflict=TRUE; }
      S->Size=Card.rpmb_size_in_byte;
      S->Reliable=Card.reliable_write_count;
    }
  }
  // The vendor structure also contains serial numbers. Do not retain them.
  ZeroMem (&Card,sizeof (Card));
}
