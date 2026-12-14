#!/usr/bin/env python3
# Copyright 2026 Phinomenon Inc.
# Licensed under the Apache License, Version 2.0; see the LICENSE file.
"""A local test server for the HTTP client's unit tests (127.0.0.1 only).

Usage: http_test_server.py DIR

Creates a test CA and three server certificates in DIR with the openssl
command line (at start, never reused):
  DIR/ca.pem        the CA the tests trust
  DIR/other-ca.pem  a second CA the tests do not trust for the server below
and serves plain HTTP and HTTPS on random ports. The first line on stdout is
"READY <http port> <https port> <https port with a certificate for the wrong
name> <https port with a self-signed certificate>". It exits when stdin
reaches end of file (the test closes the pipe) or on SIGTERM.

Routes (any method): /echo answers a JSON object of what it received;
/status/N answers N; /redirect?to=URL answers 302 to URL; /sleep?ms=N waits
N ms then answers 200; /hang never answers; /big?n=N answers N bytes;
/chunked answers a chunked body; /connects lists the CONNECT targets seen and /connect-headers the headers
of each CONNECT request; /two-dates answers two Date and two Retry-After
fields; /trailer-date has a Date in its head and its trailer; /no-date answers no Date; /early-hints answers a 103 head before
the 200 head; /head-then-pause?ms=N sends the head, waits N ms, then the
body; /trickle?n=N&ms=M sends N bytes, one every M ms; /chunked-big?n=N
answers N bytes in chunks of 64 KiB; /stream-forever?id=X (two Content-Type
fields) sends a chunk every 50 ms until the connection is closed, and /closed?id=X then answers
{"closed": true};
CONNECT tunnels to 127.0.0.1 (a proxy for the proxy tests). Nothing is
logged.
"""

import json
import os
import select
import socket
import signal
import socketserver
import ssl
import subprocess
import sys
import threading
import time
import urllib.parse
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer


def run(*args, **kwargs):
    subprocess.run(args, check=True, capture_output=True, **kwargs)


def make_certs(directory):
    def path(name):
        return os.path.join(directory, name)

    def ca(name):
        run("openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes",
            "-keyout", path(name + "-key.pem"), "-out", path(name + ".pem"),
            "-days", "2", "-subj", "/CN=Phi test " + name)

    def leaf(name, signer, san):
        run("openssl", "req", "-newkey", "rsa:2048", "-nodes",
            "-keyout", path(name + "-key.pem"), "-out", path(name + ".csr"),
            "-subj", "/CN=" + name)
        with open(path(name + ".ext"), "w") as f:
            f.write("subjectAltName=" + san + "\n")
        run("openssl", "x509", "-req", "-in", path(name + ".csr"),
            "-CA", path(signer + ".pem"), "-CAkey", path(signer + "-key.pem"),
            "-CAcreateserial", "-out", path(name + ".pem"), "-days", "2",
            "-extfile", path(name + ".ext"))

    ca("ca")
    ca("other-ca")
    leaf("good", "ca", "IP:127.0.0.1,DNS:localhost")
    leaf("wrongname", "ca", "DNS:not-the-host.invalid")
    # Self-signed: its own signer.
    run("openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes",
        "-keyout", path("selfsigned-key.pem"), "-out", path("selfsigned.pem"),
        "-days", "2", "-subj", "/CN=127.0.0.1",
        "-addext", "subjectAltName=IP:127.0.0.1")


CONNECTS = []
CONNECT_HEADERS = []
CLOSED_STREAMS = set()


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, *args):
        pass

    def handle_any(self):
        length = int(self.headers.get("Content-Length") or 0)
        body = self.rfile.read(length) if length else b""
        url = urllib.parse.urlparse(self.path)
        query = urllib.parse.parse_qs(url.query)
        route = url.path
        if route == "/echo":
            self.send_json({
                "method": self.command,
                "path": self.path,
                "headers": {k.lower(): v for k, v in self.headers.items()},
                "body": body.decode("latin-1"),
            })
        elif route == "/connects":
            self.send_json(CONNECTS)
        elif route == "/connect-headers":
            self.send_json(CONNECT_HEADERS)
        elif route.startswith("/status/"):
            self.reply(int(route.split("/")[2]), b"status body")
        elif route == "/redirect":
            self.send_response(302)
            self.send_header("Location", query["to"][0])
            self.send_header("Content-Length", "0")
            self.end_headers()
        elif route == "/sleep":
            time.sleep(int(query["ms"][0]) / 1000.0)
            self.reply(200, b"slept")
        elif route == "/hang":
            time.sleep(60)
        elif route == "/big":
            self.reply(200, b"x" * int(query["n"][0]))
        elif route == "/chunked":
            self.send_response(200)
            self.send_header("Transfer-Encoding", "chunked")
            self.end_headers()
            for part in (b"abc", b"defgh", b""):
                self.wfile.write(b"%x\r\n%s\r\n" % (len(part), part))
        elif route == "/declare-then-hang":
            # Announces n bytes, sends none, and holds the connection.
            self.send_response(200)
            self.send_header("Content-Length", query["n"][0])
            self.end_headers()
            self.wfile.flush()
            time.sleep(60)
        elif route == "/stream-then-hang":
            # Sends n bytes unannounced (chunked), then holds the connection.
            self.send_response(200)
            self.send_header("Transfer-Encoding", "chunked")
            self.end_headers()
            part = b"x" * int(query["n"][0])
            try:
                self.wfile.write(b"%x\r\n%s\r\n" % (len(part), part))
                self.wfile.flush()
            except OSError:
                return
            time.sleep(60)
        elif route == "/two-dates":
            # Two Date and two Retry-After fields, with spaces and a tab
            # around the values; none added by the server itself.
            self.send_response_only(200)
            self.send_header("Date", " \tfirst date ")
            self.send_header("Retry-After", "7")
            self.send_header("date", "second date\t")
            self.send_header("RETRY-AFTER", "  120")
            self.send_header("Content-Length", "2")
            self.end_headers()
            self.wfile.write(b"ok")
        elif route == "/trailer-date":
            # A chunked body with a Date field in the trailer as well.
            self.send_response_only(200)
            self.send_header("Date", "head date")
            self.send_header("Transfer-Encoding", "chunked")
            self.send_header("Trailer", "Date, Retry-After")
            self.end_headers()
            self.wfile.write(b"2\r\nok\r\n0\r\n"
                             b"Date: trailer date\r\n"
                             b"Retry-After: 9\r\n\r\n")
        elif route == "/no-date":
            self.send_response_only(200)
            self.send_header("Content-Length", "2")
            self.end_headers()
            self.wfile.write(b"ok")
        elif route == "/early-hints":
            # A 103 head with its own Date before the final 200 head.
            self.wfile.write(b"HTTP/1.1 103 Early Hints\r\n"
                             b"Date: early date\r\n"
                             b"Retry-After: 99\r\n"
                             b"Link: </style.css>; rel=preload\r\n\r\n")
            self.wfile.flush()
            self.send_response_only(200)
            self.send_header("Date", "final date")
            self.send_header("Content-Length", "2")
            self.end_headers()
            self.wfile.write(b"ok")
        elif route == "/head-then-pause":
            # The head at once, then ms of silence, then a 4-byte body.
            self.send_response(200)
            self.send_header("Content-Length", "4")
            self.end_headers()
            self.wfile.flush()
            time.sleep(int(query["ms"][0]) / 1000.0)
            try:
                self.wfile.write(b"body")
            except OSError:
                pass
        elif route == "/trickle":
            # n bytes, one every ms milliseconds.
            n = int(query["n"][0])
            self.send_response(200)
            self.send_header("Content-Length", str(n))
            self.end_headers()
            self.wfile.flush()
            try:
                for _ in range(n):
                    time.sleep(int(query["ms"][0]) / 1000.0)
                    self.wfile.write(b"t")
                    self.wfile.flush()
            except OSError:
                pass
        elif route == "/chunked-big":
            n = int(query["n"][0])
            self.send_response(200)
            self.send_header("Transfer-Encoding", "chunked")
            self.end_headers()
            sent = 0
            while sent < n:
                part = bytes((sent + i) % 251 for i in range(min(65536,
                                                                 n - sent)))
                self.wfile.write(b"%x\r\n%s\r\n" % (len(part), part))
                sent += len(part)
            self.wfile.write(b"0\r\n\r\n")
        elif route == "/stream-forever":
            self.send_response(200)
            self.send_header("Content-Type", "text/event-stream")
            self.send_header("content-type", " text/plain ")
            self.send_header("Transfer-Encoding", "chunked")
            self.end_headers()
            try:
                while True:
                    self.wfile.write(b"5\r\ntick\n\r\n")
                    self.wfile.flush()
                    time.sleep(0.05)
            except OSError:
                CLOSED_STREAMS.add(query["id"][0])
                self.close_connection = True
        elif route == "/closed":
            self.send_json({"closed": query["id"][0] in CLOSED_STREAMS})
        else:
            self.reply(404, b"no such route")

    def reply(self, status, payload):
        self.send_response(status)
        self.send_header("Content-Length", str(len(payload)))
        self.end_headers()
        try:
            self.wfile.write(payload)
        except OSError:
            pass

    def send_json(self, value):
        self.reply_json(json.dumps(value).encode())

    def reply_json(self, payload):
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(payload)))
        self.end_headers()
        self.wfile.write(payload)

    def do_CONNECT(self):
        # A tunnelling proxy to this machine only, so that a test can see
        # https_proxy being used: counts the tunnels, serves them to anywhere
        # on 127.0.0.1.
        host, _, port = self.path.rpartition(":")
        try:
            upstream = socket.create_connection(("127.0.0.1", int(port)), 5)
        except OSError:
            self.send_error(502)
            return
        CONNECTS.append(self.path)
        CONNECT_HEADERS.append({k.lower(): v for k, v in self.headers.items()})
        self.send_response(200)
        self.end_headers()
        self.close_connection = True
        sockets = [self.connection, upstream]
        try:
            while True:
                ready, _, _ = select.select(sockets, [], [], 30)
                if not ready:
                    break
                done = False
                for s in ready:
                    data = s.recv(65536)
                    if not data:
                        done = True
                        break
                    (upstream if s is self.connection else self.connection
                     ).sendall(data)
                if done:
                    break
        except OSError:
            pass
        finally:
            upstream.close()

    do_GET = do_POST = do_PUT = do_DELETE = do_PATCH = handle_any


class Server(ThreadingHTTPServer):
    daemon_threads = True
    request_queue_size = 64

    def handle_error(self, request, client_address):
        pass  # Handshake failures are what some tests ask for.


def serve(port_tls_pair):
    server = Server(("127.0.0.1", 0), Handler)
    if port_tls_pair:
        context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        context.load_cert_chain(*port_tls_pair)
        server.socket = context.wrap_socket(server.socket, server_side=True)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    return server.server_address[1]


def main():
    directory = sys.argv[1]
    make_certs(directory)

    def pair(name):
        return (os.path.join(directory, name + ".pem"),
                os.path.join(directory, name + "-key.pem"))

    ports = [serve(None), serve(pair("good")), serve(pair("wrongname")),
             serve(pair("selfsigned"))]
    signal.signal(signal.SIGTERM, lambda *_: os._exit(0))
    print("READY " + " ".join(str(p) for p in ports), flush=True)
    sys.stdin.read()
    os._exit(0)


if __name__ == "__main__":
    main()
