"""Windows-only local TLS smoke. No external network or production credentials."""
import http.server
import hashlib
import time
from pathlib import Path
import ssl
import subprocess
import sys
import tempfile
import threading

exe = Path(sys.argv[1]).resolve()
openssl = sys.argv[2]
seen = []
large = b'x' * (5 * 1024 * 1024)
large_hash = hashlib.sha256(large).hexdigest()
tiny_hash = hashlib.sha256(b'abc').hexdigest()
class Handler(http.server.BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def reply(self, status, body=b"{}", headers=()):
        self.send_response(status)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        for key, value in headers:
            self.send_header(key, value)
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        seen.append(self.path)
        if self.path.startswith("/binary"):
            assert self.headers.get("Authorization") == "Bearer fixture.token"
            assert self.headers.get("Accept") == "application/octet-stream"
            assert self.headers.get("Accept-Encoding") == "identity"
            data = large if self.path in ("/binary", "/binary-slow") else b"abc"
            digest = large_hash if data is large else tiny_hash
            if self.path == "/binary-wrong-bytes":
                data = b"xyz"
            if self.path == "/binary-wrong-hash":
                digest = "0" * 64
            self.send_response(200)
            self.send_header("Content-Type", "application/json" if self.path == "/binary-type" else "application/octet-stream")
            self.send_header("Content-Length", str(len(data) + (1 if self.path == "/binary-wrong-size" else 0)))
            if self.path != "/binary-no-hash":
                self.send_header("X-Content-SHA256", digest)
            if self.path == "/binary-duplicate":
                self.send_header("X-Content-SHA256", digest)
            if self.path == "/binary-encoded":
                self.send_header("Content-Encoding", "gzip")
            self.end_headers()
            try:
                if self.path == "/binary-short":
                    self.wfile.write(data[:1])
                elif self.path == "/binary-slow":
                    self.wfile.write(data[:65536])
                    self.wfile.flush()
                    time.sleep(1.5)
                    self.wfile.write(data[65536:])
                else:
                    self.wfile.write(data)
            except (OSError, ssl.SSLError):
                pass  # Client deliberately rejects or cancels the response.
        elif self.path == "/ok":
            self.reply(200 if self.headers.get("Authorization") == "Bearer fixture.token" else 403)
        elif self.path == "/redirect":
            self.reply(302, headers=[("Location", "/must-not-follow")])
        elif self.path == "/large":
            self.reply(200, b"x" * 1000)
        elif self.path == "/encoded":
            self.reply(200, headers=[("Content-Encoding", "gzip")])
        else:
            self.reply(403)

    def do_PUT(self):
        seen.append(self.path)
        body = self.rfile.read(int(self.headers["Content-Length"]))
        assert self.headers.get("Authorization") == "Bearer fixture.token"
        if self.path in ("/replay", "/replay-redirect"):
            assert self.headers.get("Content-Type") == "application/octet-stream"
            assert self.headers.get("Accept") == "application/json"
            assert self.headers.get("Accept-Encoding") == "identity"
            assert not self.headers.get("Transfer-Encoding")
            assert not self.headers.get("Content-Encoding")
            expected = bytearray(large)
            expected[0] = expected[65536] = 0
            assert body == (expected if self.path == "/replay" else b"abc")
            assert self.headers.get("X-Content-SHA256") == hashlib.sha256(body).hexdigest()
            if self.path == "/replay":
                self.reply(202)
            else:
                self.reply(307, headers=[("Location", "/must-not-follow")])
            return
        assert self.headers.get("Content-Type") == "application/json"
        assert self.headers.get("Accept") == "application/json"
        assert self.headers.get("Accept-Encoding") == "identity"
        assert body == b'{"revisionId":"10000000-0000-0000-0000-000000000001","ratePercent":125,"modFlags":32}'
        if self.path == "/redirect":
            self.reply(307, headers=[("Location", "/must-not-follow")])
        elif self.path == "/attempt":
            self.reply(201 if seen.count("/attempt") == 1 else 200)
        else:
            self.reply(400)

    def do_POST(self):
        seen.append(self.path)
        body = self.rfile.read(int(self.headers["Content-Length"]))
        self.reply(200 if self.path == "/form" and body == b"code=a%2Bb%26c" and
                   self.headers.get("Content-Type") == "application/x-www-form-urlencoded" and
                   not self.headers.get("Authorization") else 400)

def run(*args):
    return subprocess.run(args, check=True, capture_output=True, text=True, timeout=30).stdout

with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp)
    servers = []
    threads = []
    fingerprint = None
    try:
        for label in ("trusted", "untrusted"):
            cert, key = root / (label + ".crt"), root / (label + ".key")
            run(openssl, "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-days", "1",
                "-subj", "/CN=LOCUS local transport " + label,
                "-addext", "subjectAltName=IP:127.0.0.1",
                "-addext", "basicConstraints=critical,CA:TRUE",
                "-keyout", str(key), "-out", str(cert))
            if label == "trusted":
                fingerprint = run(openssl, "x509", "-in", str(cert), "-noout",
                                  "-fingerprint", "-sha1").strip().split("=")[1].replace(":", "")
                # The disposable hosted runner is elevated. CurrentUser Root
                # can trigger an interactive trust confirmation; use the
                # machine store and remove this exact generated root in finally.
                run("certutil", "-f", "-addstore", "Root", str(cert))
            server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
            ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
            ctx.minimum_version = ssl.TLSVersion.TLSv1_2
            ctx.load_cert_chain(cert, key)
            server.socket = ctx.wrap_socket(server.socket, server_side=True)
            servers.append(server)
            thread = threading.Thread(target=server.serve_forever, daemon=True)
            thread.start()
            threads.append(thread)
        destination = root / "maps"
        destination.mkdir()
        subprocess.run([str(exe), *[f"https://127.0.0.1:{s.server_port}" for s in servers],
                        str(destination), large_hash], check=True, timeout=90)
        assert seen == ["/ok", "/form", "/attempt", "/attempt", "/redirect", "/replay", "/replay-redirect", "/replay", "/redirect", "/large", "/encoded", "/denied",
                        "/binary", "/binary", "/binary-wrong-bytes", "/binary-wrong-hash",
                        "/binary-wrong-size", "/binary-no-hash", "/binary-duplicate", "/binary-encoded",
                        "/binary-type", "/redirect", "/denied", "/binary-short", "/binary-slow"], seen
        assert list(destination.iterdir()) == [destination / "Проверено.locuspack"]
        assert (destination / "Проверено.locuspack").read_bytes() == large
    finally:
        for server in servers:
            server.shutdown()
            server.server_close()
        for thread in threads:
            thread.join(timeout=5)
        if fingerprint:
            run("certutil", "-f", "-delstore", "Root", fingerprint)
print("WinHTTP TLS, redirect, bounded responses and verified streaming downloads and uploads passed.")
