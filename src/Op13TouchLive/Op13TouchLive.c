/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * OnePlus 13 (SM8750 / dodge) Standalone Hot-Reloadable Synaptics S3910 Touch Driver
 * - Pure WDM kernel service (sc start / sc stop -> instant hot-reload over LAN!)
 * - Supports Android native LBP mode (DC 0x11 = 2 -> on-chip REPORT_TOUCH 0x11)
 * - Automatic fallback to HBP raw 17x38 grid (0x13) if LBP emits no 0x11
 * - Exposes \\.\Op13Touch for Op13TouchAgent.exe + writes diagnostics to \SystemRoot\Op13TouchLive.log
 */
#include <ntifs.h>
#include <stdint.h>
#include "TouchHealth.h"
#include "../Op13SynaTouch/protocol/syna_tcm.h"
#include "../Op13SynaTouch/driver/op13_touch_shared.h"

#define OP13_SPI_BASE  0x0F130000ULL
#define OP13_SPI_SIZE  0x4000u
#define OP13_RST_BASE  0x0F1A1000ULL
#define OP13_IRQ_BASE  0x0F1A2000ULL

#define PIN_MISO_CFG   0x0000u
#define PIN_MISO_IO    0x0004u
#define PIN_MOSI_CFG   0x1000u
#define PIN_MOSI_IO    0x1004u
#define PIN_SCLK_CFG   0x2000u
#define PIN_SCLK_IO    0x2004u
#define PIN_CS_CFG     0x3000u
#define PIN_CS_IO      0x3004u

static PUCHAR g_spi = NULL, g_rst = NULL, g_irq = NULL;
static PDEVICE_OBJECT g_dev = NULL;
static KSPIN_LOCK g_lock;
static OP13_TOUCH_STATE g_state;
static volatile LONG g_stop = 0;
static PETHREAD g_thread = NULL;

static uint8_t g_tx[512];
static uint8_t g_rx[4200];
static uint8_t g_rcfg[256];
static size_t g_rcfg_len = 0;
static SynaIdentification g_id;
static SynaApplicationInfo g_app;

/* Simple ring log -> \SystemRoot\Op13TouchLive.log */
static char g_log[8192];
static size_t g_log_pos = 0;

static void log_s(const char *s) {
    while (*s && g_log_pos + 2 < sizeof(g_log)) g_log[g_log_pos++] = *s++;
    g_log[g_log_pos] = '\0';
}
static void log_hex(const char *k, ULONG v) {
    static const char H[] = "0123456789abcdef";
    char b[12];
    log_s(k);
    b[0]='0'; b[1]='x';
    for (int i = 0; i < 8; ++i) b[2+i] = H[(v >> (28 - 4*i)) & 0xf];
    b[10] = ' '; b[11] = '\0';
    log_s(b);
}
static void log_nl(void) { log_s("\r\n"); }
static void log_flush(void) {
    UNICODE_STRING path;
    OBJECT_ATTRIBUTES oa;
    IO_STATUS_BLOCK iosb;
    HANDLE h = NULL;
    RtlInitUnicodeString(&path, L"\\SystemRoot\\Op13TouchLive.log");
    InitializeObjectAttributes(&oa, &path, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    if (NT_SUCCESS(ZwCreateFile(&h, GENERIC_WRITE | SYNCHRONIZE, &oa, &iosb, NULL,
                                FILE_ATTRIBUTE_NORMAL, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                FILE_OVERWRITE_IF, FILE_SYNCHRONOUS_IO_NONALERT, NULL, 0))) {
        LARGE_INTEGER off = {0};
        ZwWriteFile(h, NULL, NULL, NULL, &iosb, g_log, (ULONG)g_log_pos, &off, NULL);
        ZwClose(h);
    }
}

static void sleep_ms(ULONG ms) {
    LARGE_INTEGER iv;
    iv.QuadPart = -((LONGLONG)ms * 10000LL);
    KeDelayExecutionThread(KernelMode, FALSE, &iv);
}

static inline void w32(PUCHAR base, ULONG off, ULONG val) { WRITE_REGISTER_ULONG((PULONG)(base + off), val); }
static inline ULONG r32(PUCHAR base, ULONG off) { return READ_REGISTER_ULONG((PULONG)(base + off)); }

static uint8_t spi_byte(uint8_t tx) {
    uint8_t rx = 0;
    for (int b = 7; b >= 0; --b) {
        w32(g_spi, PIN_MOSI_IO, ((tx >> b) & 1u) ? 2u : 0u);
        (void)r32(g_spi, PIN_MOSI_IO);
        w32(g_spi, PIN_SCLK_IO, 2u);
        (void)r32(g_spi, PIN_SCLK_IO);
        if (r32(g_spi, PIN_MISO_IO) & 1u) rx |= (uint8_t)(1u << b);
        w32(g_spi, PIN_SCLK_IO, 0u);
    }
    return rx;
}

static void spi_write(const uint8_t *buf, size_t len) {
    w32(g_spi, PIN_CS_IO, 0u);
    KeStallExecutionProcessor(2u);
    for (size_t i = 0; i < len; ++i) (void)spi_byte(buf[i]);
    KeStallExecutionProcessor(2u);
    w32(g_spi, PIN_CS_IO, 2u);
}

static NTSTATUS spi_read_msg(SynaTcmMessage *msg) {
    w32(g_spi, PIN_CS_IO, 0u);
    KeStallExecutionProcessor(5u);
    for (size_t i = 0; i < 4; ++i) g_rx[i] = spi_byte(0u);
    if (g_rx[0] != SYNA_TCM_MESSAGE_MARKER) {
        KeStallExecutionProcessor(2u);
        w32(g_spi, PIN_CS_IO, 2u);
        return STATUS_DEVICE_PROTOCOL_ERROR;
    }
    uint16_t plen = (uint16_t)((uint16_t)g_rx[2] | ((uint16_t)g_rx[3] << 8));
    if (plen > 4096u) {
        KeStallExecutionProcessor(2u);
        w32(g_spi, PIN_CS_IO, 2u);
        return STATUS_BUFFER_OVERFLOW;
    }
    size_t need = 4u + (size_t)plen + 1u;
    if (plen == 0u) {
        g_rx[4] = SYNA_TCM_MESSAGE_PADDING;
    } else {
        for (size_t i = 4; i < need; ++i) g_rx[i] = spi_byte(0u);
    }
    KeStallExecutionProcessor(2u);
    w32(g_spi, PIN_CS_IO, 2u);
    return (SynaTcmDecodeMessage(g_rx, need, msg) == SYNA_RESULT_OK) ? STATUS_SUCCESS : STATUS_DEVICE_PROTOCOL_ERROR;
}

static NTSTATUS tcm_cmd(uint8_t cmd, const uint8_t *pl, uint16_t plen, uint8_t *resp, size_t rcap, size_t *rlen) {
    size_t wlen = 0;
    if (rlen) *rlen = 0;
    if (SynaTcmBuildCommand(cmd, pl, plen, g_tx, sizeof(g_tx), &wlen) != SYNA_RESULT_OK)
        return STATUS_INVALID_PARAMETER;
    spi_write(g_tx, wlen);
    for (int tries = 0; tries < 30; ++tries) {
        SynaTcmMessage m;
        sleep_ms(5);
        if (!NT_SUCCESS(spi_read_msg(&m))) continue;
        if (m.code == SYNA_STATUS_IDLE || m.code == SYNA_STATUS_BUSY || m.code == SYNA_STATUS_PREVIOUS_COMMAND_PENDING) continue;
        if (m.code >= SYNA_REPORT_IDENTIFY && m.code != SYNA_STATUS_INVALID) continue;
        if (m.code != SYNA_STATUS_OK) return STATUS_IO_DEVICE_ERROR;
        if (rlen) *rlen = m.payload_length;
        if (resp && m.payload_length > 0 && m.payload_length <= rcap) {
            RtlCopyMemory(resp, m.payload, m.payload_length);
        }
        return STATUS_SUCCESS;
    }
    return STATUS_IO_TIMEOUT;
}

static void submit_frame(const SynaTouchFrame *f) {
    KIRQL irql;
    ULONG out_cnt = 0;
    ULONG max_x = g_app.max_x ? g_app.max_x : 14399u;
    ULONG max_y = g_app.max_y ? g_app.max_y : 31679u;

    KeAcquireSpinLock(&g_lock, &irql);
    g_state.magic = OP13_TOUCH_MAGIC;
    g_state.ready = 1u;
    RtlZeroMemory(g_state.contacts, sizeof(g_state.contacts));
    for (ULONG i = 0; i < f->parsed_contacts && out_cnt < OP13_MAX_CONTACTS; ++i) {
        const SynaContact *c = &f->contacts[i];
        if (c->classification == 0u) continue;
        uint32_t sx = c->x, sy = c->y;
        if (max_x > 1439u && max_y > 3167u) {
            sx = (uint32_t)(((ULONGLONG)sx * 1439u) / max_x);
            sy = (uint32_t)(((ULONGLONG)sy * 3167u) / max_y);
        }
        if (sx > 1439u) sx = 1439u;
        if (sy > 3167u) sy = 3167u;
        g_state.contacts[out_cnt].x = (uint16_t)sx;
        g_state.contacts[out_cnt].y = (uint16_t)sy;
        g_state.contacts[out_cnt].slot = (uint8_t)(c->index % OP13_MAX_CONTACTS);
        g_state.contacts[out_cnt].active = 1u;
        ++out_cnt;
    }
    g_state.count = out_cnt;
    g_state.seq++;
    KeReleaseSpinLock(&g_lock, irql);
}

static NTSTATUS resume_reports(void) {
    /* Same volatile settings as startup, without touching the reset line.
     * Confirm the panel and format before accepting reports again. */
    const uint8_t wake[3]={1,1,0}, report[3]={0x11,2,0}, touch=SYNA_REPORT_TOUCH;
    uint8_t data[256]={0};
    SynaApplicationInfo app={0};
    size_t n=0;
    (void)tcm_cmd(SYNA_CMD_EXIT_DEEP_SLEEP,NULL,0,NULL,0,NULL);
    NTSTATUS st=tcm_cmd(SYNA_CMD_GET_APPLICATION_INFO,NULL,0,data,sizeof(data),&n);
    if(!NT_SUCCESS(st) || !n || n>sizeof(data) ||
       SynaTcmParseApplicationInfo(data,n,&app)!=SYNA_RESULT_OK ||
       !app.max_x || !app.max_y || app.max_x!=g_app.max_x || app.max_y!=g_app.max_y)
        return STATUS_DEVICE_NOT_READY;
    if(!NT_SUCCESS(st=tcm_cmd(0x24,wake,sizeof(wake),NULL,0,NULL)))return st;
    if(!NT_SUCCESS(st=tcm_cmd(0x24,report,sizeof(report),NULL,0,NULL)))return st;
    st=tcm_cmd(SYNA_CMD_GET_TOUCH_REPORT_CONFIG,NULL,0,data,sizeof(data),&n);
    if(!NT_SUCCESS(st) || !n || n>sizeof(data))return STATUS_DEVICE_PROTOCOL_ERROR;
    if(!NT_SUCCESS(st=tcm_cmd(SYNA_CMD_ENABLE_REPORT,&touch,1,NULL,0,NULL)))return st;
    RtlCopyMemory(g_rcfg,data,n);
    g_rcfg_len=n;
    return STATUS_SUCCESS;
}

static void worker_thread(PVOID ctx) {
    UNREFERENCED_PARAMETER(ctx);
    log_s("=== Op13TouchLive start ===\r\n");

    /* Configure SPI GPIO 48..51 + RST 161 + IRQ 162 */
    w32(g_spi, PIN_MISO_CFG, 0x0003u);
    w32(g_spi, PIN_MOSI_CFG, 0x0200u);
    w32(g_spi, PIN_SCLK_CFG, 0x0200u);
    w32(g_spi, PIN_CS_CFG,   0x0200u);
    w32(g_spi, PIN_MOSI_IO,  0u);
    w32(g_spi, PIN_SCLK_IO,  0u);
    w32(g_spi, PIN_CS_IO,    2u);

    w32(g_rst, 4u, 2u);
    w32(g_rst, 0u, (r32(g_rst, 0u) & ~0x3FFu) | 0x2C3u);
    w32(g_irq, 0u, (r32(g_irq, 0u) & ~0x3FFu) | 0x0C3u);

    /* Hardware reset */
    w32(g_rst, 4u, 0u);
    sleep_ms(20);
    w32(g_rst, 4u, 2u);
    sleep_ms(180);

    uint8_t resp[256];
    size_t rlen = 0;
    SynaTcmMessage m={0};
    NTSTATUS st = spi_read_msg(&m);
    log_hex("startup_st=", (ULONG)st); log_hex("raw0=", *(ULONG *)&g_rx[0]); log_hex("code=", m.code); log_hex("len=", (ULONG)m.payload_length); log_nl();
    log_flush();

    if (!NT_SUCCESS(st) || m.code != SYNA_REPORT_IDENTIFY) {
        st = tcm_cmd(SYNA_CMD_IDENTIFY, NULL, 0, resp, sizeof(resp), &rlen);
        log_hex("id_cmd=", (ULONG)st); log_hex("rlen=", (ULONG)rlen); log_hex("raw0=", *(ULONG *)&g_rx[0]); log_nl();
        if (NT_SUCCESS(st)) SynaTcmParseIdentification(resp, rlen, &g_id);
    } else {
        SynaTcmParseIdentification(m.payload, m.payload_length, &g_id);
    }
    log_hex("mode=", g_id.mode); log_hex("build=", g_id.build_id); log_nl();
    log_flush();

    st = tcm_cmd(SYNA_CMD_GET_APPLICATION_INFO, NULL, 0, resp, sizeof(resp), &rlen);
    if (NT_SUCCESS(st)) SynaTcmParseApplicationInfo(resp, rlen, &g_app);
    log_hex("app_st=", (ULONG)st); log_hex("max_x=", g_app.max_x); log_hex("max_y=", g_app.max_y); log_nl();
    log_flush();

    /* Read factory Android LBP touch report config directly (no overwrite needed!) */
    st = tcm_cmd(SYNA_CMD_GET_TOUCH_REPORT_CONFIG, NULL, 0, g_rcfg, sizeof(g_rcfg), &g_rcfg_len);
    log_hex("get_rcfg=", (ULONG)st); log_hex("len=", (ULONG)g_rcfg_len);
    if (!NT_SUCCESS(st) || g_rcfg_len>sizeof(g_rcfg)) g_rcfg_len=0;
    if (g_rcfg_len >= 8) {
        log_hex("c0=", *(ULONG *)&g_rcfg[0]);
        log_hex("c1=", *(ULONG *)&g_rcfg[4]);
    }
    log_nl();
    log_flush();

    /* Configure Android LBP mode: DC 0x11 = 2 (on-chip REPORT_TOUCH 0x11) */
    const uint8_t dc_no_doze[3]  = { 0x01u, 0x01u, 0x00u };
    const uint8_t dc_no_hsync[3] = { 0x05u, 0x01u, 0x00u };
    const uint8_t dc_no_gest[3]  = { 0x09u, 0x00u, 0x00u };
    const uint8_t dc_lbp[3]      = { 0x11u, 0x02u, 0x00u };
    const uint8_t dc11_id = 0x11u;
    const uint8_t rpt_touch = 0x11u;
    const uint8_t rpt_hbp = 0x23u;
    const uint8_t rpt_raw = 0x13u;

    (void)tcm_cmd(SYNA_CMD_EXIT_DEEP_SLEEP, NULL, 0, NULL, 0, NULL);
    (void)tcm_cmd(0x24u, dc_no_gest, 3, NULL, 0, NULL);
    (void)tcm_cmd(0x24u, dc_no_doze, 3, NULL, 0, NULL);
    (void)tcm_cmd(0x24u, dc_no_hsync, 3, NULL, 0, NULL);
    NTSTATUS st_lbp = tcm_cmd(0x24u, dc_lbp, 3, NULL, 0, NULL);
    uint8_t rb[4] = {0}; size_t rbl = 0;
    NTSTATUS st_rb = tcm_cmd(0x23u, &dc11_id, 1, rb, sizeof(rb), &rbl);
    (void)tcm_cmd(0x06u, &rpt_hbp, 1, NULL, 0, NULL);
    (void)tcm_cmd(0x06u, &rpt_raw, 1, NULL, 0, NULL);
    NTSTATUS st_en11 = tcm_cmd(SYNA_CMD_ENABLE_REPORT, &rpt_touch, 1, NULL, 0, NULL);
    if (!NT_SUCCESS(st_en11)) {
        sleep_ms(50);
        st_en11 = tcm_cmd(SYNA_CMD_ENABLE_REPORT, &rpt_touch, 1, NULL, 0, NULL);
    }
    log_hex("st_lbp=", (ULONG)st_lbp); log_hex("rb_st=", (ULONG)st_rb);
    log_hex("dc11_val=", (ULONG)rb[0] | ((ULONG)rb[1] << 8));
    log_hex("en11=", (ULONG)st_en11); log_nl();
    log_flush();

    ULONG cnt11 = 0, cnt_other = 0, last_code = 0, parse_ok = 0, parse_err = 0;
    OP13_RECOVERY health={0};
    ULONG ticks = 0;
    while (!InterlockedCompareExchange(&g_stop, 0, 0)) {
        BOOLEAN irq_low = (r32(g_irq, 4u) & 1u) == 0u;
        ++ticks;
        unsigned int event=OP13_QUIET;
        for (int k = 0; k < (irq_low ? 4 : 1); ++k) {
            if (!NT_SUCCESS(spi_read_msg(&m))) {
                if(event==OP13_QUIET)event=OP13_BAD_READ;
                break;
            }
            if(m.code==SYNA_REPORT_IDENTIFY || m.code==SYNA_STATUS_NOT_EXECUTED_IN_DEEP_SLEEP){
                event=OP13_RESTART;
                break;
            }
            if (m.code == SYNA_STATUS_IDLE) break;
            last_code = m.code;
            if (m.code == SYNA_REPORT_TOUCH) {
                ++cnt11;
                SynaTouchFrame frame;
                int pr = SynaTcmParseTouchReport(g_rcfg, g_rcfg_len, m.payload, m.payload_length, SYNA_TCM_MAX_CONTACTS, &frame);
                if (pr == SYNA_RESULT_OK) {
                    ++parse_ok;
                    event=OP13_REPORT;
                    submit_frame(&frame);
                    if (parse_ok <= 8) {
                        log_hex("T11 cnt=", frame.parsed_contacts);
                        /* Contact positions never enter the diagnostic log. */
                        log_nl();
                        log_flush();
                    }
                } else {
                    ++parse_err;
                    if(event==OP13_QUIET)event=OP13_BAD_READ;
                    if (parse_err <= 4) {
                        log_hex("T11_PARSE_ERR=", (ULONG)pr); log_hex("len=", (ULONG)m.payload_length); log_nl();
                        log_flush();
                    }
                }
            } else {
                ++cnt_other;
                if (cnt_other <= 4) {
                    log_hex("OTHER code=", m.code); log_hex("len=", (ULONG)m.payload_length); log_nl();
                    log_flush();
                }
            }
            if ((r32(g_irq, 4u) & 1u) != 0u) break;
        }
        if(op13_recovery_step(&health,event,irq_low) && !InterlockedCompareExchange(&g_stop,0,0)){
            KIRQL irql;
            KeAcquireSpinLock(&g_lock,&irql);
            g_state.ready=0;
            g_state.count=0;
            RtlZeroMemory(g_state.contacts,sizeof(g_state.contacts));
            ++g_state.seq;
            KeReleaseSpinLock(&g_lock,irql);
            NTSTATUS recovered=resume_reports();
            KeAcquireSpinLock(&g_lock,&irql);
            g_state.ready=NT_SUCCESS(recovered)?1u:0u;
            ++g_state.seq;
            KeReleaseSpinLock(&g_lock,irql);
            if(!NT_SUCCESS(recovered))health.pending=1;
            log_hex("resume=",health.attempts);log_hex("status=",recovered);log_nl();
            log_flush();
        }
        if ((ticks % 250u) == 0u && g_log_pos+120<sizeof(g_log)) {
            log_hex("HB ticks=", ticks); log_hex("cnt11=", cnt11); log_hex("other=", cnt_other);
            log_hex("last_c=", last_code); log_hex("irq=", (r32(g_irq, 4u) & 1u) == 0u ? 1u : 0u); log_nl();
            log_flush();
        }
        sleep_ms(4);
    }
    log_s("=== Op13TouchLive stopped ===\r\n");
    log_flush();
    PsTerminateSystemThread(STATUS_SUCCESS);
}

static NTSTATUS disp_create_close(PDEVICE_OBJECT dev, PIRP irp) {
    UNREFERENCED_PARAMETER(dev);
    irp->IoStatus.Status = STATUS_SUCCESS;
    irp->IoStatus.Information = 0;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return STATUS_SUCCESS;
}

static NTSTATUS disp_read(PDEVICE_OBJECT dev, PIRP irp) {
    UNREFERENCED_PARAMETER(dev);
    PIO_STACK_LOCATION sp = IoGetCurrentIrpStackLocation(irp);
    ULONG len = sp->Parameters.Read.Length;
    if (len < sizeof(OP13_TOUCH_STATE) || !irp->AssociatedIrp.SystemBuffer) {
        irp->IoStatus.Status = STATUS_BUFFER_TOO_SMALL;
        irp->IoStatus.Information = 0;
    } else {
        KIRQL irql;
        KeAcquireSpinLock(&g_lock, &irql);
        RtlCopyMemory(irp->AssociatedIrp.SystemBuffer, &g_state, sizeof(OP13_TOUCH_STATE));
        KeReleaseSpinLock(&g_lock, irql);
        irp->IoStatus.Status = STATUS_SUCCESS;
        irp->IoStatus.Information = sizeof(OP13_TOUCH_STATE);
    }
    NTSTATUS completed=irp->IoStatus.Status;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return completed;
}

static VOID driver_unload(PDRIVER_OBJECT drv) {
    UNREFERENCED_PARAMETER(drv);
    InterlockedExchange(&g_stop, 1);
    if (g_thread) {
        KeWaitForSingleObject(g_thread, Executive, KernelMode, FALSE, NULL);
        ObDereferenceObject(g_thread);
        g_thread = NULL;
    }
    UNICODE_STRING sym;
    RtlInitUnicodeString(&sym, L"\\DosDevices\\Op13Touch");
    IoDeleteSymbolicLink(&sym);
    if (g_dev) { IoDeleteDevice(g_dev); g_dev = NULL; }
    if (g_spi) { MmUnmapIoSpace(g_spi, OP13_SPI_SIZE); g_spi = NULL; }
    if (g_rst) { MmUnmapIoSpace(g_rst, 0x1000u); g_rst = NULL; }
    if (g_irq) { MmUnmapIoSpace(g_irq, 0x1000u); g_irq = NULL; }
}

NTSTATUS DriverEntry(PDRIVER_OBJECT drv, PUNICODE_STRING reg) {
    UNREFERENCED_PARAMETER(reg);
    KeInitializeSpinLock(&g_lock);
    RtlZeroMemory(&g_state, sizeof(g_state));
    g_state.magic = OP13_TOUCH_MAGIC;
    g_state.ready = 1u;
    g_state.seq = 1u;

    PHYSICAL_ADDRESS pa;
    pa.QuadPart = (LONGLONG)OP13_SPI_BASE;
    g_spi = (PUCHAR)MmMapIoSpaceEx(pa, OP13_SPI_SIZE, PAGE_READWRITE | PAGE_NOCACHE);
    pa.QuadPart = (LONGLONG)OP13_RST_BASE;
    g_rst = (PUCHAR)MmMapIoSpaceEx(pa, 0x1000u, PAGE_READWRITE | PAGE_NOCACHE);
    pa.QuadPart = (LONGLONG)OP13_IRQ_BASE;
    g_irq = (PUCHAR)MmMapIoSpaceEx(pa, 0x1000u, PAGE_READWRITE | PAGE_NOCACHE);
    if (!g_spi || !g_rst || !g_irq) {
        driver_unload(drv);
        return STATUS_INSUFFICIENT_RESOURCES;
    }

    UNICODE_STRING dev_name, sym_name;
    RtlInitUnicodeString(&dev_name, L"\\Device\\Op13TouchLive");
    RtlInitUnicodeString(&sym_name, L"\\DosDevices\\Op13Touch");
    NTSTATUS st = IoCreateDevice(drv, 0, &dev_name, FILE_DEVICE_UNKNOWN, 0, FALSE, &g_dev);
    if (!NT_SUCCESS(st)) { driver_unload(drv); return st; }
    g_dev->Flags |= DO_BUFFERED_IO;
    IoDeleteSymbolicLink(&sym_name);
    st=IoCreateSymbolicLink(&sym_name, &dev_name);
    if (!NT_SUCCESS(st)) { driver_unload(drv); return st; }

    drv->DriverUnload = driver_unload;
    drv->MajorFunction[IRP_MJ_CREATE] = disp_create_close;
    drv->MajorFunction[IRP_MJ_CLOSE]  = disp_create_close;
    drv->MajorFunction[IRP_MJ_READ]   = disp_read;

    HANDLE hTh = NULL;
    st = PsCreateSystemThread(&hTh, THREAD_ALL_ACCESS, NULL, NULL, NULL, worker_thread, NULL);
    if (!NT_SUCCESS(st)) { driver_unload(drv); return st; }
    st=ObReferenceObjectByHandle(hTh, SYNCHRONIZE, *PsThreadType, KernelMode, (PVOID *)&g_thread, NULL);
    if (!NT_SUCCESS(st)) {
        InterlockedExchange(&g_stop,1);
        ZwWaitForSingleObject(hTh,FALSE,NULL);
    }
    ZwClose(hTh);
    if (!NT_SUCCESS(st))driver_unload(drv);
    return st;
}
