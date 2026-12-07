import http.server, pathlib, datetime

ROOT = pathlib.Path(r"D:\op13-woa\lan-debug")

class H(http.server.SimpleHTTPRequestHandler):
    def __init__(self, *a, **kw):
        super().__init__(*a, directory=str(ROOT), **kw)
    def do_POST(self):
        n = int(self.headers.get("Content-Length", "0"))
        body = self.rfile.read(n)
        out = ROOT / "last_report.txt"
        out.write_bytes(body)
        print(f"\n=== REPORT RECEIVED ({len(body)} bytes at {datetime.datetime.now()}) ===", flush=True)
        print(body.decode("utf-8", "replace"), flush=True)
        self.send_response(200)
        self.end_headers()
        self.wfile.write(b"OK\n")

http.server.ThreadingHTTPServer(("0.0.0.0", 8899), H).serve_forever()
