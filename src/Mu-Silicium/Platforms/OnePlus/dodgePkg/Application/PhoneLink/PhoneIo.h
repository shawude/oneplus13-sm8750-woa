// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "PhoneWire.h"
#include "PhoneDescriptors.h"

// The Qualcomm implementation may round OUT lengths up to a packet.
// Only a 16 byte request to endpoint 1 is interpreted.
#define WIRE_DMA 1024
#define TX EfiUsbEndpointDirectionDeviceTx
#define RX EfiUsbEndpointDirectionDeviceRx
typedef struct {
  EFI_USBFN_IO_PROTOCOL *Io;
  OP13_WIRE Wire;
  UINT8 *Control,*Receive,*Send;
  BOOLEAN Configured,Active,DataIn,TxBusy,RxBusy,ManualStatus,Extended,ExpectSel;
  UINT32 LastEvent,RawSpeed;
  UINT32 Setups,Rejects,Packets,LastRequest;
  UINT16 Packet;
} PHONE_LINK;

STATIC EFI_STATUS
LinkArm (PHONE_LINK *L)
{
  if (!L->Configured || L->RxBusy || L->TxBusy) { return EFI_SUCCESS; }
  ZeroMem (L->Receive,WIRE_DMA);
  UINTN N=L->Packet;
  EFI_STATUS S=L->Io->Transfer (L->Io,1,RX,&N,L->Receive);
  if (!EFI_ERROR (S)) { L->RxBusy=TRUE; }
  return S;
}
STATIC VOID
LinkClear (PHONE_LINK *L)
{
  L->Configured=L->DataIn=L->TxBusy=L->RxBusy=L->ExpectSel=FALSE;
  WireReset (&L->Wire);
}
STATIC EFI_STATUS
LinkStatus (PHONE_LINK *L,EFI_USBFN_ENDPOINT_DIRECTION Direction)
{
  if (!L->ManualStatus) { return EFI_SUCCESS; }
  UINTN N=0;
  EFI_STATUS S=L->Io->Transfer (L->Io,0,Direction,&N,L->Control);
  // Some controllers complete the status phase themselves.
  if (S==EFI_UNSUPPORTED || S==EFI_INVALID_PARAMETER || S==EFI_NOT_READY ||
      S==EFI_ALREADY_STARTED) { return EFI_SUCCESS; }
  return S;
}
STATIC EFI_STATUS
LinkSetup (PHONE_LINK *L,EFI_USB_DEVICE_REQUEST *Q)
{
  BOOLEAN Stall=TRUE;
  EFI_STATUS S;
  ++L->Setups;
  L->LastRequest=((UINT32)Q->RequestType<<24)|((UINT32)Q->Request<<16)|Q->Value;
  L->DataIn=FALSE;
  if (Q->RequestType&0x80) {
    UINTN N=WireDescriptor (Q,L->Control,WIRE_DMA,L->Packet,L->Configured);
    if (N) {
      S=L->Io->Transfer (L->Io,0,TX,&N,L->Control);
      if (!EFI_ERROR (S)) { L->DataIn=TRUE; }
      return S;
    }
  } else if (Q->RequestType==0 && Q->Request==0x30 && Q->Length==6 && L->Packet==1024) {
    UINTN SelBytes=6;
    S=L->Io->Transfer (L->Io,0,RX,&SelBytes,L->Control);
    L->ExpectSel=!EFI_ERROR (S);
    return S;
  } else if (!Q->Length) {
    if (Q->RequestType==0 && L->Packet==1024 &&
       (Q->Request==0x31 || ((Q->Request==1 || Q->Request==3) &&
         (Q->Value==0x30 || Q->Value==0x31)))) {
      return LinkStatus (L,TX);
    }
    if (Q->RequestType==0 && Q->Request==9 && Q->Value<=1 && !Q->Index) {
      if (L->RxBusy) { L->Io->AbortTransfer (L->Io,1,RX); }
      if (L->TxBusy) { L->Io->AbortTransfer (L->Io,1,TX); }
      LinkClear (L);
      S=LinkStatus (L,TX);
      if (EFI_ERROR (S)) { return S; }
      L->Configured=Q->Value==1;
      return LinkArm (L);
    }
    if ((Q->RequestType==0 && Q->Request==5 && Q->Value<=127 && !Q->Index) ||
        (Q->RequestType==1 && Q->Request==11 && !Q->Value && !Q->Index && L->Configured)) {
      return LinkStatus (L,TX);
    }
    if (Q->RequestType==2 && (Q->Request==1 || Q->Request==3) && !Q->Value &&
        (Q->Index==0x01 || Q->Index==0x81) && L->Configured) {
      Stall=(Q->Request==3);
      S=L->Io->SetEndpointStallState (L->Io,1,Q->Index==1?RX:TX,&Stall);
      if (EFI_ERROR (S)) { return S; }
      return LinkStatus (L,TX);
    }
  }
  ++L->Rejects;
  return L->Io->SetEndpointStallState (L->Io,0,(Q->RequestType&0x80)?TX:RX,&Stall);
}

STATIC EFI_STATUS
LinkEvent (PHONE_LINK *L, EFI_USBFN_MESSAGE Msg, EFI_USBFN_MESSAGE_PAYLOAD *P, UINTN Bytes)
{
  EFI_USBFN_TRANSFER_RESULT *R;
  EFI_STATUS Status;
  UINTN N;
  L->LastEvent=(UINT32)Msg;
  switch (Msg) {
    case EfiUsbMsgBusEventDetach:
    case EfiUsbMsgBusEventReset:
      LinkClear (L);
      if (Msg==EfiUsbMsgBusEventReset) { ++L->Wire.Resets; }
      else { L->Wire.Speed=0;L->Packet=512; }
      return EFI_SUCCESS;
    case EfiUsbMsgBusEventSpeed:
      if (Bytes<sizeof (P->ubs)) { return EFI_BAD_BUFFER_SIZE; }
      L->RawSpeed=(UINT32)P->ubs;
      // Some firmware sends Unknown during negotiation. Wait for the
      // next update. Qualcomm extends the standard SuperSpeed enum by 5.
      if (L->RawSpeed==0) { return EFI_SUCCESS; }
      if (L->RawSpeed==1 || L->RawSpeed>5) { return EFI_UNSUPPORTED; }
      L->Wire.Speed=(UINT8)L->RawSpeed;
      L->Packet=L->RawSpeed>=4?1024:(L->RawSpeed==3?512:64);
      return EFI_SUCCESS;
    case EfiUsbMsgSetupPacket:
      if (Bytes<sizeof (P->udr)) { return EFI_BAD_BUFFER_SIZE; }
      return LinkSetup (L,&P->udr);
    case EfiUsbMsgEndpointStatusChangedRx:
    case EfiUsbMsgEndpointStatusChangedTx:
      if (Bytes<sizeof (P->utr)) { return EFI_BAD_BUFFER_SIZE; }
      R=&P->utr;
      if (R->TransferStatus==UsbTransferStatusAborted || R->TransferStatus==UsbTransferStatusActive) {
        return EFI_SUCCESS;
      }
      if (R->TransferStatus!=UsbTransferStatusComplete) { return EFI_DEVICE_ERROR; }
      if (R->EndpointIndex==0) {
        if (L->ExpectSel && Msg==EfiUsbMsgEndpointStatusChangedRx) {
          L->ExpectSel=FALSE;
          if (R->BytesTransferred!=6 || R->Buffer!=L->Control) { return EFI_PROTOCOL_ERROR; }
          return LinkStatus (L,TX);
        }
        if (L->DataIn && Msg==EfiUsbMsgEndpointStatusChangedTx && R->BytesTransferred) {
          L->DataIn=FALSE;
          return LinkStatus (L,RX);
        }
        return EFI_SUCCESS;
      }
      if (R->EndpointIndex!=1 || !L->Configured) { return EFI_SUCCESS; }
      if (Msg==EfiUsbMsgEndpointStatusChangedTx) {
        if (!L->TxBusy || R->Buffer!=L->Send || R->Direction!=TX ||
            R->BytesTransferred!=OP13_REPLY) { return EFI_PROTOCOL_ERROR; }
        L->TxBusy=FALSE;
        WireSent (&L->Wire);
        return LinkArm (L);
      }
      if (!L->RxBusy || R->Buffer!=L->Receive || R->Direction!=RX || R->BytesTransferred>WIRE_DMA) {
        return EFI_PROTOCOL_ERROR;
      }
      L->RxBusy=FALSE;
      if (!WireRequest (&L->Wire,L->Receive,R->BytesTransferred,L->Send)) {
        ++L->Rejects;
        return LinkArm (L);
      }
      ++L->Packets;
      N=OP13_REPLY;
      Status=L->Io->Transfer (L->Io,1,TX,&N,L->Send);
      if (!EFI_ERROR (Status)) { L->TxBusy=TRUE; }
      return Status;
    default: return EFI_SUCCESS;
  }
}
