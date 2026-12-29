// SPDX-License-Identifier: BSD-2-Clause
#include "SessionGate.h"
extern "C" __declspec(dllimport) void __stdcall ExitProcess(unsigned);
#define CHECK(c) do{if(!(c))ExitProcess(__LINE__);}while(0)
extern "C" void entry(){
    SessionGate g={};
    g.begin();
    CHECK(!g.confirm(0)&&g.confirm(100)&&!g.confirm(101));
    CHECK(!g.ready(100,true,false,0));
    CHECK(!g.ready(200,true,true,0));
    CHECK(g.ready(300,true,true,SignalIdle));
    g.applied(true,true);
    CHECK(g.phase==GateArmed && g.requested==100);
    CHECK(!g.ready(400,true,true,SignalIdle));
    g.observe(SignalActive);CHECK(g.latest==SignalActive&&g.seen==66);
    g.observe(999);CHECK(!g.latest&&g.seen==66);
    for(unsigned i=0;i<9;i++){
        g.begin();CHECK(!g.seen&&!g.latest&&!g.changes&&g.confirm(10));
        if(i==0)CHECK(!g.ready(3010,true,true,0)&&g.phase==GateNoState);
        if(i==1)CHECK(!g.ready(3010,true,false,SignalIdle)&&g.phase==GateService);
        if(i==2)CHECK(!g.ready(11,true,true,SignalWrongRole)&&g.phase==GateRefused);
        if(i==3)CHECK(!g.ready(11,false,true,SignalIdle)&&g.phase==GateClosed);
        if(i==4)CHECK(!g.ready(9,true,true,SignalIdle)&&g.phase==GateClosed);
        if(i==5){g.stop();CHECK(g.phase==GateClosed);}
        if(i==6){CHECK(g.ready(15,true,true,SignalRestored));g.applied(false,false);CHECK(g.phase==GateBusy);}
        if(i==7){CHECK(g.ready(15,true,true,SignalRestored));g.applied(true,false);CHECK(g.phase==GateWriteFailed);}
        if(i==8){CHECK(g.ready(3009,true,true,SignalRestored));g.applied(true,true);CHECK(g.phase==GateArmed);}
        CHECK(!g.confirm(5000)&&!g.ready(5000,true,true,SignalIdle));
    }
    ExitProcess(0);
}
