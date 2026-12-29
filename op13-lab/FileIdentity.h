// For WinPE diagnostics. A file digest describes the file on X:, not kernel memory.
#pragma once
static const WCHAR wifiSysPath[] = L"X:\\Windows\\System32\\drivers\\PianoWcn7860.sys";

static bool fileDigest(const WCHAR *path, char (&hex)[65]) {
    static const char digits[] = "0123456789abcdef";
    hex[0] = 0;
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    BY_HANDLE_FILE_INFORMATION info = {};
    BYTE hash[32];
    DWORD got = 0;
    bool ok = GetFileInformationByHandle(f, &info) &&
        !(info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) &&
        !info.nFileSizeHigh && info.nFileSizeLow && info.nFileSizeLow <= 12*1024*1024;
    BYTE *bytes = ok ? (BYTE *)VirtualAlloc(nullptr, info.nFileSizeLow, MEM_RESERVE | MEM_COMMIT,
                                            PAGE_READWRITE) : nullptr;
    ok = bytes && ReadFile(f, bytes, info.nFileSizeLow, &got, nullptr) && got == info.nFileSizeLow &&
         BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, bytes, got, hash, sizeof(hash)) >= 0;
    CloseHandle(f);
    if (bytes) VirtualFree(bytes, 0, MEM_RELEASE);
    if (!ok) return false;
    for (unsigned i = 0; i < sizeof(hash); ++i) {
        hex[2*i] = digits[hash[i] >> 4];
        hex[2*i + 1] = digits[hash[i] & 15];
    }
    hex[64] = 0;
    return true;
}
