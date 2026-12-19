"""Serve a local script and verify both JS and HTTP cookies on ARM."""
import http.server
import subprocess
import sys
import threading


class Page(http.server.BaseHTTPRequestHandler):
    success = False

    def do_GET(self):
        if self.path == "/":
            self.send_response(200)
            self.send_header("Content-Type", "text/html")
            self.send_header("Set-Cookie", "server=ok; Path=/; HttpOnly")
            self.end_headers()
            self.wfile.write(b"""<!doctype html><title>Cookie test</title><body>
<script>
document.cookie = 'client=ok; Path=/';
document.cookie = 'server=changed; Path=/';
if (navigator.cookieEnabled && document.cookie.indexOf('client=ok') >= 0 &&
        document.cookie.indexOf('server=') < 0) {
    document.write('<img src="/passed">');
}
</script></body>""")
        else:
            if self.path == "/passed":
                cookies = set(self.headers.get("Cookie", "").split("; "))
                Page.success = {"client=ok", "server=ok"} <= cookies
            self.send_response(204)
            self.end_headers()


with http.server.HTTPServer(("127.0.0.1", 0), Page) as server:
    threading.Thread(target=server.serve_forever, daemon=True).start()
    subprocess.run([*sys.argv[1:], f"http://127.0.0.1:{server.server_port}/"],
                   input=b"expect 0\n" * 12 + b"quit\n", check=True, timeout=15)
    if not Page.success:
        sys.exit("Script or cookie round trip failed")
    print("JavaScript and session cookies passed")
