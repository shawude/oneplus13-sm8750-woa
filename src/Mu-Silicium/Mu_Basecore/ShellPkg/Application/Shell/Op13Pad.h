// SPDX-License-Identifier: BSD-2-Clause-Patent
// The pad edits one local command line. A token alone never runs a command.
#pragma once
typedef enum {
  PadExit, PadQuick, PadAf, PadGl, PadMr, PadSz, PadNumbers, PadPath,
  PadSigns, PadOther, PadShift, PadSpace, PadDelete, PadClear, PadRun, PadCount
} OP13_GROUP;
typedef struct {
  UINTN Group;
  UINTN Index;
  UINTN Length;
  BOOLEAN Sub;
  BOOLEAN Upper;
  BOOLEAN Full;
} OP13_PAD;
STATIC CONST CHAR16 *CONST mGroup[PadCount] = {
  L"EXIT", L"Quick", L"a-f", L"g-l", L"m-r", L"s-z", L"0-9", L"Path",
  L"Signs", L"More", L"Shift", L"Space", L"Del", L"Clear", L"RUN"
};
STATIC CONST CHAR16 *CONST mQuick[] = {
  L"ver", L"help", L"map", L"devices", L"drivers", L"ls", L"pwd",
  L"fs0:", L"fs1:", L"cd ", L"cd ..", L"cls"
};
STATIC CONST CHAR16 *CONST mChars[] = {
  L"abcdef", L"ghijkl", L"mnopqr", L"stuvwxyz", L"0123456789",
  L":\\/. -_\"'?", L"*+=,;()[]<>|", L"!@#$%^&{}~\x0060"
};
STATIC UINTN
PadItems (CONST OP13_PAD *P)
{
  if (!P->Sub) { return PadCount; }
  if (P->Group == PadQuick) { return ARRAY_SIZE (mQuick)+1; }
  return 1+StrLen (mChars[P->Group-PadAf]);
}

STATIC CHAR16
PadChar (CONST OP13_PAD *P, UINTN Index)
{
  CHAR16 Ch = mChars[P->Group-PadAf][Index-1];
  if (P->Upper && Ch>=L'a' && Ch<=L'z') { Ch=(CHAR16)(Ch-L'a'+L'A'); }
  return Ch;
}

STATIC CONST CHAR16 *
PadName (CONST OP13_PAD *P, UINTN Index, CHAR16 *One)
{
  if (!P->Sub) { return Index == PadShift && P->Upper ? L"CAPS" : mGroup[Index]; }
  if (Index == 0) { return L"Back"; }
  if (P->Group == PadQuick) { return mQuick[Index-1]; }
  One[0]=PadChar (P, Index);
  One[1]=0;
  return One[0]==L' ' ? L"Space" : One;
}

STATIC VOID
PadAppend (OP13_PAD *P, CHAR16 *Line, UINTN Capacity, CONST CHAR16 *Text)
{
  UINTN N = StrLen (Text);
  if (P->Length>=Capacity || N>=Capacity-P->Length) { P->Full=TRUE; return; }
  CopyMem (Line+P->Length, Text, (N+1)*sizeof (CHAR16));
  P->Length+=N;
  P->Full=FALSE;
}
typedef enum { PadEditing, PadSubmit, PadQuit } OP13_PAD_RESULT;

STATIC OP13_PAD_RESULT
PadPress (OP13_PAD *P, CHAR16 *Line, UINTN Capacity, EFI_INPUT_KEY Key)
{
  UINTN Count=PadItems (P);
  UINTN *Item=P->Sub ? &P->Index : &P->Group;
  CHAR16 One[2]={0,0};
  if (Key.ScanCode==SCAN_UP || Key.ScanCode==SCAN_LEFT) {
    *Item=(*Item+Count-1)%Count;
  } else if (Key.ScanCode==SCAN_DOWN || Key.ScanCode==SCAN_RIGHT) {
    *Item=(*Item+1)%Count;
  } else if (Key.ScanCode==SCAN_ESC) {
    if (!P->Sub) { return PadQuit; }
    P->Sub=FALSE;
  } else if (Key.UnicodeChar==CHAR_BACKSPACE) {
    if (P->Length) { Line[--P->Length]=0; }
    P->Full=FALSE;
  } else if (Key.UnicodeChar>=32 && Key.UnicodeChar<=126) {
    One[0]=Key.UnicodeChar;
    PadAppend (P, Line, Capacity, One);
    P->Sub=FALSE;
    P->Group=PadRun;
  } else if (Key.UnicodeChar==CHAR_CARRIAGE_RETURN) {
    if (P->Sub) {
      if (P->Index==0) { P->Sub=FALSE; return PadEditing; }
      if (P->Group==PadQuick) {
        PadAppend (P, Line, Capacity, mQuick[P->Index-1]);
        P->Sub=FALSE;
        if (!P->Full) { P->Group=PadRun; }
      } else {
        One[0]=PadChar (P, P->Index);
        PadAppend (P, Line, Capacity, One);
      }
    } else if (P->Group==PadRun) {
      if (P->Length && !P->Full) { return PadSubmit; }
    } else if (P->Group==PadExit) {
      return PadQuit;
    } else if (P->Group==PadClear) {
      Line[0]=0;
      P->Length=0;
      P->Full=FALSE;
    } else if (P->Group==PadDelete) {
      if (P->Length) { Line[--P->Length]=0; }
      P->Full=FALSE;
    } else if (P->Group==PadSpace) {
      PadAppend (P, Line, Capacity, L" ");
    } else if (P->Group==PadShift) {
      P->Upper=!P->Upper;
    } else {
      P->Sub=TRUE;
      P->Index=1;
    }
  }
  return PadEditing;
}
