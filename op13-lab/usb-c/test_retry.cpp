// SPDX-License-Identifier: BSD-2-Clause
#include "SessionRetry.h"
extern "C" __declspec(dllimport) void __stdcall ExitProcess(unsigned);
#define CHECK(x) do{ if (!(x)) ExitProcess(__LINE__); }while(0)
extern "C" void entry(){
    SessionRetry r={};
    CHECK(!r.tick(1000,SignalActive,true));
    r.begin(1);
    CHECK(!r.tick(100,SignalWaitRun,true));
    CHECK(!r.tick(300,SignalActive,true));
    CHECK(!r.tick(6799,SignalActive,true));
    CHECK(r.tick(6800,SignalActive,true)==RetryRelease);
    r.finish(RetryRelease,6800,true);
    CHECK(!r.tick(7050,SignalActive,true));
    CHECK(!r.tick(7200,SignalRestored,true));
    CHECK(!r.tick(7999,SignalIdle,true));
    CHECK(r.tick(8000,SignalIdle,true)==RetryRearm);
    r.finish(RetryRearm,8000,true);
    CHECK(!r.tick(8200,SignalActive,true)&&r.phase==RetryResumed);
    CHECK(!r.tick(42000,SignalActive,true)&&r.original==1);
    for(unsigned mode=0;mode<9;mode++){
        r.begin(1);
        CHECK(!r.tick(50,SignalActive,true));
        if(mode==0)r.stop();
        if(mode==1)CHECK(!r.tick(6700,SignalActive,false));
        if(mode==2)CHECK(!r.tick(2000,SignalPowerDown,true));
        if(mode==3)CHECK(!r.tick(119001,SignalActive,true));
        if(mode==4)CHECK(!r.tick(49,SignalActive,true));
        if(mode>=5){
            CHECK(r.tick(7000,SignalActive,true)==RetryRelease);
            r.finish(RetryRelease,7000,mode!=5);
            if(mode==6)CHECK(!r.tick(8600,SignalIdle,false));
            if(mode==7)CHECK(!r.tick(10001,SignalRestored,true));
            if(mode==8)CHECK(!r.tick(8200,SignalRestoreError,true));
        }
        CHECK(!r.tick(9000,SignalIdle,true)&&r.phase==RetryStopped);
        CHECK(!r.tick(25000,SignalActive,true));
    }
    ExitProcess(0);
}
