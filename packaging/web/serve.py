#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Local development server for the SWProgrammer WebAssembly build.

Serves the static web bundle produced by scripts/build-web.sh (dist/web) with
the MIME types browsers require for WebAssembly and web manifests.

For multi-threaded Qt for WebAssembly builds, the page must be cross-origin
isolated so that SharedArrayBuffer is available. Pass --threads (or
--coop-coep) to send the required COOP/COEP headers. Note that browsers only
enable SharedArrayBuffer in a secure context: http://localhost counts as
secure, a LAN address such as http://192.168.x.x does not.

Examples:
    python3 packaging/web/serve.py
    python3 packaging/web/serve.py --threads
    python3 packaging/web/serve.py --port 9000 --bind 0.0.0.0 dist/web

No third-party Python packages are required.
"""

from __future__ import annotations

import argparse
import functools
import http.server
import mimetypes
import os
import sys
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
DEFAULT_DIRECTORY = REPO_ROOT / "dist" / "web"

# Correct MIME types for WebAssembly and the web app manifest. Some Python
# installations do not map .wasm or .webmanifest yet.
MIME_OVERRIDES = {
    ".wasm": "application/wasm",
    ".webmanifest": "application/manifest+json",
    ".js": "text/javascript; charset=utf-8",
    ".mjs": "text/javascript; charset=utf-8",
    ".html": "text/html; charset=utf-8",
    ".json": "application/json; charset=utf-8",
    ".svg": "image/svg+xml",
    ".png": "image/png",
    ".ico": "image/x-icon",
    ".data": "application/octet-stream",
}


class SWPRequestHandler(http.server.SimpleHTTPRequestHandler):
    """Static file handler with optional cross-origin isolation headers."""

    def __init__(self, *args, coop_coep: bool = False, **kwargs):
        self._coop_coep = coop_coep
        super().__init__(*args, **kwargs)

    def guess_type(self, path):  # noqa: D401 - stdlib override
        suffix = Path(str(path)).suffix.lower()
        if suffix in MIME_OVERRIDES:
            return MIME_OVERRIDES[suffix]
        guessed, _ = mimetypes.guess_type(str(path))
        return guessed or "application/octet-stream"

    def end_headers(self):
        # Development server: never cache so rebuilt .wasm/.js files are picked
        # up immediately.
        self.send_header("Cache-Control", "no-store, max-age=0")
        self.send_header("X-Content-Type-Options", "nosniff")
        if self._coop_coep:
            # Required for SharedArrayBuffer and multi-threaded WebAssembly.
            self.send_header("Cross-Origin-Opener-Policy", "same-origin")
            self.send_header("Cross-Origin-Embedder-Policy", "require-corp")
            self.send_header("Cross-Origin-Resource-Policy", "same-origin")
        super().end_headers()

    def log_message(self, fmt, *args):
        sys.stderr.write("[serve.py] %s - %s\n" % (self.address_string(), fmt % args))


class SWPServer(http.server.ThreadingHTTPServer):
    daemon_threads = True
    allow_reuse_address = True


def parse_args(argv):
    parser = argparse.ArgumentParser(
        description="Serve a SWProgrammer WebAssembly bundle for local testing.",
        formatter_class=argparse.RawDescriptionHelpFormatter,
        epilog=(
            "The build directory defaults to dist/web (created by scripts/build-web.sh).\n"
            "Use --threads when Qt was built with WebAssembly threads."
        ),
    )
    parser.add_argument(
        "directory",
        nargs="?",
        default=str(DEFAULT_DIRECTORY),
        help="directory containing index.html, swprogrammer.js and swprogrammer.wasm "
        "(default: %(default)s)",
    )
    parser.add_argument("--bind", "-b", default="127.0.0.1",
                        help="address to bind (default: %(default)s; use 0.0.0.0 for LAN)")
    parser.add_argument("--port", "-p", type=int, default=8080,
                        help="port to listen on (default: %(default)s)")
    parser.add_argument("--threads", "--coop-coep", dest="threads", action="store_true",
                        help="send COOP/COEP headers required by multi-threaded WebAssembly")
    return parser.parse_args(argv)


def main(argv=None):
    args = parse_args(sys.argv[1:] if argv is None else argv)
    directory = Path(args.directory).expanduser().resolve()
    if not directory.is_dir():
        print(f"error: directory not found: {directory}", file=sys.stderr)
        print("hint: run scripts/build-web.sh first, or pass the bundle directory.", file=sys.stderr)
        return 2
    if not (directory / "index.html").is_file():
        print(f"warning: {directory / 'index.html'} does not exist; serving directory anyway",
              file=sys.stderr)

    handler = functools.partial(SWPRequestHandler, directory=str(directory),
                                coop_coep=args.threads)
    try:
        server = SWPServer((args.bind, args.port), handler)
    except OSError as exc:
        print(f"error: cannot bind {args.bind}:{args.port}: {exc}", file=sys.stderr)
        return 1

    shown_host = "localhost" if args.bind in ("127.0.0.1", "::1", "0.0.0.0") else args.bind
    scheme = "http"
    print(f"Serving {directory}")
    print(f"  {scheme}://{shown_host}:{args.port}/")
    print("  cross-origin isolation (COOP/COEP): "
          + ("enabled" if args.threads else "disabled (pass --threads for threaded builds)"))
    print("Press Ctrl+C to stop.")
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        print("\nStopping.")
    finally:
        server.server_close()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
