"""A package download from a host whose root the system list lacks, tried again with the fallback roots."""

import ssl
import subprocess
import sys
import tempfile
import threading
from http.server import BaseHTTPRequestHandler, HTTPServer
from pathlib import Path

from mqtt_tls_fixture import make_certs


class Package(BaseHTTPRequestHandler):
    def do_GET(self):
        self.send_response(200)
        self.send_header("Content-Length", "7")
        self.end_headers()
        self.wfile.write(b"package")

    def log_message(self, *_args):
        pass


class Server(HTTPServer):
    def handle_error(self, *_args):  # a client refusing the certificate is expected
        pass


def main():
    probe, openssl = sys.argv[1:3]
    if not openssl:  # CMake passes an empty path when openssl is not installed
        print("skipped: openssl is not installed")
        raise SystemExit(77)
    with tempfile.TemporaryDirectory(prefix="nativetv-package-tls-") as temporary:
        cert, key, trusted, wrong = make_certs(Path(temporary), openssl)
        context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        context.minimum_version = ssl.TLSVersion.TLSv1_2
        context.load_cert_chain(str(cert), str(key))
        server = Server(("127.0.0.1", 0), Package)
        server.socket = context.wrap_socket(server.socket, server_side=True)
        threading.Thread(target=server.serve_forever, daemon=True).start()
        url = "https://127.0.0.1:%d/package" % server.server_port

        def fetch(roots):
            return subprocess.run([probe, url, roots], capture_output=True, text=True, timeout=20)

        for roots, expected in ((str(trusted), 0), (str(wrong), 1), ("", 1)):
            result = fetch(roots)
            if result.returncode != expected:
                raise AssertionError("roots %r: %d %s" % (roots, result.returncode, result.stderr))
        server.shutdown()
    print("fallback root checks passed")


if __name__ == "__main__":
    main()
