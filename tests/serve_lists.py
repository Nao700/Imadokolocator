"""Serves the lists in tests/fixtures on 127.0.0.1:8765 as the real servers do: SOTA compressed, POTA not."""
import gzip
import http.server
import pathlib

FIXTURES = pathlib.Path(__file__).parent / "fixtures"


class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        body = (FIXTURES / f"{self.path[1:5]}_sample.csv").read_bytes()
        self.send_response(200)
        if self.path == "/sota" and "gzip" in self.headers.get("Accept-Encoding", ""):
            body = gzip.compress(body)
            self.send_header("Content-Encoding", "gzip")
            print("compressed", flush=True)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)


http.server.ThreadingHTTPServer(("127.0.0.1", 8765), Handler).serve_forever()
