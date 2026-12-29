// Local presentation only. Never pass entries or SSID text to the report writer.
#pragma once

namespace Nearby {
constexpr unsigned limit=48, pageSize=4;
struct Item {
    WCHAR name[40];
    int dbm;
    unsigned mhz;
#ifdef OP13_STATION
    bool canJoin;
    BYTE ssidLen,ssid[32],bssid[6];
#endif
};
static Item items[limit];
static unsigned used,page;

static bool decode(const PianoWcnBssInfo &b,Item &dest) {
    if(b.ssid_len>sizeof b.ssid || b.signal_dbm < -128 || b.signal_dbm > 127 ||
       b.freq_mhz<2300 || b.freq_mhz>7125) return false;
    dest={};
    dest.mhz=b.freq_mhz;
    dest.dbm=b.signal_dbm;
    int n=b.ssid_len?MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,(const char*)b.ssid,
             b.ssid_len,dest.name,ARRAYSIZE(dest.name)-1):0;
    if(!n) {
        lstrcpyW(dest.name,b.ssid_len?L"名称无法显示":L"隐藏网络");
        return true;
    }
    bool visible=false;
#ifdef OP13_STATION
    bool printable=true;
#endif
    for(int i=0;i<n;i++) {
        WCHAR x=dest.name[i];
        if(x<32 || (x>=0x7f && x<=0x9f) || (x>=0x200b && x<=0x200f) ||
           (x>=0x2028 && x<=0x202e) || (x>=0x2066 && x<=0x2069) || x==0xfeff)
        {
            dest.name[i]=L' ';
#ifdef OP13_STATION
            printable=false;
#endif
        }
        if(dest.name[i]>L' ')visible=true;
    }
    if(!visible) lstrcpyW(dest.name,L"隐藏网络");
#ifdef OP13_STATION
    dest.canJoin=visible&&printable&&b.pad0==1&&(b.caps&0x10)&&b.freq_mhz>=2412&&b.freq_mhz<=2462;
    if(dest.canJoin){
        dest.ssidLen=b.ssid_len;memcpy(dest.ssid,b.ssid,b.ssid_len);
        memcpy(dest.bssid,b.bssid,sizeof(dest.bssid));
    }
#endif
    return true;
}
static int quality(const Item &item) {
    return item.dbm<0 && item.dbm>=-127 ? item.dbm : -256;
}
static bool append(const PianoWcnBssInfo &b) {
    Item item={};
    if(used>=limit || !decode(b,item))return false;
    unsigned pos=used++;
    while(pos && quality(item)>quality(items[pos-1])) {
        items[pos]=items[pos-1];--pos;
    }
    items[pos]=item;
    return true;
}
static void clear() {
    SecureZeroMemory(items,sizeof(items));
    used=page=0;
}
static unsigned pageCount() {return (used+pageSize-1)/pageSize;}
static void read() {
    clear();
#ifdef OP13_TEST
    PianoWcnBssInfo b={};b.ssid_len=8;
    memcpy(b.ssid,"OP13-LAB",8);
#ifdef OP13_STATION
    b.pad0=1;b.caps=0x10;b.bssid[0]=2;
#endif
    for(int j=0;j<9;j++){b.freq_mhz=j%2?2412:5180;b.signal_dbm=-79+j;append(b);}
#else
    char digest[65];
    if(!fileDigest(wifiSysPath,digest)||lstrcmpA(digest,DRIVER_HASH))return;
    HANDLE d=CreateFileW(deviceName,GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,
                         OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(d==INVALID_HANDLE_VALUE)return;
    PianoWcnBssCount total={};
    DWORD got=0;
    if(DeviceIoControl(d,PIANO_WCN_IOCTL(PIANO_WCN_METHOD_BSS_COUNT),nullptr,0,
                       &total,sizeof(total),&got,nullptr) && got==sizeof(total) &&
                       total.count>0 && total.count<=(int)limit) {
        for(int i=0;i<total.count;i++) {
            PianoWcnBssReq req={i};
            PianoWcnBssInfo b={};
            if(DeviceIoControl(d,PIANO_WCN_IOCTL(PIANO_WCN_METHOD_BSS_GET),&req,sizeof(req),
                               &b,sizeof(b),&got,nullptr) && got==sizeof(b))
                append(b);
            SecureZeroMemory(&b,sizeof(b));
        }
    }
    CloseHandle(d);
#endif
}

static bool open;
static HWND view,heading,counter,names[pageSize],bands[pageSize],signals[pageSize],prev,next,back;

static HWND control(bool button,int id,const WCHAR *name,int x,int y,int w,int h,HFONT font,
                    DWORD extra=0) {
    HWND child=CreateWindowExW(0,button?L"BUTTON":L"STATIC",name,
          WS_CHILD|(button?WS_TABSTOP|BS_PUSHBUTTON:SS_NOPREFIX|SS_CENTERIMAGE|SS_ENDELLIPSIS)|extra,
          px(x),px(y),px(w),px(h),frame,(HMENU)(UINT_PTR)id,instance,nullptr);
    if(child)SendMessageW(child,WM_SETFONT,(WPARAM)font,TRUE);
    return child;
}
#ifdef OP13_STATION
static void render();
#include "WifiStation.h"
#endif
#ifdef OP13_RESCAN
#include "WifiRescan.h"
#endif
static bool create() {
    view=control(true,20,L"查看热点",32,270,262,54,fontBody);
    heading=control(false,0,L"附近的 Wi-Fi",32,12,260,46,fontTitle);
    counter=control(false,0,L"",292,19,288,35,fontSmall,SS_RIGHT);
    for(unsigned i=0;i<pageSize;i++){
        const int y=64+46*i;
#ifdef OP13_STATION
        names[i]=control(false,0,L"",32,y,232,43,fontBody);
        bands[i]=control(false,0,L"",267,y,89,43,fontSmall,SS_RIGHT);
        signals[i]=control(false,0,L"",360,y,115,43,fontSmall,SS_RIGHT);
#else
        names[i]=control(false,0,L"",32,y,301,43,fontBody);
        bands[i]=control(false,0,L"",340,y,113,43,fontSmall,SS_RIGHT);
        signals[i]=control(false,0,L"",460,y,120,43,fontSmall,SS_RIGHT);
#endif
        if(!names[i]||!bands[i]||!signals[i])return false;
    }
#ifdef OP13_RESCAN
    prev=control(true,3,L"上一页",32,270,111,54,fontBody);
    next=control(true,4,L"下一页",155,270,111,54,fontBody);
    back=control(true,5,L"返回结果",438,270,142,54,fontBody);
    Refresh::button=control(true,21,L"重新扫描",216,270,172,54,fontBody);
    if(!Refresh::button)return false;
#else
    prev=control(true,3,L"上一页",32,270,157,54,fontBody);
    next=control(true,4,L"下一页",201,270,157,54,fontBody);
    back=control(true,5,L"返回结果",370,270,210,54,fontBody);
#endif
#ifdef OP13_STATION
    if(!Join::create())return false;
#endif
    return view&&heading&&counter&&prev&&next&&back;
}
static void render() {
    WCHAR s[64];
    if(used)wsprintfW(s,L"仅本机显示    ·    %u / %u",page+1,pageCount());
    else lstrcpyW(s,L"未读到本次扫描记录");
    SetWindowTextW(counter,s);
    for(unsigned i=0;i<pageSize;i++){
        unsigned at=page*pageSize+i;
        bool valid=at<used;
        if(valid){
            auto &v=items[at];
            SetWindowTextW(names[i],v.name);
            SetWindowTextW(bands[i],v.mhz<2500?L"2.4 GHz":v.mhz<5925?L"5 GHz":L"6 GHz");
            if(quality(v)==-256)lstrcpyW(s,L"信号未知");
            else wsprintfW(s,L"%d dBm",v.dbm);
            SetWindowTextW(signals[i],s);
        }
#ifdef OP13_STATION
        if(valid){
            SetWindowTextW(Join::choose[i],items[at].canJoin?L"连接":L"仅查看");
            EnableWindow(Join::choose[i],items[at].canJoin);
        }
        ShowWindow(Join::choose[i],valid?SW_SHOW:SW_HIDE);
#endif
        ShowWindow(names[i],valid?SW_SHOW:SW_HIDE);
        ShowWindow(bands[i],valid?SW_SHOW:SW_HIDE);
        ShowWindow(signals[i],valid?SW_SHOW:SW_HIDE);
    }
    EnableWindow(prev,page>0);
    EnableWindow(next,page+1<pageCount());
    if(!IsWindowEnabled(GetFocus()))SetFocus(back);
}
static void offer() {
#ifdef OP13_RESCAN
    if(!complete || !scanSucceeded() || count.count<0 || !create())return;
    MoveWindow(view,px(32),px(270),px(172),px(54),TRUE);
    MoveWindow(action,px(400),px(270),px(180),px(54),TRUE);
    Refresh::controls();
#else
    if(!complete || !scanSucceeded() || count.count<=0 || !create())return;
    MoveWindow(action,px(306),px(270),px(274),px(54),TRUE);
#endif
    ShowWindow(view,SW_SHOW);
}
static void toggle(bool visible) {
    if(visible)read();
    open=visible;
    HWND normal[]={badge,title,info,result,location,action,view};
    HWND list[]={heading,counter,prev,next,back};
    for(HWND h:normal)ShowWindow(h,visible?SW_HIDE:SW_SHOW);
    for(HWND h:list)ShowWindow(h,visible?SW_SHOW:SW_HIDE);
    if(visible){
        render();
        SetFocus(back);
    }else{
        for(unsigned i=0;i<pageSize;i++){
#ifdef OP13_STATION
            ShowWindow(Join::choose[i],SW_HIDE);
#endif
            SetWindowTextW(names[i],L"");
            ShowWindow(names[i],SW_HIDE);
            ShowWindow(bands[i],SW_HIDE);
            ShowWindow(signals[i],SW_HIDE);
        }
        clear();
        SetFocus(view);
    }
#ifdef OP13_RESCAN
    Refresh::controls();
#endif
}
static bool command(WORD id) {
    if(!complete||!view)return false;
#ifdef OP13_RESCAN
    if(Refresh::busy)return true;
    if(id==21){Refresh::start();return true;}
#endif
    if(!open){
        if(id!=20||!IsWindowVisible(view))return false;
        toggle(true);return true;
    }
#ifdef OP13_STATION
    if(Join::command(id))return true;
#endif
    if(id==3 && page>0){--page;render();}
    else if(id==4 && page+1<pageCount()){++page;render();}
    else if(id==5 || id==IDCANCEL)toggle(false);
    return true;
}
}
