// SPDX-License-Identifier: BSD-2-Clause-Patent
// Landscape canvas. The portrait panel rotation follows GraphicsConsoleDxe.
#pragma once
#define OP_W 1000
#define OP_H 448
#define OP_BG 0x0c111a
#define OP_INK 0xf5f7fb
#define OP_DIM 0x9cacc4
#define OP_LINE 0x263346
#define OP_ACCENT 0x70e6d4
#define OP_WARN 0xffb770
STATIC UINT32 *mOpPixels;

STATIC VOID
OpBox (UINTN X, UINTN Y, UINTN Width, UINTN Height, UINT32 Color)
{
  UINTN I;
  if ((X >= OP_W) || (Y >= OP_H) || Width > OP_W-X || Height > OP_H-Y) {
    return;
  }
  for (I = 0; I < Height; ++I) {
    SetMem32 (&mOpPixels[(Y+I)*OP_W+X], Width*sizeof (UINT32), Color);
  }
}

STATIC VOID
OpText (UINTN X, UINTN Y, UINTN Scale, UINT32 Color, CONST CHAR16 *String);

STATIC VOID
OpPaint (CONST OP13_NAV *N)
{
  UINTN I, Count, Top, Y, Pitch;
  UINT32 Accent, Fore;
  CONST OP13_ITEM *Rows, *Focus, *Info;
  CHAR16 Number[8];

  Rows = Op13Rows (N->Page, &Count);
  Focus = &Rows[N->Row];
  Info = N->Page == 2 ? &mMore[N->ToolRow] : Focus;
  Accent = N->Page == 2 ? OP_WARN : OP_ACCENT;
  OpBox (0, 0, OP_W, OP_H, OP_BG);
  OpBox (51, 25, 32, 32, 0xef3344);
  OpText (59, 31, 1, OP_INK, L"1+");
  OpText (98, 31, 1, OP_INK, L"ONEPLUS 13");
  OpText (204, 31, 1, OP_DIM, L"SM8750  /  DODGE");
  OpText (794, 31, 1, OP_DIM, L"UEFI");
  OpText (851, 31, 1, Accent, OP13_RAM_PE ? L"v51 RAM" : L"v51 USB");
  OpBox (51, 75, 896, 1, OP_LINE);

  OpBox (53, 123, 19, 3, Accent);
  OpText (83, 115, 1, Accent, N->Page == 2 ? L"确认" : Info->Label);
  OpText (51, 152, 2, OP_INK, Info->Title);
  OpText (54, 216, 1, OP_INK, Info->Hint);
  OpText (54, 247, 1, OP_DIM, Info->Note);
  if (N->Page == 2) {
    OpText (54, 307, 1, OP_WARN, L"确认进入当前模式？");
  } else {
    OpText (54, 307, 1, OP_DIM, N->Page == 0 ? L"启动菜单" : L"高级工具");
    for (I = 0; I < Count; ++I) {
      OpBox (54+I*28, 341, 21, 3, I==N->Row ? Accent : OP_LINE);
    }
  }

  Pitch = Op13Pitch (Count);
  Top = (OP_H-Count*Pitch)/2;
  for (I = 0; I < Count; ++I) {
    Y = Top+I*Pitch;
    Fore = I==N->Row ? OP_BG : OP_INK;
    if (I == N->Row) {
      OpBox (475, Y, 470, Pitch-3, Accent);
      OpText (906, Y+(Pitch-22)/2, 1, OP_BG, L">");
    } else {
      OpBox (475, Y, 470, Pitch-3, 0x141d2b);
    }
    Number[0] = L'0';
    Number[1] = (CHAR16)(L'1'+I);
    Number[2] = 0;
    OpText (500, Y+(Pitch-22)/2, 1, I==N->Row ? 0x175047 : OP_DIM, Number);
    OpText (552, Y+(Pitch-22)/2, 1, Fore, Rows[I].Title);
    if (I != N->Row) {
      OpText (818, Y+(Pitch-22)/2, 1, OP_DIM, Rows[I].Label);
    }
  }
  OpBox (51, 379, 896, 1, OP_LINE);
  OpText (54, 398, 1, OP_INK, L"音量 + / -");
  OpText (161, 398, 1, OP_DIM, L"上下选择");
  OpText (285, 398, 1, OP_INK, L"电源键");
  OpText (351, 398, 1, OP_DIM, L"确认");
  if (N->Page != 0) {
    OpText (712, 398, 1, Accent, L"选返回或按音量上到主项");
  } else {
    OpText (778, 398, 1, OP_DIM, L"一加 13  /  主菜单");
  }
}
