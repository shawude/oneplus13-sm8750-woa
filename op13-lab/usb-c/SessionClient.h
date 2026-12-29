// SPDX-License-Identifier: BSD-2-Clause
// The worker owns the lease. The window thread can only signal a physical
// confirmation while the controller is waiting for its first reset.
#pragma once
#include "SessionState.h"
static HKEY sessionKey;
static HANDLE connectedEvent;
static bool confirmed,offerConnection,allowConfirmation;
static constexpr UINT connectionUi=WM_APP+8;

static DWORD sessionStatus(){
    DWORD state=0,n=sizeof(state);
    if(sessionKey&&!RegGetValueW(sessionKey,nullptr,L"State",RRF_RT_REG_DWORD,nullptr,&state,&n)
       &&n==sizeof(state))return state;
    return 0;
}
#ifdef OP13_SESSION_WATCH
static DWORD readProgress(){
    DWORD flags=0,n=sizeof(flags);
    if(!sessionKey || RegGetValueW(sessionKey,nullptr,L"Progress",RRF_RT_REG_DWORD,nullptr,&flags,&n)
       || n!=sizeof(flags) || (flags&~4095u))return 0;
    return flags;
}
#endif
static bool sessionTime(ULONGLONG ms){
    return sessionKey&&!RegSetValueExW(sessionKey,L"ConnectedAt",0,REG_QWORD,
                                     (const BYTE*)&ms,sizeof(ms));
}
static bool prepareSession(bool switching){
    if(!isTargetPE()||!runningFromRAM||!connectedEvent||sessionKey)return false;
    DWORD disposition=0;
    if(switching)
        err=RegCreateKeyExW(HKEY_LOCAL_MACHINE,OP13_SESSION_KEY,0,nullptr,REG_OPTION_VOLATILE,
                            KEY_QUERY_VALUE|KEY_SET_VALUE,nullptr,&sessionKey,&disposition);
    else
        err=RegOpenKeyExW(HKEY_LOCAL_MACHINE,OP13_SESSION_KEY,0,KEY_QUERY_VALUE|KEY_SET_VALUE,&sessionKey);
    if(err)return false;
    DWORD magic=OP13_SESSION_MAGIC,n=sizeof(magic);
    if(disposition==REG_CREATED_NEW_KEY &&
       RegSetValueExW(sessionKey,L"Board",0,REG_DWORD,(const BYTE*)&magic,n))return false;
    magic=0;
    if(RegGetValueW(sessionKey,nullptr,L"Board",RRF_RT_REG_DWORD,nullptr,&magic,&n) ||
       n!=sizeof(magic)||magic!=OP13_SESSION_MAGIC)return false;
    if(!sessionTime(0))return false;
    if(switching){
        DWORD none=0;
#ifdef OP13_SESSION_WATCH
        if(RegSetValueExW(sessionKey,L"Progress",0,REG_DWORD,(const BYTE*)&none,sizeof(none)))return false;
#endif
        if(RegSetValueExW(sessionKey,L"State",0,REG_DWORD,(const BYTE*)&none,sizeof(none)))return false;
    }
    return true;
}
static void connectionOffer(bool enable){
    offerConnection=enable;
    if(!enable)ResetEvent(connectedEvent);
    PostMessageW(frame,connectionUi,enable,0);
}
#ifdef OP13_SESSION_GATE
static bool canWaitForCable(HANDLE notice){
    return WaitForSingleObject(stopEvent,0)==WAIT_TIMEOUT &&
           WaitForSingleObject(notice,0)==WAIT_TIMEOUT;
}
static void gateProgress(HANDLE notice){
    if(cableGate.phase!=GatePending)return;
    DWORD state=sessionStatus();
    bool waiting=canWaitForCable(notice);
    if(cableGate.ready(GetTickCount64(),waiting,serviceOK(L"Op13Session"),state)){
        ULONGLONG stamp=0;
        DWORD bytes=sizeof(stamp);
        bool fresh=runningFromRAM && sessionKey && isTargetPE() &&
            !RegGetValueW(sessionKey,nullptr,L"ConnectedAt",RRF_RT_REG_QWORD,nullptr,&stamp,&bytes) &&
            bytes==sizeof(stamp) && !stamp && sessionStatus()==state &&
            canWaitForCable(notice);
        bool stored=fresh && sessionTime(cableGate.requested);
        cableGate.applied(fresh,stored);
        if(stored){
            confirmed=true;
            retrySession.begin(cableGate.requested);
            logline(L"PC cable confirmed");
        }
    }
    if(cableGate.phase!=GatePending){
        logline(L"connection gate",cableGate.phase);
        if(!confirmed && waiting)
            SetWindowTextW(foot,L"辅助信号未启用。若电脑未识别，请重插手机端数据线。");
    }
}
static bool gateRequest(HANDLE notice){
    if(confirmed||!offerConnection||!runningFromRAM||!sessionKey||!isTargetPE())return false;
    connectionOffer(false);
    if(!cableGate.confirm(GetTickCount64()))return false;
    gateProgress(notice);
    return true;
}
#else
static bool armSession(){
    if(confirmed||!offerConnection||!runningFromRAM||!sessionKey||!isTargetPE())return false;
    connectionOffer(false);
    DWORD state=sessionStatus();
    logline(L"before session",state);
    if(!serviceOK(L"Op13Session") || (state!=SignalIdle&&state!=SignalRestored))return false;
    ULONGLONG now=GetTickCount64();
    if(!now||!sessionTime(now))return false;
    confirmed=true;
#ifdef OP13_SESSION_RETRY
    retrySession.begin(now);
#endif
    logline(L"PC cable confirmed");
    return true;
}
#endif
static void releaseSession(){
    connectionOffer(false);
    if(!confirmed || !sessionKey)return;
    DWORD state=sessionStatus();
    logline(L"session before release",state);
    if(!sessionTime(0)){logline(L"session release failed");return;}
    for(int i=0;i<12;i++){
        Sleep(50);state=sessionStatus();
        if(state==SignalIdle || state==SignalRestored || state==SignalPowerDown)break;
    }
    logline(L"session after release",state);
    confirmed=false;
}
static void closeSession(){
    if(sessionKey){
        releaseSession();
        RegCloseKey(sessionKey);sessionKey=nullptr;
    }
}
static void sessionHint(DWORD v) {
    const WCHAR *text=L"等驱动回报 USB 状态。";
    switch(v){
    case SignalIdle:case SignalRestored:break;
    case SignalNoResource:text=L"资源不匹配，未启用。";break;
    case SignalUnsupported:text=L"控制器型号或读数不符，未启用。";break;
    case SignalWrongRole:text=L"控制器未进入设备模式，未启用。";break;
    case SignalWaitRun:text=L"控制器尚未运行，等待 UFX。";break;
    case SignalActive:text=L"设备模式信号已就绪，等待电脑复位。";break;
    case SignalReadback:case SignalRestoreError:text=L"信号回读异常，请记录本屏。";break;
    case SignalExpired:text=L"本轮已超时，已请求恢复原状态。";break;
    case SignalChanged:text=L"控制器状态已变化，已停止本轮。";break;
    case SignalPowerDown:text=L"控制器暂时休眠，等待唤醒。";break;
    default:text=L"未收到驱动状态，请记录本屏。";break;
    }
    WCHAR line[160];
    wsprintfW(line,L"S%u   %s",v,text);
    logline(L"session state",v);
    SetWindowTextW(foot,line);
}
