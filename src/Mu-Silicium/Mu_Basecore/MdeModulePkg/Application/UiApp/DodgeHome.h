// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <Library/BaseMemoryLib.h>
#include <Protocol/GraphicsOutput.h>
#include <Library/Op13Keys.h>
#include <Library/TimerLib.h>
#include <Library/ResetSystemLib.h>
#include "DodgeMenu.h"
#include "DodgeDraw.h"
#include "DodgeMotion.h"

EFI_STATUS CallFrontPage (VOID);
STATIC BOOLEAN mDrawError;
STATIC EFI_GUID mStorageInfoGuid =
  { 0x7d460449, 0x6807, 0x41ce, { 0xa7, 0x4b, 0x7d, 0xac, 0x47, 0xa3, 0x52, 0x81 } };
STATIC EFI_GUID mPhoneLinkAppGuid =
  { 0x43d4e352, 0x1508, 0x4ed9, { 0xb5, 0x9d, 0xb6, 0x9c, 0x54, 0x26, 0xc0, 0xb3 } };
STATIC EFI_GUID mUsbDiagAppGuid =
  { 0x8b237450, 0xbd40, 0x499d, { 0xa4, 0x4f, 0x91, 0x0a, 0xeb, 0x76, 0x28, 0x7a } };

STATIC VOID
OpText (UINTN X, UINTN Y, UINTN Scale, UINT32 Color, CONST CHAR16 *String)
{
  EFI_IMAGE_OUTPUT       Blt, *Output;
  EFI_FONT_DISPLAY_INFO  Info;
  EFI_STATUS             Status;
  UINTN                  Px, Py, W, H, I;
  UINT32                 *Glyph;
  W = 0;
  for (I = 0; String[I]; ++I) {
    W += (String[I] >= 0x2E80) ? 16 : 8;
  }
  H = 19;
  if (W == 0 || W > OP_W || X+Scale*W > OP_W || Y+Scale*H > OP_H) {
    mDrawError = TRUE;
    return;
  }
  ZeroMem (&Info, sizeof (Info));
  Info.ForegroundColor.Red = Info.ForegroundColor.Green = Info.ForegroundColor.Blue = 255;
  Blt.Width = (UINT16)W;
  Blt.Height = (UINT16)H;
  Glyph = AllocateZeroPool (W*H*sizeof (UINT32));
  if (Glyph == NULL) {
    mDrawError = TRUE;
    return;
  }
  Blt.Image.Bitmap = (EFI_GRAPHICS_OUTPUT_BLT_PIXEL *)Glyph;
  Output = &Blt;
  Status = gHiiFont->StringToImage (
                      gHiiFont, EFI_HII_IGNORE_IF_NO_GLYPH | EFI_HII_IGNORE_LINE_BREAK,
                      (CHAR16 *)String, &Info, &Output, 0, 0, NULL, NULL, NULL);
  if (EFI_ERROR (Status)) {
    mDrawError = TRUE;
  } else {
    for (Py = 0; Py < H; ++Py) {
      for (Px = 0; Px < W; ++Px) {
        if ((Glyph[Py*W+Px] & 0xFFFFFF) != 0) {
          OpBox (X+Px*Scale, Y+Py*Scale, Scale, Scale, Color);
        }
      }
    }
  }
  FreePool (Glyph);
}

typedef struct {
  EFI_GRAPHICS_OUTPUT_PROTOCOL *Gop;
  UINTN W, H, Scale, Left, Top;
  BOOLEAN Portrait, Valid, FullOnly;
  OP13_NAV LastNav;
  UINT32 *Last, *Next, *Tween, *Video;
} OP13_PANEL;

STATIC UINT64
Op13NowMs (VOID)
{
  return GetTimeInNanoSecond (GetPerformanceCounter ())/1000000;
}

STATIC VOID
Op13DiscardPanel (OP13_PANEL *P)
{
  if (P->Video != NULL) { FreePool (P->Video); }
  if (P->Tween != NULL) { FreePool (P->Tween); }
  if (P->Next != NULL) { FreePool (P->Next); }
  if (P->Last != NULL) { FreePool (P->Last); }
  ZeroMem (P, sizeof (*P));
  mOpPixels = NULL;
}

STATIC BOOLEAN
Op13PanelInit (OP13_PANEL *P)
{
  EFI_GRAPHICS_OUTPUT_PROTOCOL *Gop;
  UINTN W, H;
  if (gHiiFont == NULL || EFI_ERROR (gBS->HandleProtocol (
      gST->ConsoleOutHandle, &gEfiGraphicsOutputProtocolGuid, (VOID **)&Gop)) ||
      !Gop || !Gop->Mode || !Gop->Mode->Info) {
    return FALSE;
  }
  W = Gop->Mode->Info->HorizontalResolution;
  H = Gop->Mode->Info->VerticalResolution;
  if (P->Gop == Gop && P->Video && P->W == W && P->H == H) {
    return TRUE;
  }
  Op13DiscardPanel (P);
  P->Portrait = H > W;
  P->Scale = MIN ((P->Portrait ? H : W)/OP_W, (P->Portrait ? W : H)/OP_H);
  if (!P->Scale || W > 4096 || H > 4096) {
    return FALSE;
  }
  P->Gop = Gop;
  P->W = W;
  P->H = H;
  P->Left = (W-(P->Portrait ? OP_H : OP_W)*P->Scale)/2;
  P->Top = (H-(P->Portrait ? OP_W : OP_H)*P->Scale)/2;
  P->Video = AllocatePool (W*H*sizeof (*P->Video));
  P->Next = AllocatePool (OP13_PIXELS);
  if (!P->Video || !P->Next) {
    Op13DiscardPanel (P);
    return FALSE;
  }
  // With limited RAM only keep the single static screen. No framebuffer
  // persists while a different application or a boot loader is running.
  P->Last = AllocatePool (OP13_PIXELS);
  if (P->Last) {
    P->Tween = AllocatePool (OP13_PIXELS);
  }
  return TRUE;
}

STATIC EFI_STATUS
Op13Present (OP13_PANEL *P, CONST UINT32 *Src, BOOLEAN Full, BOOLEAN Page)
{
  UINTN X, Y, W, H, Y1;
  if (Full) {
    X = 0;
    Y = 0;
    W = P->W;
    H = P->H;
    SetMem32 (P->Video, W*H*sizeof (*P->Video), OP_BG);
    Op13Raster (P->Video+P->Top*W+P->Left, W, Src, P->Portrait, P->Scale, 0, 0, OP_W, OP_H);
  } else {
    // No console ClearScreen and no panel mode change between frames.
    Y1 = Page ? 425 : 373;
    X = P->Left + (P->Portrait ? OP_H-Y1 : 48)*P->Scale;
    Y = P->Top + (P->Portrait ? 48 : 83)*P->Scale;
    W = (P->Portrait ? Y1-83 : 900)*P->Scale;
    H = (P->Portrait ? 900 : Y1-83)*P->Scale;
    Op13Raster (P->Video, W, Src, P->Portrait, P->Scale, 48, 83, 900, Y1-83);
  }
  return P->Gop->Blt (P->Gop, (EFI_GRAPHICS_OUTPUT_BLT_PIXEL *)P->Video,
                      EfiBltBufferToVideo, 0, 0, X, Y, W, H, 0);
}

STATIC BOOLEAN
OpPaintPanel (OP13_PANEL *P, OP13_NAV *N, OP13_KEYS *Keys, EFI_INPUT_KEY *Pending, BOOLEAN *Ready)
{
  EFI_STATUS Status;
  UINT32 *Swap;
  UINT64 Start, Elapsed, NextFrame;
  UINTN Duration, Loops;
  BOOLEAN Page;
  if (!Op13PanelInit (P)) {
    return FALSE;
  }
  mOpPixels = P->Next;
  mDrawError = FALSE;
  OpPaint (N);
  mOpPixels = NULL;
  if (mDrawError) {
    return FALSE;
  }
  Page = P->LastNav.Page != N->Page;
  if (P->Valid && P->Tween && !P->FullOnly) {
    Duration = Page ? OP13_PAGE_MS : OP13_ROW_MS;
    Start = Op13NowMs ();
    NextFrame = 6;
    // Bound both elapsed time and iterations. If a GOP blit is slow, skip
    // missed frames. A real new keystroke jumps straight to the final frame.
    for (Loops = 0; Loops < 192; ++Loops) {
      Elapsed = Op13NowMs () - Start;
      if (Elapsed >= Duration) {
        break;
      }
      if (!EFI_ERROR (gST->ConIn->ReadKeyStroke (gST->ConIn, Pending)) &&
          Op13KeyAccepted (Keys, *Pending, Op13NowMs ())) {
        *Ready = TRUE;
        break;
      }
      if (Elapsed < NextFrame) {
        gBS->Stall (1000);
        continue;
      }
      Op13Tween (P->Tween, P->Last, P->Next, &P->LastNav, N, Op13Ease ((UINTN)Elapsed, Duration));
      if (EFI_ERROR (Op13Present (P, P->Tween, FALSE, Page))) {
        P->FullOnly = TRUE;
        break;
      }
      NextFrame = Elapsed + OP13_FRAME_MS;
    }
  }
  Status = Op13Present (P, P->Next, !P->Valid || P->FullOnly, Page);
  if (EFI_ERROR (Status) && P->Valid && !P->FullOnly) {
    P->FullOnly = TRUE;
    Status = Op13Present (P, P->Next, TRUE, Page);
  }
  if (!EFI_ERROR (Status) && P->Last) {
    P->LastNav = *N;
    P->Valid = TRUE;
    Swap = P->Last;
    P->Last = P->Next;
    P->Next = Swap;
  }
  return !EFI_ERROR (Status);
}

STATIC VOID
OpTextMenu (OP13_NAV *N)
{
  UINTN Count, I;
  CONST OP13_ITEM *Rows = Op13Rows (N->Page, &Count);
  gST->ConOut->ClearScreen (gST->ConOut);
  Print (L"\r\n  ONEPLUS 13  /  v51    音量键选择    电源键确认\r\n\r\n");
  if (N->Page == 2) {
    Print (L"  %s ?\r\n\r\n", mMore[N->ToolRow].Title);
  }
  for (I = 0; I < Count; ++I) {
    Print (L"  %s  %s\r\n\r\n", I==N->Row ? L">" : L" ", Rows[I].Title);
  }
  Print (L"  %s\r\n", Rows[N->Row].Note);
}

STATIC VOID
Op13KeyQuiet (VOID)
{
  EFI_EVENT Wait[2];
  EFI_INPUT_KEY Key;
  UINTN Index, Limit;
  Wait[0] = gST->ConIn->WaitForKey;
  if (EFI_ERROR (gBS->CreateEvent (EVT_TIMER, 0, NULL, NULL, &Wait[1]))) {
    return;
  }
  for (Limit = 0; Limit < 32; ++Limit) {
    if (EFI_ERROR (gBS->SetTimer (Wait[1], TimerRelative, 3500000)) ||
        EFI_ERROR (gBS->WaitForEvent (2, Wait, &Index)) || Index == 1 ||
        EFI_ERROR (gST->ConIn->ReadKeyStroke (gST->ConIn, &Key))) {
      break;
    }
  }
  gBS->CloseEvent (Wait[1]);
}

VOID
Op13Home (VOID)
{
  OP13_NAV Nav = {0};
  OP13_ACTION Which;
  EFI_INPUT_KEY Key;
  UINTN Index;
  EFI_STATUS Status;
  OP13_KEYS Keys = {0};
  OP13_PANEL Panel = {0};
  BOOLEAN Ready = FALSE;
  OP13_NAV Prev;
  BOOLEAN Refresh = TRUE;
  BOOLEAN OldCursor = gST->ConOut->Mode->CursorVisible;
#if OP13_WIFI_BENCH == 1 && OP13_RAM_PE == 1
  // Only a separately built RAM test image takes this path. No boot
  // entries or persistent settings are modified. Only Volume Up cancels.
  gST->ConOut->ClearScreen (gST->ConOut);
  Print (L"\r\n  OnePlus 13   /   Wi-Fi + USB cable test\r\n");
  Print (L"  Stay connected to the PC. Volume Up within 3s: menu.\r\n");
  Op13KeyQuiet ();
  for (Index=0;Index<300;++Index) {
    if (!EFI_ERROR (gST->ConIn->ReadKeyStroke (gST->ConIn,&Key)) &&
        Key.ScanCode==SCAN_UP) {
      break;
    }
    gBS->Stall (10000);
  }
  if (Index==300) {
    LaunchFvAppByGuid (&mPeRamAppGuid,L"OnePlus 13 Wi-Fi bench");
  }
  Keys.LastEnter=Op13NowMs ();
  Keys.Active=TRUE;
#endif
  for (;;) {
    if (Refresh) {
      gST->ConOut->EnableCursor (gST->ConOut, FALSE);
      if (!OpPaintPanel (&Panel, &Nav, &Keys, &Key, &Ready)) {
        Op13DiscardPanel (&Panel);
        OpTextMenu (&Nav);
      }
      // Keep the debounce interval measured from the physical key event.
      // Don't extend it by the duration of an ordinary transition.
      if (!Ready && Keys.Active && Op13NowMs () - Keys.LastEnter >= 470) {
        Keys.LastEnter = Op13NowMs ();
      }
      Refresh = FALSE;
    }
    if (!Ready) {
      Status = gBS->WaitForEvent (1, &gST->ConIn->WaitForKey, &Index);
      if (EFI_ERROR (Status)) {
        break;
      }
      if (EFI_ERROR (gST->ConIn->ReadKeyStroke (gST->ConIn, &Key)) ||
          !Op13KeyAccepted (&Keys, Key, Op13NowMs ())) {
        continue;
      }
    }
    Ready = FALSE;
    Prev = Nav;
    Which = Op13Step (&Nav, Key);
    if (Which == OpBack) {
      Refresh = (Prev.Page != Nav.Page || Prev.Row != Nav.Row);
      continue;
    }
    // When transferring input to a separate application, let the physical
    // power key settle. Drain queued repeats before it gets its own waiter.
    Op13DiscardPanel (&Panel);
    Op13KeyQuiet ();
    gST->ConOut->EnableCursor (gST->ConOut, OldCursor);
    Status = EFI_SUCCESS;
    switch (Which) {
      case OpContinue:
        gST->ConOut->ClearScreen (gST->ConOut);
        return;
#if OP13_RAM_PE == 1
      case OpRam:
        Status = LaunchFvAppByGuid (&mPeRamAppGuid, L"WinPE RAM Wi-Fi + USB-C");
        break;
#endif
      case OpUsb:
        Status = LaunchFvAppByGuid (&mUsbDiagAppGuid, L"USB-C");
        break;
      case OpCard:
        Status = LaunchFvAppByGuid (&mStorageInfoGuid, L"UFS and RPMB info");
        break;
      case OpLink:
        Status = LaunchFvAppByGuid (&mPhoneLinkAppGuid, L"OP13 UEFI Link");
        break;
      case OpSetup:
        Status = CallFrontPage ();
        Nav.Row = 0;
        break;
      case OpReset:
        // Only the local menu, outside storage mode. Use the dodge PSCI
        // library directly to avoid USB reset callbacks after MSD teardown.
        gST->ConOut->ClearScreen (gST->ConOut);
        Print (L"\r\n  Restarting (PSCI). If stalled hold Power + Vol Up for 10s.\r\n");
        ResetWarm ();
        Print (L"  Warm reset returned. Requesting cold reset.\r\n");
        ResetCold ();
        Print (L"  Reset returned. Going back to menu.\r\n");
        gBS->Stall (1500000);
        break;
      case OpOff:
        gST->ConOut->ClearScreen (gST->ConOut);
        Print (L"\r\n  Shutting down (PSCI).\r\n");
        ResetShutdown ();
        Print (L"  Shutdown returned. Going back to menu.\r\n");
        gBS->Stall (1500000);
        break;
      case OpShell:
        Status = LaunchFvAppByGuid (&mShellAppGuid, L"UEFI Shell");
        break;
      case OpStorage:
        Status = LaunchFvAppByGuid (&mMassStorageAppGuid, L"MassStorage");
        break;
      case OpFfu:
        Status = LaunchFvAppByGuid (&mUfpLoaderAppGuid, L"FFU Mode");
        break;
      case OpEdl:
        Status = UiFrontPageCallbackHandler (gFrontPagePrivate.HiiHandle, EFI_BROWSER_ACTION_CHANGED,
                                    FRONT_PAGE_KEY_EDL, 0, NULL, NULL);
        break;
      default:
        break;
    }
    if (EFI_ERROR (Status) && Status != EFI_ABORTED && Which != OpRam) {
      gST->ConOut->ClearScreen (gST->ConOut);
      Print (L"\r\n  ONEPLUS 13    /    %s\r\n\r\n  %r (%lx)\r\n",
        Which==OpShell ? L"Shell" : Which==OpStorage ? L"Mass storage" :
        Which==OpLink ? L"USB link" : Which==OpUsb ? L"USB status" :
        Which==OpCard ? L"UFS information" : Which==OpEdl ? L"EDL refused" : Which==OpFfu ? L"FFU loader" : L"Settings",
        Status,(UINT64)Status);
      Print (L"\r\n  Volume +/- or Power: back\r\n");
      while (!EFI_ERROR (gBS->WaitForEvent (1, &gST->ConIn->WaitForKey, &Index))) {
        if (!EFI_ERROR (gST->ConIn->ReadKeyStroke (gST->ConIn,&Key)) &&
            (Key.ScanCode!=SCAN_NULL || Key.UnicodeChar!=CHAR_NULL)) {
          break;
        }
      }
    }
    Keys.LastEnter = GetTimeInNanoSecond (GetPerformanceCounter ())/1000000;
    Keys.Active = TRUE;
    Refresh = TRUE;
  }
  Op13DiscardPanel (&Panel);
  gST->ConOut->EnableCursor (gST->ConOut, OldCursor);
}
