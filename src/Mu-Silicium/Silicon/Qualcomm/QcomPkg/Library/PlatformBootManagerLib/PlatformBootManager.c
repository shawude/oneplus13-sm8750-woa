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
