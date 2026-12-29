// Internal WinPE link between one station and its NDIS endpoint. No pointers,
// credentials, monitor data or radio commands cross this boundary.
#pragma once
#include <stdint.h>
enum {
    Op13PortVersion=0x13310001u, Op13EtherHeader=14, Op13Mtu=1500,
    Op13FrameBytes=Op13Mtu+Op13EtherHeader, Op13QueueLimit=64,
    OP13_PORT_QUERY=(0x22u<<16)|(0x911u<<2),
    OP13_PORT_TX=(0x22u<<16)|(0x912u<<2),
    OP13_PORT_RX=(0x22u<<16)|(0x913u<<2)
};
typedef struct Op13PortStatus {
    uint32_t version, epoch, up;
    uint8_t mac[6],reserved[2];
} Op13PortStatus;
typedef struct Op13Frame {
    uint32_t version,epoch,length;
    uint8_t data[Op13FrameBytes], reserved[2];
} Op13Frame;
typedef struct Op13Fifo {
    uint32_t head,count;
    Op13Frame slots[Op13QueueLimit];
} Op13Fifo;
typedef struct Op13Port {
    Op13PortStatus link;
    Op13Fifo rx,tx;
    uint32_t accepted,submitted,rxFull,txFull,txDropped,rxDropped;
} Op13Port;
static inline int Op13MacValid(const uint8_t *a) {
    return !(a[0]&1)&&(a[0]|a[1]|a[2]|a[3]|a[4]|a[5]);
}
static inline int Op13EqualMac(const uint8_t *a,const uint8_t *b) {
    for(unsigned i=0;i<6;++i)if(a[i]!=b[i])return 0;
    return 1;
}
static inline int Op13PayloadOk(const uint8_t *data,unsigned len) {
    if(!data||len<Op13EtherHeader||len>Op13FrameBytes)return 0;
    const unsigned type=((unsigned)data[12]<<8)|data[13];
    // Ethernet II IPv4, ARP and IPv6. Authentication stays with the station.
    return type==0x0800 || type==0x0806 || type==0x86dd;
}
static inline void Op13Publish(Op13Port *p,const uint8_t *mac,int online) {
    const int valid=mac&&Op13MacValid(mac);
    uint32_t up=(uint32_t)(valid&&online);
    if(p->link.version==Op13PortVersion&&p->link.up==up&&
       (valid?Op13EqualMac(p->link.mac,mac):!Op13MacValid(p->link.mac)))return;
    p->link.version=Op13PortVersion;
    if(++p->link.epoch==0)++p->link.epoch;
    p->link.up=up;
    for(unsigned i=0;i<6;++i)p->link.mac[i]=valid?mac[i]:0;
    p->rxDropped+=p->rx.count;
    p->txDropped+=p->tx.count;
    p->rx.count=p->rx.head=p->tx.count=p->tx.head=0;
}
static inline int Op13Push(Op13Fifo *q,const Op13PortStatus *link,const uint8_t *data,unsigned n) {
    if(!link->up||q->count>=Op13QueueLimit||!Op13PayloadOk(data,n))return 0;
    Op13Frame *slot=&q->slots[(q->head+q->count)%Op13QueueLimit];
    slot->version=Op13PortVersion;slot->epoch=link->epoch;slot->length=n;
    for(unsigned i=0;i<n;++i)slot->data[i]=data[i];
    ++q->count;
    return 1;
}
static inline int Op13Pop(Op13Fifo *q,const Op13PortStatus *link,Op13Frame *out) {
    if(!link->up||!q->count)return 0;
    Op13Frame *src=&q->slots[q->head];
    q->head=(q->head+1)%Op13QueueLimit;--q->count;
    if(src->version!=Op13PortVersion||src->epoch!=link->epoch||
       !Op13PayloadOk(src->data,src->length))return 0;
    out->version=src->version;out->epoch=src->epoch;out->length=src->length;
    for(unsigned i=0;i<src->length;++i)out->data[i]=src->data[i];
    return 1;
}
static inline int Op13AcceptTx(Op13Port *p,const Op13Frame *frame) {
    if(frame->version!=Op13PortVersion||!p->link.up||frame->epoch!=p->link.epoch||
       !Op13PayloadOk(frame->data,frame->length)||!Op13EqualMac(frame->data+6,p->link.mac))return 0;
    if(!Op13Push(&p->tx,&p->link,frame->data,frame->length)){++p->txFull;return 0;}
    ++p->accepted;return 1;
}
static inline int Op13AcceptRx(Op13Port *p,const uint8_t *data,unsigned n) {
    if(!p->link.up||!Op13PayloadOk(data,n)||
       (!(data[0]&1)&&!Op13EqualMac(data,p->link.mac)))return 0;
    if(!Op13Push(&p->rx,&p->link,data,n)){++p->rxFull;return 0;}
    return 1;
}
