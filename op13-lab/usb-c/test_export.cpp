// Real SHA-256, file I/O only in the private test directory. Drive letters are fake.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <bcrypt.h>
#include "../FileIdentity.h"

static int mask=1;
static UINT driveKind(LPCWSTR root) {
    if (*root=='X') ExitProcess(41);
    return (*root=='E'&&(mask&1))||(*root=='G'&&(mask&2))? DRIVE_REMOVABLE:DRIVE_FIXED;
}
static DWORD folderFlags(LPCWSTR folder) {
    return (mask&4)?FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT:FILE_ATTRIBUTE_DIRECTORY;
}
static bool digest(LPCWSTR path,char (&s)[65]){
    if(path[1]!=':')return fileDigest(path,s);
    if(mask&8)return false;
    lstrcpyA(s,path[8]=='C'?"a95466a526f189356d9bb53ed64a51fae9a35614831b4ca3ddc2f75e3adf52fb":
              "eab7207bc206767cb87b9af197f1f6aa0317ea3a96e17fa8fb97ea0f434931d0");
    return true;
}
static const WCHAR trace[]=L"trace.txt",title[]=L"test";
static bool runningFromRAM;
static bool scanPnp(bool,WCHAR*,ULONG*){return false;}
#define APP_TAG L"C8"
#define GetDriveTypeW driveKind
#define GetFileAttributesW folderFlags
#define fileDigest digest
#include "LinkExport.h"
#undef fileDigest
extern "C" void *memset(void *d,int c,size_t n){
    volatile BYTE *p=(BYTE*)d;
    while(n--)*p++=(BYTE)c;
    return d;
}
extern "C" void entry(){
    char s[65];
    if(!fileDigest(trace,s)||lstrcmpA(s,"ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"))ExitProcess(1);
    if(fileDigest(L"empty",s)||fileDigest(L"oversize",s)||fileDigest(L"missing",s)||fileDigest(L".",s))ExitProcess(2);
    for(mask=0;mask<=15;++mask){
        const WCHAR want=mask==1?'E':mask==2?'G':0;
        if(uniqueStick()!=want)ExitProcess(3+mask);
    }
    mask=1;
    if(exportStatus('G',L"log.txt")||!exportStatus('E',L"log.txt")||exportStatus('E',L"log.txt"))ExitProcess(20);
    mask=3;
    if(exportStatus('E',L"unexpected.txt"))ExitProcess(21);
    ExitProcess(0);
}
