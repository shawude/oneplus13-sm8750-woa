// SPDX-License-Identifier: BSD-2-Clause-Patent
// Compact local editor at the real Shell prompt. Do not replace ConIn or
// intercept input to a script, application, or child command.
#pragma once
#include <Library/TimerLib.h>
#include <Library/Op13Keys.h>
#include "Op13Pad.h"

STATIC VOID
PadRow (UINTN Row, UINTN Width, UINTN Color, CONST CHAR16 *Text)
{
  CHAR16 Line[160];
  UINTN I;
  for (I=0; I<Width && Text[I]; ++I) { Line[I]=Text[I]; }
  for (; I<Width; ++I) { Line[I]=L' '; }
  Line[Width]=0;
  gST->ConOut->SetAttribute (gST->ConOut, Color);
  gST->ConOut->SetCursorPosition (gST->ConOut, 0, Row);
  gST->ConOut->OutputString (gST->ConOut, Line);
}

STATIC EFI_STATUS
Op13ReadCommand (CHAR16 *Line, UINTN *Size, UINTN Cols, UINTN Rows)
{
  OP13_PAD P={PadQuick,0,0,FALSE,FALSE,FALSE};
  OP13_KEYS Gate={GetTimeInNanoSecond (GetPerformanceCounter ())/1000000, TRUE};
  EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *Out=gST->ConOut;
  EFI_INPUT_KEY Key;
  EFI_STATUS Status;
  OP13_PAD_RESULT Result=PadEditing;
  UINTN Index,Base,Width,Count,Item,Color,Capacity,Attr;
  BOOLEAN Cursor;
  CHAR16 Prev[2],Focus[2],Next[2],Text[184];
  if (Cols<40 || Rows<8 || *Size<10) { return EFI_UNSUPPORTED; }
  Capacity=MIN (*Size/sizeof (CHAR16),256);
  Width=MIN (Cols-1,159);
  Cursor=Out->Mode->CursorVisible;
  Attr=Out->Mode->Attribute;
  Out->EnableCursor (Out,FALSE);
  Out->OutputString (Out,L"\r\n\r\n\r\n\r\n");
  Base=(UINTN)Out->Mode->CursorRow;
  if (Base<3 || Base>=Rows) {
    Out->EnableCursor (Out,Cursor);
    return EFI_UNSUPPORTED;
  }
  Base-=3;
  Line[0]=0;
  for (;;) {
    Count=PadItems (&P);
    Item=P.Sub ? P.Index : P.Group;
    Color=P.Full ? EFI_YELLOW : EFI_LIGHTCYAN;
    PadRow (Base,Width,EFI_LIGHTGRAY,
      Cols>=68 ? L"VOL +/-  Select    POWER  Pick    BACK  Groups    EXIT  Return to menu" :
      L"VOL +/- select   POWER pick   EXIT menu");
    UnicodeSPrint (Text,sizeof (Text),L"%s %u/%u   %s  < %s >  %s",
      P.Sub ? mGroup[P.Group] : (P.Upper ? L"CAPS" : L"Keys"),
      (UINT32)Item+1,(UINT32)Count,PadName (&P,(Item+Count-1)%Count,Prev),
      PadName (&P,Item,Focus),PadName (&P,(Item+1)%Count,Next));
    PadRow (Base+1,Width,Color,Text);
    PadRow (Base+2,Width,EFI_DARKGRAY,P.Full ? L"Command full. Use Del or Clear." :
      P.Sub ? L"Select Back to change groups." : L"Quick: ver, help, map, ls ...   RUN executes the line below.");
    UnicodeSPrint (Text,sizeof (Text),L"%s%s_",P.Length>Width-6 ? L"... " : L"> ",
      Line+(P.Length>Width-6 ? P.Length-(Width-6) : 0));
    PadRow (Base+3,Width,EFI_WHITE,Text);
    do {
      Status=gBS->WaitForEvent (1,&gST->ConIn->WaitForKey,&Index);
      if (EFI_ERROR (Status)) { break; }
      Status=gST->ConIn->ReadKeyStroke (gST->ConIn,&Key);
      if (Status==EFI_NOT_READY) { continue; }
      if (EFI_ERROR (Status) || Op13KeyAccepted (&Gate, Key, GetTimeInNanoSecond (GetPerformanceCounter ())/1000000)) { break; }
    } while (TRUE);
    if (EFI_ERROR (Status)) { Result=PadQuit; break; }
    Result=PadPress (&P,Line,Capacity,Key);
    if (Result!=PadEditing) { break; }
  }
  for (Index=0; Index<4; ++Index) { PadRow (Base+Index,Width,Attr,L""); }
  Out->SetCursorPosition (Out,0,Base);
  Out->EnableCursor (Out,Cursor);
  if (Result==PadQuit) {
    // Discard pending text. Use the Shell's own exit flag, not the input line.
    Line[0]=0;
    *Size=0;
    ShellCommandRegisterExit (FALSE,0);
    return EFI_ABORTED;
  }
  *Size=P.Length*sizeof (CHAR16);
  Out->OutputString (Out,L"> ");
  Out->OutputString (Out,Line);
  Out->OutputString (Out,L"\r\n");
  return EFI_SUCCESS;
}
