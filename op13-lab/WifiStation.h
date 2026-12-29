// Included within Nearby. Selection is local and explicit. No automatic join.
namespace Join {
static HWND choose[pageSize],network,explain,passLabel,secret,keyButton,note,cancel,submit;
static constexpr UINT prepared=WM_APP+18;
static constexpr UINT_PTR timer=221;
enum Phase { Closed, Prompt, Preparing, Joining, Linked, Leaving };
static Phase mode=Closed;
static unsigned selected;
static ULONGLONG since;
static bool stopSetup;
static void restoreList();
static void clearInput(){
    SetWindowTextW(secret,L"");
    SendMessageW(secret,EM_EMPTYUNDOBUFFER,0,0);
}
static bool create(){
    for(unsigned i=0;i<pageSize;i++){
        choose[i]=control(true,30+i,L"连接",490,65+46*i,90,39,fontSmall);
        if(!choose[i])return false;
    }
    network=control(false,0,L"",32,13,548,46,fontTitle);
    explain=control(false,0,L"仅在本次 PE 加载网卡。密码只用于连接，不保存。",32,61,548,33,fontSmall);
    passLabel=control(false,0,L"Wi-Fi 密码",32,101,548,31,fontBody);
    secret=CreateWindowExW(WS_EX_CLIENTEDGE,L"EDIT",L"",WS_CHILD|WS_TABSTOP|WS_BORDER|ES_LEFT|
           ES_PASSWORD|ES_AUTOHSCROLL,px(32),px(140),px(380),px(49),frame,(HMENU)43,instance,nullptr);
    SendMessageW(secret,WM_SETFONT,(WPARAM)fontBody,TRUE);
    SendMessageW(secret,EM_SETLIMITTEXT,63,0);
    keyButton=control(true,42,L"屏幕键盘",424,140,156,49,fontBody);
    note=control(false,0,L"",32,200,548,56,fontSmall);
    cancel=control(true,40,L"返回列表",32,270,224,54,fontBody);
    submit=control(true,41,L"连接",268,270,312,54,fontBody);
    return network && explain && passLabel && secret && keyButton && note && cancel && submit;
}
static void phase(Phase next,const WCHAR *message){
    mode=next;
    bool edit=mode==Prompt;
    if(mode!=Preparing)clearInput();
    EnableWindow(secret,edit);
    EnableWindow(keyButton,edit);
    SetWindowTextW(submit,edit?L"连接":mode==Preparing?L"正在准备网卡":mode==Joining?L"取消连接":
                   mode==Linked?L"断开连接":L"正在断开");
    EnableWindow(submit,edit||mode==Linked||mode==Joining);
    SetWindowTextW(cancel,(mode==Preparing)?L"取消":L"返回列表");
    EnableWindow(cancel,mode!=Leaving);
    SetWindowTextW(note,message);
    if(edit)SetFocus(secret);
}
static bool pack(const Item &item,const WCHAR *text,int n,PianoWcnConnectReq &q){
    SecureZeroMemory(&q,sizeof(q));
    if(!item.canJoin||n<1||n>63||!text||!item.ssidLen||item.ssidLen>32)return false;
    for(int i=0;i<n;i++)if(text[i]<32||text[i]==127)return false;
    int bytes=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,text,n,q.pass,63,nullptr,nullptr);
    if(bytes<8 || bytes>63){SecureZeroMemory(&q,sizeof(q));return false;}
    q.pass_len=(DWORD)bytes;q.ssid_len=item.ssidLen;
    memcpy(q.ssid,item.ssid,q.ssid_len);
    q.has_bssid=1;memcpy(q.bssid,item.bssid,6);
    return true;
}
static bool status(PianoWcnStatus &s){
#ifdef OP13_TEST
    s={};s.state=1;
    return true;
#else
    if(!isPE())return false;
    HANDLE d=CreateFileW(deviceName,GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,
                         OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(d==INVALID_HANDLE_VALUE)return false;
    DWORD n=0;
    bool ok=DeviceIoControl(d,PIANO_WCN_IOCTL(PIANO_WCN_METHOD_STATUS),nullptr,0,&s,sizeof(s),&n,nullptr)&&
            n==sizeof(s)&&s.state<=6;
    CloseHandle(d);
    return ok;
#endif
}
static DWORD request(PianoWcnConnectReq *q){
#ifdef OP13_TEST
    (void)q;
    return ERROR_BAD_ENVIRONMENT;
#else
    if(!PeNet::verified())return ERROR_INVALID_DATA;
    HANDLE d=CreateFileW(deviceName,GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,
                         nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(d==INVALID_HANDLE_VALUE)return GetLastError();
    DWORD n=0;
    DWORD code=q?PIANO_WCN_IOCTL(PIANO_WCN_METHOD_CONNECT):PIANO_WCN_IOCTL(PIANO_WCN_METHOD_DISCONNECT);
    BOOL sent=DeviceIoControl(d,code,q,q?sizeof(*q):0,nullptr,0,&n,nullptr);
    DWORD result=sent?0:GetLastError();
    CloseHandle(d);
    return result;
#endif
}
static const WCHAR *reason(int code){
    switch(code){
    case 1:return L"已找不到选定的热点。";
    case 2:return L"热点没有及时响应。";
    case 3:return L"热点拒绝了连接请求。";
    case 4:return L"验证未通过，请检查密码。";
    case 5:return L"当前只支持兼容的 WPA2 个人网络。";
    default:return L"连接没有完成，未自动重试。";
    }
}
static void leave(){
    if(request(nullptr)){SetWindowTextW(note,L"断开请求失败，请检查驱动状态。");return;}
    since=GetTickCount64();phase(Leaving,L"正在断开热点…");
    SetTimer(frame,timer,500,nullptr);
}
static void tick(){
    if(mode!=Joining&&mode!=Linked&&mode!=Leaving)return;
    PianoWcnStatus s={};
    ULONGLONG elapsed=GetTickCount64()-since;
    if(!status(s)){
        SetWindowTextW(note,L"暂时无法读取驱动状态。");
        if(elapsed>30000){KillTimer(frame,timer);phase(Prompt,L"驱动没有响应，请先确认设备状态。");}
        return;
    }
    if(mode==Leaving){
        if(s.state<=2){KillTimer(frame,timer);phase(Prompt,L"已断开。");}
        else if(elapsed>12000){KillTimer(frame,timer);phase(Linked,L"尚未确认断开，请重试。");}
        return;
    }
    if(!s.state || s.state==1 || s.state==2){
        if(mode==Linked || elapsed>2500){
            KillTimer(frame,timer);
            phase(Prompt,mode==Linked?L"连接已断开。":reason(s.result));
        }
        return;
    }
    if(!PeNet::equal(s.bssid,items[selected].bssid)){
        KillTimer(frame,timer);
        phase(Prompt,L"当前连接与所选热点不同，请先断开原连接。");
        return;
    }
    if(s.state==6){
        if(mode!=Linked){
            since=GetTickCount64();phase(Linked,L"已连接热点，正在等待 IPv4 地址…");
        }
        bool ipv4=PeNet::hasAddress(s.mac);
        SetWindowTextW(note,ipv4?L"已获取 IPv4 地址。打开浏览器试试能否上网。":
                       GetTickCount64()-since>30000?L"已连接热点，暂未获取 IPv4 地址。":L"已连接热点，正在等待 IPv4 地址…");
        SetTimer(frame,timer,2000,nullptr);
        return;
    }
    if(elapsed>30000){leave();return;}
    SetWindowTextW(note,s.state==3?L"正在向热点请求认证…":s.state==4?L"正在关联热点…":L"正在验证连接…");
}
static DWORD WINAPI setup(void*){
    DWORD result=PeNet::install();
    PostMessageW(frame,prepared,result,0);
    return 0;
}
static void setupDone(DWORD code){
    if(mode!=Preparing)return;
    if(stopSetup){restoreList();return;}
    if(code){
        WCHAR msg[100];
        wsprintfW(msg,L"网卡未启动，错误 0x%08X。未发送密码。",code);
        phase(Prompt,msg);
        return;
    }
    WCHAR input[65]={};
    PianoWcnConnectReq q={};
    int n=GetWindowTextW(secret,input,ARRAYSIZE(input));
    bool valid=pack(items[selected],input,n,q);
    SecureZeroMemory(input,sizeof(input));clearInput();
    DWORD err=valid?request(&q):ERROR_INVALID_PASSWORD;
    SecureZeroMemory(&q,sizeof(q));
    if(err){
        phase(Prompt,valid?L"驱动未接受连接请求。请检查热点是否还在。":L"密码应为 8 至 63 字节。");
        return;
    }
    since=GetTickCount64();phase(Joining,L"正在连接…");
    if(!SetTimer(frame,timer,500,nullptr)){
        request(nullptr); phase(Prompt,L"无法检查连接状态，已请求取消。");
    }
}
static void connect(){
    if(mode!=Prompt)return;
    PianoWcnStatus s={};
    if(!status(s)||s.state!=1){
        SetWindowTextW(note,L"无线接口忙，请先断开已有连接。");return;
    }
    WCHAR input[65]={};
    PianoWcnConnectReq q={};
    int n=GetWindowTextW(secret,input,ARRAYSIZE(input));
    bool valid=pack(items[selected],input,n,q);
    SecureZeroMemory(input,sizeof(input));SecureZeroMemory(&q,sizeof(q));
    if(!valid){
        SetWindowTextW(note,L"密码应为 8 至 63 字节，请重新检查。");SetFocus(secret);return;
    }
    stopSetup=false;
    phase(Preparing,L"正在本次 PE 中检查网卡，完成后再提交连接。");
    HANDLE thread=CreateThread(nullptr,0,setup,nullptr,0,nullptr);
    if(thread)CloseHandle(thread);
    else phase(Prompt,L"无法准备网卡。");
}
static void showGroup(bool enter){
    HWND list[]={heading,counter,prev,next,back};
#ifdef OP13_RESCAN
    ShowWindow(GetDlgItem(frame,21),enter?SW_HIDE:SW_SHOW);
#endif
    HWND form[]={network,explain,passLabel,secret,keyButton,note,cancel,submit};
    for(HWND h:list)ShowWindow(h,enter?SW_HIDE:SW_SHOW);
    if(enter){
        for(unsigned i=0;i<pageSize;i++){
            ShowWindow(names[i],SW_HIDE);ShowWindow(bands[i],SW_HIDE);
            ShowWindow(signals[i],SW_HIDE);ShowWindow(choose[i],SW_HIDE);
        }
    }
    for(HWND h:form)ShowWindow(h,enter?SW_SHOW:SW_HIDE);
}
static void restoreList(){
    KillTimer(frame,timer);
    clearInput();
    SetWindowTextW(network,L"");
    mode=Closed;
    showGroup(false);render();
    SetFocus(choose[selected%pageSize]);
}
static void open(unsigned index){
    if(index>=used||!items[index].canJoin||mode!=Closed)return;
    selected=index;
    SetWindowTextW(network,items[index].name);
    showGroup(true);
    PianoWcnStatus s={};
    if(status(s)&&s.state>=3&&PeNet::equal(s.bssid,items[index].bssid)){
        since=GetTickCount64();
        phase(s.state==6?Linked:Joining,L"正在读取连接状态…");
        SetTimer(frame,timer,500,nullptr);tick();
    }else phase(Prompt,L"支持 WPA2 个人版。输入密码后点「连接」。");
}
static void keyboard(){
#ifdef OP13_TEST
    return;
#else
    if(mode!=Prompt||!isPE())return;
    SetFocus(secret);
    WCHAR file[]=L"X:\\Windows\\System32\\osk.exe";
    STARTUPINFOW si={};si.cb=sizeof(si);
    PROCESS_INFORMATION pi={};
    if(!CreateProcessW(file,nullptr,nullptr,nullptr,FALSE,0,nullptr,L"X:\\Windows\\System32",&si,&pi)){
        SetWindowTextW(note,L"屏幕键盘启动失败，请从 PE 桌面打开。");return;
    }
    CloseHandle(pi.hThread);CloseHandle(pi.hProcess);
#endif
}
static bool command(WORD id){
    if(mode==Closed){
        if(id<30||id>=30+pageSize)return false;
        open(page*pageSize+id-30);return true;
    }
    if(id==40||id==IDCANCEL){
        if(mode==Preparing){
            stopSetup=true;clearInput();SetWindowTextW(note,L"已取消连接，等待网卡准备结束。");
        }else if(mode==Joining)leave();
        else if(mode!=Leaving)restoreList();
    }else if(id==41){
        if(mode==Prompt)connect();
        else if(mode==Joining||mode==Linked)leave();
    }else if(id==42)keyboard();
    return true;
}
}
