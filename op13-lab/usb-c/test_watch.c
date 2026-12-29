// SPDX-License-Identifier: BSD-2-Clause
// Simulated WDF callback milestones. No device and no kernel resources.
#include "SessionState.h"
#include "SessionWatch.h"
__declspec(dllimport) void __stdcall ExitProcess(unsigned);
#define CHECK(c) do{if(!(c))ExitProcess(__LINE__);}while(0)
void entry(void){
    unsigned ticks=0;
    CHECK(Op13RequestMark(1,1,8,0)==0);
    CHECK(Op13RequestMark(1,1,8,7)==WatchRequest);
    CHECK(Op13RequestMark(0,1,8,7)==WatchReadError);
    CHECK(Op13RequestMark(1,0,8,7)==WatchBadType);
    CHECK(Op13RequestMark(1,1,4,7)==WatchBadLength);
    for(unsigned i=0;i<10;i++){
        unsigned flags=Op13TimerMark(&ticks,SignalIdle);
        CHECK(!!(flags&WatchRepeated)==(i>=3));
        CHECK(flags&WatchTimer);
        CHECK(!(flags&WatchActive));
    }
    CHECK(ticks==4);
    CHECK(Op13TimerMark(&ticks,SignalExpired)&WatchExpired);
    CHECK(Op13TimerMark(&ticks,SignalActive)&WatchActive);
    CHECK(Op13TimerMark(&ticks,SignalRestored)&WatchRelease);
    CHECK(!(Op13TimerMark(&ticks,SignalWrongRole)&WatchActive));
    ExitProcess(0);
}
