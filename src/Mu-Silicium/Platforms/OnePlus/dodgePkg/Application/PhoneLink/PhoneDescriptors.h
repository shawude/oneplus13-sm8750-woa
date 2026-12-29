// SPDX-License-Identifier: BSD-2-Clause-Patent
// USB 2.0 and SuperSpeed, one vendor interface, private test PID from pid.codes.
// Microsoft OS 1.0 descriptors for the in-box WinUSB driver.
#pragma once
#define LINK_GUID L"{2E9445DF-182D-48FB-8B09-8800330A610E}"
#pragma pack(1)
typedef struct {
  EFI_USB_CONFIG_DESCRIPTOR Config;
  EFI_USB_INTERFACE_DESCRIPTOR Iface;
  EFI_USB_ENDPOINT_DESCRIPTOR In;
  EFI_USB_ENDPOINT_DESCRIPTOR Out;
} OP13_CONFIG;
#pragma pack()
STATIC_ASSERT (sizeof (OP13_CONFIG)==32,"USB configuration layout");
STATIC EFI_USB_DEVICE_DESCRIPTOR mDev = {
  18,1,0x0210,0,0,0,64,0x1209,0x0002,0x0151,1,2,0,1
};
STATIC OP13_CONFIG mConfig = {
  {9,2,32,1,1,0,0x80,50},
  {9,4,0,0,2,0xff,0,0,0},
  {7,5,0x81,2,512,0},
  {7,5,0x01,2,512,0}
};
STATIC EFI_USB_ENDPOINT_DESCRIPTOR *mEndpoints[]={&mConfig.In,&mConfig.Out};
STATIC EFI_USB_INTERFACE_INFO mInterface={&mConfig.Iface,mEndpoints};
STATIC EFI_USB_INTERFACE_INFO *mInterfaces[]={&mInterface};
STATIC EFI_USB_CONFIG_INFO mInfo={&mConfig.Config,mInterfaces};
STATIC EFI_USB_CONFIG_INFO *mConfigs[]={&mInfo};
STATIC EFI_USB_DEVICE_INFO mDeviceInfo={&mDev,mConfigs};
// Qualcomm EFIUsbfnIo.h extends the standard table by appending
// ConfigureEnableEndpointsEx at 0x90. Keep the standard prefix unmodified.
#pragma pack(1)
typedef struct {
  EFI_USB_CONFIG_DESCRIPTOR Config;
  EFI_USB_INTERFACE_DESCRIPTOR Iface;
  EFI_USB_ENDPOINT_DESCRIPTOR In;
  UINT8 InCompanion[6];
  EFI_USB_ENDPOINT_DESCRIPTOR Out;
  UINT8 OutCompanion[6];
} OP13_SS_CONFIG;
#pragma pack()
typedef struct { EFI_USB_ENDPOINT_DESCRIPTOR *Ep; UINT8 *Companion; } OP13_SS_EP;
typedef struct { EFI_USB_INTERFACE_DESCRIPTOR *Desc; OP13_SS_EP **Endpoints; } OP13_SS_IF;
typedef struct { EFI_USB_CONFIG_DESCRIPTOR *Desc; OP13_SS_IF **Ifaces; } OP13_SS_INFO;
typedef struct { EFI_USB_DEVICE_DESCRIPTOR *Device; OP13_SS_INFO **Configs; UINT8 *Bos; } OP13_SS_DEVICE;
typedef struct {
  EFI_USBFN_IO_PROTOCOL Base;
  EFI_STATUS (EFIAPI *ConfigureEx) (EFI_USBFN_IO_PROTOCOL *,EFI_USB_DEVICE_INFO *,OP13_SS_DEVICE *);
} OP13_FN_EX;
STATIC_ASSERT (sizeof (OP13_SS_CONFIG)==44 && OFFSET_OF (OP13_FN_EX,ConfigureEx)==0x90,"dodge USBFN extension layout");
STATIC UINT8 mBos[]={
  5,0x0f,22,0,2,
  7,0x10,2,2,0,0,0,
  10,0x10,3,0,0x0e,0,2,10,0xff,0
};
STATIC EFI_USB_DEVICE_DESCRIPTOR mSsDev={18,1,0x0300,0,0,0,9,0x1209,0x0002,0x0151,1,2,0,1};
STATIC OP13_SS_CONFIG mSsConfig={
  {9,2,44,1,1,0,0x80,12}, {9,4,0,0,2,0xff,0,0,0},
  {7,5,0x81,2,1024,0}, {6,0x30,0,0,0,0},
  {7,5,0x01,2,1024,0}, {6,0x30,0,0,0,0}
};
STATIC OP13_SS_EP mSsIn={&mSsConfig.In,mSsConfig.InCompanion};
STATIC OP13_SS_EP mSsOut={&mSsConfig.Out,mSsConfig.OutCompanion};
STATIC OP13_SS_EP *mSsEndpoints[]={&mSsIn,&mSsOut};
STATIC OP13_SS_IF mSsIf={&mSsConfig.Iface,mSsEndpoints};
STATIC OP13_SS_IF *mSsIfaces[]={&mSsIf};
STATIC OP13_SS_INFO mSsInfo={&mSsConfig.Config,mSsIfaces};
STATIC OP13_SS_INFO *mSsConfigs[]={&mSsInfo};
STATIC OP13_SS_DEVICE mSsDeviceInfo={&mSsDev,mSsConfigs,mBos};
STATIC CONST UINT8 mLang[]={4,3,9,4};
STATIC CONST UINT8 mOsString[]={18,3,'M',0,'S',0,'F',0,'T',0,'1',0,'0',0,'0',0,0x21,0};
STATIC CONST UINT8 mQualifier[]={10,6,0x10,2,0,0,0,64,1,0};
STATIC CONST UINT8 mCompat[40]={
  40,0,0,0,0,1,4,0,1,0,0,0,0,0,0,0,0,1,'W','I','N','U','S','B'
};

STATIC UINTN
WireString (UINT8 *Data, CONST CHAR16 *Text)
{
  UINTN N=StrLen (Text)*2;
  Data[0]=(UINT8)(N+2);
  Data[1]=3;
  CopyMem (Data+2,Text,N);
  return N+2;
}

STATIC UINTN
WireDescriptor (EFI_USB_DEVICE_REQUEST *Q, UINT8 *Data, UINTN Max, UINT16 Packet, BOOLEAN Configured)
{
  UINTN N=0;
  if (Max<146 || !Q->Length) { return 0; }
  if (Q->RequestType==0x80 && Q->Request==6) {
    switch (Q->Value) {
      case 0x0100:
        N=sizeof (mDev);CopyMem (Data,Packet==1024?&mSsDev:&mDev,N);break;
      case 0x0f00:
        N=sizeof (mBos);CopyMem (Data,mBos,N);break;
      case 0x0200:
      case 0x0700: {
        if (Packet==1024) {
          if (Q->Value==0x0700) { return 0; }
          N=sizeof (mSsConfig);CopyMem (Data,&mSsConfig,N);break;
        }
        OP13_CONFIG C=mConfig;
        if (Q->Value==0x0700) {
          C.Config.DescriptorType=7;
          Packet=(Packet==512)?64:512;
        }
        C.In.MaxPacketSize=C.Out.MaxPacketSize=Packet;
        N=sizeof (C);CopyMem (Data,&C,N);break;
      }
      case 0x0300:
        N=sizeof (mLang);CopyMem (Data,mLang,N);break;
      case 0x0301:
        N=WireString (Data,L"OP13 Lab");break;
      case 0x0302:
        N=WireString (Data,L"OnePlus 13 UEFI Link");break;
      case 0x03ee:
        N=sizeof (mOsString);CopyMem (Data,mOsString,N);break;
      case 0x0600:
        if (Packet==1024) { return 0; }
        N=sizeof (mQualifier);CopyMem (Data,mQualifier,N);break;
      default: break;
    }
  } else if (Q->RequestType==0xc0 && Q->Request==0x21 && Q->Index==4 && !Q->Value) {
    N=sizeof (mCompat);CopyMem (Data,mCompat,N);
  } else if ((Q->RequestType==0xc1 || Q->RequestType==0xc0) &&
             Q->Request==0x21 && Q->Index==5 && !Q->Value) {
    // REG_MULTI_SZ DeviceInterfaceGUIDs, including two terminating NULs.
    CONST CHAR16 Name[]=L"DeviceInterfaceGUIDs";
    CONST CHAR16 Value[]=LINK_GUID L"\0";
    N=24+sizeof (Name)+sizeof (Value);
    if (N>Max) { return 0; }
    ZeroMem (Data,N);
    WirePut (Data,(UINT32)N);Data[5]=1;Data[6]=5;Data[8]=1;
    WirePut (Data+10,(UINT32)(N-10));
    WirePut (Data+14,7);Data[18]=sizeof (Name);
    CopyMem (Data+20,Name,sizeof (Name));
    WirePut (Data+20+sizeof (Name),sizeof (Value));
    CopyMem (Data+24+sizeof (Name),Value,sizeof (Value));
  } else if (Q->Request==0 && Q->RequestType>=0x80 && Q->RequestType<=0x82 && !Q->Value) {
    Data[0]=Data[1]=0;N=2;
  } else if (Q->RequestType==0x80 && Q->Request==8 && !Q->Value) {
    Data[0]=Configured?1:0;N=1;
  } else if (Q->RequestType==0x81 && Q->Request==10 && !Q->Value && !Q->Index && Configured) {
    Data[0]=0;N=1;
  }
  return MIN (N,Q->Length);
}
