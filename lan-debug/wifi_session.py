"""OnePlus 13 WinPE test: only serve the Wi-Fi kit on the direct Ethernet link."""
import argparse
import datetime
import http.server
import ipaddress
import os
from pathlib import Path
import re
import shutil
import time
from urllib.parse import urlsplit

ROOT = Path(__file__).resolve().parent
HOST = "169.254.189.90"
PORT = 8899
# Serve only the matching version. Keep the old shortcut URL so an
# existing LanRun PE still works, but never fall back to an older binary.
ROUTES = {"/run.cmd":"run-Q5.cmd", "/run-Q5.cmd":"run-Q5.cmd", "/Q5.exe":"Q5.exe"}
ALLOWED = set(ROUTES)
MAX_REPORT = 2 * 1024 * 1024


def report_summary(body):
    lines = body.replace(b"\0", b"").decode("utf-8", "replace").splitlines()
    keep = re.compile(r"^===|^State:|^Visible BSS|htt_probe|probe[ABC]\(|^FAILED|^ERROR|^DRIVER:|^BUNDLE:|^SYS_FILE:|^QUEUES:|^DETAIL:|^stuck: (ce[34] src |wmi credits )|^wmi command |^FILE:|^RESULT:|^AIDA:|^OP13:|^fw_diag|^htt_(cfg|sel|sample)|^rx_fill")
    return "\n".join(line[:240] for line in lines if keep.search(line))[:3000]


class Handler(http.server.BaseHTTPRequestHandler):
    def setup(self):
        super().setup()
        self.connection.settimeout(15)

    def do_GET(self):
        key = urlsplit(self.path).path
        if key == "/op13-ready":
            reply = b"OP13-WIFI/1\n"
            self.send_response(200)
            self.send_header("Cache-Control", "no-store")
            self.send_header("Content-Type", "text/plain")
            self.send_header("Content-Length", str(len(reply)))
            self.end_headers()
            if self.command == "GET":
                self.wfile.write(reply)
            return
        if key not in self.server.allowed:
            self.send_error(404)
            return
        path = self.server.root / ROUTES[key]
        if path.resolve()!=path or path.is_symlink() or not path.is_file():
            self.send_error(404)
            return
        with path.open("rb") as stream:
            self.send_response(200)
            self.send_header("Content-Type", "application/octet-stream")
            self.send_header("Cache-Control", "no-store")
            self.send_header("Content-Length", str(os.fstat(stream.fileno()).st_size))
            self.end_headers()
            if self.command == "GET":
                shutil.copyfileobj(stream, self.wfile)

    do_HEAD = do_GET

    def do_POST(self):
        if self.path != "/report":
            self.send_error(404)
            return
        try:
            count = int(self.headers.get("Content-Length", "0"))
        except ValueError:
            count = 0
        if not 0 < count <= MAX_REPORT:
            self.send_error(413)
            return
        body = self.rfile.read(count)
        if len(body) != count or not body.startswith(b"=== OP13 Wi-Fi /"):
            self.send_error(400)
            return
        folder = self.server.root / "reports"
        folder.mkdir(exist_ok=True)
        stamp = datetime.datetime.now().strftime("%Y%m%d-%H%M%S-%f")
        saved = folder / (stamp + ".bin")
        partial = folder / (stamp + ".part")
        with partial.open("xb") as f:
            f.write(body)
        partial.replace(saved)
        staging = folder / (stamp + ".tmp")
        staging.write_bytes(body)
        staging.replace(self.server.root / "last_report.txt")
        print(f"\nRECEIVED {saved.name} ({count} bytes)", flush=True)
        print(report_summary(body).encode("ascii", "backslashreplace").decode(), flush=True)
        self.send_response(200)
        self.send_header("Content-Length", "3")
        self.end_headers()
        self.wfile.write(b"OK\n")


class WifiSession(http.server.ThreadingHTTPServer):
    def __init__(self, address, root=ROOT):
        self.root = root.resolve()
        self.allowed = ALLOWED.copy()
        super().__init__(address, Handler)

    def verify_request(self, request, client_address):
        ip = ipaddress.ip_address(client_address[0])
        return ip.is_link_local or (ip.is_loopback and self.server_address[0] == "127.0.0.1")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--minutes", type=int, default=90)
    args = parser.parse_args()
    end = time.monotonic() + 60 * args.minutes
    print(f"Waiting for Ethernet {HOST}:{PORT}", flush=True)
    while time.monotonic() < end and not (ROOT / ".stop-wifi-session").exists():
        try:
            server = WifiSession((HOST, PORT))
        except OSError as exc:
            if getattr(exc, "winerror", 0) != 10049:
                raise
            time.sleep(1)
            continue
        with server:
            print("Ready for LanRun.cmd", flush=True)
            server.timeout = 1
            while time.monotonic() < end and not (ROOT / ".stop-wifi-session").exists():
                server.handle_request()
        return


if __name__ == "__main__":
    main()
