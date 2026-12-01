#!/usr/bin/env python3
"""Stand-in for the official LocalSend app (v1.19 behavior) used to test localsend-nx.

server mode: HTTPS server that requires a client certificate and checks that the
             claimed fingerprint equals the SHA-256 of that certificate, like the
             official Rust core does.
upload mode: sends files to a localsend-nx receiver with chunked transfer encoding,
             like the official client (reqwest streaming body).
announce mode: sends a multicast announcement and waits for the register request.
"""

import hashlib
import http.client
import http.server
import json
import os
import socket
import ssl
import struct
import subprocess
import sys
import tempfile
import threading
import time
import uuid

WORK = tempfile.mkdtemp(prefix="fake-ls-")
CERT = os.path.join(WORK, "cert.pem")
KEY = os.path.join(WORK, "key.pem")


def make_cert():
    subprocess.run(
        ["openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-keyout", KEY, "-out", CERT,
         "-days", "3650", "-subj", "/CN=LocalSend User"],
        check=True, capture_output=True)
    der = ssl.PEM_cert_to_DER_cert(open(CERT).read())
    return hashlib.sha256(der).hexdigest().upper()


def info(fingerprint, port):
    return {"alias": "Fake Official", "version": "2.2", "deviceModel": "Python", "deviceType": "desktop",
            "fingerprint": fingerprint, "port": port, "protocol": "https", "download": False}


def serve(port, client_ca, expect_files):
    fingerprint = make_cert()
    received = {}
    state = {"tokens": {}, "done": 0}

    class Handler(http.server.BaseHTTPRequestHandler):
        protocol_version = "HTTP/1.1"

        def log_message(self, fmt, *args):
            print("server:", fmt % args, flush=True)

        def client_fp(self):
            der = self.connection.getpeercert(binary_form=True)
            return hashlib.sha256(der).hexdigest().upper() if der else None

        def reply(self, status, body=None):
            data = json.dumps(body).encode() if body is not None else b""
            self.send_response(status)
            self.send_header("Content-Length", str(len(data)))
            if body is not None:
                self.send_header("Content-Type", "application/json")
            self.end_headers()
            self.wfile.write(data)

        def read_body(self):
            n = int(self.headers.get("Content-Length", "0"))
            return self.rfile.read(n)

        def do_POST(self):
            path = self.path.split("?")[0]
            client_fp = self.client_fp()
            if client_fp is None:
                return self.reply(403, {"message": "client certificate required"})
            body = self.read_body()
            if path == "/api/localsend/v2/register":
                claimed = json.loads(body)["fingerprint"]
                print("register from", json.loads(body)["alias"], "claimed", claimed, "cert", client_fp, flush=True)
                if claimed.upper() != client_fp:
                    return self.reply(403, {"message": "fingerprint mismatch"})
                r = info(fingerprint, port)
                del r["port"], r["protocol"]
                return self.reply(200, r)
            if path == "/api/localsend/v2/prepare-upload":
                req = json.loads(body)
                if req["info"]["fingerprint"].upper() != client_fp:
                    return self.reply(403, {"message": "fingerprint mismatch"})
                files = req["files"]
                print("prepare-upload:", [f["fileName"] for f in files.values()], flush=True)
                if len(files) == 1 and list(files.values())[0].get("preview") is not None:
                    print("MESSAGE:", list(files.values())[0]["preview"], flush=True)
                    return self.reply(204)
                state["tokens"] = {fid: uuid.uuid4().hex for fid in files}
                state["names"] = {fid: f["fileName"] for fid, f in files.items()}
                return self.reply(200, {"sessionId": "s1", "files": state["tokens"]})
            if path == "/api/localsend/v2/upload":
                q = dict(p.split("=") for p in self.path.split("?")[1].split("&"))
                if state["tokens"].get(q["fileId"]) != q["token"]:
                    return self.reply(403, {"message": "bad token"})
                name = state["names"][q["fileId"]]
                received[name] = hashlib.sha256(body).hexdigest()
                print("UPLOAD", name, len(body), received[name], flush=True)
                state["done"] += 1
                return self.reply(200)
            return self.reply(404)

    httpd = http.server.ThreadingHTTPServer(("0.0.0.0", port), Handler)
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    ctx.load_cert_chain(CERT, KEY)
    ctx.verify_mode = ssl.CERT_REQUIRED
    ctx.load_verify_locations(client_ca)
    httpd.socket = ctx.wrap_socket(httpd.socket, server_side=True)
    print("FINGERPRINT", fingerprint, flush=True)
    threading.Thread(target=httpd.serve_forever, daemon=True).start()
    deadline = time.time() + 60
    while time.time() < deadline and state["done"] < expect_files:
        time.sleep(0.1)
    time.sleep(0.5)
    print("SERVER DONE", state["done"], flush=True)


def upload(host, port, paths):
    """Sends files the way the official client does: chunked bodies, HTTP/1.1 keep-alive."""
    conn = http.client.HTTPConnection(host, port, timeout=30)
    me = info("FAKEFINGERPRINT", 53399)
    files = {}
    for p in paths:
        fid = uuid.uuid4().hex
        files[fid] = {"id": fid, "fileName": os.path.basename(p), "size": os.path.getsize(p),
                      "fileType": "application/octet-stream",
                      "sha256": hashlib.sha256(open(p, "rb").read()).hexdigest()}
    conn.request("POST", "/api/localsend/v2/prepare-upload", body=json.dumps({"info": me, "files": files}),
                 headers={"Content-Type": "application/json"})
    r = conn.getresponse()
    body = r.read()
    print("prepare-upload", r.status, body, flush=True)
    if r.status != 200:
        return
    resp = json.loads(body)
    for fid, token in resp["files"].items():
        path = [p for p in paths if os.path.basename(p) == files[fid]["fileName"]][0]

        def chunks(path=path):
            with open(path, "rb") as f:
                while True:
                    b = f.read(65536)
                    if not b:
                        return
                    yield b

        conn.request("POST", f"/api/localsend/v2/upload?sessionId={resp['sessionId']}&fileId={fid}&token={token}",
                     body=chunks(), encode_chunked=True)
        r = conn.getresponse()
        print("upload", files[fid]["fileName"], r.status, r.read(), flush=True)


def announce(port, server_port, fingerprint):
    msg = info(fingerprint, server_port)
    msg["announce"] = True
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_TTL, 1)
    s.sendto(json.dumps(msg).encode(), ("224.0.0.167", port))
    print("announced", flush=True)


if __name__ == "__main__":
    mode = sys.argv[1]
    if mode == "serve":
        serve(int(sys.argv[2]), sys.argv[3], int(sys.argv[4]))
    elif mode == "upload":
        upload(sys.argv[2], int(sys.argv[3]), sys.argv[4:])
    elif mode == "announce":
        announce(int(sys.argv[2]), int(sys.argv[3]), sys.argv[4])
