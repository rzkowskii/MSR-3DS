"""Exercise the actual loopback launcher. No browser, network download or game required."""
from html.parser import HTMLParser
import http.client
import io
import json
from pathlib import Path
import sys
import tempfile
import threading
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from builder import launcher, session


# A tiny converter stand-in lets the real session exercise subprocess output and publication.
CHILD = """
from pathlib import Path
import sys
assert Path(sys.argv[1]).read_bytes() == b'disc'
assert '--fetch-makerom' not in sys.argv
out = Path(sys.argv[sys.argv.index('--output') + 1]) / 'MSR-3DS/3ds/msr3ds'
out.mkdir(parents=True)
(out / 'msr3ds.3dsx').write_bytes(b'app')
print('Circuit (1/4)')
"""


class LocalTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name).resolve()
        self.parent = self.root / "Games with spaces"
        self.job = session.Session(parent=self.parent, command=[sys.executable, "-IB", "-c", CHILD])
        space = patch.object(session, "free_bytes", return_value=60 << 30)
        space.start()
        self.addCleanup(space.stop)
        self.addCleanup(self.stop)
        self.args = dict(mode="starter", output="3dsx", size=4, type="iso")

    def stop(self):
        self.job.cancel()
        if self.job.thread:
            self.job.thread.join(15)

    def run_job(self):
        self.job.start()
        self.job.thread.join(15)
        self.assertFalse(self.job.thread.is_alive())
        return self.job.snapshot()


class SessionTests(LocalTests):
    def test_rejects_bad_input_before_writing(self):
        for field, value in (("size", -1), ("size", True), ("size", session.MAX_INPUT + 1),
                             ("type", "../iso"), ("mode", "dev"), ("output", "elf"), ("preset", True)):
            with self.subTest(field=field, value=value), self.assertRaises(ValueError):
                self.job.prepare({**self.args, field: value})
        with patch.object(session, "free_bytes", return_value=1), self.assertRaisesRegex(ValueError, "space"):
            self.job.prepare(self.args)
        self.assertFalse(self.parent.exists())

    def test_chunk_order_busy_and_cancellation(self):
        self.job.prepare(self.args)
        for offset, payload in ((1, b"d"), (0, b""), (0, b"discs")):
            with self.assertRaises(ValueError):
                self.job.append(offset, payload)
        self.job.append(0, b"di")
        for action in (self.job.start, self.job.reset, lambda: self.job.change_parent(self.root),
                       lambda: self.job.prepare(self.args), lambda: self.job.append(0, b"di")):
            with self.assertRaises(ValueError):
                action()
        self.assertEqual(self.job.snapshot()["done"], 2)
        self.job.cancel()
        self.assertEqual(self.job.phase, "cancelled")
        self.assertEqual(list(self.parent.iterdir()), [])
        with self.assertRaises(ValueError):
            self.job.append(2, b"sc")

    @patch.object(session.disc, "inspect")
    def test_status_remains_available_during_cleanup(self, inspect):
        self.job.prepare(self.args)
        self.job.append(0, b"disc")
        stage = self.job.stage
        entered, release = threading.Event(), threading.Event()
        cleanup = stage.cleanup

        def slow_cleanup():
            entered.set()
            release.wait(10)
            cleanup()

        with patch.object(stage, "cleanup", slow_cleanup):
            self.job.start()
            try:
                self.assertTrue(entered.wait(10))
                status = self.job.snapshot()
                self.assertEqual(status["state"], "cleaning")
                self.assertTrue(self.job.busy)
                self.job.cancel()
                with self.assertRaises(ValueError):
                    self.job.reset()
            finally:
                release.set()
                self.job.thread.join(15)
        self.assertEqual(self.job.snapshot()["state"], "complete")
        self.assertFalse(Path(stage.name).exists())

    def test_cancel_while_checking_the_disc(self):
        self.job.prepare(self.args)
        self.job.append(0, b"disc")
        inspecting, release = threading.Event(), threading.Event()

        def hold(path):
            inspecting.set()
            release.wait(10)

        with patch.object(session.disc, "inspect", hold), patch.object(session.subprocess, "Popen") as child:
            self.job.start()
            try:
                self.assertTrue(inspecting.wait(10))
                self.job.cancel()
            finally:
                release.set()
                self.job.thread.join(15)
            child.assert_not_called()
        self.assertEqual(self.job.snapshot()["state"], "cancelled")
        self.assertEqual(list(self.parent.iterdir()), [])

    def test_bad_disc_stops_cleanly(self):
        self.job.prepare(self.args)
        self.job.append(0, b"disc")
        status = self.run_job()
        self.assertEqual(status["state"], "failed")
        self.assertTrue(status["error"])
        self.assertEqual(list(self.parent.iterdir()), [])

    @patch.object(session.disc, "inspect")
    def test_file_and_numbered_destination(self, inspect):
        previous = self.parent / "MSR-3DS"
        previous.mkdir(parents=True)
        (previous / "progress").write_bytes(b"save")
        self.job.prepare(self.args)
        self.job.append(0, b"di")
        self.job.append(2, b"sc")
        status = self.run_job()
        self.assertEqual(status["state"], "complete", status["error"])
        inspect.assert_called_once()
        self.assertEqual((previous / "progress").read_bytes(), b"save")
        target = self.parent / "MSR-3DS (2)"
        self.assertEqual((target / "3ds/msr3ds/msr3ds.3dsx").read_bytes(), b"app")
        self.assertEqual(status["destination"], session.friendly(target))
        self.assertIn("Circuit (1/4)", status["progress"])
        self.job.reset()
        self.assertTrue(self.job.snapshot()["destination"].endswith("MSR-3DS (3)"))
        self.assertFalse(list(self.parent.glob(".msr-*")))

    @patch.object(session.disc, "inspect")
    def test_preselected_disc_and_racing_destination(self, inspect):
        source = self.root / "Track 03.bin"
        source.write_bytes(b"disc")
        self.job.source = source
        self.job.prepare(dict(self.args, preset=True))
        with self.assertRaises(ValueError):
            self.job.append(0, b"edit")
        self.job.destination.mkdir()
        marker = self.job.destination / "keep"
        marker.write_bytes(b"existing")
        self.assertEqual(self.run_job()["state"], "failed")
        inspect.assert_called_once_with(source)
        self.assertEqual(marker.read_bytes(), b"existing")
        self.assertEqual(source.read_bytes(), b"disc")
        self.assertFalse(list(self.parent.glob(".msr-*")))

    @patch.object(session.disc, "inspect")
    def test_converter_error_uses_the_reason_and_shortens_paths(self, inspect):
        self.job.command[-1] = """
import sys
work = sys.argv[sys.argv.index("--output") + 1]
print("PermissionError: Access denied " + repr(work) + " " + "x" * 360)
sys.exit(1)
"""
        self.job.prepare(self.args)
        self.job.append(0, b"disc")
        status = self.run_job()
        self.assertEqual(status["state"], "failed")
        self.assertTrue(status["error"].startswith("PermissionError: Access denied 'workspace'"))
        self.assertLessEqual(len(status["error"]), 300)
        self.assertFalse(list(self.parent.iterdir()))

    @patch.object(session.disc, "inspect")
    def test_unexpected_worker_exit_does_not_report_progress_as_an_error(self, inspect):
        self.job.command[-1] = "print('Circuit 2/8')\nraise SystemExit(7)"
        self.job.prepare(self.args)
        self.job.append(0, b"disc")
        status = self.run_job()
        self.assertEqual(status["state"], "failed")
        self.assertIn("exit code 7", status["error"])
        self.assertEqual(status["progress"], ["Circuit 2/8"])
        self.assertFalse(list(self.parent.iterdir()))

    def test_conversion_counters(self):
        self.assertEqual(session.status_line("Circuit (17/253)"), ("Building circuits", 17, 253))
        self.assertEqual(session.status_line("Garage 2/69"), ("Building garage", 2, 69))
        self.assertEqual(session.status_line("Building menu graphics")[0], "Building artwork")
        self.assertIsNone(session.status_line("Other converter text"))


class WindowTests(LocalTests):
    def setUp(self):
        super().setUp()
        self.app = launcher.Window(self.job)
        self.addCleanup(self.app.server_close)
        thread = threading.Thread(target=self.app.serve_forever, args=(0.05,))
        thread.start()
        self.addCleanup(thread.join, 5)
        self.addCleanup(self.app.shutdown)

    def request(self, path, method="POST", payload=None, **headers):
        client = http.client.HTTPConnection("127.0.0.1", self.app.server_port, timeout=5)
        body = payload if isinstance(payload, bytes) else json.dumps(payload or {}).encode()
        defaults = {"Origin": self.app.origin, "X-MSR-Session": self.app.session_id}
        try:
            client.request(method, path, body if method == "POST" else None, {**defaults, **headers})
            response = client.getresponse()
            return response.status, response.read(), response.headers
        finally:
            client.close()

    def test_only_static_assets_are_public(self):
        self.assertEqual(self.app.server_address[0], "127.0.0.1")
        status, body, headers = self.request("/", "GET")
        self.assertEqual(status, 200)
        self.assertNotIn(self.app.session_id.encode(), body)
        self.assertIn("frame-ancestors 'none'", headers["Content-Security-Policy"])
        self.assertEqual(headers["Cache-Control"], "no-store")
        self.assertEqual(self.request("/app.js", "GET")[0], 200)
        self.assertEqual(self.request("/../build.py", "GET")[0], 404)
        self.assertEqual(self.request("/status", "GET")[0], 404)
        self.assertEqual(self.request("/", "GET", Host="other.invalid")[0], 404)

    def test_controls_and_icons_have_distinct_ids(self):
        class Elements(HTMLParser):
            def handle_starttag(self, tag, attrs):
                fields = dict(attrs)
                if "id" in fields:
                    ids.append(fields["id"])
                    tags[fields["id"]] = tag
                if tag == "use":
                    icons.append(fields["href"].removeprefix("#"))

        ids, tags, icons = [], {}, []
        Elements().feed(self.request("/", "GET")[1].decode())
        self.assertEqual(len(ids), len(set(ids)))
        for name in ("folder", "close", "show", "build"):
            self.assertEqual(tags[name], "button")
        for icon in icons:
            self.assertEqual(tags[icon], "symbol")

    @patch("builder.launcher.choose_folder")
    def test_change_folder_and_dismiss_picker(self, choose):
        root = self.job.parent / "My games"
        root.mkdir(parents=True)
        choose.side_effect = [root, None]
        for _ in range(2):
            code, body, _ = self.request("/folder")
            self.assertEqual(code, 200)
            self.assertEqual(json.loads(body)["destination"], session.friendly(root / "MSR-3DS"))
        self.assertEqual(self.request("/prepare", payload=self.args)[0], 200)
        self.assertEqual(self.request("/folder")[0], 400)
        self.assertEqual(choose.call_count, 2)
        self.assertEqual(self.request("/cancel")[0], 200)

    def test_requests_are_scoped_and_bounded(self):
        for key in ("Origin", "Host", "X-MSR-Session"):
            self.assertEqual(self.request("/prepare", payload=self.args, **{key: "incorrect"})[0], 403)
        self.assertEqual(self.request("/status", payload=b"x" * 4097)[0], 413)
        self.assertEqual(self.request("/status", payload=b"[]")[0], 400)
        self.assertEqual(self.request("/unknown")[0], 404)
        self.assertEqual(self.request("/show")[0], 400)
        self.assertEqual(self.job.phase, "idle")

    def short_upload(self):
        # Model a tab closing with half of its last chunk still in flight.
        handler = object.__new__(launcher.Handler)
        handler.server = self.app
        handler.close_connection = False
        handler.request_version = "HTTP/1.1"
        handler.command, handler.path = "POST", "/chunk"
        handler.requestline = "POST /chunk HTTP/1.1"
        handler.headers = http.client.HTTPMessage()
        for key, value in (("Host", self.app.host), ("Origin", self.app.origin),
                           ("X-MSR-Session", self.app.session_id), ("Content-Length", "4"), ("X-Offset", "0")):
            handler.headers[key] = value
        handler.rfile, handler.wfile = io.BytesIO(b"di"), io.BytesIO()
        return handler

    def test_short_upload_still_reports_an_error_to_a_connected_tab(self):
        self.job.prepare(self.args)
        handler = self.short_upload()
        handler.do_POST()
        headers, body = handler.wfile.getvalue().split(b"\r\n\r\n", 1)
        self.assertIn(b" 400 ", headers.splitlines()[0])
        self.assertIn("Incomplete local transfer", json.loads(body)["error"])
        self.assertEqual(self.job.done, 0)
        self.assertEqual(self.job.phase, "reading")

    def test_tab_disconnect_during_error_reply(self):
        self.job.prepare(self.args)
        self.job.cancel()
        for responses in ([BrokenPipeError()], [None, ConnectionAbortedError()], [None, ConnectionResetError()]):
            with self.subTest(disconnect=type(responses[-1]).__name__):
                handler = self.short_upload()
                with patch.object(handler.wfile, "write", side_effect=responses) as write:
                    handler.do_POST()
                self.assertEqual(write.call_count, len(responses))
                self.assertTrue(handler.close_connection)
                self.assertEqual(self.job.phase, "cancelled")
                self.assertFalse(self.app.finished.is_set())
        self.assertEqual(json.loads(self.request("/reset")[1])["state"], "idle")
        self.assertEqual(self.request("/prepare", payload=self.args)[0], 200)
        self.assertEqual(self.request("/chunk", payload=b"disc", **{"X-Offset": "0"})[0], 200)
        self.assertEqual(self.job.done, 4)

    def test_quit_replies_before_ending_the_launcher(self):
        # The production loop can exit as soon as the handler sets finished.
        # Record the ordering without relying on the OS thread scheduler.
        finished_when_replying = []
        send = launcher.Handler.reply

        def observe(handler, *args):
            finished_when_replying.append(handler.server.finished.is_set())
            return send(handler, *args)

        with patch.object(launcher.Handler, "reply", observe):
            status, body, headers = self.request("/quit")
        self.assertEqual(finished_when_replying, [False])
        self.assertEqual(status, 200)
        self.assertEqual(int(headers["Content-Length"]), len(body))
        self.assertEqual(json.loads(body)["state"], "idle")
        self.assertTrue(self.app.finished.wait(5))

    def test_quit_still_closes_if_the_tab_disconnects(self):
        with patch.object(launcher.Handler, "reply", side_effect=BrokenPipeError) as send:
            with self.assertRaises((http.client.RemoteDisconnected, ConnectionError)):
                self.request("/quit")
            self.assertTrue(self.app.finished.wait(5))
            send.assert_called_once()

    def test_drop_cancel_reset_and_exit(self):
        self.assertEqual(self.request("/prepare", payload=self.args)[0], 200)
        self.assertEqual(self.request("/quit")[0], 400)
        self.assertFalse(self.app.finished.is_set())
        self.assertEqual(self.request("/chunk", payload=b"di")[0], 400)
        self.assertEqual(self.request("/chunk", payload=b"di", **{"X-Offset": "0"})[0], 200)
        self.assertEqual(json.loads(self.request("/status")[1])["done"], 2)
        self.assertEqual(json.loads(self.request("/cancel")[1])["state"], "cancelled")
        self.assertEqual(json.loads(self.request("/reset")[1])["state"], "idle")
        self.assertEqual(self.request("/quit")[0], 200)
        self.assertTrue(self.app.finished.wait(5))


if __name__ == "__main__":
    unittest.main()
