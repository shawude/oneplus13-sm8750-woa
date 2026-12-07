/* SPDX-License-Identifier: GPL-2.0-only */
#include "nx_touch.h"

static NTSTATUS
NxWriteCommand(_In_ NxDeviceContext *Context, _In_ size_t Length)
{
    size_t limit = Context->Identification.max_write_size;
    size_t written;
    NTSTATUS status;

    if (limit == 0u || Length <= limit) {
        return NxBusWrite(Context, Context->TxWire, Length);
    }
    if (limit < 3u) {
        return STATUS_DEVICE_PROTOCOL_ERROR;
    }

    status = NxBusWrite(Context, Context->TxWire, limit);
    written = limit;
    while (NT_SUCCESS(status) && written < Length) {
        size_t count = Length - written;
        if (count >= limit) {
            count = limit - 1u;
        }
        Context->IoScratch[0] = SYNA_CMD_CONTINUE_WRITE;
        RtlCopyMemory(&Context->IoScratch[1], &Context->TxWire[written], count);
        NxDelayMilliseconds(1u);
        status = NxBusWrite(Context, Context->IoScratch, count + 1u);
        written += count;
    }
    return status;
}

static NTSTATUS
NxCopyResponse(_In_ const SynaTcmMessage *Message,
               _Out_writes_bytes_to_opt_(ResponseCapacity, *ResponseLength)
                   uint8_t *Response,
               _In_ size_t ResponseCapacity,
               _Out_opt_ size_t *ResponseLength)
{
    if (ResponseLength != NULL) {
        *ResponseLength = Message->payload_length;
    }
    if (Message->payload_length == 0u || Response == NULL) {
        return STATUS_SUCCESS;
    }
    if (ResponseCapacity < Message->payload_length) {
        return STATUS_BUFFER_TOO_SMALL;
    }
    RtlCopyMemory(Response, Message->payload, Message->payload_length);
    return STATUS_SUCCESS;
}

NTSTATUS
NxIssueCommand(_In_ NxDeviceContext *Context,
               _In_ uint8_t Command,
               _In_reads_bytes_opt_(PayloadLength) const uint8_t *Payload,
               _In_ uint16_t PayloadLength,
               _Out_writes_bytes_to_opt_(ResponseCapacity, *ResponseLength)
                   uint8_t *Response,
               _In_ size_t ResponseCapacity,
               _Out_opt_ size_t *ResponseLength)
{
    size_t wire_length = 0;
    ULONGLONG started;
    NTSTATUS status;
    int result;

    if (ResponseLength != NULL) {
        *ResponseLength = 0u;
    }
    WdfWaitLockAcquire(Context->IoLock, NULL);
    result = SynaTcmBuildCommand(Command, Payload, PayloadLength,
                                 Context->TxWire, sizeof(Context->TxWire),
                                 &wire_length);
    if (result != SYNA_RESULT_OK) {
        WdfWaitLockRelease(Context->IoLock);
        return STATUS_INVALID_PARAMETER;
    }

    NxDiagValue(Context, L"NXLastCommand", Command);
    status = NxWriteCommand(Context, wire_length);
    NxDiagValue(Context, L"NXLastWriteStatus", (ULONG)status);
    if (!NT_SUCCESS(status)) {
        WdfWaitLockRelease(Context->IoLock);
        return status;
    }

    started = KeQueryInterruptTime();
    while (KeQueryInterruptTime() - started <
           NX_TOUCH_COMMAND_TIMEOUT_MS * 10000ull) {
        SynaTcmMessage message;

        NxDelayMilliseconds(10u);
        status = NxReadWireMessage(Context, &message);
        if (!NT_SUCCESS(status)) {
            continue;
        }

        if (message.code >= SYNA_REPORT_IDENTIFY &&
            message.code != SYNA_STATUS_INVALID) {
            NxProcessMessage(Context, &message);
            continue;
        }
        if (message.code == SYNA_STATUS_IDLE ||
            message.code == SYNA_STATUS_BUSY ||
            message.code == SYNA_STATUS_PREVIOUS_COMMAND_PENDING) {
            continue;
        }
        if (message.code != SYNA_STATUS_OK) {
            status = STATUS_IO_DEVICE_ERROR;
            break;
        }

        status = NxCopyResponse(&message, Response, ResponseCapacity,
                                ResponseLength);
        WdfWaitLockRelease(Context->IoLock);
        return status;
    }

    WdfWaitLockRelease(Context->IoLock);
    KdPrintEx((DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL,
        "NxSynaTouch: TCM command 0x%02x failed, status %#lx\n",
        Command, NT_SUCCESS(status) ? STATUS_IO_TIMEOUT : status));
    return NT_SUCCESS(status) ? STATUS_IO_TIMEOUT : status;
}

static NTSTATUS
NxGetControllerInformation(_In_ NxDeviceContext *Context)
{
    uint8_t response[256];
    size_t response_length;
    NTSTATUS status;
    int result;
    SynaTcmMessage startup;

    status = NxReadWireMessage(Context, &startup);
    NxDiagValue(Context, L"NXStartupReadStatus", (ULONG)status);
    if (NT_SUCCESS(status)) { NxDiagValue(Context, L"NXStartupMessage", startup.code); }
    if (NT_SUCCESS(status) && startup.code == SYNA_REPORT_IDENTIFY) {
        result = SynaTcmParseIdentification(startup.payload,
                                            startup.payload_length,
                                            &Context->Identification);
    } else {
        status = NxIssueCommand(Context, SYNA_CMD_IDENTIFY, NULL, 0,
                                response, sizeof(response), &response_length);
        if (!NT_SUCCESS(status)) {
            return status;
        }
        result = SynaTcmParseIdentification(response, response_length,
                                            &Context->Identification);
    }
    if (result != SYNA_RESULT_OK) {
        return STATUS_DEVICE_PROTOCOL_ERROR;
    }
    NxDiagValue(Context, L"NXControllerMode", Context->Identification.mode);
    NxDiagStage(Context, 31u, STATUS_SUCCESS);
    if (Context->Identification.mode != 0x01u) {
        return STATUS_DEVICE_NOT_READY;
    }

    NxDiagStage(Context, 32u, STATUS_SUCCESS);
    status = NxIssueCommand(Context, SYNA_CMD_GET_APPLICATION_INFO,
                            NULL, 0, response, sizeof(response),
                            &response_length);
    if (!NT_SUCCESS(status)) {
        return status;
    }
    result = SynaTcmParseApplicationInfo(response, response_length,
                                         &Context->ApplicationInfo);
    if (result == SYNA_RESULT_OK) {
        NxDiagValue(Context, L"NXMaxX", Context->ApplicationInfo.max_x);
        NxDiagValue(Context, L"NXMaxY", Context->ApplicationInfo.max_y);
        if (response_length >= 44u) {
            NxDiagValue(Context, L"NXImgRows", (ULONG)response[40] | ((ULONG)response[41] << 8));
            NxDiagValue(Context, L"NXImgCols", (ULONG)response[42] | ((ULONG)response[43] << 8));
        }
    }
    return result == SYNA_RESULT_OK
         ? STATUS_SUCCESS : STATUS_DEVICE_PROTOCOL_ERROR;
}

static NTSTATUS
NxConfigureTouchReports(_In_ NxDeviceContext *Context)
{
    static const uint8_t s3910_cfg[] = {
        SYNA_TOUCH_FOREACH_ACTIVE_OBJECT,
            SYNA_TOUCH_OBJECT_N_INDEX, 4,
            SYNA_TOUCH_OBJECT_N_CLASSIFICATION, 4,
            SYNA_TOUCH_OBJECT_N_X_POSITION, 16,
            SYNA_TOUCH_OBJECT_N_Y_POSITION, 16,
            SYNA_TOUCH_OBJECT_N_X_WIDTH, 12,
            SYNA_TOUCH_OBJECT_N_Y_WIDTH, 12,
        SYNA_TOUCH_FOREACH_END,
        SYNA_TOUCH_END
    };
    uint8_t response[SYNA_TCM_MAX_CONFIG_SIZE];
    uint8_t cfg_buf[SYNA_TCM_MAX_CONFIG_SIZE];
    size_t response_length = 0;
    size_t desired_length;
    NTSTATUS status;

    /* Inspect stock HBP report config first */
    status = NxIssueCommand(Context, SYNA_CMD_GET_TOUCH_REPORT_CONFIG,
                            NULL, 0, response, sizeof(response),
                            &response_length);
    if (NT_SUCCESS(status) && response_length >= 4u) {
        ULONG orig0 = (ULONG)response[0] | ((ULONG)response[1] << 8) |
                      ((ULONG)response[2] << 16) | ((ULONG)response[3] << 24);
        NxDiagValue(Context, L"NXOrigCfg0", orig0);
        NxDiagValue(Context, L"NXReportConfigLen", (ULONG)response_length);
    }

    /* Program explicit S3910 active-object touch report config (as in synaptics_tcm_S3910.c) */
    desired_length = Context->ApplicationInfo.max_touch_report_config_size;
    if (desired_length < sizeof(s3910_cfg) || desired_length > sizeof(cfg_buf)) {
        if (NT_SUCCESS(status) && response_length > 0u && response_length <= sizeof(Context->ReportConfig)) {
            RtlCopyMemory(Context->ReportConfig, response, response_length);
            Context->ReportConfigLength = response_length;
            return STATUS_SUCCESS;
        }
        return STATUS_DEVICE_CONFIGURATION_ERROR;
    }
    RtlZeroMemory(cfg_buf, sizeof(cfg_buf));
    RtlCopyMemory(cfg_buf, s3910_cfg, sizeof(s3910_cfg));
    status = NxIssueCommand(Context, SYNA_CMD_SET_TOUCH_REPORT_CONFIG,
                            cfg_buf, (uint16_t)desired_length, NULL, 0, NULL);
    NxDiagValue(Context, L"NXSetCfgStatus", (ULONG)status);
    if (NT_SUCCESS(status)) {
        RtlCopyMemory(Context->ReportConfig, s3910_cfg, sizeof(s3910_cfg));
        Context->ReportConfigLength = sizeof(s3910_cfg);
        return STATUS_SUCCESS;
    }
    if (response_length > 0u && response_length <= sizeof(Context->ReportConfig)) {
        RtlCopyMemory(Context->ReportConfig, response, response_length);
        Context->ReportConfigLength = response_length;
        return STATUS_SUCCESS;
    }
    return status;
}

NTSTATUS
NxControllerStart(_In_ NxDeviceContext *Context)
{
    const uint8_t touch_report_code = SYNA_REPORT_TOUCH;
    NTSTATUS status;

    Context->ControllerReady = FALSE;
    Context->ReportConfigLength = 0u;
    RtlZeroMemory(&Context->Identification, sizeof(Context->Identification));
    NxDelayMilliseconds(200u);
    NxDiagStage(Context, 20u, STATUS_SUCCESS);
    status = NxSetResetPin(Context, FALSE);
    if (!NT_SUCCESS(status)) {
        return status;
    }
    NxDelayMilliseconds(20u);
    status = NxSetResetPin(Context, TRUE);
    if (!NT_SUCCESS(status)) {
        return status;
    }
    NxDelayMilliseconds(200u);

    NxDiagStage(Context, 30u, STATUS_SUCCESS);
    status = NxGetControllerInformation(Context);
    if (!NT_SUCCESS(status)) {
        return status;
    }
    NxDiagStage(Context, 40u, STATUS_SUCCESS);
    status = NxConfigureTouchReports(Context);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    NxDiagStage(Context, 50u, STATUS_SUCCESS);
    /* Official OnePlus 13 S3910 (OnePlusOSS syna_tcm2.c):
     *   DC_CONTROL_LBP_HBP (0x11): 2 = LBP (on-chip REPORT_TOUCH 0x11), 1 = HBP (0x23 raw frame)
     *   DC_DISABLE_DOZE    (0x01): 1 = stay active
     *   DC_DISABLE_HSYNC   (0x05): 1 = free-run scan (no DSI HSYNC dependency)
     */
    {
        const uint8_t dc_no_doze[3]  = { 0x01u, 0x01u, 0x00u };
        const uint8_t dc_no_hsync[3] = { 0x05u, 0x01u, 0x00u };
        const uint8_t dc_no_gest[3]  = { 0x09u, 0x00u, 0x00u };
        const uint8_t dc_lbp_mode[3] = { 0x11u, 0x02u, 0x00u }; /* 2 = LBP (Android on-chip REPORT_TOUCH 0x11) */
        const uint8_t hbp_report_code = 0x23u;
        const uint8_t raw_report_code = 0x13u;
        const uint8_t dc11_id = 0x11u;
        uint8_t rb[4] = { 0 };
        size_t rb_len = 0;
        NTSTATUS st11;

        (void)NxIssueCommand(Context, SYNA_CMD_EXIT_DEEP_SLEEP, NULL, 0, NULL, 0, NULL);
        (void)NxIssueCommand(Context, 0x24u, dc_no_gest, sizeof(dc_no_gest), NULL, 0, NULL);
        (void)NxIssueCommand(Context, 0x24u, dc_no_doze, sizeof(dc_no_doze), NULL, 0, NULL);
        (void)NxIssueCommand(Context, 0x24u, dc_no_hsync, sizeof(dc_no_hsync), NULL, 0, NULL);
        st11 = NxIssueCommand(Context, 0x24u, dc_lbp_mode, sizeof(dc_lbp_mode), NULL, 0, NULL);
        NxDiagValue(Context, L"NXDc11Status", (ULONG)st11);
        if (NT_SUCCESS(NxIssueCommand(Context, 0x23u /* CMD_GET_DYNAMIC_CONFIG */,
                                      &dc11_id, 1u, rb, sizeof(rb), &rb_len)) && rb_len >= 2u) {
            NxDiagValue(Context, L"NXDc11Val", (ULONG)rb[0] | ((ULONG)rb[1] << 8));
        }
        (void)NxIssueCommand(Context, 0x06u /* CMD_DISABLE_REPORT */,
                             &hbp_report_code, sizeof(hbp_report_code),
                             NULL, 0, NULL);
        (void)NxIssueCommand(Context, 0x06u /* CMD_DISABLE_REPORT */,
                             &raw_report_code, sizeof(raw_report_code),
                             NULL, 0, NULL);
    }

    status = NxIssueCommand(Context, SYNA_CMD_ENABLE_REPORT,
                            &touch_report_code, sizeof(touch_report_code),
                            NULL, 0, NULL);
    NxDiagValue(Context, L"NXEnable11Status", (ULONG)status);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    /* Reporting is already enabled. A rejected rezero is nonfatal. */
    (void)NxIssueCommand(Context, SYNA_CMD_REZERO, NULL, 0, NULL, 0, NULL);
    Context->ControllerReady = TRUE;
    return STATUS_SUCCESS;
}

void
NxControllerStop(_In_ NxDeviceContext *Context)
{
    Context->ControllerReady = FALSE;
}

static void
NxProcessRawGrid(_In_ NxDeviceContext *Context,
                 _In_reads_bytes_(Length) const uint8_t *Data,
                 _In_ size_t Length)
{
    const ULONG rows = 17u;
    const ULONG cols = 38u;
    const int32_t enter_thresh = 68;
    const int32_t fast_thresh = 95;
    const int32_t stay_thresh = 42;
    const int32_t centroid_floor = 24;
    static uint32_t s_base_acc[17][38];
    static uint32_t s_base_q8[17][38];
    static int32_t grid[17][38];
    static BOOLEAN s_was_touching = FALSE;
    static ULONG s_down_streak = 0;
    static ULONG s_raw_frames = 0;
    static ULONG s_peak_diff = 0;
    static BOOLEAN s_slot_used[SYNA_TCM_MAX_CONTACTS];
    static uint32_t s_slot_x[SYNA_TCM_MAX_CONTACTS];
    static uint32_t s_slot_y[SYNA_TCM_MAX_CONTACTS];
    SynaTouchFrame frame;
    ULONG r, c;
    int32_t max_val = 0;
    ULONG max_r = 0, max_c = 0;
    int32_t active_thresh;

    if (Length < rows * cols * 2u) {
        return;
    }

    ++s_raw_frames;
    if (s_raw_frames <= 16u) {
        if (s_raw_frames == 1u) {
            uint16_t s0 = (uint16_t)Data[0] | ((uint16_t)Data[1] << 8);
            uint16_t sm = (uint16_t)Data[646] | ((uint16_t)Data[647] << 8);
            RtlZeroMemory(s_base_acc, sizeof(s_base_acc));
            RtlZeroMemory(s_slot_used, sizeof(s_slot_used));
            NxDiagValue(Context, L"NXRawSample0", s0);
            NxDiagValue(Context, L"NXRawSampleMid", sm);
        }
        for (r = 0u; r < rows; ++r) {
            for (c = 0u; c < cols; ++c) {
                size_t off = (r * cols + c) * 2u;
                uint16_t raw = (uint16_t)Data[off] | ((uint16_t)Data[off + 1u] << 8);
                s_base_acc[r][c] += (uint32_t)raw;
                if (s_raw_frames == 16u) {
                    s_base_q8[r][c] = (s_base_acc[r][c] / 16u) << 8;
                }
            }
        }
        return;
    }

    for (r = 0u; r < rows; ++r) {
        for (c = 0u; c < cols; ++c) {
            size_t off = (r * cols + c) * 2u;
            uint16_t raw = (uint16_t)Data[off] | ((uint16_t)Data[off + 1u] << 8);
            int32_t base = (int32_t)(s_base_q8[r][c] >> 8);
            int32_t v = (int32_t)raw - base;
            if (v < 0) { v = -v; }
            if (v > 20000) { v = 0; }
            grid[r][c] = v;
            if (v > max_val) {
                max_val = v;
                max_r = r;
                max_c = c;
            }
        }
    }

    if ((ULONG)max_val > s_peak_diff) {
        s_peak_diff = (ULONG)max_val;
    }
    Context->SharedState.ready = 0x20000000u | ((s_raw_frames & 0xFFFu) << 16) | (s_peak_diff & 0xFFFFu);

    /* Slow adaptive baseline tracking when no finger is near the screen */
    if (!s_was_touching && max_val < stay_thresh && ((s_raw_frames & 1u) == 0u)) {
        for (r = 0u; r < rows; ++r) {
            for (c = 0u; c < cols; ++c) {
                size_t off = (r * cols + c) * 2u;
                uint16_t raw = (uint16_t)Data[off] | ((uint16_t)Data[off + 1u] << 8);
                s_base_q8[r][c] = s_base_q8[r][c] - (s_base_q8[r][c] >> 6) + ((uint32_t)raw << 2);
            }
        }
    }

    active_thresh = s_was_touching ? stay_thresh : enter_thresh;

    RtlZeroMemory(&frame, sizeof(frame));
    for (r = 0u; r < rows && frame.parsed_contacts < SYNA_TCM_MAX_CONTACTS; ++r) {
        for (c = 0u; c < cols && frame.parsed_contacts < SYNA_TCM_MAX_CONTACTS; ++c) {
            int32_t v = grid[r][c];
            int dr, dc;
            BOOLEAN is_peak = TRUE;
            int64_t sw = 0, sr = 0, sc = 0;
            SynaContact *ct;

            if (v < active_thresh) {
                continue;
            }
            for (dr = -1; dr <= 1 && is_peak; ++dr) {
                for (dc = -1; dc <= 1; ++dc) {
                    int nr = (int)r + dr;
                    int nc = (int)c + dc;
                    if ((dr == 0 && dc == 0) || nr < 0 || nr >= (int)rows || nc < 0 || nc >= (int)cols) {
                        continue;
                    }
                    if (grid[nr][nc] > v || (grid[nr][nc] == v && (dr < 0 || (dr == 0 && dc < 0)))) {
                        is_peak = FALSE;
                        break;
                    }
                }
            }
            if (!is_peak) {
                continue;
            }
            for (dr = -1; dr <= 1; ++dr) {
                for (dc = -1; dc <= 1; ++dc) {
                    int nr = (int)r + dr;
                    int nc = (int)c + dc;
                    if (nr < 0 || nr >= (int)rows || nc < 0 || nc >= (int)cols) {
                        continue;
                    }
                    if (grid[nr][nc] > centroid_floor) {
                        int64_t w = (int64_t)(grid[nr][nc] - centroid_floor);
                        sw += w;
                        sr += w * (int64_t)nr;
                        sc += w * (int64_t)nc;
                    }
                }
            }
            if (sw <= 0) {
                continue;
            }
            ct = &frame.contacts[frame.parsed_contacts];
            ct->index = frame.parsed_contacts;
            ct->classification = 1u; /* Finger */
            ct->x = (uint32_t)((sr * 14399LL) / (sw * (int64_t)(rows - 1u)));
            ct->y = (uint32_t)((sc * 31679LL) / (sw * (int64_t)(cols - 1u)));
            if (ct->x > 14399u) { ct->x = 14399u; }
            if (ct->y > 31679u) { ct->y = 31679u; }
            frame.parsed_contacts++;
        }
    }

    /* Stable nearest-neighbor slot tracking for up to 10 simultaneous fingers */
    if (frame.parsed_contacts > 0u) {
        BOOLEAN next_used[SYNA_TCM_MAX_CONTACTS];
        BOOLEAN matched[SYNA_TCM_MAX_CONTACTS];
        ULONG i, s;
        RtlZeroMemory(next_used, sizeof(next_used));
        RtlZeroMemory(matched, sizeof(matched));
        for (i = 0u; i < frame.parsed_contacts; ++i) {
            ULONG best_s = SYNA_TCM_MAX_CONTACTS;
            ULONGLONG best_d2 = 0xFFFFFFFFFFFFFFFFULL;
            for (s = 0u; s < SYNA_TCM_MAX_CONTACTS; ++s) {
                if (!s_slot_used[s] || next_used[s]) continue;
                {
                    int64_t dx = (int64_t)frame.contacts[i].x - (int64_t)s_slot_x[s];
                    int64_t dy = (int64_t)frame.contacts[i].y - (int64_t)s_slot_y[s];
                    ULONGLONG d2 = (ULONGLONG)(dx * dx + dy * dy);
                    /* Max jump per 8ms frame: ~3500 logical units (~350 px) */
                    if (d2 < best_d2 && d2 < (3500ULL * 3500ULL)) {
                        best_d2 = d2;
                        best_s = s;
                    }
                }
            }
            if (best_s < SYNA_TCM_MAX_CONTACTS) {
                frame.contacts[i].index = (uint8_t)best_s;
                next_used[best_s] = TRUE;
                s_slot_x[best_s] = frame.contacts[i].x;
                s_slot_y[best_s] = frame.contacts[i].y;
                matched[i] = TRUE;
            }
        }
        for (i = 0u; i < frame.parsed_contacts; ++i) {
            if (matched[i]) continue;
            for (s = 0u; s < SYNA_TCM_MAX_CONTACTS; ++s) {
                if (!next_used[s]) {
                    frame.contacts[i].index = (uint8_t)s;
                    next_used[s] = TRUE;
                    s_slot_x[s] = frame.contacts[i].x;
                    s_slot_y[s] = frame.contacts[i].y;
                    break;
                }
            }
        }
        RtlCopyMemory(s_slot_used, next_used, sizeof(s_slot_used));
    } else {
        RtlZeroMemory(s_slot_used, sizeof(s_slot_used));
    }

    frame.active_objects = frame.parsed_contacts;
    if ((s_raw_frames & 0xFu) == 1u) {
        NxDiagValue(Context, L"NXRawFrames", s_raw_frames);
        NxDiagValue(Context, L"NXRawMaxDiff", (ULONG)max_val);
        NxDiagValue(Context, L"NXRawPeakDiff", s_peak_diff);
        NxDiagValue(Context, L"NXRawMaxRC", (max_r << 8) | max_c);
    }
    if (frame.parsed_contacts > 0u) {
        ++s_down_streak;
        if (s_was_touching || max_val >= fast_thresh || s_down_streak >= 2u) {
            NTSTATUS st = NxVhfSubmitFrame(Context, &frame);
            s_was_touching = TRUE;
            if ((s_raw_frames & 0x7u) == 1u) {
                NxDiagValue(Context, L"NXLastContacts", frame.parsed_contacts);
                NxDiagValue(Context, L"NXLastX0", frame.contacts[0].x);
                NxDiagValue(Context, L"NXLastY0", frame.contacts[0].y);
                NxDiagValue(Context, L"NXLastHidStatus", (ULONG)st);
            }
        }
    } else {
        s_down_streak = 0u;
        if (s_was_touching) {
            (void)NxVhfSubmitRelease(Context);
            s_was_touching = FALSE;
        }
    }
}

void
NxProcessMessage(_In_ NxDeviceContext *Context,
                 _In_ const SynaTcmMessage *Message)
{
    static ULONG s_cnt11 = 0;
    static ULONG s_cnt12 = 0;
    static ULONG s_cnt13 = 0;
    static ULONG s_cnt23 = 0;
    SynaTouchFrame frame;
    int result;

    switch (Message->code) {
    case 0x11u: ++s_cnt11; break;
    case 0x12u: ++s_cnt12; break;
    case 0x13u: ++s_cnt13; break;
    case 0x23u: ++s_cnt23; break;
    default: break;
    }
    if (((s_cnt11 + s_cnt12 + s_cnt13 + s_cnt23) & 0x3Fu) == 1u) {
        NxDiagValue(Context, L"NXCnt11", s_cnt11);
        NxDiagValue(Context, L"NXCnt12", s_cnt12);
        NxDiagValue(Context, L"NXCnt13", s_cnt13);
        NxDiagValue(Context, L"NXCnt23", s_cnt23);
    }

    if (Message->code == SYNA_REPORT_IDENTIFY &&
        Message->payload_length >= 24u) {
        (void)SynaTcmParseIdentification(Message->payload,
                                         Message->payload_length,
                                         &Context->Identification);
        return;
    }
    if (Message->code == 0x13u && Context->ControllerReady && Message->payload_length >= 1292u) {
        NxProcessRawGrid(Context, Message->payload, Message->payload_length);
        return;
    }
    if (Message->code == 0x23u && Context->ControllerReady && Message->payload_length >= 32u) {
        static int32_t s_base_acc[1024];
        static int16_t s_base[1024];
        static ULONG s_hbp_frames = 0;
        static ULONG s_peak_abs = 0;
        static ULONG s_peak_off = 0;
        static ULONG s_peak_sign = 0;
        static ULONG s_min_hit_off = 0xFFFFu;
        static ULONG s_max_hit_off = 0u;
        const uint8_t *p = Message->payload;
        ULONG words = (ULONG)(Message->payload_length / 2u);
        ULONG k;
        if (words > 1024u) {
            words = 1024u;
        }
        ++s_hbp_frames;
        if (s_hbp_frames <= 16u) {
            if (s_hbp_frames == 1u) {
                RtlZeroMemory(s_base_acc, sizeof(s_base_acc));
                NxDiagValue(Context, L"NXHbpHdr0", (ULONG)p[0] | ((ULONG)p[1] << 8) | ((ULONG)p[2] << 16) | ((ULONG)p[3] << 24));
                NxDiagValue(Context, L"NXHbpHdr1", (ULONG)p[4] | ((ULONG)p[5] << 8) | ((ULONG)p[6] << 16) | ((ULONG)p[7] << 24));
                NxDiagValue(Context, L"NXHbpHdr2", (ULONG)p[8] | ((ULONG)p[9] << 8) | ((ULONG)p[10] << 16) | ((ULONG)p[11] << 24));
                NxDiagValue(Context, L"NXHbpHdr3", (ULONG)p[12] | ((ULONG)p[13] << 8) | ((ULONG)p[14] << 16) | ((ULONG)p[15] << 24));
            }
            for (k = 0u; k < words; ++k) {
                int16_t v = (int16_t)((uint16_t)p[k * 2u] | ((uint16_t)p[k * 2u + 1u] << 8));
                s_base_acc[k] += (int32_t)v;
                if (s_hbp_frames == 16u) {
                    s_base[k] = (int16_t)(s_base_acc[k] / 16);
                }
            }
            return;
        }
        {
            ULONG best_abs = 0u;
            ULONG best_off = 0u;
            int32_t best_d = 0;
            /* Skip first 16 bytes (header/frame counter) when scanning matrix deltas */
            for (k = 8u; k < words; ++k) {
                int16_t v = (int16_t)((uint16_t)p[k * 2u] | ((uint16_t)p[k * 2u + 1u] << 8));
                int32_t d = (int32_t)v - (int32_t)s_base[k];
                ULONG ad = (d < 0) ? (ULONG)(-d) : (ULONG)d;
                if (ad > best_abs) {
                    best_abs = ad;
                    best_off = k * 2u;
                    best_d = d;
                }
                if (ad > 120u) {
                    if (k * 2u < s_min_hit_off) { s_min_hit_off = k * 2u; }
                    if (k * 2u > s_max_hit_off) { s_max_hit_off = k * 2u; }
                }
            }
            if (best_abs > s_peak_abs) {
                s_peak_abs = best_abs;
                s_peak_off = best_off;
                s_peak_sign = (best_d >= 0) ? 1u : 0u;
            }
            if ((s_hbp_frames & 0xFu) == 1u) {
                NxDiagValue(Context, L"NXHbpFrames", s_hbp_frames);
                NxDiagValue(Context, L"NXHbpLiveDiff", best_abs);
                NxDiagValue(Context, L"NXHbpLiveOff", best_off);
                NxDiagValue(Context, L"NXHbpPeakDiff", s_peak_abs);
                NxDiagValue(Context, L"NXHbpPeakOff", s_peak_off);
                NxDiagValue(Context, L"NXHbpPeakSign", s_peak_sign);
                NxDiagValue(Context, L"NXHbpMinOff", s_min_hit_off);
                NxDiagValue(Context, L"NXHbpMaxOff", s_max_hit_off);
            }
        }
        return;
    }
    if (!Context->ControllerReady || Message->code != SYNA_REPORT_TOUCH ||
        Context->ReportConfigLength == 0u) {
        return;
    }

    static ULONG s_msg_cnt = 0;
    ++s_msg_cnt;
    if ((s_msg_cnt & 0xFu) == 1u) {
        NxDiagValue(Context, L"NXLastMsgCode", Message->code);
        NxDiagValue(Context, L"NXLastMsgLen", (ULONG)Message->payload_length);
    }

    if (!Context->DiagFirstReport) {
        Context->DiagFirstReport = TRUE;
        NxDiagValue(Context, L"NXFirstTouchBytes", Message->payload_length);
        if (Message->payload_length >= 16u) {
            NxDiagValue(Context, L"NX11D0", (ULONG)Message->payload[0] | ((ULONG)Message->payload[1] << 8) | ((ULONG)Message->payload[2] << 16) | ((ULONG)Message->payload[3] << 24));
            NxDiagValue(Context, L"NX11D1", (ULONG)Message->payload[4] | ((ULONG)Message->payload[5] << 8) | ((ULONG)Message->payload[6] << 16) | ((ULONG)Message->payload[7] << 24));
            NxDiagValue(Context, L"NX11D2", (ULONG)Message->payload[8] | ((ULONG)Message->payload[9] << 8) | ((ULONG)Message->payload[10] << 16) | ((ULONG)Message->payload[11] << 24));
            NxDiagValue(Context, L"NX11D3", (ULONG)Message->payload[12] | ((ULONG)Message->payload[13] << 8) | ((ULONG)Message->payload[14] << 16) | ((ULONG)Message->payload[15] << 24));
        }
        if (Context->ReportConfigLength >= 16u) {
            NxDiagValue(Context, L"NXCfgW0", (ULONG)Context->ReportConfig[0] | ((ULONG)Context->ReportConfig[1] << 8) | ((ULONG)Context->ReportConfig[2] << 16) | ((ULONG)Context->ReportConfig[3] << 24));
            NxDiagValue(Context, L"NXCfgW1", (ULONG)Context->ReportConfig[4] | ((ULONG)Context->ReportConfig[5] << 8) | ((ULONG)Context->ReportConfig[6] << 16) | ((ULONG)Context->ReportConfig[7] << 24));
            NxDiagValue(Context, L"NXCfgW2", (ULONG)Context->ReportConfig[8] | ((ULONG)Context->ReportConfig[9] << 8) | ((ULONG)Context->ReportConfig[10] << 16) | ((ULONG)Context->ReportConfig[11] << 24));
            NxDiagValue(Context, L"NXCfgW3", (ULONG)Context->ReportConfig[12] | ((ULONG)Context->ReportConfig[13] << 8) | ((ULONG)Context->ReportConfig[14] << 16) | ((ULONG)Context->ReportConfig[15] << 24));
        }
    }
    result = SynaTcmParseTouchReport(Context->ReportConfig,
                                     Context->ReportConfigLength,
                                     Message->payload,
                                     Message->payload_length,
                                     SYNA_TCM_MAX_CONTACTS,
                                     &frame);
    if ((s_msg_cnt & 0xFu) == 1u || result != SYNA_RESULT_OK) {
        NxDiagValue(Context, L"NXLastParseRes", (ULONG)result);
    }
    if (result == SYNA_RESULT_OK) {
        NTSTATUS submit_status = NxVhfSubmitFrame(Context, &frame);
        Context->SharedState.ready = 0x30000000u | ((s_msg_cnt & 0xFFFu) << 16) | ((ULONG)frame.parsed_contacts << 8) | (ULONG)(submit_status & 0xFFu);
        if ((s_msg_cnt & 0xFu) == 1u) {
            NxDiagValue(Context, L"NXLastContacts", frame.parsed_contacts);
            NxDiagValue(Context, L"NXLastActive", frame.active_objects);
            if (frame.parsed_contacts > 0u) {
                NxDiagValue(Context, L"NXLastCls0", frame.contacts[0].classification);
                NxDiagValue(Context, L"NXLastX0", frame.contacts[0].x);
                NxDiagValue(Context, L"NXLastY0", frame.contacts[0].y);
            }
            NxDiagValue(Context, L"NXLastHidStatus", (ULONG)submit_status);
        }
        if (!Context->DiagFirstSubmit) {
            Context->DiagFirstSubmit = TRUE;
            NxDiagValue(Context, L"NXFirstHidStatus", (ULONG)submit_status);
        }
    }
}
