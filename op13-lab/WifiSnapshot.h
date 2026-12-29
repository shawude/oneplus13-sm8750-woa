#pragma once
// Q5 keeps the Q4 wire format and path so the same C8 receiver works.
// PE-local numeric handoff. No SSIDs, device identifiers or arbitrary text.
static const WCHAR wifiSnapshotPath[]=L"X:\\OP13-Q4.dat";
struct WifiSnapshot {
    DWORD magic;
    DWORD source;       // 0 absent, 1 started by this app, 2 pre-existing, 3 staged
    DWORD state;        // 0 pending, 1 completed, 2 error, 3 incomplete, 4 aborted
    DWORD win32;
    DWORD stage, scans;
    LONG count, error;
};
static_assert(sizeof(WifiSnapshot)==32);
static constexpr DWORD wifiSnapshotMagic=0x34465157;
static bool snapshotValid(const WifiSnapshot &s){
    return s.magic==wifiSnapshotMagic && s.source<=3 && s.state<=4 &&
           s.stage<=32 && s.scans<=100000 && s.count>=-1 && s.count<=65535 &&
           (s.state!=1 || (s.stage>=6 && s.scans && s.count>=0 && !s.error && !s.win32));
}
