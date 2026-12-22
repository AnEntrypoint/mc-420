import http.server
import os
import socketserver
import sys

root, port_file, failures = sys.argv[1], sys.argv[2], int(sys.argv[3])
served = {"requests": 0}


class Flaky(http.server.SimpleHTTPRequestHandler):
    def __init__(self, *args, **kwargs):
        super().__init__(*args, directory=root, **kwargs)

    def do_GET(self):
        served["requests"] += 1
        with open(port_file + ".requests", "a") as log:
            log.write(self.path + "\n")
        if served["requests"] <= failures:
            self.send_error(503, "not yet")
            return
        super().do_GET()

    def log_message(self, *args):
        pass


with socketserver.TCPServer(("127.0.0.1", 0), Flaky) as server:
    with open(port_file + ".tmp", "w") as port:
        port.write(str(server.server_address[1]))
    os.rename(port_file + ".tmp", port_file)
    server.serve_forever()
