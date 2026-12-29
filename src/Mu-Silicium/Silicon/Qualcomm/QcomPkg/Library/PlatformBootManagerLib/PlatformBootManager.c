#include <Library/DebugLib.h>
#include <Library/IoLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/DeviceBootManagerLib.h>
#include <Library/RfsProtectionLib.h>
#include <Protocol/EFIScm.h>

#define SM8750_DWC3_BASE            0x0A600000ULL
#define DWC3_GCTL                   0xC110ULL
#define DWC3_GSNPSID                0xC120ULL
#define DWC3_GUSB2PHYCFG            0xC200ULL
#define DWC3_GUSB3PIPECTL           0xC2C0ULL
#define QSCRATCH_HS_PHY_CTRL        0x0A6F8810ULL

STATIC
VOID
ForceDwc3HostMode (
  IN CONST CHAR8 *Stage
  )
{
#if defined (OP13_DIRECT_HANDOFF) && OP13_DIRECT_HANDOFF == 1
  // A dedicated RAM test starts with the PC attached. Leave role selection
  // to the PE drivers and avoid changing the USB controller at BDS or EBS.
  (VOID)Stage;
  return;
#else
  UINT32 SnpsId = MmioRead32 (SM8750_DWC3_BASE + DWC3_GSNPSID);
  UINT32 Cap    = MmioRead32 (SM8750_DWC3_BASE);
  UINT32 Gctl   = MmioRead32 (SM8750_DWC3_BASE + DWC3_GCTL);
  UINT32 Phy2   = MmioRead32 (SM8750_DWC3_BASE + DWC3_GUSB2PHYCFG);
  UINT32 HsCtrl = MmioRead32 (QSCRATCH_HS_PHY_CTRL);

  DEBUG ((EFI_D_ERROR, "[USB:%a] ID=0x%08x Cap=0x%08x GCTL=0x%08x PHY2=0x%08x HSCtrl=0x%08x\n",
          Stage, SnpsId, Cap, Gctl, Phy2, HsCtrl));

  if (SnpsId == 0 || SnpsId == 0xFFFFFFFF) {
    return;
  }

  // Clear Device-mode forced VBUS/SESSVLD in QSCRATCH HS_PHY_CTRL
  HsCtrl &= ~((1U << 20) | (1U << 28));
  MmioWrite32 (QSCRATCH_HS_PHY_CTRL, HsCtrl);

  // Switch DWC3 PRTCAPDIR [13:12] to 1 (Host Mode) and disable clock gating (bit 0)
  Gctl = (Gctl & ~(3U << 12)) | (1U << 12) | 1U;
  MmioWrite32 (SM8750_DWC3_BASE + DWC3_GCTL, Gctl);

  // Keep USB2 HS PHY and USB3 PIPE awake (clear SUSPHY & ENBLSLPM)
  Phy2 &= ~((1U << 6) | (1U << 8));
  MmioWrite32 (SM8750_DWC3_BASE + DWC3_GUSB2PHYCFG, Phy2);

  UINT32 Phy3 = MmioRead32 (SM8750_DWC3_BASE + DWC3_GUSB3PIPECTL);
  Phy3 &= ~(1U << 17);
  MmioWrite32 (SM8750_DWC3_BASE + DWC3_GUSB3PIPECTL, Phy3);

  DEBUG ((EFI_D_ERROR, "[USB:%a] Forced HOST -> GCTL=0x%08x PHY2=0x%08x HSCtrl=0x%08x\n",
          Stage,
          MmioRead32 (SM8750_DWC3_BASE + DWC3_GCTL),
          MmioRead32 (SM8750_DWC3_BASE + DWC3_GUSB2PHYCFG),
          MmioRead32 (QSCRATCH_HS_PHY_CTRL)));
#endif
}

// ============================================================================
// OnePlus 13 (SM8750) Synaptics S3910 Power-On (RPMh ldob4 + SPMI v7 GPIO3)
// and TLMM Bit-Bang SPI Identify Probe (v36)
// ============================================================================
#define CMD_DB_BASE                 0x81C60000ULL
#define CMD_DB_MAGIC                0x0C0330DBU
#define RSC_DRV2_BASE               0x16520000ULL
#define RSC_TCS_BASE                (RSC_DRV2_BASE + 0xD00ULL)
#define RSC_TCS_STRIDE              672U
#define RSC_CMD_STRIDE              24U
#define SPMI_CORE_BASE              0x0C400000ULL
#define SPMI_CNFG_BASE              0x0C42D000ULL
#define SPMI_CHNLS_BASE             0x0C500000ULL
#define TLMM_BASE                   0x0F100000ULL
#define TLMM_CFG(g)                 (TLMM_BASE + (UINT64)(g) * 0x1000ULL)
#define TLMM_INOUT(g)               (TLMM_BASE + (UINT64)(g) * 0x1000ULL + 4ULL)

STATIC
UINT32
FindCmdDbAddr (
  IN CONST CHAR8 *ResName
  )
{
  UINT32 Magic = MmioRead32 (CMD_DB_BASE + 4);
  if (Magic != CMD_DB_MAGIC) {
    return 0;
  }
  // rsc_hdr array starts at +8, 8 entries of 16 bytes each (slv_id:u16, hdr_offset:u16, data_offset:u16, cnt:u16, version:u16, resv[3]:u16)
  for (UINT32 i = 0; i < 8; i++) {
    UINT64 HdrAddr = CMD_DB_BASE + 8 + i * 16;
    UINT32 W0 = MmioRead32 (HdrAddr);
    UINT32 W1 = MmioRead32 (HdrAddr + 4);
    UINT16 SlvId = (UINT16)(W0 & 0xFFFF);
    UINT16 HdrOff = (UINT16)((W0 >> 16) & 0xFFFF);
    UINT16 Cnt = (UINT16)((W1 >> 16) & 0xFFFF);
    if (SlvId != 4 || Cnt == 0) { // 4 = CMD_DB_HW_VRM
      continue;
    }
    UINT64 EntBase = CMD_DB_BASE + 0x90 + HdrOff;
    for (UINT32 j = 0; j < Cnt; j++) {
      UINT64 E = EntBase + j * 24;
      CHAR8 Id[9];
      UINT32 A0 = MmioRead32 (E);
      UINT32 A1 = MmioRead32 (E + 4);
      Id[0] = (CHAR8)(A0 & 0xFF); Id[1] = (CHAR8)((A0 >> 8) & 0xFF);
      Id[2] = (CHAR8)((A0 >> 16) & 0xFF); Id[3] = (CHAR8)((A0 >> 24) & 0xFF);
      Id[4] = (CHAR8)(A1 & 0xFF); Id[5] = (CHAR8)((A1 >> 8) & 0xFF);
      Id[6] = (CHAR8)((A1 >> 16) & 0xFF); Id[7] = (CHAR8)((A1 >> 24) & 0xFF);
      Id[8] = '\0';
      BOOLEAN Match = TRUE;
      for (UINT32 k = 0; k < 8; k++) {
        if (Id[k] != ResName[k]) { Match = FALSE; break; }
        if (ResName[k] == '\0') break;
      }
      if (Match) {
        return MmioRead32 (E + 16); // entry_header.addr at +16 (id[8] + priority[2]*4)
      }
    }
  }
  return 0;
}

STATIC
BOOLEAN
RpmhSendVrm (
  IN UINT32 VrmAddr,
  IN UINT32 Mv,
  IN UINT32 Enable,
  IN UINT32 Mode
  )
{
  UINT32 RscId = MmioRead32 (RSC_DRV2_BASE);
  UINT32 Major = (RscId >> 16) & 0xFF;
  UINT32 OffCtrl = (Major >= 3) ? 0x24 : 0x14;
  UINT32 OffStat = (Major >= 3) ? 0x28 : 0x18;
  UINT32 OffEn   = (Major >= 3) ? 0x2C : 0x1C;
  UINT32 OffMsg  = (Major >= 3) ? 0x34 : 0x30;
  UINT32 OffAddr = (Major >= 3) ? 0x38 : 0x34;
  UINT32 OffData = (Major >= 3) ? 0x3C : 0x38;
  UINT32 OffWait = (Major >= 3) ? 0x20 : 0x10;
  UINT32 CmdStr  = (Major >= 3) ? 24U  : 20U;

  // Use Active TCS 0 at RSC_TCS_BASE
  UINT64 Tcs = RSC_TCS_BASE;
  (VOID)MmioRead32 (Tcs + OffStat);

  UINT32 Addrs[3] = { VrmAddr + 0x0, VrmAddr + 0x4, VrmAddr + 0x8 };
  UINT32 Datas[3] = { Mv, Enable, Mode };

  // Enable AMC mode (bit 16) and clear trigger (bit 24)
  UINT32 Ctrl = MmioRead32 (Tcs + OffCtrl);
  Ctrl |= (1U << 16);
  Ctrl &= ~(1U << 24);
  MmioWrite32 (Tcs + OffCtrl, Ctrl);

  // Wait-for-completion mask for 3 commands
  MmioWrite32 (Tcs + OffWait, 0x7U);
  for (UINT32 i = 0; i < 3; i++) {
    // MSGID: write (bit 16) | response_req (bit 8) | len=8 (8)
    MmioWrite32 (Tcs + OffMsg  + i * CmdStr, (1U << 16) | (1U << 8) | 8U);
    MmioWrite32 (Tcs + OffAddr + i * CmdStr, Addrs[i]);
    MmioWrite32 (Tcs + OffData + i * CmdStr, Datas[i]);
  }
  MmioWrite32 (Tcs + OffEn, 0x7U);
  // Trigger AMC
  MmioWrite32 (Tcs + OffCtrl, Ctrl | (1U << 24));

  for (UINT32 t = 0; t < 50000; t++) {
    if (MmioRead32 (Tcs + OffStat) & 1U) {
      // Clear IRQ status
      MmioWrite32 (RSC_TCS_BASE + 0x08, 1U);
      return TRUE;
    }
    gBS->Stall (10);
  }
  return FALSE;
}

STATIC
BOOLEAN
SpmiV7WriteByte (
  IN UINT16 Apid,
  IN UINT8  RegOff,
  IN UINT8  Val
  )
{
  UINT64 ChBase = SPMI_CHNLS_BASE + (UINT64)Apid * 0x1000ULL;
  MmioWrite32 (ChBase + 0x10, (UINT32)Val); // WDATA0
  MmioWrite32 (ChBase + 0x00, ((UINT32)RegOff << 4)); // EXT_WRITEL (opc=0), bc=0 (1 byte)
  for (UINT32 t = 0; t < 10000; t++) {
    UINT32 St = MmioRead32 (ChBase + 0x08);
    if (St & 1U) {
      return ((St & 0xEU) == 0);
    }
    gBS->Stall (1);
  }
  return FALSE;
}

STATIC
BOOLEAN
EnableAvddSpmiGpio3 (
  VOID
  )
{
  // Find APID for SID=9, PPID=0x8A (pm8550vs@9 GPIO 3 -> 0x098A)
  for (UINT16 Apid = 0; Apid < 1024; Apid++) {
    UINT32 MapVal = MmioRead32 (SPMI_CORE_BASE + 0x2000ULL + (UINT64)Apid * 4ULL);
    UINT16 Ppid   = (UINT16)((MapVal >> 8) & 0xFFF);
    if (Ppid == 0x098A) {
      UINT32 Owner = MmioRead32 (SPMI_CNFG_BASE + (UINT64)Apid * 4ULL) & 0x7U;
      if (Owner != 0) {
        continue;
      }
      BOOLEAN Ok = TRUE;
      // Qualcomm PM8550VS LV/MV GPIO register layout (Linux pinctrl-spmi-gpio.c):
      //   0x40 MODE_CTL           = 0x01 (Digital Output, bits[1:0]=1; NOT 0x10!)
      //   0x41 DIG_VIN_CTL        = 0x00 (VIN0)
      //   0x42 DIG_PULL_CTL       = 0x05 (No Pull)
      //   0x44 LV_MV_OUT_SRC_CTL  = 0x80 (bit7=OUT_INVERT -> Output HIGH!)
      //   0x45 DIG_OUT_CTL        = 0x01 (CMOS push-pull, drive strength 1)
      //   0x46 EN_CTL             = 0x80 (Enable)
      Ok &= SpmiV7WriteByte (Apid, 0x40, 0x01);
      Ok &= SpmiV7WriteByte (Apid, 0x41, 0x00);
      Ok &= SpmiV7WriteByte (Apid, 0x42, 0x05);
      Ok &= SpmiV7WriteByte (Apid, 0x44, 0x80);
      Ok &= SpmiV7WriteByte (Apid, 0x45, 0x01);
      Ok &= SpmiV7WriteByte (Apid, 0x46, 0x80);
      return Ok;
    }
  }
  return FALSE;
}

STATIC
VOID
PowerOnS3910AndProbe (
  VOID
  )
{
  // 1. Enable AVDD (3.3V) via pm8550vs@9 GPIO 3
  EnableAvddSpmiGpio3 ();

  // 2. Enable VDD (1.8V) via RPMh ldob4
  UINT32 Ldob4Addr = FindCmdDbAddr ("ldob4");
  if (Ldob4Addr != 0) {
    RpmhSendVrm (Ldob4Addr, 1800, 1, 7);
  }

  // 3. Silent hardware stabilization + TLMM SPI/RST/IRQ init + RST161 pulse (no DEBUG logs)
  gBS->Stall (200000); // 200ms power rail settle
  MmioWrite32 (TLMM_CFG (48), 0x0003); // MISO input pull-up
  MmioWrite32 (TLMM_CFG (49), 0x0200); // MOSI output
  MmioWrite32 (TLMM_CFG (50), 0x0200); // SCLK output
  MmioWrite32 (TLMM_CFG (51), 0x0200); // CS_N output
  MmioWrite32 (TLMM_INOUT (49), 0);
  MmioWrite32 (TLMM_INOUT (50), 0);
  MmioWrite32 (TLMM_INOUT (51), 2);    // CS_N idle high
  MmioWrite32 (TLMM_CFG (161), 0x0200); // RST161 output
  MmioWrite32 (TLMM_CFG (162), 0x0003); // IRQ162 input pull-up
  MmioWrite32 (TLMM_INOUT (161), 0);    // RST low
  gBS->Stall (10000);                   // 10ms
  MmioWrite32 (TLMM_INOUT (161), 2);    // RST high
  gBS->Stall (80000);                   // 80ms firmware boot
}

EFI_HANDLE
EFIAPI
DeviceBootManagerBeforeConsole (
  OUT EFI_DEVICE_PATH_PROTOCOL  **DevicePath,
  OUT BDS_CONSOLE_CONNECT_ENTRY **PlatformConsoles)
{
  return NULL;
}

EFI_DEVICE_PATH_PROTOCOL**
EFIAPI
DeviceBootManagerAfterConsole ()
{
  // OnePlus 13 (dodge) has no SD card slot; signaling gSdCardInitGuid hangs SdccDxe and triggers WDT reset.
  ForceDwc3HostMode ("BDS");
  PowerOnS3910AndProbe ();
  return NULL;
}

EFI_DEVICE_PATH_PROTOCOL**
EFIAPI
DeviceBootManagerOnDemandConInConnect ()
{
  return NULL;
}

VOID
EFIAPI
DeviceBootManagerProcessBootCompletion (OUT EFI_BOOT_MANAGER_LOAD_OPTION *BootOption)
{
  return;
}

EFI_STATUS
EFIAPI
DeviceBootManagerPriorityBoot (IN OUT EFI_BOOT_MANAGER_LOAD_OPTION *BootOption)
{
  return EFI_SUCCESS;
}

VOID
EFIAPI
DeviceBootManagerUnableToBoot ()
{
  return;
}

STATIC
VOID
ExitBootServicesCallback (
  IN EFI_EVENT Event,
  IN VOID     *Context)
{
  EFI_STATUS Status;
  QCOM_SCM_PROTOCOL *ScmProtocol;

  DEBUG ((EFI_D_ERROR, "\n[EBS] ExitBootServicesCallback entered!\n"));
  // Locate SCM Protocol
  Status = gBS->LocateProtocol (&gQcomScmProtocolGuid, NULL, (VOID *)&ScmProtocol);
  if (EFI_ERROR (Status)) {
    DEBUG ((EFI_D_ERROR, "[EBS] Failed to Locate SCM Protocol! Status = %r\n", Status));
    return;
  }

  DEBUG ((EFI_D_ERROR, "[EBS] Calling ScmExitBootServicesHandler...\n"));
  // Call Exit Boot Services Callback
  Status = ScmProtocol->ScmExitBootServicesHandler(ScmProtocol);
  DEBUG ((EFI_D_ERROR, "[EBS] ScmExitBootServicesHandler returned %r\n", Status));
  ForceDwc3HostMode ("EBS");
  gBS->Stall (2000000);
  if (EFI_ERROR (Status)) {
    return;
  }

  return;
}

STATIC
VOID
EFIAPI
RegisterEBSCallback ()
{
  EFI_STATUS Status;
  EFI_EVENT  EBSEvent;

  // Create Exit Boot Services Event
  Status = gBS->CreateEventEx (EVT_NOTIFY_SIGNAL, TPL_CALLBACK, ExitBootServicesCallback, NULL, &gEfiEventExitBootServicesGuid, &EBSEvent);
  if (EFI_ERROR (Status)) {
    DEBUG ((EFI_D_ERROR, "%a: Failed to Create ExitBootServices Event! Status = %r\n", __FUNCTION__, Status));
  }

  return;
}

VOID
EFIAPI
DeviceBootManagerBdsEntry ()
{
  // Protect Shared RFS Area
  ProtectRfsSharedArea ();

  // Register EBS Callback
  RegisterEBSCallback ();
}
