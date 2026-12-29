// SPDX-License-Identifier: BSD-2-Clause
// Volatile progress bits only. Never log the time stamp or hardware values.
#pragma once
enum {
    WatchPrepared=1, WatchEntered=2, WatchTimer=4, WatchRepeated=8,
    WatchRequest=16, WatchReadError=32, WatchBadType=64, WatchBadLength=128,
    WatchExpired=256, WatchActive=512, WatchSleep=1024, WatchRelease=2048
};
static unsigned Op13RequestMark(int ok,int qword,unsigned n,unsigned long long stamp){
    if(!ok)return WatchReadError;
    if(!qword)return WatchBadType;
    if(n!=8)return WatchBadLength;
    return stamp?WatchRequest:0;
}
static unsigned Op13TimerMark(unsigned *ticks,unsigned signal){
    if(*ticks<4)++*ticks;
    unsigned mask=WatchTimer;
    if(*ticks>=4)mask|=WatchRepeated;
    if(signal==SignalExpired)mask|=WatchExpired;
    else if(signal==SignalActive)mask|=WatchActive;
    else if(signal==SignalRestored)mask|=WatchRelease;
    return mask;
}
