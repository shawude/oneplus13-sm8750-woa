// SPDX-License-Identifier: BSD-2-Clause
#pragma once
#include "SessionState.h"

// Only the worker owns this state. A click can arrive before KMDF publishes
// its initial state. Keep the same pending notification and its deadline.
enum {
    GateOff, GatePending, GateArmed, GateService, GateNoState,
    GateRefused, GateBusy, GateWriteFailed, GateClosed
};
struct SessionGate {
    unsigned long long requested;
    unsigned phase, seen, latest, changes;
    void begin() {
        requested=0;phase=GateOff;seen=0;latest=0;changes=0;
    }
    bool confirm(unsigned long long stamp) {
        if(!stamp || phase!=GateOff)return false;
        requested=stamp;phase=GatePending;
        return true;
    }
    void observe(unsigned state) {
        latest=state<=SignalPowerDown?state:0;
        if(latest)seen|=1u<<latest;
    }
    void stop() {
        if(phase==GatePending)phase=GateClosed;
    }
    bool ready(unsigned long long now,bool pending,bool running,unsigned state) {
        if(phase!=GatePending)return false;
        observe(state);
        if(!pending || now<requested){stop();return false;}
        if(now-requested>=3000){
            phase=running?GateNoState:GateService;
            return false;
        }
        if(!state || !running)return false;
        if(state!=SignalIdle && state!=SignalRestored){phase=GateRefused;return false;}
        return true;
    }
    void applied(bool fresh,bool stored) {
        if(phase!=GatePending)return;
        phase=!fresh ? GateBusy : stored ? GateArmed : GateWriteFailed;
    }
};
