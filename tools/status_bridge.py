#!/usr/bin/env python3
"""Serves the ClassCaption status page and passes its calls on to `classcaption serve`.

A browser can't open a Unix socket, so this bridge does it: GET / returns web/status.html, and
POST /rpc sends the JSON-RPC request in the body to the control socket and returns the reply.

    python3 tools/status_bridge.py [--socket classcaption.sock] [--host 127.0.0.1] [--port 8080]

There is no authentication: anyone who can reach the port can start and stop sessions. That is
why it listens on 127.0.0.1 unless --host says otherwise.
"""

import argparse
import socket
from http import HTTPStatus
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

PAGE = Path(__file__).resolve().parent.parent / "web" / "status.html"
MAX_BODY_BYTES = 64 * 1024
# session.stop waits for the last pass of captions to finish.
RPC_TIMEOUT_SECONDS = 60


def call(socket_path: str, request: bytes) -> bytes:
    """Sends one request line to the control socket and returns the reply line (empty for a
    notification, which gets none)."""
    with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as connection:
        connection.settimeout(RPC_TIMEOUT_SECONDS)
        connection.connect(socket_path)
        # JSON never needs a raw newline, and the server reads one request per line.
        connection.sendall(request.replace(b"\n", b" ") + b"\n")
        # Hanging up our side tells the server this is the only request, so it moves on to the
        # next client as soon as it has replied.
        connection.shutdown(socket.SHUT_WR)
        reply = bytearray()
        while chunk := connection.recv(4096):
            reply += chunk
        return bytes(reply).strip()


class Handler(BaseHTTPRequestHandler):
    socket_path = "classcaption.sock"

    def do_GET(self) -> None:
        if self.path != "/":
            self.send_text(HTTPStatus.NOT_FOUND, "not found")
            return
        self.send(HTTPStatus.OK, "text/html; charset=utf-8", PAGE.read_bytes())

    def do_POST(self) -> None:
        if self.path != "/rpc":
            self.send_text(HTTPStatus.NOT_FOUND, "not found")
            return
        # Other websites can only send JSON here after a CORS preflight, which this server never
        # grants, so this check keeps random pages from driving sessions through the browser.
        if self.headers.get_content_type() != "application/json":
            self.send_text(HTTPStatus.UNSUPPORTED_MEDIA_TYPE, "send application/json")
            return
        try:
            length = int(self.headers.get("Content-Length", ""))
        except ValueError:
            self.send_text(HTTPStatus.LENGTH_REQUIRED, "Content-Length is required")
            return
        if not 0 < length <= MAX_BODY_BYTES:
            self.send_text(HTTPStatus.REQUEST_ENTITY_TOO_LARGE, "request is too large")
            return
        try:
            reply = call(self.socket_path, self.rfile.read(length))
        except OSError as error:
            self.send_text(HTTPStatus.BAD_GATEWAY, f"control socket {self.socket_path}: {error}")
            return
        self.send(HTTPStatus.OK, "application/json", reply)

    def send_text(self, status: HTTPStatus, text: str) -> None:
        self.send(status, "text/plain; charset=utf-8", text.encode())

    def send(self, status: HTTPStatus, content_type: str, body: bytes) -> None:
        self.send_response(status)
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, format: str, *args) -> None:  # noqa: A002 (the base class's name)
        # The page polls status every second, so only failures are worth a line.
        if args and str(args[1]) not in ("200", "304"):
            super().log_message(format, *args)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--socket", default=Handler.socket_path, help="control socket path")
    parser.add_argument("--host", default="127.0.0.1", help="address to listen on")
    parser.add_argument("--port", type=int, default=8080)
    args = parser.parse_args()

    Handler.socket_path = args.socket
    server = ThreadingHTTPServer((args.host, args.port), Handler)
    print(f"Status page on http://{args.host}:{args.port}, talking to {args.socket}")
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
