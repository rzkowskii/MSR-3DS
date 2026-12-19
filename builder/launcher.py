"""A single-user drag-and-drop window served by a temporary loopback listener."""
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import os
from pathlib import Path
import secrets
import shutil
import subprocess
import sys
import threading
import time
import webbrowser

from builder.session import CHUNK, ROOT, Session

UI = ROOT / "builder/ui"
FILES = {"/": (UI / "index.html", "text/html; charset=utf-8"),
         "/app.css": (UI / "app.css", "text/css; charset=utf-8"),
         "/app.js": (UI / "app.js", "text/javascript; charset=utf-8"),
         "/icon.svg": (UI / "icon.svg", "image/svg+xml"),
         "/race.png": (ROOT / "media/pacific-heights.png", "image/png")}


def choose_folder():
    if sys.platform == "darwin":
        cmd = ["/usr/bin/osascript", "-e", 'POSIX path of (choose folder with prompt "Save MSR-3DS in")']
    elif sys.platform == "win32":
        cmd = ["powershell.exe", "-NoProfile", "-STA", "-Command",
               "[Console]::OutputEncoding=[Text.Encoding]::UTF8; Add-Type -AssemblyName System.Windows.Forms; "
               "$d=New-Object Windows.Forms.FolderBrowserDialog; $d.Description='Save MSR-3DS in'; "
               "if ($d.ShowDialog() -eq 'OK') {[Console]::WriteLine($d.SelectedPath)}"]
    elif shutil.which("zenity"):
        cmd = ["zenity", "--file-selection", "--directory", "--title=Save MSR-3DS in"]
    elif shutil.which("kdialog"):
        cmd = ["kdialog", "--getexistingdirectory", str(Path.home())]
    else:
        try:
            import tkinter as tk
            from tkinter import filedialog
            root = tk.Tk()
            root.withdraw()
            try:
                folder = filedialog.askdirectory(title="Save MSR-3DS in", mustexist=True)
            finally:
                root.destroy()
            return Path(folder) if folder else None
        except Exception as exc:
            raise ValueError("Choose the default folder, or install Zenity to pick a folder.") from exc
    result = subprocess.run(cmd, capture_output=True, timeout=240, encoding="utf-8", errors="replace",
                            creationflags=subprocess.CREATE_NO_WINDOW if os.name == "nt" else 0)
    answer = result.stdout.rstrip("\r\n")
    return Path(answer) if result.returncode == 0 and answer else None


def reveal(folder):
    if folder is None or not folder.is_dir():
        raise ValueError("The output folder is unavailable.")
    if sys.platform == "win32":
        os.startfile(str(folder))
    else:
        subprocess.run(["/usr/bin/open" if sys.platform == "darwin" else "xdg-open", str(folder)],
                       timeout=20, check=True, capture_output=True)


class Handler(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def reply(self, code, payload, mime="application/json"):
        data = payload if isinstance(payload, bytes) else json.dumps(payload).encode("utf-8")
        self.send_response(code)
        self.send_header("Content-Type", mime)
        self.send_header("Content-Length", str(len(data)))
        self.send_header("Cache-Control", "no-store")
        self.send_header("Content-Security-Policy", "default-src 'self'; base-uri 'none'; object-src 'none'; "
                         "form-action 'none'; frame-ancestors 'none'; connect-src 'self'")
        self.send_header("X-Content-Type-Options", "nosniff")
        self.send_header("Referrer-Policy", "no-referrer")
        self.send_header("Cross-Origin-Resource-Policy", "same-origin")
        try:
            self.end_headers()
            self.wfile.write(data)
        except (BrokenPipeError, ConnectionAbortedError, ConnectionResetError):
            # The browser can leave while the last chunk is in flight after Cancel.
            # Only the socket write is disposable. Conversion errors still reach an open tab.
            self.close_connection = True

    def do_GET(self):
        if self.headers.get("Host") != self.server.host or self.path not in FILES:
            return self.reply(404, {})
        path, mime = FILES[self.path]
        return self.reply(200, path.read_bytes(), mime)

    def do_POST(self):
        srv = self.server
        supplied = self.headers.get("X-MSR-Session", "")
        if (self.headers.get("Host") != srv.host or self.headers.get("Origin") != srv.origin
                or not supplied.isascii() or not secrets.compare_digest(supplied, srv.session_id)):
            return self.reply(403, {"error": "Reopen Build MSR to start a new session."})
        try:
            if self.headers.get("Transfer-Encoding") or len(self.headers.get_all("Content-Length", [])) != 1:
                raise ValueError("A fixed content length is required.")
            size = int(self.headers["Content-Length"])
            binary = self.path == "/chunk"
            if not 0 <= size <= (CHUNK if binary else 4096):
                return self.reply(413, {"error": "This local transfer is too large."})
            body = self.rfile.read(size)
            if len(body) != size:
                raise ValueError("Incomplete local transfer.")
            srv.last = time.monotonic()
            session = srv.session
            if binary:
                session.append(int(self.headers.get("X-Offset", "-1")), body)
            else:
                data = json.loads(body)
                if not isinstance(data, dict):
                    raise ValueError("Invalid operation.")
                if self.path == "/prepare":
                    session.prepare(data)
                elif self.path == "/start":
                    session.start()
                elif self.path == "/cancel":
                    session.cancel()
                elif self.path == "/reset":
                    session.reset()
                elif self.path == "/folder":
                    session.check_idle()
                    dest = choose_folder()
                    if dest:
                        session.change_parent(dest)
                elif self.path == "/show":
                    if session.phase != "complete":
                        raise ValueError("Wait for a completed build.")
                    reveal(session.destination)
                elif self.path == "/quit":
                    session.check_idle()
                    # The request runs on a daemon thread. Let it write the
                    # whole reply before the launcher can exit.
                    state = session.snapshot()
                    try:
                        self.reply(200, state)
                        self.wfile.flush()
                    except OSError:
                        pass  # The tab closed while we were replying.
                    finally:
                        srv.finished.set()
                    return
                elif self.path != "/status":
                    return self.reply(404, {})
            return self.reply(200, session.snapshot() if not binary else {})
        except (OSError, ValueError, subprocess.SubprocessError) as exc:
            return self.reply(400, {"error": str(exc).replace(str(Path.home()), "~")})


class Window(ThreadingHTTPServer):
    allow_reuse_address = False
    request_queue_size = 8

    def __init__(self, session):
        super().__init__(("127.0.0.1", 0), Handler)
        self.session = session
        self.host = f"127.0.0.1:{self.server_port}"
        self.origin = "http://" + self.host
        self.session_id = secrets.token_urlsafe(32)
        self.last = time.monotonic()
        self.finished = threading.Event()
        self.timeout = 1

    @property
    def url(self):
        # Fragments stay in the browser and are removed immediately after launch.
        return f"{self.origin}/#{self.session_id}"

    def get_request(self):
        connection, address = super().get_request()
        connection.settimeout(30)
        return connection, address

    def run(self):
        while not self.finished.is_set():
            self.handle_request()
            if time.monotonic() - self.last > 600:
                if self.session.phase == "reading":
                    self.session.cancel()
                if not self.session.busy:
                    return


def launch(source=None, parent=None):
    session = Session(source, parent)
    with Window(session) as app:
        if not webbrowser.open_new_tab(app.url):
            raise RuntimeError("Set a default browser or run build.py from a terminal.")
        print("MSR-3DS is open in your browser. Keep this window open while building.", flush=True)
        try:
            app.run()
        finally:
            session.cancel()
            if session.thread:
                session.thread.join()
