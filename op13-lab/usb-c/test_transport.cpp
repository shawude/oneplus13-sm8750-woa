// Replay the C4 packet/pipe/event logic against fixed synthetic IOCTL
// responses. The only I/O handles are the runner's stdin and stdout pipes.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winioctl.h>
#include <usb.h>
#include <uusbfn.h>
#include <GenericUsbFnIoctl.h>
extern "C" void *memset(void *d,int c,size_t n){volatile BYTE *q=(BYTE*)d;while(n--)*q++=(BYTE)c;return d;}
extern "C" void *memcpy(void *d,const void *s,size_t n){volatile BYTE *q=(BYTE*)d;auto p=(const BYTE*)s;while(n--)*q++=*p++;return d;}
static BYTE raw[512*1024],sample[512*1024],capture[4095];
static DWORD sampleLen=0,err=0,mode=0,step=0,sends=0,receives=0;
#define CHECK(x) do{if(!(x))ExitProcess(__LINE__);}while(0)
static void logline(const WCHAR*,DWORD){}
static void show(const WCHAR*,const WCHAR*,const WCHAR*){}
static bool fail(const WCHAR*,DWORD reason){err=reason;return false;}
static DWORD readFile(const WCHAR *p,BYTE *b,DWORD n){
    CHECK(!lstrcmpW(p,L"X:\\Windows\\PianoWcn7860.log"));
    CHECK(n>=sampleLen);memcpy(b,sample,sampleLen);return sampleLen;
}
static ULONGLONG fakeTicks(){return step++;}
static DWORD ioctl(HANDLE h,DWORD code,void *in,DWORD ins,void *out,DWORD len,DWORD *got,DWORD){
    CHECK(h==(HANDLE)1&&step<35);
    if(code==IOCTL_GENERICUSBFN_GET_CLASS_INFO){
        CHECK(len==sizeof(USBFN_CLASS_INFORMATION_PACKET));
        auto cl=(USBFN_CLASS_INFORMATION_PACKET*)out;
        memset(cl,0,len);
        if(mode==1)return ERROR_INVALID_FUNCTION;
        *got=mode==2?0:len;
        auto ci=mode==8?&cl->SuperSpeedClassInterface:mode==9?&cl->FullSpeedClassInterface:&cl->HighSpeedClassInterface;
        ci->PipeCount=mode==5?1:2;
        ci->PipeArr[0].PipeId=3;ci->PipeArr[0].EpDesc.bmAttributes=2;
        ci->PipeArr[0].EpDesc.bEndpointAddress=0x02;
        ci->PipeArr[1].PipeId=7;ci->PipeArr[1].EpDesc.bmAttributes=2;
        ci->PipeArr[1].EpDesc.bEndpointAddress=0x81;
        return 0;
    }
    if(code==IOCTL_GENERICUSBFN_ACTIVATE_USB_BUS)return mode==3?ERROR_BAD_DEVICE:0;
    if(code==IOCTL_GENERICUSBFN_BUS_EVENT_NOTIFICATION){
        if(mode==4)return WAIT_TIMEOUT;
        CHECK(len==sizeof(USBFN_NOTIFICATION));
        auto evt=(USBFN_NOTIFICATION*)out;
        *got=len;
        if(mode==10){evt->Event=UsbfnEventSetupPacket;evt->u.SetupPacket.bRequest=17;return 0;}
        if(step==3)evt->Event=UsbfnEventAttach;
        else if(step==5){
            evt->Event=UsbfnEventReset;
            evt->u.BusSpeed=mode==8?UsbfnBusSpeedSuper:mode==9?UsbfnBusSpeedFull:UsbfnBusSpeedHigh;
        }else if(mode==11&&step==7)evt->Event=UsbfnEventDetach;
        else if(mode==11&&step==9)evt->Event=UsbfnEventAttach;
        else evt->Event=UsbfnEventConfigured;
        return 0;
    }
    CHECK(ins==sizeof(USBFNPIPEID));
    if(code==IOCTL_GENERICUSBFN_TRANSFER_IN){
        CHECK(*(USBFNPIPEID*)in==7&&len==sizeof(capture)&&!sends);
        sends++;*got=len;memcpy(capture,out,len);
        return mode==6?ERROR_OPERATION_ABORTED:0;
    }
    if(code==IOCTL_GENERICUSBFN_TRANSFER_OUT){
        CHECK(*(USBFNPIPEID*)in==3&&len>=11&&sends==1&&!receives);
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
    for(mode=0;mode<=12;mode++){
        step=sends=receives=err=0;
        bool ok=listen((HANDLE)1);
        CHECK(ok==(mode==0||mode==8||mode==9||mode==11));
        if(mode==0){
            CHECK(sends==1&&receives==1);
            CHECK(WriteFile(GetStdHandle(STD_OUTPUT_HANDLE),capture,sizeof(capture),&n,nullptr)&&n==sizeof(capture));
        }
        if((mode>=1&&mode<=5)||mode==10)CHECK(!sends&&!receives);
        if(mode==6)CHECK(sends==1&&!receives);
        #ifdef COUNTS_IN_ERRORS
        if(mode==7||mode==12)CHECK(receives==1&&err==(mode==7?11:10));
#else
        if(mode==7||mode==12)CHECK(receives==1&&err==ERROR_INVALID_DATA);
#endif
    }
    ExitProcess(0);
}
