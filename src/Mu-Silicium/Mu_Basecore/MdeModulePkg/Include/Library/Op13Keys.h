// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
// ButtonsDxe reports keystrokes, not key-up. Repeated Enter updates the quiet
// interval without opening the selected child a second time.
typedef struct {
  UINT64 LastEnter;
  BOOLEAN Active;
} OP13_KEYS;

STATIC BOOLEAN
Op13KeyAccepted (OP13_KEYS *Keys, EFI_INPUT_KEY Key, UINT64 NowMs)
{
  BOOLEAN Accept;
  if (Key.UnicodeChar == CHAR_CARRIAGE_RETURN) {
    Accept = !Keys->Active || (NowMs-Keys->LastEnter >= 470);
    Keys->LastEnter = NowMs;
    Keys->Active = TRUE;
    return Accept;
  }
  if (Key.ScanCode == SCAN_UP || Key.ScanCode == SCAN_DOWN ||
      Key.ScanCode == SCAN_LEFT || Key.ScanCode == SCAN_ESC) {
    Keys->Active = FALSE;
    return TRUE;
  }
  // No partial or modifier-only keystroke should trigger a repaint.
  return Key.ScanCode != SCAN_NULL || Key.UnicodeChar != CHAR_NULL;
}
