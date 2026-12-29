// Test the unmodified UEFI descriptor, control, transfer, card and key handlers.
// This DLL does not link the Windows runtime, drivers or device APIs.
#include <Uefi.h>
#include <Protocol/UsbFunctionIo.h>
#include <Protocol/EFICardInfo.h>
#define API __declspec(dllexport)
#define CHECK(X) do { if (!(X)) return __LINE__; } while (0)
VOID *memset(VOID *p,int c,UINTN n){volatile UINT8 *a=p;while(n--)*a++=(UINT8)c;return p;}
VOID *memcpy(VOID *to,CONST VOID *from,UINTN n){volatile UINT8 *d=to;CONST UINT8 *s=from;while(n--)*d++=*s++;return to;}
#define ZeroMem(p,n) memset((p),0,(n))
#define CopyMem(d,s,n) memcpy((d),(s),(n))
STATIC INTN CompareMem(CONST VOID *a,CONST VOID *b,UINTN n){
  CONST UINT8 *x=a,*y=b;while(n--){if(*x!=*y)return 1;++x;++y;}return 0;
}
STATIC UINTN StrLen(CONST CHAR16 *s){UINTN i=0;while(s[i])++i;return i;}
#include "PhoneIo.h"
#include "CardSummary.h"
#include "Op13Pad.h"
#include "Drp.h"

STATIC UINT8 Control[1024],Receive[1024],Send[1024];
STATIC UINTN ControlN,TxBytes,Stalls,Arms,Zeros;
STATIC EFI_USBFN_IO_PROTOCOL Io;
STATIC PHONE_LINK L;
STATIC EFI_STATUS EFIAPI
Xfer (EFI_USBFN_IO_PROTOCOL *This,UINT8 Ep,EFI_USBFN_ENDPOINT_DIRECTION Dir,UINTN *N,VOID *Data){
  if(This!=&Io || *N>1024)return EFI_INVALID_PARAMETER;
  if(Ep==0&&Data==Control){
    if(!*N)++Zeros;
    else if(Dir==TX)ControlN=*N;
    else return EFI_DEVICE_ERROR;
  }else if(Ep==1&&Dir==TX&&Data==Send){TxBytes=*N;}
  else if(Ep==1&&Dir==RX&&Data==Receive&&(*N==512||*N==64||*N==1024)){++Arms;}
  else return EFI_DEVICE_ERROR;
  return EFI_SUCCESS;
}
STATIC EFI_STATUS EFIAPI
Stall (EFI_USBFN_IO_PROTOCOL *This,UINT8 Ep,EFI_USBFN_ENDPOINT_DIRECTION Dir,BOOLEAN *V){
  if(This!=&Io||Ep>1)return EFI_INVALID_PARAMETER;
  if(*V)++Stalls;
  return EFI_SUCCESS;
}
STATIC EFI_STATUS EFIAPI Abort(EFI_USBFN_IO_PROTOCOL *This,UINT8 Ep,EFI_USBFN_ENDPOINT_DIRECTION Dir){
  return This==&Io && Ep==1 && (Dir==RX || Dir==TX) ? EFI_SUCCESS : EFI_INVALID_PARAMETER;
}
API int Begin(int manual){
  ZeroMem(&L,sizeof L);
  Io.Transfer=Xfer;Io.SetEndpointStallState=Stall;Io.AbortTransfer=Abort;
  L.Io=&Io;L.Control=Control;L.Receive=Receive;L.Send=Send;L.ManualStatus=(BOOLEAN)manual;
  L.Packet=512;L.Wire.Width=1440;L.Wire.Height=3168;
  TxBytes=ControlN=Stalls=Arms=Zeros=0;
  EFI_USBFN_MESSAGE_PAYLOAD p={0};
  CHECK(!LinkEvent(&L,EfiUsbMsgBusEventReset,&p,0));
  p.ubs=UsbBusSpeedHigh;
  CHECK(!LinkEvent(&L,EfiUsbMsgBusEventSpeed,&p,sizeof p));
  CHECK(mDeviceInfo.DeviceDescriptor->NumConfigurations==1);
  CHECK(mDeviceInfo.ConfigInfoTable[0]->InterfaceInfoTable[0]->InterfaceDescriptor->NumEndpoints==2);
  return 0;
}
API int Setup(UINT8 Type,UINT8 Code,UINT16 Value,UINT16 Index,UINT16 N,UINT8 *Out){
  EFI_USBFN_MESSAGE_PAYLOAD p={0};
  p.udr.RequestType=Type;p.udr.Request=Code;p.udr.Value=Value;p.udr.Index=Index;p.udr.Length=N;
  ControlN=0;UINTN previous=Stalls;
  if(LinkEvent(&L,EfiUsbMsgSetupPacket,&p,sizeof p.udr))return -2;
  if(previous!=Stalls)return -1;
  if(ControlN){
    CopyMem(Out,Control,ControlN);
    p.utr.EndpointIndex=0;p.utr.TransferStatus=UsbTransferStatusComplete;p.utr.BytesTransferred=ControlN;
    if(LinkEvent(&L,EfiUsbMsgEndpointStatusChangedTx,&p,sizeof p.utr))return -3;
  }
  return (int)ControlN;
}
API int Round(CONST UINT8 *In,UINTN N,UINT8 *Out){
  EFI_USBFN_MESSAGE_PAYLOAD p={0};
  if(N>sizeof Receive || !L.RxBusy)return -5;
  CopyMem(Receive,In,N);TxBytes=0;
  p.utr.TransferStatus=UsbTransferStatusComplete;p.utr.EndpointIndex=1;p.utr.Direction=RX;
  p.utr.Buffer=Receive;p.utr.BytesTransferred=N;
  if(LinkEvent(&L,EfiUsbMsgEndpointStatusChangedRx,&p,sizeof p.utr))return -6;
  if(!TxBytes)return 0;
  CopyMem(Out,Send,TxBytes);
  p.utr.Buffer=Send;p.utr.Direction=TX;p.utr.BytesTransferred=TxBytes;
  if(LinkEvent(&L,EfiUsbMsgEndpointStatusChangedTx,&p,sizeof p.utr))return -7;
  if(!L.RxBusy||L.TxBusy)return -8;
  return (int)TxBytes;
}
API int Speed(int value){
  EFI_USBFN_MESSAGE_PAYLOAD p={0};p.ubs=(EFI_USB_BUS_SPEED)value;
  return EFI_ERROR(LinkEvent(&L,EfiUsbMsgBusEventSpeed,&p,sizeof p))?-1:L.Packet;
}
API int Disconnect(VOID){
  EFI_USBFN_MESSAGE_PAYLOAD p={0};
  CHECK(!LinkEvent(&L,EfiUsbMsgBusEventDetach,&p,0));
  CHECK(!L.Configured&&!L.RxBusy&&!L.TxBusy&&!L.Wire.Pending&&!L.Wire.Finishing);
  CHECK(LinkEvent(&L,EfiUsbMsgSetupPacket,&p,0)==EFI_BAD_BUFFER_SIZE);
  CHECK(LinkEvent(&L,EfiUsbMsgEndpointStatusChangedRx,&p,1)==EFI_BAD_BUFFER_SIZE);
  CHECK(LinkEvent(&L,EfiUsbMsgBusEventSpeed,&p,0)==EFI_BAD_BUFFER_SIZE);
  return 0;
}
STATIC int CardCalls;
STATIC EFI_STATUS EFIAPI ProbeCard(EFI_MEM_CARDINFO_PROTOCOL *Info,MEM_CARD_INFO *Card){
  ++CardCalls;
  CopyMem(Card->card_type,"UFS",3);
  Card->rpmb_size_in_byte=CardCalls==1?0:CardCalls==2?4194304:8388608;
  Card->reliable_write_count=2;
  return EFI_SUCCESS;
}
API int Cards(VOID){
  EFI_MEM_CARDINFO_PROTOCOL info={0};
  OP13_CARD_SUMMARY s={0};
  CardCalls=0;
  ReadCardSummary(NULL,&s);CHECK(s.Last==EFI_UNSUPPORTED&&!s.Ufs);
  info.GetCardInfo=ProbeCard;ReadCardSummary(&info,&s);CHECK(!CardCalls);
  info.Revision=EFI_MEM_CARD_INFO_PROTOCOL_REVISION;
  ReadCardSummary(&info,&s);CHECK(CardCalls==1&&s.Ufs==1&&s.Size==0);
  ReadCardSummary(&info,&s);CHECK(s.Size==4194304&&!s.Conflict&&s.Reliable==2);
  ReadCardSummary(&info,&s);CHECK(s.Conflict);
  return 0;
}
STATIC UINT32 PmCommand, PmMode, PmDrp, PmReads, PmWrites, PortChecks;
STATIC BOOLEAN PmDetached (VOID) {
  ++PortChecks;
  return (BOOLEAN)(PmMode!=1 && !(PmMode==8 && PortChecks>=5));
}
STATIC VOID PmWait (VOID) {}
STATIC EFI_STATUS EFIAPI PmState(BOOLEAN *Open) { *Open=TRUE;return EFI_SUCCESS; }
STATIC EFI_STATUS EFIAPI PmOpen (VOID) { return EFI_NOT_READY; }
STATIC EFI_STATUS EFIAPI PmWrite(VOID *P,UINT8 N) {
  if(N!=48)return EFI_BAD_BUFFER_SIZE;
  ++PmWrites;
  PmCommand=WireGet((UINT8*)P+8);
  if(PmCommand==0x02010008u) ++PmDrp;
  else if(PmCommand!=0x06 && PmCommand!=0x10007 && PmCommand!=0x10012 && PmCommand!=0x20004)
    return EFI_UNSUPPORTED;
  return EFI_SUCCESS;
}
STATIC EFI_STATUS EFIAPI PmRead(VOID **Data,UINT8 N) {
  UINT8 *P=*Data;
  if(N!=48)return EFI_BAD_BUFFER_SIZE;
  ++PmReads;P[1]=PmMode==2?2:1;
  if(PmMode==3){P[7]=0x80;return EFI_SUCCESS;}
  if(!PmCommand)return EFI_SUCCESS;
  if(PmMode==4){P[7]=0x10;return EFI_SUCCESS;}
  P[7]=PmCommand==0x20004?0x20:0x80;
  if(PmMode==9)P[7]|=0x40;
  if(PmCommand==6){P[5]=16;P[20]=1;P[21]=PmMode==5?0:1;}
  if(PmCommand==0x10007){P[5]=2;P[16]=4;P[17]=PmMode==6?1:3;}
  if(PmCommand==0x10012){P[5]=4;P[18]=PmMode==7?8:0;}
  PmCommand=0;
  return EFI_SUCCESS;
}
API int Drp(VOID){
  OP13_PM pm={0x1000b,PmRead,PmWrite,{0},PmOpen,PmState};
  OP13_DRP d={&pm,PmDetached,PmWait,0,0};
  for(PmMode=0;PmMode<=9;++PmMode) {
    PmReads=PmWrites=PmDrp=PortChecks=PmCommand=0;
    EFI_STATUS s=TryDualRole(&d);
    if(PmMode==0){CHECK(s==EFI_SUCCESS && PmDrp==1 && PmWrites==8 && d.Stage==5);}
    else {CHECK(EFI_ERROR(s)&&!PmDrp);}
    if(PmMode<=3&&PmMode)CHECK(PmWrites==0);
    if(PmMode==4)CHECK(s==EFI_TIMEOUT && PmReads==26);
    if(PmMode==8)CHECK(d.Stage==5&&s==EFI_ACCESS_DENIED);
  }
  pm.Revision=0;CHECK(TryDualRole(&d)==EFI_UNSUPPORTED);
  return 0;
}
STATIC OP13_PAD_RESULT Key(OP13_PAD *p,CHAR16 *line,UINTN cap,CHAR16 ch){
  EFI_INPUT_KEY k={0,0};
  if(ch=='U')k.ScanCode=SCAN_UP;else if(ch=='D')k.ScanCode=SCAN_DOWN;
  else if(ch=='P')k.UnicodeChar=CHAR_CARRIAGE_RETURN;
  else if(ch=='E')k.ScanCode=SCAN_ESC;else k.UnicodeChar=ch;
  return PadPress(p,line,cap,k);
}
API int Pad(VOID){
  OP13_PAD p={PadQuick,0,0,FALSE,FALSE,FALSE};CHAR16 line[17]={0};
  CHECK(Key(&p,line,16,'U')==PadEditing&&Key(&p,line,16,'P')==PadQuit);
  p.Group=PadQuick;
  CHECK(Key(&p,line,16,'P')==PadEditing&&p.Sub);
  CHECK(Key(&p,line,16,'P')==PadEditing&&!p.Sub&&p.Group==PadRun);
  CHECK(!CompareMem(line,L"ver",8)&&Key(&p,line,16,'P')==PadSubmit);
  p.Group=PadClear;Key(&p,line,16,'P');CHECK(!line[0]&&!p.Length);
  for(UINTN g=PadQuick;g<=PadOther;g++){
    p.Group=g;Key(&p,line,16,'P');CHECK(p.Sub);
    CHAR16 one[2];
    for(UINTN j=0;j<PadItems(&p);++j){CHECK(StrLen(PadName(&p,j,one))>0);}
    Key(&p,line,16,'U');Key(&p,line,16,'P');CHECK(!p.Sub);
  }
  p.Group=PadAf;Key(&p,line,16,'P');Key(&p,line,16,'P');
  Key(&p,line,16,'D');Key(&p,line,16,'P');
  CHECK(!CompareMem(line,L"ab",6));Key(&p,line,16,'E');CHECK(!p.Sub);
  p.Group=PadSpace;Key(&p,line,16,'P');CHECK(line[2]==L' ');
  p.Group=PadDelete;Key(&p,line,16,'P');CHECK(p.Length==2);
  p.Group=PadShift;Key(&p,line,16,'P');p.Group=PadGl;Key(&p,line,16,'P');Key(&p,line,16,'P');
  CHECK(line[2]==L'G');
  Key(&p,line,16,'E');p.Group=PadSpace;
  line[16]=0x4567;
  for(UINTN i=0;i<24;++i)Key(&p,line,16,'P');
  CHECK(line[16]==0x4567&&!line[15]&&p.Full&&p.Length==15);
  p.Group=PadRun;CHECK(Key(&p,line,16,'P')==PadEditing);
  p.Group=PadDelete;Key(&p,line,16,'P');CHECK(!p.Full&&p.Length==14);
  CHECK(Key(&p,line,16,'E')==PadQuit);
  return 0;
}
