// SPDX-License-Identifier: BSD-2-Clause
#pragma once
#define OP13_SESSION_KEY L"SYSTEM\\CurrentControlSet\\Control\\USBFN\\OP13Session7"
#define OP13_SESSION_MAGIC 0x37504f44u
#define OP13_LEASE_MS 120000ull
enum {
    SignalIdle=1, SignalNoResource, SignalUnsupported, SignalWrongRole,
    SignalWaitRun, SignalActive, SignalReadback, SignalRestored,
    SignalRestoreError, SignalExpired, SignalChanged, SignalPowerDown
};
