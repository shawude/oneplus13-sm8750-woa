#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdint.h>
#include "../Op13SynaTouch/driver/op13_touch_shared.h"

static void put_s(HANDLE h, const char *s) {
    DWORD w = 0;
    WriteFile(h, s, (DWORD)lstrlenA(s), &w, NULL);
}
static void put_hex(HANDLE h, const char *p, uint32_t v) {
    static const char H[] = "0123456789abcdef";
    char b[16];
    put_s(h, p);
    b[0]='0'; b[1]='x';
    for (int i = 0; i < 8; ++i) b[2+i] = H[(v >> (28 - 4*i)) & 0xf];
    b[10]='\r'; b[11]='\n'; b[12]=0;
    put_s(h, b);
}

void mainCRTStartup(void) {
    SetProcessDPIAware();
    HANDLE hOut = GetStdHandle(STD_OUTPUT_HANDLE);
    put_s(hOut, "=== Op13TouchProbe ===\r\n");
    put_hex(hOut, "sizeof(OP13_TOUCH_STATE)=", (uint32_t)sizeof(OP13_TOUCH_STATE));
    put_hex(hOut, "ScrW=", (uint32_t)GetSystemMetrics(SM_CXSCREEN));
    put_hex(hOut, "ScrH=", (uint32_t)GetSystemMetrics(SM_CYSCREEN));

    HANDLE hDev = CreateFileW(L"\\\\.\\Op13Touch", GENERIC_READ, FILE_SHARE_READ|FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    put_hex(hOut, "OpenDev=", hDev != INVALID_HANDLE_VALUE ? 1u : 0u);
    if (hDev == INVALID_HANDLE_VALUE) {
        put_hex(hOut, "OpenErr=", GetLastError());
        ExitProcess(1);
    }

    BOOL ti = InitializeTouchInjection(OP13_MAX_CONTACTS, TOUCH_FEEDBACK_DEFAULT);
    put_hex(hOut, "InitTouchInj=", (uint32_t)ti);
    if (!ti) put_hex(hOut, "InitTouchErr=", GetLastError());

    for (int i = 0; i < 5; ++i) {
        OP13_TOUCH_STATE st;
        DWORD got = 0;
        BOOL ok = ReadFile(hDev, &st, sizeof(st), &got, NULL);
        put_hex(hOut, "read_ok=", (uint32_t)ok);
        put_hex(hOut, "got=", got);
        if (ok && got >= 16) {
            put_hex(hOut, "magic=", st.magic);
            put_hex(hOut, "seq=", st.seq);
            put_hex(hOut, "ready=", st.ready);
            put_hex(hOut, "count=", st.count);
        } else {
            put_hex(hOut, "read_err=", GetLastError());
        }
        Sleep(200);
    }
    CloseHandle(hDev);
    ExitProcess(0);
}
