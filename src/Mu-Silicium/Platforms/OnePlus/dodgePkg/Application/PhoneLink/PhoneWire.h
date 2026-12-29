// SPDX-License-Identifier: BSD-2-Clause-Patent
// The entire PC-facing vocabulary. No shell, script, file, storage access,
// address fields, diagnostic dumps, variable writes, or power commands.
#pragma once
#define OP13_BOARD_REV 51
#define OP13_REQUEST 16
#define OP13_REPLY 32
typedef struct {
  UINT32 Nonce;
  UINT32 Completed;
  UINT32 Resets;
  UINT32 Uptime;
  UINT16 Width;
  UINT16 Height;
  UINT8 Speed;
  BOOLEAN Pending;
  BOOLEAN Finishing;
} OP13_WIRE;

STATIC VOID
WireReset (OP13_WIRE *W)
{
  W->Nonce = 0;
  W->Pending = W->Finishing = FALSE;
}

STATIC VOID
WirePut (UINT8 *P, UINT32 Word)
{
  P[0]=(UINT8)Word;
  P[1]=(UINT8)(Word>>8);
  P[2]=(UINT8)(Word>>16);
  P[3]=(UINT8)(Word>>24);
}

STATIC UINT32
WireGet (CONST UINT8 *P)
{
  return P[0] | ((UINT32)P[1]<<8) | ((UINT32)P[2]<<16) | ((UINT32)P[3]<<24);
}

STATIC BOOLEAN
WireRequest (OP13_WIRE *W, CONST UINT8 *In, UINTN N, UINT8 *Out)
{
  UINT32 Token;
  if (N!=OP13_REQUEST || W->Finishing) { return FALSE; }
  Token=WireGet (In+8);
  if (!Token || WireGet (In+12)!=~Token) { return FALSE; }
  if (CompareMem (In,"DGE1PING",8)==0) {
    W->Nonce=Token;
    W->Pending=TRUE;
    CopyMem (Out,"DGE1PONG",8);
  } else if (W->Pending && W->Nonce==Token && CompareMem (In,"DGE1ACK!",8)==0) {
    W->Pending=FALSE;
    W->Finishing=TRUE;
    CopyMem (Out,"DGE1DONE",8);
  } else {
    return FALSE;
  }
  WirePut (Out+8,Token);
  WirePut (Out+12,OP13_BOARD_REV | ((UINT32)W->Speed<<16));
  WirePut (Out+16,W->Resets);
  WirePut (Out+20,W->Completed + (W->Finishing?1U:0U));
  WirePut (Out+24,W->Uptime);
  WirePut (Out+28,W->Width | ((UINT32)W->Height<<16));
  return TRUE;
}

STATIC VOID
WireSent (OP13_WIRE *W)
{
  if (W->Finishing) {
    ++W->Completed;
    WireReset (W);
  }
}
