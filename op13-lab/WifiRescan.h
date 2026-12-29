// Included within Nearby. The worker never touches a HWND except to post completion.
namespace Refresh {
static constexpr UINT finished=WM_APP+25;
static HWND button;
static bool busy;
static PianoWcnStatus sample;
static LONG freshCount;
static int classify(const PianoWcnStatus &s,DWORD previous){
    // An enqueued request can still report the previous scan for a short time.
    if(s.scans==previous && s.stage==5 && s.last_err)return -1;
    if(s.scans==previous)return 0;
    if(s.scans!=previous+1 || s.stage!=6 || s.state!=1 || s.last_err)return -1;
    return 1;
}
static DWORD run(){
#ifdef OP13_TEST
    return ERROR_BAD_ENVIRONMENT;
#else
    char digest[65];
    if(!isPE() || !fileDigest(wifiSysPath,digest) || lstrcmpA(digest,DRIVER_HASH))return ERROR_INVALID_DATA;
    HANDLE d=CreateFileW(deviceName,GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,
                         nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(d==INVALID_HANDLE_VALUE)return GetLastError();
    auto readState=[&](){
        DWORD n=0;
        return DeviceIoControl(d,PIANO_WCN_IOCTL(PIANO_WCN_METHOD_STATUS),nullptr,0,
                               &sample,sizeof(sample),&n,nullptr) && n==sizeof(sample);
    };
    DWORD rc=ERROR_TIMEOUT,n=0;
    if(!readState() || sample.state!=1 || sample.stage<5 || !sample.scans){
        CloseHandle(d);return ERROR_BUSY;
    }
    DWORD baseline=sample.scans;
    PianoWcnScanReq q={};
    if(!DeviceIoControl(d,PIANO_WCN_IOCTL(PIANO_WCN_METHOD_SCAN),&q,sizeof(q),nullptr,0,&n,nullptr)){
        CloseHandle(d);return ERROR_BUSY;
    }
    for(unsigned i=0;i<160;i++){
        Sleep(125);
        if(!readState())continue;
        int decision=classify(sample,baseline);
        if(!decision)continue;
        if(decision<0){rc=ERROR_CANCELLED;break;}
        PianoWcnBssCount b={};
        if(DeviceIoControl(d,PIANO_WCN_IOCTL(PIANO_WCN_METHOD_BSS_COUNT),nullptr,0,
                           &b,sizeof(b),&n,nullptr)&&n==sizeof(b)&&b.count>=0&&b.count<=(int)limit&&
           (DWORD)b.count==sample.bss_seen){
            freshCount=b.count;rc=0;
        }else rc=ERROR_INVALID_DATA;
        break;
    }
    CloseHandle(d);
    return rc;
#endif
}
static DWORD WINAPI worker(void*){
    DWORD rc=run();
    PostMessageW(frame,finished,rc,0);
    return 0;
}
static void controls(){
    if(!button)return;
    MoveWindow(button,px(open?278:216),px(270),px(open?148:172),px(54),TRUE);
    ShowWindow(button,SW_SHOW);
    EnableWindow(button,!busy);
    SetWindowTextW(button,busy?L"正在扫描":L"重新扫描");
    EnableWindow(action,!busy);
    EnableWindow(view,!busy&&count.count>0);
    EnableWindow(back,!busy);
    if(!open)return;
    EnableWindow(prev,!busy&&page>0);
    EnableWindow(next,!busy&&page+1<pageCount());
    for(unsigned i=0;i<pageSize;i++){
        unsigned at=page*pageSize+i;
        EnableWindow(Join::choose[i],!busy&&at<used&&items[at].canJoin);
    }
}
static void completeScan(DWORD code){
    if(!busy)return;
    busy=false;
    if(code){
        const WCHAR *reason=code==ERROR_BUSY?L"请先断开连接或等待扫描结束":
            code==ERROR_TIMEOUT?L"扫描超时，仍显示上次结果":L"扫描未完成，保留上次结果";
        SetWindowTextW(open?counter:result,reason);
    }else{
        st=sample;
        count.count=freshCount;
        WCHAR line[100];
        wsprintfW(line,L"已扫描 %u 次　　热点 %d 个　　2.4 GHz",st.scans,count.count);
        show(count.count?L"扫描已发现热点":L"本轮暂未发现热点",line,
             count.count?L"点「查看热点」选择网络。":L"确认热点已开启 2.4 GHz，然后重新扫描。");
        SetWindowTextW(location,L"本轮扫描已完成。热点名称仅在手机上显示。");
#ifndef OP13_TEST
        // Only refresh the numerical hand-off. No copy of an association log.
        WifiSnapshot update={wifiSnapshotMagic,readOnly?2u:1u,1,0,st.stage,st.scans,count.count,0};
        if(snapshotValid(update)&&writeBytes(L"X:\\OP13-Q4.tmp",&update,sizeof(update)))
            MoveFileExW(L"X:\\OP13-Q4.tmp",wifiSnapshotPath,MOVEFILE_REPLACE_EXISTING);
#endif
        if(open){
            read();render();
            if(!used)SetWindowTextW(counter,count.count?L"热点列表读取失败":L"本轮未发现热点");
        }
    }
    controls();SetFocus(button);
}
static void start(){
    if(!complete||busy||!button||Join::mode!=Join::Closed)return;
    busy=true;
    controls();
    SetWindowTextW(open?counter:result,L"正在扫描 2.4 GHz…");
    HANDLE h=CreateThread(nullptr,0,worker,nullptr,0,nullptr);
    if(h)CloseHandle(h);else completeScan(ERROR_NOT_ENOUGH_MEMORY);
}
}
