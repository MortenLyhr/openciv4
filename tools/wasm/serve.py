"""Serves a folder with the headers SharedArrayBuffer needs: python serve.py build/wasm/bin 8700"""
import functools
import http.server
import sys


class Handler(http.server.SimpleHTTPRequestHandler):
    def end_headers(self):
        self.send_header("Cross-Origin-Opener-Policy", "same-origin")
        self.send_header("Cross-Origin-Embedder-Policy", "require-corp")
        self.send_header("Cache-Control", "no-cache")
        super().end_headers()


class Server(http.server.ThreadingHTTPServer):
    allow_reuse_address = False  # on Windows it would share a port another server already has


folder, port = sys.argv[1], int(sys.argv[2])
Server(("localhost", port), functools.partial(Handler, directory=folder)).serve_forever()
