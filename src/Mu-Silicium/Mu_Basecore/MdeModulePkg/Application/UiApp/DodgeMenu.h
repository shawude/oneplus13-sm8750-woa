// SPDX-License-Identifier: BSD-2-Clause-Patent
// Phone navigation shared with the host replay. Up at the first row returns.
// Only a separate confirmation can dispatch storage, FFU, EDL and shell actions.
#pragma once
typedef enum {
  OpBack, OpContinue, OpRam, OpUsb, OpMore, OpReset, OpOff,
  OpSetup, OpShell, OpStorage, OpFfu, OpEdl, OpAccept, OpLink, OpCard
} OP13_ACTION;

typedef struct {
  OP13_ACTION Action;
  CONST CHAR16 *Title;
  CONST CHAR16 *Label;
  CONST CHAR16 *Hint;
  CONST CHAR16 *Note;
} OP13_ITEM;

STATIC CONST OP13_ITEM mHome[] = {
  {OpContinue, L"启动 Windows", L"INTERNAL", L"从内置存储启动", L"继续引导 Windows 或 WinPE"},
#if OP13_RAM_PE == 1
#if defined (OP13_WIFI_BENCH) && OP13_WIFI_BENCH == 1
  {OpRam, L"WinPE 测试", L"RAM TEST", L"Wi-Fi AUTO / USB C8", L"从 PE 01 载入，仅当前启动"},
#else
  {OpRam, L"WinPE 测试", L"RAM TEST", L"Wi-Fi Q5 与 USB C8", L"从 PE 01 载入，仅当前启动"},
#endif
#endif
  {OpUsb, L"USB-C 状态", L"TYPE-C", L"查看 USB 与电源状态", L"可接入外设，按电源键返回"},
  {OpMore, L"高级工具", L"TOOLS", L"UEFI 设置与维护工具", L"可选返回主菜单"},
  {OpReset, L"重启系统", L"RESTART", L"退出当前 UEFI", L"重新启动手机"},
  {OpOff, L"关机", L"POWER OFF", L"关闭手机电源", L"按电源键确认"}
};
STATIC CONST OP13_ITEM mMore[] = {
  {OpBack, L"返回主菜单", L"BACK", L"返回启动菜单", L"按电源键返回"},
  {OpSetup, L"UEFI 设置", L"SETUP", L"引导管理与设备设置", L"按音量上到主项可返回"},
  {OpLink, L"USB-C 调试", L"PC LINK", L"用 USB-C 接入电脑", L"仅测试，按音量上返回"},
  {OpShell, L"UEFI Shell", L"CONSOLE", L"音量键选择，电源键输入", L"选 EXIT 返回"},
  {OpCard, L"UFS 与 RPMB", L"STORAGE", L"查看 RPMB 容量与状态", L"仅查看，按音量上返回"},
  {OpStorage, L"大容量存储", L"USB DISK", L"将手机存储挂载到电脑", L"按音量上退出"},
  {OpFfu, L"FFU 刷机模式", L"FFU", L"进入固件刷新模式", L"维护工具"},
  {OpEdl, L"9008 刷机模式", L"EDL", L"重启进入 9008 模式", L"维护工具"}
};
STATIC CONST OP13_ITEM mConfirm[] = {
  {OpBack, L"取消并返回", L"CANCEL", L"取消当前选择", L"按电源键返回"},
  {OpAccept, L"确认进入", L"CONFIRM", L"按电源键确认", L"可按音量上取消"}
};
typedef struct {
  UINTN Page;
  UINTN Row;
  UINTN ParentRow;
  UINTN ToolRow;
} OP13_NAV;

STATIC UINTN
Op13Pitch (UINTN Count)
{
  return Count>7 ? 35 : Count>6 ? 39 : 45;
}

STATIC CONST OP13_ITEM *
Op13Rows (UINTN Page, UINTN *Count)
{
  if (Page == 2) {
    *Count = ARRAY_SIZE (mConfirm);
    return mConfirm;
  }
  if (Page == 1) {
    *Count = ARRAY_SIZE (mMore);
    return mMore;
  }
  *Count = ARRAY_SIZE (mHome);
  return mHome;
}

STATIC OP13_ACTION
Op13Step (OP13_NAV *N, EFI_INPUT_KEY Key)
{
  UINTN Count;
  CONST OP13_ITEM *Rows;
  OP13_ACTION Action;

  Rows = Op13Rows (N->Page, &Count);
  if (Key.ScanCode == SCAN_DOWN) {
    N->Row = (N->Row+1) % Count;
    return OpBack;
  }
  if (Key.ScanCode == SCAN_UP && N->Row > 0) {
    --N->Row;
    return OpBack;
  }
  if (Key.ScanCode == SCAN_ESC || Key.ScanCode == SCAN_LEFT || Key.ScanCode == SCAN_UP) {
    Action = OpBack;
  } else if (Key.UnicodeChar == CHAR_CARRIAGE_RETURN) {
    Action = Rows[N->Row].Action;
  } else {
    return OpBack;
  }
  if (Action == OpBack) {
    if (N->Page == 2) {
      N->Page = 1;
      N->Row = 0;
    } else if (N->Page == 1) {
      N->Page = 0;
      N->Row = N->ParentRow;
    } else {
      N->Row = 0;
    }
    return OpBack;
  }
  if (Action == OpMore) {
    N->ParentRow = N->Row;
    N->Row = 0;
    N->Page = 1;
    return OpBack;
  }
  if (Action == OpShell || Action == OpStorage || Action == OpFfu || Action == OpEdl) {
    N->ToolRow = N->Row;
    N->Row = 0;
    N->Page = 2;
    return OpBack;
  }
  if (Action == OpAccept) {
    Action = mMore[N->ToolRow].Action;
    N->Page = 1;
    N->Row = 0;
  }
  return Action;
}
