#!/usr/bin/env python3
"""serve_docs.py - static file server for docs/html, with an optional password.

usage: serve_docs.py <directory> <host> <port>

With FW_DOCS_PASSWORD_HASH in the environment (see hash_password) every request
needs HTTP Basic authentication; the user name is ignored. This is plain HTTP:
the password is not encrypted on the way.
"""
import base64
import functools
import hashlib
import hmac
import http.server
import os
import socket
import sys
import time

ITERATIONS = 200_000


def hash_password(password, salt=None, iterations=ITERATIONS):
    """'pbkdf2:<iterations>:<salt>:<digest>', what fw.env stores."""
    salt = os.urandom(16) if salt is None else salt
    digest = hashlib.pbkdf2_hmac("sha256", password.encode(), salt, iterations)
    return f"pbkdf2:{iterations}:{salt.hex()}:{digest.hex()}"


def check_password(password, stored):
    """False for a wrong password and for a damaged hash."""
    try:
        kind, iterations, salt, _ = stored.split(":")
        expected = hash_password(password, bytes.fromhex(salt), int(iterations))
    except (ValueError, OverflowError):
        return False
    return kind == "pbkdf2" and hmac.compare_digest(expected, stored)


class Handler(http.server.SimpleHTTPRequestHandler):
    def __init__(self, *args, stored="", accepted=None, **kwargs):
        self.stored = stored
        # Browsers repeat the header on every request: remember the good one
        # instead of running the slow hash each time.
        self.accepted = accepted
        super().__init__(*args, **kwargs)

    def authorized(self):
        if not self.stored:
            return True
        header = self.headers.get("Authorization", "").encode("latin-1", "replace")
        if any(hmac.compare_digest(header, good) for good in list(self.accepted)):
            return True
        scheme, _, token = header.partition(b" ")
        if scheme.lower() != b"basic":
            return False
        try:
            password = base64.b64decode(token, validate=True).decode().partition(":")[2]
        except ValueError:
            return False
        if check_password(password, self.stored):
            self.accepted.add(header)
            return True
        time.sleep(1.0)  # slows down guessing
        return False

    def send_head(self):  # both GET and HEAD go through here
        if self.authorized():
            return super().send_head()
        self.send_response(401)
        self.send_header("WWW-Authenticate", 'Basic realm="docs", charset="UTF-8"')
        self.send_header("Content-Length", "0")
        self.end_headers()
        return None


def make_server(directory, host, port, stored=""):
    class Server(http.server.ThreadingHTTPServer):
        address_family = socket.getaddrinfo(host, port, type=socket.SOCK_STREAM)[0][0]

    handler = functools.partial(Handler, directory=directory, stored=stored, accepted=set())
    return Server((host, port), handler)


def main():
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    directory, host, port = sys.argv[1], sys.argv[2], int(sys.argv[3])
    try:
        server = make_server(directory, host, port, os.environ.get("FW_DOCS_PASSWORD_HASH", ""))
    except OSError as e:
        sys.exit(str(e))
    with server:
        server.serve_forever()


if __name__ == "__main__":
    main()
