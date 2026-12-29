// SPDX-License-Identifier: BSD-2-Clause
// Shared by the dodge UFX upper filter and the fake-register replay.
// Two fixed fields of the controller's own resource. No VBUS regulator,
// port power, role switch, controller reset, clock or PHY tuning here.
#pragma once
#define OP13_DWC_BASE 0x0A600000ull
#define OP13_DWC_SIZE 0x00100000u
#define OP13_QHS      0xF8810u
#define OP13_QSS      0xF8830u
#define OP13_GCTL     0xC110u
#define OP13_SNPS     0xC120u
#define OP13_DCTL     0xC704u
#define OP13_DSTS     0xC70Cu
#define OP13_HSMASK   ((1u<<20)|(1u<<28))
#define OP13_SSMASK   (1u<<24)
#include "SessionState.h"
typedef struct {
    unsigned long long stamp;
    unsigned hs,ss;
    int changed,terminal;
} OP13_SIGNAL;

static int Op13ControllerRange(unsigned long long base, unsigned bytes) {
    return base==OP13_DWC_BASE && bytes==OP13_DWC_SIZE;
}

static unsigned Op13Role(void *io,int requireRun) {
    unsigned id=Op13Read(io,OP13_SNPS)>>16;
    if(id!=0x5533u && id!=0x3331u && id!=0x3332u)return SignalUnsupported;
    unsigned g=Op13Read(io,OP13_GCTL);
    if(((g>>12)&3u)!=2u || (g&(1u<<11)))return SignalWrongRole;
    if(requireRun){
        unsigned ctl=Op13Read(io,OP13_DCTL);
        if((ctl>>30)!=2u || Op13Read(io,OP13_DSTS)==0xffffffffu)return SignalWaitRun;
    }
    return 0;
}
static int Op13Set(void *io,unsigned reg,unsigned mask,unsigned value) {
    unsigned old=Op13Read(io,reg);
    if(old==0xffffffffu)return 0;
    unsigned next=(old&~mask)|(value&mask);
    if(old!=next)Op13Write(io,reg,next);
    unsigned actual=Op13Read(io,reg);
    return actual!=0xffffffffu && (actual&mask)==(value&mask);
}
static unsigned Op13Release(OP13_SIGNAL *s,void *io) {
    if(!s->changed)return SignalIdle;
    // Only restore bits that were originally clear and are still ours.
    // The issuing device must still be powered and in function mode.
    if(!io || Op13Role(io,0))return SignalRestoreError;
    int hs=Op13Set(io,OP13_QHS,OP13_HSMASK & ~s->hs,0);
    int ss=Op13Set(io,OP13_QSS,OP13_SSMASK & ~s->ss,0);
    if(!hs||!ss)return SignalRestoreError;
    s->changed=0;
    return SignalRestored;
}
static unsigned Op13Tick(OP13_SIGNAL *s,void *io,unsigned long long now,unsigned long long stamp) {
    if(!io)return SignalNoResource;
    if(!stamp || stamp>now || now-stamp>=OP13_LEASE_MS || stamp!=s->stamp){
        unsigned r=Op13Release(s,io);
        if(r==SignalRestoreError)return r;
        if(!stamp){s->stamp=0;s->terminal=0;return r;}
        if(stamp>now||now-stamp>=OP13_LEASE_MS)return SignalExpired;
        s->stamp=stamp;s->terminal=0;
    }
    if(s->terminal)return (unsigned)s->terminal;
    unsigned why=Op13Role(io,1);
    if(why){
        if(s->changed){
            unsigned r=Op13Release(s,io);
            if(r==SignalRestoreError)return r;
            s->terminal=SignalChanged;
            return SignalChanged;
        }
        return why;
    }
    unsigned hs=Op13Read(io,OP13_QHS),ss=Op13Read(io,OP13_QSS);
    if(hs==0xffffffffu || ss==0xffffffffu)return SignalUnsupported;
    if(s->changed){
        if((hs&OP13_HSMASK)==OP13_HSMASK && (ss&OP13_SSMASK)==OP13_SSMASK)
            return SignalActive;
        s->terminal=SignalChanged;
        return Op13Release(s,io)==SignalRestoreError ? SignalRestoreError : SignalChanged;
    }
    s->hs=hs & OP13_HSMASK;s->ss=ss & OP13_SSMASK;
    s->changed=1;
    if(!Op13Set(io,OP13_QSS,OP13_SSMASK,OP13_SSMASK) ||
       Op13Role(io,1) || !Op13Set(io,OP13_QHS,OP13_HSMASK,OP13_HSMASK)){
        s->terminal=SignalReadback;
        return Op13Release(s,io)==SignalRestoreError ? SignalRestoreError : SignalReadback;
    }
    return SignalActive;
}
