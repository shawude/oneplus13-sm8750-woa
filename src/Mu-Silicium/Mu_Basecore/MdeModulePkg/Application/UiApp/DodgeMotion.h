// SPDX-License-Identifier: BSD-2-Clause-Patent
// All positions are in the same 1000 x 448 coordinate space as DodgeDraw.
// Keep the two rendered endpoints. Animation never re-rasterizes a glyph.
#pragma once
#define OP13_ROW_MS   112
#define OP13_PAGE_MS  176
#define OP13_FRAME_MS  16
#define OP13_PIXELS (OP_W * OP_H * sizeof (UINT32))

STATIC UINTN
Op13Ease (UINTN Elapsed, UINTN Duration)
{
  UINTN R;
  if (Elapsed >= Duration) {
    return 256;
  }
  R = Duration - Elapsed;
  return 256 - (R * R * 256 + Duration * Duration / 2) / (Duration * Duration);
}

STATIC UINTN
Op13Lerp (UINTN A, UINTN B, UINTN T)
{
  return (A * (256 - T) + B * T + 128) >> 8;
}

STATIC UINT32
Op13Mix (UINT32 A, UINT32 B, UINTN T)
{
  UINTN Rb = (A & 0xFF00FF) * (256 - T) + (B & 0xFF00FF) * T;
  UINTN G  = (A & 0x00FF00) * (256 - T) + (B & 0x00FF00) * T;
  return (UINT32)(((Rb >> 8) & 0xFF00FF) | ((G >> 8) & 0x00FF00));
}

STATIC VOID
Op13Tween (
  UINT32 *Out, CONST UINT32 *From, CONST UINT32 *To,
  CONST OP13_NAV *Old, CONST OP13_NAV *New, UINTN T
  )
{
  UINTN X, Y, At, Count, First, Pitch, Bar, A, B, Line, Index, Marker, Reveal, Dim;
  INTN Offset, U;
  BOOLEAN Page, Forward, Adjacent;
  CONST UINT32 *Left;
  if (T == 0 || T >= 256) {
    CopyMem (Out, T == 0 ? From : To, OP13_PIXELS);
    return;
  }
  Page = Old->Page != New->Page;
  Forward = New->Page > Old->Page;
  CopyMem (Out, To, OP13_PIXELS);
  // Separate outgoing and incoming text. Never superimpose two titles.
  Left = T < 128 ? From : To;
  Dim = T < 128 ? 2*T : 2*(256-T);
  Offset = (INTN)((Dim * (Page ? 26 : 6)) >> 8);
  if ((T >= 128) == (Page ? Forward : New->Row > Old->Row)) {
    Offset = -Offset;
  }
  if (Page || New->Page != 2) {
    for (Y = 94; Y < 354; ++Y) {
      for (X = 50; X < 465; ++X) {
        U = Page ? (INTN)X + Offset : (INTN)Y + Offset;
        At = Page ? Y*OP_W+(UINTN)U : (UINTN)U*OP_W+X;
        Out[Y*OP_W+X] = Op13Mix (
          Page && (U < 50 || U >= 465) ? OP_BG : Left[At], OP_BG, Dim);
      }
    }
  }
  if (Page) {
    // Only the list moves horizontally. The header and rules stay anchored.
    Reveal = Op13Lerp (0, 470, T);
    for (Y = 83; Y < 373; ++Y) {
      At = Y*OP_W+475;
      if (Forward) {
        CopyMem (Out+At, From+At+Reveal, (470-Reveal)*sizeof (UINT32));
        CopyMem (Out+At+470-Reveal, To+At, Reveal*sizeof (UINT32));
      } else {
        CopyMem (Out+At, To+At+470-Reveal, Reveal*sizeof (UINT32));
        CopyMem (Out+At+Reveal, From+At, (470-Reveal)*sizeof (UINT32));
      }
    }
    for (Y = 394; Y < 424; ++Y) {
      for (X = 696; X < 948; ++X) {
        At = Y*OP_W+X;
        Out[At] = Op13Mix (Left[At], OP_BG, Dim);
      }
    }
    return;
  }
  Op13Rows (New->Page, &Count);
  Pitch = Op13Pitch (Count);
  Bar = Pitch-3;
  First = (OP_H - Count*Pitch)/2;
  A = First + Old->Row*Pitch;
  B = First + New->Row*Pitch;
  Line = Op13Lerp (A, B, T);
  Adjacent = (A+Pitch == B || B+Pitch == A);
  for (Y = First; Y < First+Count*Pitch; ++Y) {
    At = Y*OP_W+475;
    if (!Adjacent) {
      // On wrap don't make the selection appear to traverse unrelated tools.
      if ((Y >= A && Y < A+Bar) || (Y >= B && Y < B+Bar)) {
        for (X = 0; X < 470; ++X) {
          Out[At+X] = Op13Mix (From[At+X], To[At+X], T);
        }
      }
      continue;
    }
    // The tint moves over the text without moving the text baseline.
    if (Y >= Line && Y < Line+Bar) {
      if (Y >= A && Y < A+Bar) {
        CopyMem (Out+At, From+At, 470*sizeof (UINT32));
      } else if (Y < B || Y >= B+Bar) {
        SetMem32 (Out+At, 470*sizeof (UINT32), New->Page==2 ? OP_WARN : OP_ACCENT);
      }
    } else if (Y >= B && Y < B+Bar) {
      CopyMem (Out+At, From+At, 470*sizeof (UINT32));
    }
  }
  if (New->Page != 2) {
    Marker = 54+Op13Lerp (Old->Row*28, New->Row*28, T);
    for (Y = 334; Y < 351; ++Y) {
      SetMem32 (Out+Y*OP_W+50, 230*sizeof (UINT32), OP_BG);
    }
    for (Y = 341; Y < 344; ++Y) {
      for (Index = 0; Index < Count; ++Index) {
        SetMem32 (Out+Y*OP_W+54+Index*28, 21*sizeof (UINT32), OP_LINE);
      }
      SetMem32 (Out+Y*OP_W+Marker, 21*sizeof (UINT32), OP_ACCENT);
    }
  }
}

// Expand one logical rectangle directly into physical panel scanlines.
// The clockwise rotation matches GraphicsConsoleDxe on dodge.
STATIC VOID
Op13Raster (
  UINT32 *Dst, UINTN Stride, CONST UINT32 *Src, BOOLEAN Portrait, UINTN Scale,
  UINTN X0, UINTN Y0, UINTN Width, UINTN Height
  )
{
  UINTN X, Y, A, B, Row, Index, Columns = Portrait ? Height : Width;
  for (Y = 0; Y < (Portrait ? Width : Height); ++Y) {
    Row = Y*Scale*Stride;
    for (X = 0; X < Columns; ++X) {
      Index = Portrait ? (Y0+Height-1-X)*OP_W+X0+Y : (Y0+Y)*OP_W+X0+X;
      for (A = 0; A < Scale; ++A) {
        Dst[Row+X*Scale+A] = Src[Index];
      }
    }
    for (B = 1; B < Scale; ++B) {
      CopyMem (Dst+Row+B*Stride, Dst+Row, Columns*Scale*sizeof (UINT32));
    }
  }
}
