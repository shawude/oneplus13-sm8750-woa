// Optional adapter setup. Runs only on explicit local request in the matching RAM PE.
// No interface installation, system tools or network calls in the x64 test.
#pragma once
namespace PeNet {
static const GUID netClass={0x4d36e972,0xe325,0x11ce,{0xbf,0xc1,0x08,0x00,0x2b,0xe1,0x03,0x18}};
static const WCHAR hardware[]=L"Root\\OP13PeNet";
static const WCHAR driverInf[]=L"X:\\Op13Net\\Op13Net.inf";
struct File {const WCHAR *path;const char *hash;};
static const File inputs[]={
#include "station_pins.h"
};

static bool usable(const BYTE *ip) {
    return ip && ip[0] && ip[0]!=127 && ip[0]<224 && !(ip[0]==169&&ip[1]==254);
}
static bool equal(const BYTE *a,const BYTE *b){
    BYTE d=0;
    for(unsigned i=0;i<6;i++)d|=a[i]^b[i];
    return !d;
}
static bool verified() {
    if(!isPE() || !exists(L"X:\\Op13Lab\\run.once") || !exists(L"X:\\Windows\\System32\\drivers\\ndis.sys"))return false;
    DWORD dir=GetFileAttributesW(L"X:\\Op13Net");
    if(dir==INVALID_FILE_ATTRIBUTES || !(dir&FILE_ATTRIBUTE_DIRECTORY) || dir&FILE_ATTRIBUTE_REPARSE_POINT)return false;
    char hex[65];
    if(!fileDigest(wifiSysPath,hex)||lstrcmpA(hex,DRIVER_HASH))return false;
    for(const auto &p:inputs)if(!fileDigest(p.path,hex)||lstrcmpA(hex,p.hash))return false;
    return true;
}
#ifndef OP13_TEST
static DWORD problem(SP_DEVINFO_DATA &item) {
    ULONG flags=0,reason=0;
    CONFIGRET rc=CM_Get_DevNode_Status(&flags,&reason,item.DevInst,0);
    if(rc!=CR_SUCCESS)return ERROR_DEVICE_NOT_AVAILABLE;
    if(flags&DN_HAS_PROBLEM)return 0xe1000000u|(reason&0xffffu);
    return (flags&DN_STARTED)?ERROR_SUCCESS:ERROR_DEVICE_NOT_CONNECTED;
}
// Enumerate only matching network devices. Never replace or remove a pre-existing node.
static DWORD matchExisting(HDEVINFO set,SP_DEVINFO_DATA &item,bool &found){
    found=false;
    for(DWORD i=0;i<512;i++){
        SP_DEVINFO_DATA data={};data.cbSize=sizeof(data);
        if(!SetupDiEnumDeviceInfo(set,i,&data)){
            DWORD err=GetLastError();
            return err==ERROR_NO_MORE_ITEMS?ERROR_SUCCESS:err;
        }
        WCHAR ids[512]={};
        DWORD key=0,needed=0;
        if(!SetupDiGetDeviceRegistryPropertyW(set,&data,SPDRP_HARDWAREID,&key,
                                             (BYTE*)ids,sizeof(ids),&needed)){
            DWORD err=GetLastError();
            if(err==ERROR_INVALID_DATA || err==ERROR_FILE_NOT_FOUND)continue;
            return err;
        }
        if(key!=REG_MULTI_SZ || !needed || needed>sizeof(ids) || needed%2 || ids[needed/2-1])continue;
        for(DWORD at=0;at<needed/2&&ids[at];at+=lstrlenW(ids+at)+1){
            if(lstrcmpiW(ids+at,hardware))continue;
            if(found)return ERROR_DUP_NAME;
            WCHAR service[64]={};
            if(!SetupDiGetDeviceRegistryPropertyW(set,&data,SPDRP_SERVICE,&key,
                     (BYTE*)service,sizeof(service),nullptr)||key!=REG_SZ||
                     service[ARRAYSIZE(service)-1]||lstrcmpiW(service,L"Op13Net"))return ERROR_ALREADY_EXISTS;
            item=data;
            found=true;
            break;
        }
    }
    return ERROR_BUFFER_OVERFLOW;
}
static DWORD install(){
    if(!verified())return ERROR_INVALID_DATA;
    HDEVINFO set=SetupDiGetClassDevsW(&netClass,nullptr,nullptr,DIGCF_PRESENT);
    if(set==INVALID_HANDLE_VALUE)return GetLastError();
    SP_DEVINFO_DATA item={};item.cbSize=sizeof(item);
    bool found=false;
    DWORD err=matchExisting(set,item,found);
    if(!err&&found)err=problem(item);
    SetupDiDestroyDeviceInfoList(set);
    if(err||found)return err;
    set=SetupDiCreateDeviceInfoList(&netClass,nullptr);
    if(set==INVALID_HANDLE_VALUE)return GetLastError();
    WCHAR ids[]=L"Root\\OP13PeNet\0";
    BOOL reboot=FALSE;
    if(!SetupDiCreateDeviceInfoW(set,L"OP13PeNet",&netClass,nullptr,nullptr,DICD_GENERATE_ID,&item)||
       !SetupDiSetDeviceRegistryPropertyW(set,&item,SPDRP_HARDWAREID,(BYTE*)ids,sizeof(ids))||
       !SetupDiCallClassInstaller(DIF_REGISTERDEVICE,set,&item)){
        err=GetLastError();
    }else{
        if(!UpdateDriverForPlugAndPlayDevicesW(nullptr,hardware,driverInf,INSTALLFLAG_NONINTERACTIVE,&reboot))
            err=GetLastError();
        else if(reboot)err=ERROR_SUCCESS_REBOOT_REQUIRED;
        else{
            for(unsigned i=0;i<50;i++){
                err=problem(item);
                if(!err)break;
                Sleep(100);
            }
        }
        if(err)SetupDiCallClassInstaller(DIF_REMOVE,set,&item);
    }
    SetupDiDestroyDeviceInfoList(set);
    return err;
}
static bool hasAddress(const BYTE *mac) {
    // Only a usable address assigned to the station's Ethernet endpoint counts.
    ULONG bytes=16384;
    for(unsigned attempt=0;attempt<3 && bytes && bytes<=1048576;attempt++){
        auto *head=(IP_ADAPTER_ADDRESSES*)VirtualAlloc(nullptr,bytes,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE);
        if(!head)return false;
        ULONG rc=GetAdaptersAddresses(AF_INET,GAA_FLAG_SKIP_ANYCAST|GAA_FLAG_SKIP_DNS_SERVER|
                          GAA_FLAG_SKIP_MULTICAST,nullptr,head,&bytes);
        bool assigned=false;
        if(rc==NO_ERROR)for(auto *a=head;a&&!assigned;a=a->Next){
            if(a->OperStatus!=IfOperStatusUp||a->IfType!=IF_TYPE_ETHERNET_CSMACD||
               a->PhysicalAddressLength!=6 || !equal(a->PhysicalAddress,mac))continue;
            for(auto *v=a->FirstUnicastAddress;v;v=v->Next){
                if(!v->Address.lpSockaddr || v->Address.iSockaddrLength<(int)sizeof(sockaddr_in)||
                   v->Address.lpSockaddr->sa_family!=AF_INET || v->DadState!=IpDadStatePreferred)continue;
                const auto *sa=(const sockaddr_in*)v->Address.lpSockaddr;
                if(usable((const BYTE*)&sa->sin_addr)){assigned=true;break;}
            }
        }
        VirtualFree(head,0,MEM_RELEASE);
        if(rc!=ERROR_BUFFER_OVERFLOW)return assigned;
    }
    return false;
}
#else
static DWORD install(){return ERROR_BAD_ENVIRONMENT;}
static bool hasAddress(const BYTE*){return false;}
#endif
}
