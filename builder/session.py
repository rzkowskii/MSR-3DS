"""One conversion at a time, with bounded local staging and atomic publication."""
from collections import deque
import os
from pathlib import Path
import re
import shutil
import signal
import subprocess
import sys
import tempfile
import threading
import time

from builder import disc, image

ROOT = Path(__file__).resolve().parents[1]
MAX_INPUT = 2 * (1 << 30)
CHUNK = 8 * (1 << 20)


def friendly(path):
    try:
        return "~/" + path.relative_to(Path.home()).as_posix()
    except ValueError:
        return str(path)


def next_folder(parent):
    """Never reuse a completed build, even if the existing entry is a broken link."""
    for index in range(1, 10000):
        name = "MSR-3DS" if index == 1 else f"MSR-3DS ({index})"
        if not os.path.lexists(parent / name):
            return parent / name
    raise ValueError("Select another destination for the new build.")


def free_bytes(folder):
    while not folder.exists() and folder.parent != folder:
        folder = folder.parent
    return shutil.disk_usage(folder).free


def log_message(raw, work):
    # Tracebacks may quote a Windows path with doubled backslashes.
    line = raw.strip()
    for path, label in ((str(work), "workspace"), (str(Path.home()), "~")):
        line = line.replace(repr(path)[1:-1], label).replace(path, label)
    return line if len(line) <= 300 else line[:297] + "..."


def status_line(line):
    """Report real converter counters. No time estimates during the long verification pass."""
    for label, phase in (("Extracting disc files", "Reading disc"), ("Circuit", "Building circuits"),
                         ("Garage", "Building garage"), ("Car models and plates", "Preparing race cars")):
        match = re.match(re.escape(label) + r" \(?(\d+)/(\d+)", line)
        if match:
            return phase, int(match[1]), int(match[2])
    for prefix, phase in (("Downloading makerom", "Preparing image tool"), ("[1/3]", "Reading disc"),
                          ("[2/3]", "Preparing circuits"), ("Checking extracted", "Checking game files"),
                          ("Preparing ", "Preparing circuits"), ("Building visibility", "Calculating visibility"),
                          ("Building menu", "Building artwork"), ("Building ", "Building garage"),
                          ("Prepared ", "Preparing race cars"), ("Creating route", "Calculating visibility"),
                          ("Converting effects", "Building scenery"), ("Converting engine", "Converting sound"),
                          ("Converting menu", "Converting radio"), ("Packaging and", "Verifying data"),
                          ("[3/3]", "Checking output"), ("Writing the", "Writing cartridge image"),
                          ("Checking every file", "Checking cartridge image"),
                          ("Verified the .3ds", "Checking cartridge image")):
        if line.startswith(prefix):
            return phase, 0, 0
    return None


class Session:
    def __init__(self, source=None, parent=None, *, command=None):
        self.lock = threading.RLock()
        self.source = source.expanduser().absolute() if source else None
        self.parent = (parent or Path.home() / "Games").expanduser().resolve()
        self.command = command or [sys.executable, "-I", "-B", "-X", "utf8", "-u", str(ROOT / "build.py")]
        self.stage = None
        self.process = self.thread = None
        self.destination = None
        self.busy = False
        self.phase = "idle"
        self.title = ""
        self.done = self.total = 0
        self.history = deque(maxlen=8)
        self.error = ""
        self.elapsed = self.started = 0
        self.mode = self.output = ""
        self.stopping = False

    def snapshot(self):
        with self.lock:
            path = self.destination or next_folder(self.parent)
            host = image.target()
            local = bool(host and image.cached_archive(host).is_file())
            return dict(state=self.phase, title=self.title, done=self.done, total=self.total,
                        progress=list(self.history), error=self.error, destination=friendly(path),
                        source=self.source.name if self.source else None, available=free_bytes(self.parent),
                        mode=self.mode, output=self.output, can_image=bool(host), cached=local,
                        seconds=int(time.monotonic() - self.started if self.busy else self.elapsed))

    def check_idle(self):
        if self.busy:
            raise ValueError("A build is already in progress.")

    def change_parent(self, parent):
        with self.lock:
            self.check_idle()
            if not parent.is_dir():
                raise ValueError("Select an existing folder.")
            self.parent = parent.resolve()
            self.destination = None

    def prepare(self, args):
        with self.lock:
            self.check_idle()
            mode, output = args.get("mode"), args.get("output")
            if mode not in ("starter", "full") or output not in ("3ds", "3dsx", "both"):
                raise ValueError("Choose a valid build size and output.")
            if output != "3dsx" and not image.target():
                raise ValueError("Use .3dsx on this CPU, or provide makerom on the command line.")
            use_path = args.get("preset") is True
            if use_path:
                if not self.source:
                    raise ValueError("Choose a disc image first.")
                size = 0
            else:
                size, ext = args.get("size"), args.get("type")
                if type(size) is not int or not 0 < size <= MAX_INPUT or ext not in ("iso", "bin"):
                    raise ValueError("Choose a Dreamcast ISO or Track 3 BIN up to 2 GiB.")
            if free_bytes(self.parent) < size + (3 if mode == "starter" else 30) * (1 << 30):
                raise ValueError("Insufficient space for the temporary files. Choose another drive.")
            target = next_folder(self.parent)
            self.parent.mkdir(parents=True, exist_ok=True)
            self.stage = tempfile.TemporaryDirectory(prefix=".msr-input-", dir=self.parent)
            self.destination = target
            self.mode, self.output = mode, output
            self.input = self.source if use_path else Path(self.stage.name) / ("track." + ext)
            self.stopping = False
            self.started = time.monotonic()
            self.busy, self.phase = True, "reading"
            self.done, self.total = 0, size
            self.title = "Reading local image"
            self.error = ""
            self.history.clear()

    def append(self, offset, data):
        with self.lock:
            if self.phase != "reading" or self.stopping or not self.total:
                raise ValueError("No local copy is in progress.")
            if offset != self.done or not 0 < len(data) <= min(CHUNK, self.total - self.done):
                raise ValueError("The local copy was interrupted. Select your disc again.")
            with self.input.open("ab" if self.done else "xb") as stream:
                if stream.write(data) != len(data):
                    raise ValueError("Could not store the complete disc image.")
            self.done += len(data)

    def start(self):
        with self.lock:
            if self.phase != "reading" or self.stopping or self.done != self.total:
                raise ValueError("Wait for the entire disc image to finish copying.")
            self.phase, self.title = "building", "Checking disc edition"
            self.done = self.total = 0
            self.thread = threading.Thread(target=self._build, name="MSR converter")
            self.thread.start()

    def _build(self):
        outcome, error = "failed", ""
        try:
            disc.inspect(self.input)
            work = Path(self.stage.name)
            args = [*self.command, str(self.input), "--output", str(work), "--mode", self.mode,
                    "--format", self.output, "--jobs", str(min(4, max(1, (os.cpu_count() or 2) - 1)))]
            if self.output != "3dsx":
                args.append("--fetch-makerom")
            with self.lock:
                if self.stopping:
                    return
                windows = os.name == "nt"
                self.process = subprocess.Popen(args, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                    stderr=subprocess.STDOUT, cwd=ROOT, encoding="utf-8", errors="replace",
                    start_new_session=not windows, creationflags=subprocess.CREATE_NO_WINDOW if windows else 0)
            with self.process.stdout as stream:
                for raw in stream:
                    line = log_message(raw, work)
                    if line:
                        with self.lock:
                            self.history.append(line)
                            update = status_line(line)
                            if update:
                                self.title, self.done, self.total = update
            code = self.process.wait()
            with self.lock:
                self.process = None
                if self.stopping:
                    return
                if code:
                    if not self.history or status_line(self.history[-1]):
                        raise ValueError(f"Converter stopped with exit code {code}. See Build details.")
                    raise ValueError(self.history[-1].removeprefix("Build stopped").strip())
                result = work / "MSR-3DS"
                if self.output != "3dsx":
                    image.validate(result / image.NAME)
                if self.output != "3ds" and not (result / "3ds/msr3ds/msr3ds.3dsx").is_file():
                    raise ValueError("The Homebrew Launcher application is missing.")
                if os.path.lexists(self.destination):
                    raise FileExistsError("The output folder appeared during the build. It was left unchanged.")
                result.rename(self.destination)
                outcome = "complete"
        except (OSError, ValueError, RuntimeError, subprocess.SubprocessError) as exc:
            error = str(exc).replace(str(Path.home()), "~")
        finally:
            self._finish(outcome, error)

    def _finish(self, outcome, error=""):
        # A cancelled Full build may own thousands of files. Keep the status
        # endpoint responsive until cleanup has finished on slower drives.
        with self.lock:
            self.phase, self.title = "cleaning", "Clearing temporary files"
            self.done = self.total = 0
            self.process = None
            stage, self.stage = self.stage, None
            if self.stopping and outcome != "complete":
                outcome, error = "cancelled", ""
        if stage:
            try:
                stage.cleanup()
            except OSError:
                error = "Could not clear the temporary working folder. Close any open files in it."
        with self.lock:
            self.elapsed = time.monotonic() - self.started
            self.busy, self.phase, self.error = False, outcome, error
            self.title = {"complete": "Build complete", "cancelled": "Build cancelled", "failed": "Build stopped"}[outcome]

    def cancel(self):
        with self.lock:
            if not self.busy or self.stopping or self.phase == "cleaning":
                return
            self.stopping = True
            reading = self.phase == "reading"
            self.title = "Stopping conversion"
            child = self.process
            if child and child.poll() is None:
                try:
                    if os.name == "nt":
                        taskkill = Path(os.environ["SystemRoot"]) / "System32/taskkill.exe"
                        subprocess.run([str(taskkill), "/T", "/F", "/PID", str(child.pid)], timeout=15,
                                       capture_output=True, creationflags=subprocess.CREATE_NO_WINDOW)
                    else:
                        os.killpg(child.pid, signal.SIGTERM)
                except ProcessLookupError:
                    pass
        if reading:
            self._finish("cancelled")

    def reset(self):
        with self.lock:
            self.check_idle()
            self.phase, self.error, self.title = "idle", "", ""
            self.mode = self.output = ""
            self.done = self.total = self.elapsed = 0
            self.destination = None
            self.source = None
            self.history.clear()
