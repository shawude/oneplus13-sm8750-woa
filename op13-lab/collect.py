"""Import reports (not executables) from an OP13 USB stick; leave the stick untouched."""
from pathlib import Path
import argparse
import hashlib
import os
import re
import string
import ctypes

LAB = Path(__file__).resolve().parent
LAN = LAB.parent / "lan-debug"
NAME = re.compile(r"\d{8}-\d{6}-\d{3}-[a-f0-9]{8}\.txt", re.I)
PROBE = re.compile(r"htt_probe ([\w]+): rc=(-?\d+) cr=(-?\d+) hp=(\d+) tp=(\d+)")
SAMPLE = re.compile(r"htt_sample ring=(\d+) sel=([01]) ce=(\d+) hp=(\d+) tp=(\d+) initial=(\d+) early=(\d+) cr=(-?\d+)")
HEADER = b"=== OP13 Wi-Fi /"
LIMIT = 270000


def summary(body):
    lines = body.rstrip(b"\0").decode("utf-8", "replace").splitlines()
    last_ok = None
    first_bad = None
    last_htt = None
    first_htt = None
    late_ack = 0
    scan_logged = False
    status_error = False
    vdev_failed = aborted = False
    last_stat = None
    for line in lines:
        if line.startswith("State:") and "Err: -" in line:
            status_error=True
        if line.startswith("[wifi] stat stage="):
            last_stat=line
        if line.startswith(("wifi: scan request failed","[wifi] stat stage=6 ")) or (
                line.startswith("wifi: scan ") and " finished" in line):
            scan_logged=True
        if line.startswith(("failed to create WMI vdev","failed to submit WMI_VDEV_CREATE_CMDID",
                            "wmi command 20481 timeout")):
            vdev_failed=True
        if line.startswith("wifi: scan ") and " finished" in line:
            aborted="(aborted)" in line
        sample = SAMPLE.search(line)
        if sample:
            ring,sel,ce,hp,tp,initial,early,cr = map(int, sample.groups())
            label = f"CE{ce} {'filter' if sel else 'setup'} {ring}"
            if hp == tp:
                if not first_htt:
                    last_htt = label
                if early != hp:
                    late_ack += 1
            elif not first_htt:
                first_htt = f"{label} (hp={hp} tp={tp} WMI_credit={cr})"
        m = PROBE.search(line)
        if m:
            tag = m[1]
            rc, credits, hp, tp = map(int, m.groups()[1:])
            if not rc and hp == tp and not first_bad:
                last_ok = tag
            if (rc or hp != tp) and not first_bad:
                first_bad = f"{tag} (rc={rc} credit={credits} hp={hp} tp={tp})"
        if line.startswith(("RESULT:", "DRIVER:", "BUNDLE:", "SYS_FILE:", "QUEUES:", "DETAIL:", "State:", "Channels:", "Visible BSS count:",
                            "htt_sample ", "htt_sel ", "rx_fill ", "[wifi] lab ", "[wifi] stage4_scan",
                            "[wifi] scan_done", "wifi: scan request failed", "stuck: wmi credits",
                            "probeA(", "probeB(", "probeC(", "htt_probe ", "htt_cfg ",
                            "stuck: ce3 src", "stuck: ce4 src", "failed to submit WMI", "failed to create WMI vdev",
                            "[wifi] diag", "[wifi] nw_wifi_start", "wmi command ")):
            yield "".join(c for c in line if 32<=ord(c)<127)[:240]
    if last_stat:
        yield "".join(c for c in last_stat if 32<=ord(c)<127)[:240]
    if vdev_failed:
        yield "WMI vdev creation failed. The scan callback alone does not establish a completed scan."
    if aborted:
        yield "Firmware aborted the scan. A zero count cannot be interpreted as no networks."
    if last_ok:
        yield "Last matched CE3 sample: " + last_ok
    if first_bad:
        yield "First mismatch (not proof of a firmware crash): " + first_bad
    if last_htt:
        yield "Last matched HTT sample before any lag: " + last_htt
    if first_htt:
        yield "First delayed HTT progress (compare to final CE state): " + first_htt
    if late_ack:
        yield f"{late_ack} HTT sample(s) caught up after 20 ms."
    if status_error and not scan_logged:
        yield "WARNING: status error with no matching scan log yet. Read the running driver again."


def read_only(path):
    report = path.resolve(strict=True)
    if report.parent != path.parent.resolve(strict=True) or not report.is_file():
        raise ValueError("Check report path")
    with report.open("rb") as f:
        body = f.read(LIMIT + 1)
    if len(body) > LIMIT:
        raise ValueError("Oversize report")
    return body


def copy_report(path):
    if not NAME.fullmatch(path.name):
        return None
    body = read_only(path)
    if not body.startswith(HEADER) or b"RESULT:" not in body[:512]:
        return None
    out=LAN / "reports"
    out.mkdir(exist_ok=True)
    sha=hashlib.sha256(body).hexdigest()
    target=out / f"usb-{path.stem}-{sha[:12]}.txt"
    if target.exists():
        if target.read_bytes() != body:
            raise ValueError("Existing report changed")
        return None
    with target.open("xb") as f:
        f.write(body)
    if hashlib.sha256(target.read_bytes()).hexdigest()!=sha:
        raise OSError("Read-back failed")
    print("Saved", target.name)
    print("\n".join(summary(body)))
    return target


def drives():
    if os.name == "nt":
        for c in string.ascii_uppercase:
            root = c + ":\\"
            if ctypes.windll.kernel32.GetDriveTypeW(root) == 2:
                yield Path(root) / "OP13" / "OP13-Reports"


def main():
    parser=argparse.ArgumentParser()
    parser.add_argument("--read", type=Path, help="Summarize a report locally without importing")
    args=parser.parse_args()
    if args.read:
        print("\n".join(summary(read_only(args.read))))
        return
    imported=[]
    for folder in drives():
        if not folder.is_dir():
            continue
        for f in sorted(folder.glob("*.txt"), key=lambda p: p.stat().st_mtime):
            p=copy_report(f)
            if p:
                imported.append(p)
    if not imported:
        print("No new OP13 reports on a removable drive.")
    else:
        print(f"{len(imported)} new report(s) saved. Last: {imported[-1]}")


if __name__=="__main__":
    main()

