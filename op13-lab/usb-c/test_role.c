// In-memory model of the PJZ110 controller. Never touches hardware.
__declspec(dllimport) void __stdcall ExitProcess(unsigned);
static unsigned Op13Read(void *,unsigned);
static void Op13Write(void *,unsigned,unsigned);
#include "SessionSignal.h"
#define CHECK(c) do {if(!(c))ExitProcess(__LINE__);}while(0)
typedef struct {
    unsigned id,gctl,dctl,dsts,hs,ss;
    unsigned fail,writes,reads;
} FAKE;
static unsigned Op13Read(void *io,unsigned offset){
    FAKE *f=io;
    ++f->reads;
    switch(offset){
    case OP13_SNPS:return f->id;
    case OP13_GCTL:return f->gctl;
    case OP13_DCTL:return f->dctl;
    case OP13_DSTS:return f->dsts;
    case OP13_QHS:return f->hs;
    case OP13_QSS:return f->ss;
    default:ExitProcess(__LINE__);return 0;
    }
}
static void Op13Write(void *io,unsigned offset,unsigned val){
    FAKE *f=io;
    ++f->writes;
    if(offset==OP13_QHS){
        CHECK(!((f->hs^val)&~OP13_HSMASK));
        if(f->fail!=offset)f->hs=val;
    }else if(offset==OP13_QSS){
        CHECK(!((f->ss^val)&~OP13_SSMASK));
        if(f->fail!=offset)f->ss=val;
    }else ExitProcess(__LINE__);
}
void entry(void){
    CHECK(Op13ControllerRange(0xa600000,0x100000));
    CHECK(!Op13ControllerRange(0xa600000,0xfffff));
    CHECK(!Op13ControllerRange(0xa600004,0x100000));
    OP13_SIGNAL s={0};
    FAKE f={0x3331200a,0x2001,0x80000000,0,0x8100,0x8210,0,0,0};
    CHECK(Op13Tick(&s,(void*)0,200,110)==SignalNoResource);
    CHECK(Op13Tick(&s,&f,200,0)==SignalIdle);
    CHECK(Op13Tick(&s,&f,200,201)==SignalExpired);
    CHECK(Op13Tick(&s,&f,120200,200)==SignalExpired);
    CHECK(!f.writes&&!f.reads);
    f.id=0;CHECK(Op13Tick(&s,&f,201,200)==SignalUnsupported);
    f.id=0xffffffff;CHECK(Op13Tick(&s,&f,201,200)==SignalUnsupported);
    f.id=0x3332200a;
    for(unsigned i=0;i<4;i++)if(i!=2){
        f.gctl=i<<12;
        CHECK(Op13Tick(&s,&f,201,200)==SignalWrongRole);
    }
    f.gctl=0x2800;CHECK(Op13Tick(&s,&f,201,200)==SignalWrongRole);
    f.gctl=0x2000;
    f.dctl=0;CHECK(Op13Tick(&s,&f,201,200)==SignalWaitRun);
    f.dctl=0xc0000000;CHECK(Op13Tick(&s,&f,201,200)==SignalWaitRun);
    f.dctl=0x80000000;
    f.dsts=0xffffffff;CHECK(Op13Tick(&s,&f,201,200)==SignalWaitRun);
    f.dsts=0;CHECK(!f.writes);
    // Sweep all eight possible pre-existing combinations, each with
    // unrelated bits changing while the filter owns the session.
    for(unsigned v=0;v<8;v++){
        unsigned hs=0x8100|((v&1)<<20)|((v&2)<<27),ss=0x8210|((v&4)<<22);
        f.hs=hs;f.ss=ss;
        CHECK(Op13Tick(&s,&f,1000,999)==SignalActive);
        unsigned first=f.writes;
        CHECK(f.hs==(hs|OP13_HSMASK)&&f.ss==(ss|OP13_SSMASK));
        CHECK(Op13Tick(&s,&f,120998,999)==SignalActive&&first==f.writes);
        f.hs ^= 0x80;f.ss ^= 0x10;
        CHECK(Op13Tick(&s,&f,120999,999)==SignalExpired);
        CHECK(!s.changed&&f.hs==(hs^0x80)&&f.ss==(ss^0x10));
    }
    f.hs=0x80;f.ss=0;
    f.fail=OP13_QHS;
    CHECK(Op13Tick(&s,&f,450,445)==SignalReadback);
    CHECK(f.hs==0x80&&!f.ss&&!s.changed);
    unsigned attempts=f.writes;
    f.fail=0;
    CHECK(Op13Tick(&s,&f,770,445)==SignalReadback&&attempts==f.writes);
    CHECK(Op13Tick(&s,&f,780,750)==SignalActive);
    f.gctl=0x1000;attempts=f.writes;
    CHECK(Op13Tick(&s,&f,790,0)==SignalRestoreError&&f.writes==attempts);
    f.gctl=0x2000;
    CHECK(Op13Tick(&s,&f,795,0)==SignalRestored);
    CHECK(f.hs==0x80&&!f.ss&&!s.changed);
    f.ss=0xffffffff;
    CHECK(Op13Tick(&s,&f,800,800)==SignalUnsupported);
    f.ss=0;f.id=0x55331000;
    CHECK(Op13Tick(&s,&f,810,800)==SignalActive);
    f.ss=0;CHECK(Op13Tick(&s,&f,820,800)==SignalChanged);
    CHECK(!s.changed&&f.hs==0x80&&!f.ss);
    CHECK(Op13Tick(&s,&f,980,900)==SignalActive);
    f.dctl=0;CHECK(Op13Tick(&s,&f,990,900)==SignalChanged&&!s.changed);
    CHECK(Op13Tick(&s,&f,1000,0)==SignalIdle);
    ExitProcess(0);
}
