#pragma once
// The original two files identify the stick. Do not replace either one during updates.
static bool markedStick(WCHAR drive) {
    WCHAR root[]=L"D:\\", path[80];
    root[0]=drive;
    if(drive==L'X'||GetDriveTypeW(root)!=DRIVE_REMOVABLE)return false;
    wsprintfW(path,L"%sOP13",root);
    DWORD a=GetFileAttributesW(path);
    if(a==INVALID_FILE_ATTRIBUTES || !(a&FILE_ATTRIBUTE_DIRECTORY) || (a&FILE_ATTRIBUTE_REPARSE_POINT))
        return false;
    char hash[65];
    wsprintfW(path,L"%sOP13\\C1.exe",root);
    if(!fileDigest(path,hash)||lstrcmpA(hash,"a95466a526f189356d9bb53ed64a51fae9a35614831b4ca3ddc2f75e3adf52fb"))
        return false;
    wsprintfW(path,L"%sOP13\\OP13-WiFi.exe",root);
    return fileDigest(path,hash) && !lstrcmpA(hash,"eab7207bc206767cb87b9af197f1f6aa0317ea3a96e17fa8fb97ea0f434931d0");
}

static WCHAR uniqueStick(){
    WCHAR selected=0;
    for(WCHAR drive=L'D';drive<=L'Z';++drive){
        if(!markedStick(drive))continue;
        if(selected)return 0;
        selected=drive;
    }
    return selected;
}
