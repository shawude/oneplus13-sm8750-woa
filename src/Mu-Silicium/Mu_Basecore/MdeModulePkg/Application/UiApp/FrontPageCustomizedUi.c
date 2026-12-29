/** @file

  This library class defines a set of interfaces to customize Ui module

Copyright (c) 2016, Intel Corporation. All rights reserved.<BR>
SPDX-License-Identifier: BSD-2-Clause-Patent

**/
#include <Uefi.h>
#include <IndustryStandard/ArmStdSmc.h>
#include <Protocol/HiiConfigAccess.h>
#include <Protocol/LoadedImage.h>
#include <Library/ArmMonitorLib.h>
#include <Library/BaseLib.h>
#include <Library/DevicePathLib.h>
#include <Library/HiiLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/UefiBootManagerLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>
#include "FrontPage.h"
#include "FrontPageCustomizedUiSupport.h"

extern FRONT_PAGE_CALLBACK_DATA  gFrontPagePrivate;

#if defined (OP13_RAM_PE) && OP13_RAM_PE == 1
#define FRONT_PAGE_KEY_PE_RAM  0x1016
STATIC EFI_GUID mPeRamAppGuid = { 0x62eb041a, 0x691e, 0x4fa8, { 0xaa, 0xd4, 0x17, 0x5f, 0xc1, 0xe6, 0xfa, 0x5b } };
#endif

#define FRONT_PAGE_KEY_SHELL         0x1010
#define FRONT_PAGE_KEY_MASS_STORAGE  0x1011
#define FRONT_PAGE_KEY_FFU           0x1012
#define FRONT_PAGE_KEY_SHUTDOWN      0x1013
#define FRONT_PAGE_KEY_SECURE_BOOT   0x1014
#define FRONT_PAGE_KEY_EDL           0x1015

STATIC EFI_GUID  mShellAppGuid       = { 0x7C04A583, 0x9E3E, 0x4F1C, { 0xAD, 0x65, 0xE0, 0x52, 0x68, 0xD0, 0xB4, 0xD1 } };
STATIC EFI_GUID  mMassStorageAppGuid = { 0xFB14ECD8, 0x9432, 0x48B8, { 0xA6, 0x92, 0xAE, 0x4B, 0xC1, 0x9D, 0x56, 0x8B } };
STATIC EFI_GUID  mUfpLoaderAppGuid   = { 0xCC680C97, 0x94CE, 0x4C09, { 0xA3, 0x77, 0x4B, 0xED, 0x5E, 0x6E, 0x9C, 0xB9 } };

STATIC
EFI_STATUS
LaunchFvAppByGuid (
  IN EFI_GUID  *AppGuid,
  IN CHAR16    *Description
  )
{
  EFI_STATUS                         Status;
  EFI_LOADED_IMAGE_PROTOCOL          *LoadedImage;
  MEDIA_FW_VOL_FILEPATH_DEVICE_PATH  FileNode;
  EFI_DEVICE_PATH_PROTOCOL           *DevicePath;
  EFI_BOOT_MANAGER_LOAD_OPTION       LoadOption;

  Status = gBS->HandleProtocol (gImageHandle, &gEfiLoadedImageProtocolGuid, (VOID **)&LoadedImage);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  EfiInitializeFwVolDevicepathNode (&FileNode, AppGuid);
  DevicePath = AppendDevicePathNode (DevicePathFromHandle (LoadedImage->DeviceHandle), (EFI_DEVICE_PATH_PROTOCOL *)&FileNode);
  if (DevicePath == NULL) {
    return EFI_OUT_OF_RESOURCES;
  }

  Status = EfiBootManagerInitializeLoadOption (
             &LoadOption,
             LoadOptionNumberUnassigned,
             LoadOptionTypeBoot,
             LOAD_OPTION_CATEGORY_APP | LOAD_OPTION_ACTIVE,
             Description,
             DevicePath,
             NULL,
             0
             );
  FreePool (DevicePath);
  if (!EFI_ERROR (Status)) {
    EfiBootManagerBoot (&LoadOption);
    Status = LoadOption.Status;
    EfiBootManagerFreeLoadOption (&LoadOption);
  }
  return Status;
}

/**
  Customize menus in the page.

  @param[in]  HiiHandle             The HII Handle of the form to update.
  @param[in]  StartOpCodeHandle     The context used to insert opcode.
  @param[in]  CustomizePageType     The page type need to be customized.

**/
VOID
UiCustomizeFrontPage (
  IN EFI_HII_HANDLE  HiiHandle,
  IN VOID            *StartOpCodeHandle
  )
{
  //
  // Phone users can leave the settings screen without an external keyboard.
#ifdef OP13_DODGE_UI
  HiiCreateActionOpCode (StartOpCodeHandle, 0x1000, STRING_TOKEN (STR_OP13_BACK),
                         STRING_TOKEN (STR_OP13_BACK_HELP), EFI_IFR_FLAG_CALLBACK, 0);
  UiCreateEmptyLine (HiiHandle, StartOpCodeHandle);
  UiListThirdPartyDrivers (HiiHandle, &gEfiIfrFrontPageGuid, NULL, StartOpCodeHandle);
#else
  // 1. Direct Boot Windows (Continue)
  //
  UiCreateContinueMenu (HiiHandle, StartOpCodeHandle);

#if defined (OP13_RAM_PE) && OP13_RAM_PE == 1
  HiiCreateActionOpCode (
    StartOpCodeHandle, FRONT_PAGE_KEY_PE_RAM,
    STRING_TOKEN (STR_OP13_RAM_PROMPT), STRING_TOKEN (STR_OP13_RAM_HELP),
    EFI_IFR_FLAG_CALLBACK, 0
    );
#endif

  //
  // 2. Direct Launch: UEFI Shell, MassStorage, FFU Mode
  //
  HiiCreateActionOpCode (
    StartOpCodeHandle,
    FRONT_PAGE_KEY_SHELL,
    STRING_TOKEN (STR_SHELL_PROMPT),
    STRING_TOKEN (STR_SHELL_HELP),
    EFI_IFR_FLAG_CALLBACK,
    0
    );

  HiiCreateActionOpCode (
    StartOpCodeHandle,
    FRONT_PAGE_KEY_MASS_STORAGE,
    STRING_TOKEN (STR_MASS_STORAGE_PROMPT),
    STRING_TOKEN (STR_MASS_STORAGE_HELP),
    EFI_IFR_FLAG_CALLBACK,
    0
    );

  HiiCreateActionOpCode (
    StartOpCodeHandle,
    FRONT_PAGE_KEY_FFU,
    STRING_TOKEN (STR_FFU_PROMPT),
    STRING_TOKEN (STR_FFU_HELP),
    EFI_IFR_FLAG_CALLBACK,
    0
    );

  HiiCreateActionOpCode (
    StartOpCodeHandle,
    FRONT_PAGE_KEY_SECURE_BOOT,
    STRING_TOKEN (STR_SECURE_BOOT_PROMPT),
    STRING_TOKEN (STR_SECURE_BOOT_HELP),
    EFI_IFR_FLAG_CALLBACK,
    0
    );

  HiiCreateActionOpCode (
    StartOpCodeHandle,
    FRONT_PAGE_KEY_EDL,
    STRING_TOKEN (STR_EDL_PROMPT),
    STRING_TOKEN (STR_EDL_HELP),
    EFI_IFR_FLAG_CALLBACK,
    0
    );

  UiCreateEmptyLine (HiiHandle, StartOpCodeHandle);

  //
  // 3. Standard UEFI Submenus (Boot Manager, Device Manager, Boot Maintenance)
  //
  UiListThirdPartyDrivers (HiiHandle, &gEfiIfrFrontPageGuid, NULL, StartOpCodeHandle);

  UiCreateEmptyLine (HiiHandle, StartOpCodeHandle);

  //
  // 4. Reset & Shutdown
  //
  UiCreateResetMenu (HiiHandle, StartOpCodeHandle);

  HiiCreateActionOpCode (
    StartOpCodeHandle,
    FRONT_PAGE_KEY_SHUTDOWN,
    STRING_TOKEN (STR_SHUTDOWN_PROMPT),
    STRING_TOKEN (STR_SHUTDOWN_HELP),
    EFI_IFR_FLAG_CALLBACK,
    0
    );
#endif
}

/**
  This function processes the results of changes in configuration.


  @param HiiHandle       Points to the hii handle for this formset.
  @param Action          Specifies the type of action taken by the browser.
  @param QuestionId      A unique value which is sent to the original exporting driver
                         so that it can identify the type of data to expect.
  @param Type            The type of value for the question.
  @param Value           A pointer to the data being sent to the original exporting driver.
  @param ActionRequest   On return, points to the action requested by the callback function.

  @retval  EFI_SUCCESS           The callback successfully handled the action.
  @retval  EFI_OUT_OF_RESOURCES  Not enough storage is available to hold the variable and its data.
  @retval  EFI_DEVICE_ERROR      The variable could not be saved.
  @retval  EFI_UNSUPPORTED       The specified Action is not supported by the callback.

**/
EFI_STATUS
UiFrontPageCallbackHandler (
  IN  EFI_HII_HANDLE              HiiHandle,
  IN  EFI_BROWSER_ACTION          Action,
  IN  EFI_QUESTION_ID             QuestionId,
  IN  UINT8                       Type,
  IN  EFI_IFR_TYPE_VALUE          *Value,
  OUT EFI_BROWSER_ACTION_REQUEST  *ActionRequest
  )
{
  EFI_STATUS  Status;

  if (Action == EFI_BROWSER_ACTION_CHANGED) {
#ifdef OP13_DODGE_UI
    if (QuestionId == 0x1000 && ActionRequest != NULL) {
      *ActionRequest = EFI_BROWSER_ACTION_REQUEST_EXIT;
      return EFI_SUCCESS;
    }
#endif
#if defined (OP13_RAM_PE) && OP13_RAM_PE == 1
    if (QuestionId == FRONT_PAGE_KEY_PE_RAM) {
      LaunchFvAppByGuid (&mPeRamAppGuid, L"WinPE on RAM Q5+C8");
      return EFI_SUCCESS;
    }
#endif
    if (QuestionId == FRONT_PAGE_KEY_SHELL) {
      LaunchFvAppByGuid (&mShellAppGuid, L"UEFI Shell");
      return EFI_SUCCESS;
    }

    if (QuestionId == FRONT_PAGE_KEY_MASS_STORAGE) {
      LaunchFvAppByGuid (&mMassStorageAppGuid, L"MassStorage");
      return EFI_SUCCESS;
    }

    if (QuestionId == FRONT_PAGE_KEY_FFU) {
      LaunchFvAppByGuid (&mUfpLoaderAppGuid, L"FFU Mode");
      return EFI_SUCCESS;
    }

    if (QuestionId == FRONT_PAGE_KEY_SECURE_BOOT) {
      return EFI_SUCCESS;
    }

    if (QuestionId == FRONT_PAGE_KEY_EDL) {
      ARM_MONITOR_ARGS  Args = {0};
      Args.Arg0 = ARM_SMC_ID_PSCI_SYSTEM_RESET2_AARCH64;
      Args.Arg1 = 0x80000001;
      Args.Arg2 = 0x1;
      ArmMonitorCall (&Args);
      // The generic platform-specific fallback maps to an ordinary cold
      // reset and does not establish that download mode was entered.
      return EFI_UNSUPPORTED;
    }

    if (QuestionId == FRONT_PAGE_KEY_SHUTDOWN) {
      gRT->ResetSystem (EfiResetShutdown, EFI_SUCCESS, 0, NULL);
      return EFI_SUCCESS;
    }
  }

  if (UiSupportLibCallbackHandler (HiiHandle, Action, QuestionId, Type, Value, ActionRequest, &Status)) {
    return Status;
  }

  return EFI_UNSUPPORTED;
}

/**
  Update the banner string in the front page.

  Current layout for the banner string like below:
  PS: Totally only 5 lines of banner supported.

  Line 1: Left BannerStr                           RightBannerStr
  Line 2: Left BannerStr                           RightBannerStr
  Line 3: Left BannerStr                           RightBannerStr
  Line 4: Left BannerStr                           RightBannerStr
  Line 5: Left BannerStr                           RightBannerStr
  <EmptyLine>
  First menu in front page.
  ...

  @param  LineIndex         The line index of the banner need to check.
  @param  LeftOrRight       The left or right banner need to check.
  @param  BannerStr         Banner string need to update.
                            Input the current string and user can update
                            it and return the new string.

**/
VOID
UiCustomizeFrontPageBanner (
  IN     UINTN       LineIndex,
  IN     BOOLEAN     LeftOrRight,
  IN OUT EFI_STRING  *BannerStr
  )
{
  if ((LineIndex == 5) && LeftOrRight) {
    // Update STR_CUSTOMIZE_BANNER_LINE5_LEFT
    if (PcdGetBool (PcdTestKeyUsed)) {
      if (BannerStr != NULL) {
        FreePool (*BannerStr);
      }

      *BannerStr = HiiGetString (gFrontPagePrivate.HiiHandle, STRING_TOKEN (STR_TEST_KEY_USED), NULL);
    }
  }

  return;
}

#ifdef OP13_DODGE_UI
#include "DodgeHome.h"
#endif
