// SPDX-License-Identifier: BSD-2-Clause-Patent
// Op13CpuFreq.sys: Standalone automatic dynamic CPU frequency governor for OnePlus 13 (SM8750)
// Uses Qualcomm CPUCP SCMI PERF (already verified on OnePlus 13: 16 levels x 2 clusters)
// and Windows per-core processor utilization to scale 6x Perf (up to 3.53GHz) and 2x Prime (up to 4.32GHz).

#include <ntddk.h>
#include <stdint.h>
#include "ScmiPerf.h"

typedef struct _SYSTEM_PROCESSOR_PERFORMANCE_INFORMATION {
    LARGE_INTEGER IdleTime;
    LARGE_INTEGER KernelTime;
    LARGE_INTEGER UserTime;
    LARGE_INTEGER DpcTime;
    LARGE_INTEGER InterruptTime;
    ULONG InterruptCount;
} SYSTEM_PROCESSOR_PERFORMANCE_INFORMATION;

extern "C" NTSTATUS NTAPI ZwQuerySystemInformation(
    ULONG SystemInformationClass,
    PVOID SystemInformation,
    ULONG SystemInformationLength,
    PULONG ReturnLength
);

static volatile uint8_t *g_tx = nullptr;
static volatile uint8_t *g_shm = nullptr;
static scmi::Perf g_perf;
static volatile LONG g_stop = 0;
static PETHREAD g_thread = nullptr;

static uint32_t scmi_rd(void *, uint32_t off) {
    uint32_t v = *(volatile uint32_t *)(g_shm + off);
    __asm__ volatile("dmb ld" ::: "memory");
    return v;
}
static void scmi_wr(void *, uint32_t off, uint32_t v) {
    __asm__ volatile("dmb st" ::: "memory");
    *(volatile uint32_t *)(g_shm + off) = v;
}
static void scmi_ring(void *, uint32_t v) {
    __asm__ volatile("dsb sy" ::: "memory");
    *(volatile uint32_t *)(g_tx + scmi::kDoorbell) = v;
    __asm__ volatile("dsb sy" ::: "memory");
}
static uint64_t scmi_now(void *) {
    uint64_t v = 0;
    __asm__ volatile("isb\n\tmrs %0, cntvct_el0" : "=r"(v) :: "memory");
    return v;
}
static void scmi_pause(void *, uint64_t waited) {
    if (waited < 1920) {
        __asm__ volatile("yield" ::: "memory");
    } else {
        LARGE_INTEGER dt;
        dt.QuadPart = -10000LL; // 1ms
        KeDelayExecutionThread(KernelMode, FALSE, &dt);
    }
}
static bool scmi_allowed(void *) {
    return KeGetCurrentIrql() == PASSIVE_LEVEL;
}

static void delay_ms(ULONG ms) {
    LARGE_INTEGER dt;
    dt.QuadPart = -(LONGLONG)ms * 10000LL;
    KeDelayExecutionThread(KernelMode, FALSE, &dt);
}

static void write_log(const char *msg) {
    UNICODE_STRING path;
    RtlInitUnicodeString(&path, L"\\??\\X:\\Op13Cpu\\cpufreq.log");
    OBJECT_ATTRIBUTES oa;
    InitializeObjectAttributes(&oa, &path, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, nullptr, nullptr);
    HANDLE h = nullptr;
    IO_STATUS_BLOCK iosb;
    if (NT_SUCCESS(ZwCreateFile(&h, FILE_APPEND_DATA | SYNCHRONIZE, &oa, &iosb, nullptr,
                                FILE_ATTRIBUTE_NORMAL, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                FILE_OPEN_IF, FILE_SYNCHRONOUS_IO_NONALERT, nullptr, 0))) {
        ULONG len = 0;
        while (msg[len]) ++len;
        ZwWriteFile(h, nullptr, nullptr, nullptr, &iosb, (PVOID)msg, len, nullptr, nullptr);
        ZwClose(h);
    }
}

static void log_probe_status(const scmi::Result &r) {
    char buf[256];
    scmi::Text t = { buf, 0, sizeof(buf) };
    scmi::put(&t, "[Op13CpuFreq] probe=");
    scmi::putUnsigned(&t, (uint64_t)r.error);
    scmi::put(&t, " d0_cnt=");
    scmi::putUnsigned(&t, g_perf.domain[0].count);
    if (g_perf.domain[0].count > 0) {
        scmi::put(&t, " d0_max=");
        scmi::putUnsigned(&t, g_perf.domain[0].levels[g_perf.domain[0].count - 1].khz);
        scmi::put(&t, "kHz");
    }
    scmi::put(&t, " d1_cnt=");
    scmi::putUnsigned(&t, g_perf.domain[1].count);
    if (g_perf.domain[1].count > 0) {
        scmi::put(&t, " d1_max=");
        scmi::putUnsigned(&t, g_perf.domain[1].levels[g_perf.domain[1].count - 1].khz);
        scmi::put(&t, "kHz");
    }
    scmi::put(&t, "\r\n");
    write_log(buf);
}

static void governor_thread(PVOID) {
    PHYSICAL_ADDRESS pa_tx, pa_shm;
    pa_tx.QuadPart = (LONGLONG)scmi::kTxBase;
    pa_shm.QuadPart = (LONGLONG)scmi::kShmemBase;
    g_tx = (volatile uint8_t *)MmMapIoSpace(pa_tx, scmi::kTxBytes, MmNonCached);
    g_shm = (volatile uint8_t *)MmMapIoSpace(pa_shm, scmi::kShmemBytes, MmNonCached);
    if (!g_tx || !g_shm) {
        write_log("[Op13CpuFreq] MmMapIoSpace failed\r\n");
        PsTerminateSystemThread(STATUS_UNSUCCESSFUL);
        return;
    }

    RtlZeroMemory(&g_perf, sizeof(g_perf));
    g_perf.channel.io = { nullptr, scmi_rd, scmi_wr, scmi_ring, scmi_now, scmi_pause, scmi_allowed, 19200000ULL, 30 };
    scmi::Result pr = scmi::probe(&g_perf);
    log_probe_status(pr);
    if (!scmi::ok(pr)) {
        PsTerminateSystemThread(STATUS_SUCCESS);
        return;
    }

    uint32_t cur_lvl[2] = { 0xFFFFFFFFu, 0xFFFFFFFFu };
    uint32_t idle_ticks[2] = { 0, 0 };

    // Start at max for crisp boot/desktop responsiveness
    for (uint32_t d = 0; d < 2; ++d) {
        if (g_perf.domain[d].count > 0) {
            uint32_t top = g_perf.domain[d].count - 1;
            if (scmi::ok(scmi::levelSet(&g_perf, d, top))) {
                cur_lvl[d] = top;
            }
        }
    }

    SYSTEM_PROCESSOR_PERFORMANCE_INFORMATION prev[16];
    SYSTEM_PROCESSOR_PERFORMANCE_INFORMATION curr[16];
    RtlZeroMemory(prev, sizeof(prev));
    ULONG ret_len = 0;
    bool have_prev = NT_SUCCESS(ZwQuerySystemInformation(8, prev, sizeof(prev), &ret_len));

    while (!InterlockedCompareExchange(&g_stop, 0, 0)) {
        delay_ms(200);
        if (InterlockedCompareExchange(&g_stop, 0, 0)) break;

        RtlZeroMemory(curr, sizeof(curr));
        ret_len = 0;
        if (!NT_SUCCESS(ZwQuerySystemInformation(8, curr, sizeof(curr), &ret_len))) {
            continue;
        }
        ULONG ncpu = ret_len / sizeof(SYSTEM_PROCESSOR_PERFORMANCE_INFORMATION);
        if (ncpu > 16) ncpu = 16;
        if (!have_prev) {
            RtlCopyMemory(prev, curr, sizeof(prev));
            have_prev = true;
            continue;
        }

        // Compute max per-core busy percentage for Domain 0 (CPUs 0..5) and Domain 1 (CPUs 6..7)
        uint32_t max_busy[2] = { 0, 0 };
        for (ULONG c = 0; c < ncpu && c < 8; ++c) {
            LONGLONG d_idle = curr[c].IdleTime.QuadPart - prev[c].IdleTime.QuadPart;
            LONGLONG d_kern = curr[c].KernelTime.QuadPart - prev[c].KernelTime.QuadPart;
            LONGLONG d_user = curr[c].UserTime.QuadPart - prev[c].UserTime.QuadPart;
            // In Windows, KernelTime includes IdleTime
            LONGLONG total = d_kern + d_user;
            LONGLONG busy = total - d_idle;
            if (total > 0 && busy >= 0) {
                uint32_t pct = (uint32_t)((busy * 100LL) / total);
                if (pct > 100) pct = 100;
                uint32_t dom = (c < 6) ? 0u : 1u;
                if (pct > max_busy[dom]) max_busy[dom] = pct;
            }
        }
        RtlCopyMemory(prev, curr, sizeof(prev));

        for (uint32_t d = 0; d < 2; ++d) {
            uint32_t cnt = g_perf.domain[d].count;
            if (cnt == 0) continue;
            uint32_t top = cnt - 1;
            uint32_t floor_lvl = (cnt > 4) ? 3u : 0u;
            uint32_t target = cur_lvl[d];
            if (target >= cnt) target = top;

            if (max_busy[d] >= 65) {
                target = top;
                idle_ticks[d] = 0;
            } else if (max_busy[d] >= 40) {
                uint32_t mid_hi = (top * 3) / 4;
                if (mid_hi > target) target = mid_hi;
                idle_ticks[d] = 0;
            } else if (max_busy[d] >= 20) {
                uint32_t mid = top / 2;
                if (mid > target) target = mid;
                idle_ticks[d] = 0;
            } else {
                // Smoothly step down when idle to keep phone cool & save battery
                idle_ticks[d]++;
                if (idle_ticks[d] >= 3 && target > floor_lvl) {
                    target--;
                    idle_ticks[d] = 0;
                }
            }

            if (target != cur_lvl[d]) {
                if (scmi::ok(scmi::levelSet(&g_perf, d, target))) {
                    cur_lvl[d] = target;
                }
            }
        }
    }

    if (g_tx) { MmUnmapIoSpace((PVOID)g_tx, scmi::kTxBytes); g_tx = nullptr; }
    if (g_shm) { MmUnmapIoSpace((PVOID)g_shm, scmi::kShmemBytes); g_shm = nullptr; }
    PsTerminateSystemThread(STATUS_SUCCESS);
}

static void DriverUnload(PDRIVER_OBJECT) {
    InterlockedExchange(&g_stop, 1);
    if (g_thread) {
        KeWaitForSingleObject(g_thread, Executive, KernelMode, FALSE, nullptr);
        ObDereferenceObject(g_thread);
        g_thread = nullptr;
    }
}

extern "C" NTSTATUS DriverEntry(PDRIVER_OBJECT DriverObject, PUNICODE_STRING) {
    DriverObject->DriverUnload = DriverUnload;
    HANDLE hThread = nullptr;
    NTSTATUS st = PsCreateSystemThread(&hThread, THREAD_ALL_ACCESS, nullptr, nullptr, nullptr, governor_thread, nullptr);
    if (NT_SUCCESS(st)) {
        ObReferenceObjectByHandle(hThread, THREAD_ALL_ACCESS, *PsThreadType, KernelMode, (PVOID *)&g_thread, nullptr);
        ZwClose(hThread);
    }
    return STATUS_SUCCESS;
}
