// SPDX-License-Identifier: BSD-2-Clause
#pragma once
#include "SessionState.h"

// C9 only. While the same bus request is pending, briefly return the
// session-valid bits to their saved state once. Do not touch the controller
// directly, change roles, reset the port, supply power or extend the lease.
enum { RetryNone, RetryRelease, RetryRearm };
enum { RetryWaiting, RetryReleased, RetryArmed, RetryStopped, RetryResumed };
struct SessionRetry {
    unsigned long long original,activeAt,releasedAt;
    unsigned phase;
    void begin(unsigned long long stamp) {
        original=stamp;activeAt=0;releasedAt=0;phase=RetryWaiting;
    }
    void stop(){
        if(phase==RetryWaiting || phase==RetryReleased)phase=RetryStopped;
    }
    unsigned tick(unsigned long long now,unsigned signal,bool pending) {
        if(!original || phase==RetryStopped || phase==RetryResumed)return RetryNone;
        if(!pending || now<original || now-original>=OP13_LEASE_MS-3000){
            stop();return RetryNone;
        }
        if(phase==RetryArmed){
            if(signal==SignalActive)phase=RetryResumed;
            return RetryNone;
        }
        if(phase==RetryReleased){
            if(now<releasedAt || now-releasedAt>3000){
                stop();return RetryNone;
            }
            if(signal==SignalActive && now-releasedAt<750)return RetryNone;
            if(signal!=SignalIdle && signal!=SignalRestored){
                stop();return RetryNone;
            }
            if(now-releasedAt>=1200)return RetryRearm;
            return RetryNone;
        }
        if(signal!=SignalActive){
            if(activeAt || (signal!=SignalIdle && signal!=SignalRestored && signal!=SignalWaitRun))
                stop();
            return RetryNone;
        }
        if(!activeAt)activeAt=now;
        if(now<activeAt){stop();return RetryNone;}
        return now-activeAt>=6500 ? RetryRelease : RetryNone;
    }
    void finish(unsigned action,unsigned long long now,bool ok){
        if(!ok){phase=RetryStopped;return;}
        if(action==RetryRelease && phase==RetryWaiting){releasedAt=now;phase=RetryReleased;}
        else if(action==RetryRearm && phase==RetryReleased)phase=RetryArmed;
        else phase=RetryStopped;
    }
};
