// SPDX-License-Identifier: BSD-2-Clause-Patent
// OnePlus 13 only. Transport ABI checked against PmicGlinkDxe 3a7cb058.
// See skb8/bootmenu-dodge firmware/Ucsi.c and UCSI 1.x. No source-only mode,
// PPM reset, power-role override or direct access to a regulator.
#pragma once
typedef struct {
  UINT64 Revision;
  EFI_STATUS (EFIAPI *Read)(VOID **, UINT8);
  EFI_STATUS (EFIAPI *Write)(VOID *, UINT8);
  VOID *Other[5];
  EFI_STATUS (EFIAPI *Open)(VOID);
  EFI_STATUS (EFIAPI *State)(BOOLEAN *);
} OP13_PM;
STATIC_ASSERT (OFFSET_OF (OP13_PM, Open)==64 && OFFSET_OF (OP13_PM, State)==72, "dodge PMIC ABI");
typedef struct {
  OP13_PM *Pm;
  BOOLEAN (*Detached)(VOID);
  VOID (*Pause)(VOID);
  UINT32 LastCci;
  UINT8 Stage;
} OP13_DRP;

STATIC EFI_STATUS
DrpRead (OP13_DRP *D, UINT8 *Block)
{
  BOOLEAN Open=FALSE;
  EFI_STATUS Status=D->Pm->State (&Open);
  if (EFI_ERROR (Status)) { return Status; }
  if (Open!=TRUE) { return EFI_NOT_READY; }
  VOID *Buffer=Block;
  ZeroMem (Block,48);
  Status=D->Pm->Read (&Buffer,48);
  if (EFI_ERROR (Status)) { return Status; }
  if (Buffer!=Block || Block[1]!=1) { return EFI_INCOMPATIBLE_VERSION; }
  D->LastCci=(UINT32)Block[4]|((UINT32)Block[5]<<8)|((UINT32)Block[6]<<16)|((UINT32)Block[7]<<24);
  return EFI_SUCCESS;
}

STATIC EFI_STATUS
DrpSend (OP13_DRP *D,UINT32 Command,UINT32 Expected,UINT8 *Buffer)
{
  UINT8 Out[48]={0};
  for (UINTN I=0; I<4; ++I) { Out[8+I]=(UINT8)(Command>>(8*I)); }
  EFI_STATUS Status=D->Pm->Write (Out,48);
  if (EFI_ERROR (Status)) { return Status; }
  for (UINTN I=0; I<25; ++I) {
    Status=DrpRead (D,Buffer);
    if (EFI_ERROR (Status)) { return Status; }
    if (!(D->LastCci & BIT28) && (D->LastCci & Expected)) { return EFI_SUCCESS; }
    D->Pause ();
  }
  return EFI_TIMEOUT;
}

STATIC EFI_STATUS
DrpCommand (OP13_DRP *D,UINT32 Command,UINTN Need,UINT8 *Result)
{
  UINT8 B[48];
  EFI_STATUS Status=DrpRead (D,B);
  if (EFI_ERROR (Status)) { return Status; }
  // Never acknowledge an outstanding transaction owned by another client.
  if (D->LastCci & (BIT28|BIT31|BIT30|BIT25)) { return EFI_NOT_READY; }
  if (!D->Detached ()) { return EFI_ACCESS_DENIED; }
  Status=DrpSend (D,Command,BIT31,B);
  if (EFI_ERROR (Status)) { return Status; }
  UINT32 Cci=D->LastCci;
  UINTN Size=(Cci>>8)&0xff;
  if (Size>=Need && Size<=16 && Need) { CopyMem (Result,B+16,Need); }
  Status=DrpSend (D,0x20004u,BIT29,B);
  if (EFI_ERROR (Status)) { return Status; }
  if ((Cci|D->LastCci)&BIT25) { return EFI_UNSUPPORTED; }
  if ((Cci|D->LastCci)&BIT30) { return EFI_DEVICE_ERROR; }
  if (Size<Need || Size>16) { return EFI_BAD_BUFFER_SIZE; }
  return EFI_SUCCESS;
}

STATIC EFI_STATUS
TryDualRole (OP13_DRP *D)
{
  UINT8 Data[16];
  EFI_STATUS Status;
  BOOLEAN Open=FALSE;
  D->Stage=1;
  if (!D->Pm || D->Pm->Revision!=0x1000B || !D->Pm->Open || !D->Pm->State ||
      !D->Pm->Read || !D->Pm->Write) { return EFI_UNSUPPORTED; }
  if (!D->Detached ()) { return EFI_ACCESS_DENIED; }
  Status=D->Pm->State (&Open);
  if (EFI_ERROR (Status) || Open>1) { return EFI_NOT_READY; }
  if (!Open) {
    Status=D->Pm->Open ();
    if (EFI_ERROR (Status)) { return Status; }
  }
  D->Stage=2;
  Status=DrpCommand (D,0x06u,16,Data);
  if (EFI_ERROR (Status)) { return Status; }
  if ((Data[4]&127)!=1 || !(Data[5]&1)) { return EFI_UNSUPPORTED; }
  D->Stage=3;
  Status=DrpCommand (D,0x10007u,2,Data);
  if (EFI_ERROR (Status)) { return Status; }
  if (!(Data[0]&4) || (Data[1]&3)!=3) { return EFI_UNSUPPORTED; }
  D->Stage=4;
  Status=DrpCommand (D,0x10012u,4,Data);
  if (EFI_ERROR (Status)) { return Status; }
  if (Data[2]&BIT3) { return EFI_ACCESS_DENIED; }
  D->Stage=5;
  // SET_CCOM, connector 1, DRP only. The PPM chooses the safe negotiated role.
  return DrpCommand (D,0x02010008u,0,NULL);
}
