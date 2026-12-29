#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdint.h>
#include "../driver/op13_touch_shared.h"

#define OP13_LOGICAL_W 1440
#define OP13_LOGICAL_H 3168

static void *my_memset(void *d, int c, size_t n) {
    uint8_t *p = (uint8_t *)d;
    while (n--) *p++ = (uint8_t)c;
    return d;
}

static void log_str(HANDLE hLog, const char *s) {
    if (hLog == INVALID_HANDLE_VALUE) return;
    DWORD w = 0;
    WriteFile(hLog, s, (DWORD)lstrlenA(s), &w, NULL);
}

static void log_hex(HANDLE hLog, const char *prefix, uint32_t v) {
    static const char hex[] = "0123456789abcdef";
    char buf[14];
    log_str(hLog, prefix);
    buf[0] = '0'; buf[1] = 'x';
    for (int i = 0; i < 8; ++i) buf[2 + i] = hex[(v >> (28 - 4 * i)) & 0xf];
    buf[10] = '\r'; buf[11] = '\n'; buf[12] = '\0';
    log_str(hLog, buf);
}

static void map_coords(uint16_t rx, uint16_t ry, LONG scr_w, LONG scr_h, LONG *ox, LONG *oy) {
    if (rx >= OP13_LOGICAL_W) rx = OP13_LOGICAL_W - 1;
    if (ry >= OP13_LOGICAL_H) ry = OP13_LOGICAL_H - 1;
    if (scr_w > scr_h) {
        /* 90-deg CCW landscape (punch-hole on left, USB-C on right) */
        *ox = (LONG)(((uint64_t)ry * (uint64_t)scr_w) / OP13_LOGICAL_H);
        *oy = (LONG)(((uint64_t)(OP13_LOGICAL_W - 1 - rx) * (uint64_t)scr_h) / OP13_LOGICAL_W);
    } else {
        /* Native portrait */
        *ox = (LONG)(((uint64_t)rx * (uint64_t)scr_w) / OP13_LOGICAL_W);
        *oy = (LONG)(((uint64_t)ry * (uint64_t)scr_h) / OP13_LOGICAL_H);
    }
    if (*ox < 0) *ox = 0;
    if (*ox >= scr_w) *ox = scr_w - 1;
    if (*oy < 0) *oy = 0;
    if (*oy >= scr_h) *oy = scr_h - 1;
}

static BOOL send_mouse_abs(LONG px, LONG py, LONG scr_w, LONG scr_h, DWORD flags) {
    INPUT inp;
    my_memset(&inp, 0, sizeof(inp));
    inp.type = INPUT_MOUSE;
    inp.mi.dx = (LONG)(((uint64_t)px * 65535ULL) / (uint64_t)(scr_w > 1 ? scr_w - 1 : 1));
    inp.mi.dy = (LONG)(((uint64_t)py * 65535ULL) / (uint64_t)(scr_h > 1 ? scr_h - 1 : 1));
    inp.mi.dwFlags = MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_MOVE | flags;
    return SendInput(1, &inp, sizeof(INPUT)) == 1;
}

// ERROR_NOT_READY is transient. Re-use the identical frame before reading
// another one, including the final UP, or Windows can retain an old contact.
static BOOL deliver(UINT32 n, POINTER_TOUCH_INFO *p) {
    for (unsigned attempt = 0; attempt < 3; ++attempt) {
        if (InjectTouchInput(n,p)) return TRUE;
        if (GetLastError() != ERROR_NOT_READY || attempt == 2) return FALSE;
        Sleep(1);
    }
    return FALSE;
}

static HANDLE open_sensor(void) {
    return CreateFileW(L"\\\\.\\Op13Touch", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                       NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
}

static BOOL is_active(const uint8_t *slots) {
    for (unsigned i=0; i<OP13_MAX_CONTACTS; ++i) if (slots[i]) return TRUE;
    return FALSE;
}

static void cancel_fingers(uint8_t *down,const LONG *x,const LONG *y) {
    POINTER_TOUCH_INFO batch[OP13_MAX_CONTACTS];
    UINT32 n=0;
    for(unsigned s=0; s<OP13_MAX_CONTACTS; ++s) {
        if(!down[s])continue;
        POINTER_TOUCH_INFO *p=&batch[n++];
        my_memset(p,0,sizeof(*p));
        p->pointerInfo.pointerType=PT_TOUCH;
        p->pointerInfo.pointerId=s;
        p->pointerInfo.ptPixelLocation.x=x[s];
        p->pointerInfo.ptPixelLocation.y=y[s];
        p->pointerInfo.pointerFlags=POINTER_FLAG_UP | POINTER_FLAG_CANCELED;
        down[s]=0;
    }
    if(n)deliver(n,batch);
}

static BOOL sample_valid(const OP13_TOUCH_STATE *state,DWORD bytes) {
    if(bytes!=sizeof(*state) || state->magic!=OP13_TOUCH_MAGIC ||
       !state->ready || state->count>OP13_MAX_CONTACTS) return FALSE;
    unsigned seen=0;
    for(unsigned i=0;i<state->count;i++) {
        const OP13_CONTACT *p=&state->contacts[i];
        if(!p->active || p->slot>=OP13_MAX_CONTACTS || p->x>=OP13_LOGICAL_W ||
           p->y>=OP13_LOGICAL_H || (seen&(1u<<p->slot)))return FALSE;
        seen|=1u<<p->slot;
    }
    return TRUE;
}

void WinMainCRTStartup(void) {
    SetProcessDPIAware();
    HANDLE hLog = INVALID_HANDLE_VALUE;
    log_str(hLog, "Op13TouchAgent start\r\n");
    log_hex(hLog, "ScrW=", (uint32_t)GetSystemMetrics(SM_CXSCREEN));
    log_hex(hLog, "ScrH=", (uint32_t)GetSystemMetrics(SM_CYSCREEN));

    HANDLE hDev = INVALID_HANDLE_VALUE;
    while (hDev == INVALID_HANDLE_VALUE) {
        hDev = open_sensor();
        if (hDev == INVALID_HANDLE_VALUE) Sleep(500);
    }

    BOOL use_touch = InitializeTouchInjection(OP13_MAX_CONTACTS, TOUCH_FEEDBACK_DEFAULT);
    log_hex(hLog, "InitTouchInj=", (uint32_t)use_touch);
    if (!use_touch) {
        log_hex(hLog, "InitTouchErr=", GetLastError());
        log_str(hLog, "Fallback to SendInput mouse mode\r\n");
    }

    OP13_TOUCH_STATE st;
    uint32_t last_seq = 0;
    uint8_t prev_active[OP13_MAX_CONTACTS];
    uint8_t dragging[OP13_MAX_CONTACTS];
    LONG anchor_x[OP13_MAX_CONTACTS];
    LONG anchor_y[OP13_MAX_CONTACTS];
    LONG prev_x[OP13_MAX_CONTACTS];
    LONG prev_y[OP13_MAX_CONTACTS];
    my_memset(prev_active, 0, sizeof(prev_active));
    my_memset(dragging, 0, sizeof(dragging));
    my_memset(anchor_x, 0, sizeof(anchor_x));
    my_memset(anchor_y, 0, sizeof(anchor_y));
    my_memset(prev_x, 0, sizeof(prev_x));
    my_memset(prev_y, 0, sizeof(prev_y));
    DWORD last_tap_up_tick = 0;
    LONG last_tap_x = -10000, last_tap_y = -10000;
    BOOL mouse_down = FALSE;
    LONG last_mx = 0, last_my = 0;
    BOOL initialized = use_touch, ignore_held = FALSE;
    unsigned failures = 0;
    DWORD last_frame = GetTickCount(), retry_after = last_frame;
    LONG previous_w = 0, previous_h = 0;

    for (;;) {
        DWORD got = 0;
        DWORD now = GetTickCount();
        if (!ReadFile(hDev,&st,sizeof(st),&got,NULL) || !sample_valid(&st,got)) {
            if (++failures < 6) { Sleep(5); continue; }
            cancel_fingers(prev_active,prev_x,prev_y);
            if (mouse_down) mouse_down = !send_mouse_abs(last_mx,last_my,previous_w,previous_h,MOUSEEVENTF_LEFTUP);
            ignore_held = TRUE;
            CloseHandle(hDev);
            do {
                Sleep(200);
                hDev = open_sensor();
            } while (hDev == INVALID_HANDLE_VALUE);
            last_seq = 0; failures = 0; last_frame = GetTickCount(); last_tap_up_tick = 0;
            continue;
        }
        failures=0;
        if (st.seq == last_seq && (DWORD)(now - last_frame) >= 2500 &&
            (is_active(prev_active) || mouse_down)) {
            // A stale contact is canceled, never synthesized as another tap.
            cancel_fingers(prev_active,prev_x,prev_y);
            if(mouse_down)mouse_down=!send_mouse_abs(last_mx,last_my,previous_w,previous_h,MOUSEEVENTF_LEFTUP);
            ignore_held=TRUE; last_tap_up_tick=0; last_frame=now;
        }
        {
            if (st.seq != last_seq || ignore_held) {
                last_frame = now;
                last_seq = st.seq;
                LONG scr_w = GetSystemMetrics(SM_CXSCREEN);
                LONG scr_h = GetSystemMetrics(SM_CYSCREEN);
                if (scr_w <= 0) scr_w = 1440;
                if (scr_h <= 0) scr_h = 3168;
                if (previous_w && (previous_w!=scr_w || previous_h!=scr_h)) {
                    // The OS has already canceled injected contacts on display change.
                    my_memset(prev_active,0,sizeof(prev_active));
                    ignore_held=TRUE;last_tap_up_tick=0;
                }
                previous_w=scr_w;previous_h=scr_h;
                if(ignore_held) {
                    if(mouse_down)mouse_down=!send_mouse_abs(last_mx,last_my,scr_w,scr_h,MOUSEEVENTF_LEFTUP);
                    if(!st.count && !mouse_down)ignore_held=FALSE;
                    Sleep(5);continue;
                }
                if(!use_touch && !mouse_down && (DWORD)(now-retry_after)>=2500) {
                    if(!initialized)initialized=InitializeTouchInjection(OP13_MAX_CONTACTS,TOUCH_FEEDBACK_DEFAULT);
                    use_touch=initialized;retry_after=now;
                }

                uint8_t cur_active[OP13_MAX_CONTACTS];
                LONG cur_x[OP13_MAX_CONTACTS];
                LONG cur_y[OP13_MAX_CONTACTS];
                my_memset(cur_active, 0, sizeof(cur_active));

                for (uint32_t i = 0; i < st.count && i < OP13_MAX_CONTACTS; ++i) {
                    if (st.contacts[i].active) {
                        uint8_t slot = st.contacts[i].slot % OP13_MAX_CONTACTS;
                        cur_active[slot] = 1;
                        map_coords(st.contacts[i].x, st.contacts[i].y, scr_w, scr_h, &cur_x[slot], &cur_y[slot]);
                    }
                }

                if (use_touch) {
                    POINTER_TOUCH_INFO infos[OP13_MAX_CONTACTS];
                    UINT32 cnt = 0;
                    DWORD now_tick = GetTickCount();
                    for (uint32_t s = 0; s < OP13_MAX_CONTACTS; ++s) {
                        if (!cur_active[s] && !prev_active[s]) continue;
                        POINTER_TOUCH_INFO *ti = &infos[cnt++];
                        my_memset(ti, 0, sizeof(*ti));
                        ti->pointerInfo.pointerType = PT_TOUCH;
                        ti->pointerInfo.pointerId = s;
                        ti->touchMask = TOUCH_MASK_CONTACTAREA | TOUCH_MASK_ORIENTATION | TOUCH_MASK_PRESSURE;
                        ti->orientation = 90;
                        ti->pressure = 1024;

                        LONG x, y;
                        if (cur_active[s] && !prev_active[s]) {
                            /* New finger down: double-tap snap for crisp icon double-clicks */
                            x = cur_x[s];
                            y = cur_y[s];
                            if (s == 0 && (now_tick - last_tap_up_tick) <= 450u) {
                                LONG dtx = x - last_tap_x;
                                LONG dty = y - last_tap_y;
                                if (dtx * dtx + dty * dty <= 56 * 56) {
                                    x = last_tap_x;
                                    y = last_tap_y;
                                }
                            }
                            anchor_x[s] = x;
                            anchor_y[s] = y;
                            dragging[s] = 0;
                            ti->pointerInfo.pointerFlags = POINTER_FLAG_DOWN | POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT;
                        } else if (cur_active[s] && prev_active[s]) {
                            /* Finger held: keep tap anchor locked within 24px slop so taps never drift */
                            LONG rx = cur_x[s];
                            LONG ry = cur_y[s];
                            if (!dragging[s]) {
                                LONG dax = rx - anchor_x[s];
                                LONG day = ry - anchor_y[s];
                                if (dax * dax + day * day > 30 * 30) {
                                    dragging[s] = 1;
                                    x = (prev_x[s] + rx) / 2;
                                    y = (prev_y[s] + ry) / 2;
                                } else {
                                    x = anchor_x[s];
                                    y = anchor_y[s];
                                }
                            } else {
                                x = (prev_x[s] * 2 + rx * 2) / 4;
                                y = (prev_y[s] * 2 + ry * 2) / 4;
                                if (x - prev_x[s] >= -2 && x - prev_x[s] <= 2 &&
                                    y - prev_y[s] >= -2 && y - prev_y[s] <= 2) {
                                    x = prev_x[s];
                                    y = prev_y[s];
                                }
                            }
                            ti->pointerInfo.pointerFlags = POINTER_FLAG_UPDATE | POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT;
                        } else {
                            /* Finger up: emit UP at exact stable position */
                            x = prev_x[s];
                            y = prev_y[s];
                            if (s == 0 && !dragging[s]) {
                                last_tap_up_tick = now_tick;
                                last_tap_x = x;
                                last_tap_y = y;
                            }
                            dragging[s] = 0;
                            ti->touchMask = 0;
                            ti->pointerInfo.pointerFlags = POINTER_FLAG_UP;
                        }

                        ti->pointerInfo.ptPixelLocation.x = x;
                        ti->pointerInfo.ptPixelLocation.y = y;
                        ti->rcContact.left   = (x >= 4) ? x - 4 : 0;
                        ti->rcContact.right  = x + 4;
                        ti->rcContact.top    = (y >= 4) ? y - 4 : 0;
                        ti->rcContact.bottom = y + 4;

                    }
                    if (cnt > 0) {
                        if (deliver(cnt,infos)) {
                            for(UINT32 k=0;k<cnt;k++) {
                                UINT32 slot=infos[k].pointerInfo.pointerId;
                                prev_active[slot]=cur_active[slot];
                                prev_x[slot]=infos[k].pointerInfo.ptPixelLocation.x;
                                prev_y[slot]=infos[k].pointerInfo.ptPixelLocation.y;
                            }
                        } else {
                            cancel_fingers(prev_active,prev_x,prev_y);
                            use_touch=FALSE;retry_after=GetTickCount();last_tap_up_tick=0;
                            ignore_held=st.count!=0;
                            Sleep(2);continue;
                        }
                    }
                }

                if (!use_touch) {
                    /* Single-finger absolute mouse fallback */
                    int found = -1;
                    for (uint32_t s = 0; s < OP13_MAX_CONTACTS; ++s) {
                        if (cur_active[s]) { found = (int)s; break; }
                    }
                    if (found >= 0) {
                        last_mx = cur_x[found];
                        last_my = cur_y[found];
                        if (!mouse_down) {
                            mouse_down = send_mouse_abs(last_mx,last_my,scr_w,scr_h,MOUSEEVENTF_LEFTDOWN);
                            if(!mouse_down)ignore_held=TRUE;
                        } else {
                            send_mouse_abs(last_mx, last_my, scr_w, scr_h, 0);
                        }
                    } else if (mouse_down) {
                        mouse_down = !send_mouse_abs(last_mx,last_my,scr_w,scr_h,MOUSEEVENTF_LEFTUP);
                        if(mouse_down)ignore_held=TRUE;
                    }
                }
            }
        }
        Sleep(2);
    }
    CloseHandle(hDev);
    ExitProcess(0);
}
