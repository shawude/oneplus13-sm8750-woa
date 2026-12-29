// Replay the C8 packet/pipe/event logic against fixed synthetic IOCTL
// responses. The only I/O handles are the runner's stdin and stdout pipes.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winioctl.h>
#include <usb.h>
#include <uusbfn.h>
#include <GenericUsbFnIoctl.h>
#include "../WifiSnapshot.h"
extern "C" void *memset(void *d,int c,size_t n){volatile BYTE *q=(BYTE*)d;while(n--)*q++=(BYTE)c;return d;}
extern "C" void *memcpy(void *d,const void *s,size_t n){volatile BYTE *q=(BYTE*)d;auto p=(const BYTE*)s;while(n--)*q++=*p++;return d;}
static BYTE raw[512*1024],sample[512*1024],capture[2][4095];
static DWORD sampleLen=0,err=0,mode=0,step=0,sends=0,receives=0;
#define CHECK(x) do{if(!(x))ExitProcess(__LINE__);}while(0)
static bool confirmed=false,offered=false;
static void connectionOffer(bool enabled){offered=enabled;}
static void logline(const WCHAR*,DWORD){}
static void show(const WCHAR*,const WCHAR*,const WCHAR*){}
static bool fail(const WCHAR*,DWORD reason){err=reason;return false;}
static const WCHAR wifiSysPath[]=L"X:\\Windows\\System32\\drivers\\PianoWcn7860.sys";
static bool fileDigest(const WCHAR *p,char (&out)[65]){
    CHECK(p==wifiSysPath);out[0]=0;return false;
}
static DWORD readFile(const WCHAR *path,BYTE *out,DWORD n) {
    CHECK(path==wifiSnapshotPath && n==sizeof(WifiSnapshot)+1);
    if(sampleLen<10 || sample[0]!='Q')return 0;
    const WifiSnapshot s={wifiSnapshotMagic,1,1,0,6,2,8,0};
    memcpy(out,&s,sizeof(s));return sizeof(s);
}
static bool serviceOK(const WCHAR *p){CHECK(!lstrcmpW(p,L"PianoWcn7860"));return false;}
static DWORD readRecentWifi(BYTE *b,DWORD n){
    CHECK(n>=sampleLen);memcpy(b,sample,sampleLen);return sampleLen;
}
static ULONGLONG fakeTicks(){return step++;}
template<class T> static void supplyPair(T *ci){
    ci->PipeCount=mode==5?1:mode==20?3:2;
    auto p=ci->PipeArr+(mode==20);
    p[0].PipeId=3;p[0].EpDesc.bmAttributes=2;p[0].EpDesc.bEndpointAddress=0x02;
    p[1].PipeId=mode==21?3:7;p[1].EpDesc.bmAttributes=2;p[1].EpDesc.bEndpointAddress=0x81;
    if(mode==22)p[0].EpDesc.bEndpointAddress=0x71;
}
static DWORD ioctl(HANDLE h,DWORD code,void *in,DWORD ins,void *out,DWORD len,DWORD *got,DWORD){
    CHECK(h==(HANDLE)1&&step<35);
    if(code==IOCTL_GENERICUSBFN_GET_CLASS_INFO_EX){
        CHECK(len==sizeof(USBFN_CLASS_INFORMATION_PACKET_EX));
        for(unsigned i=0;i<len;++i)CHECK(!((BYTE*)out)[i]);
        if(mode==1||mode==13||mode==14)return ERROR_INVALID_FUNCTION;
        if(mode==15)return ERROR_ACCESS_DENIED;
        *got=mode==2||mode==16?0:mode==17?32:len;
        if(mode==16)return 0;
        auto cl=(USBFN_CLASS_INFORMATION_PACKET_EX*)out;
        supplyPair(mode==8?&cl->SuperSpeedClassInterfaceEx:mode==9?&cl->FullSpeedClassInterfaceEx:&cl->HighSpeedClassInterfaceEx);
        return 0;
    }
    if(code==IOCTL_GENERICUSBFN_GET_CLASS_INFO){
        CHECK(mode==1||mode==13||mode==14);
        CHECK(len==sizeof(USBFN_CLASS_INFORMATION_PACKET));
        auto cl=(USBFN_CLASS_INFORMATION_PACKET*)out;
        for(unsigned i=0;i<len;++i)CHECK(!((BYTE*)out)[i]);
        if(mode==1)return ERROR_INVALID_FUNCTION;
        *got=mode==14?0:len;
        supplyPair(&cl->HighSpeedClassInterface);
        return 0;
    }
    if(code==IOCTL_GENERICUSBFN_ACTIVATE_USB_BUS)return mode==3?ERROR_BAD_DEVICE:0;
    if(code==IOCTL_GENERICUSBFN_BUS_EVENT_NOTIFICATION){
        if(mode==4)return WAIT_TIMEOUT;
        CHECK(len==sizeof(USBFN_NOTIFICATION));
        auto evt=(USBFN_NOTIFICATION*)out;
        *got=mode==2||mode==18?0:mode==19?3:len;
        if(mode==18)return 0;
        if(mode==23){evt->Event=UsbfnEventMaximum;return 0;}
        if(mode==24){evt->Event=UsbfnEventBusTearDown;return 0;}
        if(mode==10){evt->Event=UsbfnEventSetupPacket;evt->u.SetupPacket.bRequest=17;return 0;}
        if(step==3)evt->Event=UsbfnEventAttach;
        else if(step==5){
            evt->Event=UsbfnEventReset;
            evt->u.BusSpeed=mode==8||mode==25?UsbfnBusSpeedSuper:mode==9?UsbfnBusSpeedFull:UsbfnBusSpeedHigh;
        }else if(mode==11&&step==7)evt->Event=UsbfnEventDetach;
        else if(mode==11&&step==9)evt->Event=UsbfnEventAttach;
        else evt->Event=UsbfnEventConfigured;
        return 0;
    }
    CHECK(ins==sizeof(USBFNPIPEID));
    if(code==IOCTL_GENERICUSBFN_TRANSFER_IN){
        CHECK(*(USBFNPIPEID*)in==7&&len==sizeof(capture[0])&&sends==receives);
        if(sends<2)memcpy(capture[sends],out,len);
        sends++;*got=mode==26?len-1:len;
        return mode==6?ERROR_OPERATION_ABORTED:0;
    }
    if(code==IOCTL_GENERICUSBFN_TRANSFER_OUT){
        CHECK(*(USBFNPIPEID*)in==3&&len>=21&&sends==receives+1);
        if(!receives && mode!=27){
            const char* msg=mode==28?"OP13-NEXT/1 00000000\n":mode==29?"OP13-NEXT/1 abcdef01\n":"OP13-NEXT/1 AB12009F\n";
            memcpy(out,msg,21);receives++;*got=mode==30?20:21;return 0;
        }
        if(mode==31){memcpy(out,"OP13-NEXT/1 AB12009F\n",21);++receives;*got=21;return 0;}
        if(mode==32|| (mode==33&&receives<19)){
            memcpy(out,"OP13-NEXT/1 00000000\n",21);
            ((BYTE*)out)[18]+=(BYTE)(receives/10);
            ((BYTE*)out)[19]+=(BYTE)(receives%10);
            ++receives;*got=21;return 0;
        }
        receives++;memcpy(out,mode==7?"BAD!-ACK/1\n":"OP13-ACK/1\n",11);
        *got=mode==12?10:11;
        return 0;
    }
    ExitProcess(100);
}
#include "transport.inl"
extern "C" __declspec(noreturn) void entry(){
    DWORD n=0;
    while(ReadFile(GetStdHandle(STD_INPUT_HANDLE),sample+sampleLen,sizeof(sample)-1-sampleLen,&n,nullptr)&&n){
        sampleLen+=n;CHECK(sampleLen<sizeof(sample));
    }
    for(mode=0;mode<=33;mode++){
        step=sends=receives=err=0;
        bool ok=listen((HANDLE)1);
        CHECK(ok==(mode==0||mode==2||mode==8||mode==9||mode==11||mode==13||mode==14||mode==20||mode==33));
        if(ok)CHECK(sends==(mode==33?20u:2u)&&receives==sends);
        if(mode==0){
            CHECK(WriteFile(GetStdHandle(STD_OUTPUT_HANDLE),capture,sizeof(capture),&n,nullptr)&&n==sizeof(capture));
        }
        if(mode==1||(mode>=3&&mode<=5)||mode==10||(mode>=15&&mode<=19)||(mode>=21&&mode<=25))CHECK(!sends&&!receives);
        if(mode==6||mode==26)CHECK(sends==1&&!receives);
        if(mode==7||mode==12)CHECK(receives==2&&err==(mode==7?11:10));
        if(mode>=27&&mode<=30)CHECK(receives==1);
        if(mode==31)CHECK(receives==2);
        if(mode==32)CHECK(receives==20&&err==ERROR_INVALID_DATA);
    }
    ExitProcess(0);
}
