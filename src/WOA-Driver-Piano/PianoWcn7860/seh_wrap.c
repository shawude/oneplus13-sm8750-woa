#include <stdint.h>
#include <excpt.h>
#include "nw_abi.h"

typedef struct _EXCEPTION_RECORD_MIN {
    uint32_t ExceptionCode;
    uint32_t ExceptionFlags;
    void *ExceptionRecord;
    void *ExceptionAddress;
    uint32_t NumberParameters;
    uint32_t _pad;
    uint64_t ExceptionInformation[4];
} EXCEPTION_RECORD_MIN;

typedef struct _EXCEPTION_POINTERS_MIN {
    EXCEPTION_RECORD_MIN *ExceptionRecord;
    void *ContextRecord;
} EXCEPTION_POINTERS_MIN;

uint32_t g_seh_code = 0;
uint64_t g_seh_addr = 0;
uint64_t g_seh_info0 = 0;
uint64_t g_seh_info1 = 0;

static int seh_filter(void *ep_void) {
    EXCEPTION_POINTERS_MIN *ep = (EXCEPTION_POINTERS_MIN *)ep_void;
    if (ep && ep->ExceptionRecord) {
        g_seh_code = ep->ExceptionRecord->ExceptionCode;
        g_seh_addr = (uint64_t)(uintptr_t)ep->ExceptionRecord->ExceptionAddress;
        g_seh_info0 = ep->ExceptionRecord->ExceptionInformation[0];
        g_seh_info1 = ep->ExceptionRecord->ExceptionInformation[1];
    }
    return 1; /* EXCEPTION_EXECUTE_HANDLER */
}

int nw_wifi_start_seh(const struct lx_platform *p, const struct nw_board *b) {
    g_seh_code = 0;
    g_seh_addr = 0;
    g_seh_info0 = 0;
    g_seh_info1 = 0;
    __try {
        return nw_wifi_start(p, b);
    } __except (seh_filter(GetExceptionInformation())) {
        return -9999;
    }
}
