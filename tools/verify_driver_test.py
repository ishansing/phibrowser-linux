#!/usr/bin/env python3
# Copyright 2026 Phinomenon Inc.
# Licensed under the Apache License, Version 2.0; see the LICENSE file.
"""Tests of verify_driver.py. Run: python3 tools/verify_driver_test.py

No X server and no browser: the parsers get recorded tool output, the CDP
client talks to a WebSocket server in the test, and the process tests start
sleep and sh as the stand-ins of Xvfb and the browser.
"""

import base64
import hashlib
import json
import os
import re
import shutil
import signal
import socket
import struct
import subprocess
import sys
import tempfile
import textwrap
import threading
import time
import zlib
import unittest
from unittest import mock

import framework_base
import verify_driver
from verify_driver import Blocked, StepFailed

# Before any test patches it.
REAL_OWN_ADDRESSES = verify_driver.own_addresses

TOOLS_DIR = os.path.dirname(os.path.abspath(__file__))

XPROP_ROOT = "_NET_CLIENT_LIST(WINDOW): window id # 0x400006, 0x80000a\n"
XPROP_WINDOW = ('_NET_WM_PID(CARDINAL) = 2453736\n'
                'WM_NAME(UTF8_STRING) = "Phi"\n')
XWININFO = """
xwininfo: Window id: 0x400006 "Phi"

  Absolute upper-left X:  10
  Absolute upper-left Y:  20
  Relative upper-left X:  0
  Relative upper-left Y:  0
  Width: 1280
  Height: 800
  Depth: 24
  Map State: IsViewable
"""


def alive(pid):
    try:
        with open("/proc/%d/stat" % pid, encoding="utf-8") as f:
            return f.read().rsplit(")", 1)[1].split()[0] != "Z"
    except OSError:
        return False


class PointerReachesTest(unittest.TestCase):
    """A real pointer move right after a window is made can be dropped;
    a gesture waits until the page has seen the pointer."""

    def test_nudges_until_the_page_hovers_and_returns(self):
        moves = []
        answers = iter([False, False, True])
        verify_driver.pointer_reaches(moves.append, lambda: next(answers),
                                      5, interval=0.001)
        self.assertEqual(len(moves), 3)
        self.assertEqual(moves[0], 0)
        self.assertNotEqual(moves[0], moves[1])

    def test_a_pointer_that_never_arrives_fails_the_step(self):
        with self.assertRaises(StepFailed):
            verify_driver.pointer_reaches(lambda _: None, lambda: False,
                                          0.05, interval=0.001)

    def test_hovering_at_once_still_moves_once(self):
        moves = []
        verify_driver.pointer_reaches(moves.append, lambda: True, 5,
                                      interval=0.001)
        self.assertEqual(len(moves), 1)


class DisplayNumberTest(unittest.TestCase):
    """Xvfb -displayfd writes the number and then a newline, in two writes.
    A reader that closes the pipe after the first one makes Xvfb die with
    "Cannot write display number to fd" and frees the number for another
    run."""

    def test_waits_for_the_newline_and_keeps_the_pipe_open(self):
        read_fd, write_fd = os.pipe()
        wrote = []

        def writer():
            os.write(write_fd, b"7")
            time.sleep(0.3)
            try:
                os.write(write_fd, b"\n")
                wrote.append(True)
            except OSError:
                wrote.append(False)
        thread = threading.Thread(target=writer)
        thread.start()
        number = verify_driver.read_display_number(read_fd, 5)
        thread.join()
        os.close(write_fd)
        os.close(read_fd)
        self.assertEqual(number, "7")
        self.assertEqual(wrote, [True])

    def test_nothing_written_answers_empty(self):
        read_fd, write_fd = os.pipe()
        self.assertEqual(verify_driver.read_display_number(read_fd, 0.2), "")
        os.close(write_fd)
        os.close(read_fd)


class WindowManagerTest(unittest.TestCase):
    def test_the_window_manager_starts_with_the_drivers_own_config(self):
        # openbox's default bindings take keys the product uses (Ctrl+Alt+
        # Left/Right switch desktops): the driver must not depend on the
        # caller's environment for a config with one key binding (Alt+F4).
        command = verify_driver.window_manager_command()
        self.assertEqual("openbox", command[0])
        self.assertEqual("--config-file", command[1])
        self.assertTrue(os.path.isfile(command[2]), command)
        with open(command[2], encoding="utf-8") as f:
            text = f.read()
        # Two bindings only: Alt+F4 closes the focused window and Alt+F9
        # iconifies it, as the title bar's buttons do (the onboarding feature
        # uses both); no Ctrl+Alt+arrow, no desktop switching.
        self.assertEqual(2, text.count("<keybind"))
        self.assertIn('<keybind key="A-F4">', text)
        self.assertIn('<keybind key="A-F9">', text)
        keyboard = text.split("<keyboard>")[1].split("</keyboard>")[0]
        self.assertNotIn("Left", keyboard)
        self.assertNotIn("Desktop", keyboard)

    def test_the_mouse_bindings_move_by_the_title_bar_and_resize_by_the_frame(
            self):
        # A scenario with two windows has to put them side by side with a
        # real drag, and one that resizes drags the frame's edge; nothing in
        # the windows' content may be bound.
        with open(verify_driver.window_manager_command()[2],
                  encoding="utf-8") as f:
            text = f.read()
        contexts = re.findall(r'<context name="([^"]*)"', text)
        self.assertEqual(["Titlebar", "BRCorner", "Handle", "Bottom", "Right"],
                         contexts)
        self.assertEqual(5, text.count("<mousebind"))
        self.assertEqual(5, text.count('action="Drag"'))
        self.assertEqual(1, text.count('<action name="Move"/>'))
        self.assertEqual(4, text.count('<action name="Resize"/>'))

    def test_a_callers_xdg_config_home_does_not_change_it(self):
        old = os.environ.get("XDG_CONFIG_HOME")
        os.environ["XDG_CONFIG_HOME"] = "/nonexistent"
        try:
            command = verify_driver.window_manager_command()
        finally:
            if old is None:
                del os.environ["XDG_CONFIG_HOME"]
            else:
                os.environ["XDG_CONFIG_HOME"] = old
        self.assertTrue(os.path.isfile(command[2]))


class ParseTest(unittest.TestCase):
    def test_client_list(self):
        self.assertEqual(["0x400006", "0x80000a"],
                         verify_driver.parse_client_list(XPROP_ROOT))

    def test_client_list_of_a_screen_without_windows(self):
        self.assertEqual([], verify_driver.parse_client_list(
            "_NET_CLIENT_LIST(WINDOW): window id # \n"))
        self.assertEqual([], verify_driver.parse_client_list(
            "_NET_CLIENT_LIST:  not found.\n"))

    def test_window(self):
        window = verify_driver.parse_window("0x400006", XPROP_WINDOW,
                                            XWININFO)
        self.assertEqual(
            verify_driver.Window("0x400006", 2453736, "Phi", 10, 20, 1280,
                                 800, True), window)

    def test_window_that_is_not_mapped_or_has_no_pid(self):
        window = verify_driver.parse_window(
            "0x1", "_NET_WM_PID:  not found.\nWM_NAME:  not found.\n",
            XWININFO.replace("IsViewable", "IsUnMapped"))
        self.assertEqual((None, "", False),
                         (window.pid, window.name, window.viewable))

    def test_devtools_port_file(self):
        self.assertEqual(46357, verify_driver.parse_devtools_port(
            "46357\n/devtools/browser/22a9\n"))
        self.assertIsNone(verify_driver.parse_devtools_port(""))


class InputTest(unittest.TestCase):
    def test_keys_of_a_character(self):
        self.assertEqual(["a"], verify_driver.keys_of("a"))
        self.assertEqual(["7"], verify_driver.keys_of("7"))
        self.assertEqual(["Shift_L", "a"], verify_driver.keys_of("A"))
        self.assertEqual(["Shift_L", "semicolon"], verify_driver.keys_of(":"))
        self.assertEqual(["slash"], verify_driver.keys_of("/"))

    def test_a_character_without_a_key_blocks_instead_of_typing_wrong(self):
        with self.assertRaises(Blocked):
            verify_driver.keys_of(chr(0xE9))


class RecordingXtst:
    """Stands in for libXtst: records the button events."""

    def __init__(self):
        self.buttons = []

    def XTestFakeMotionEvent(self, *args):
        pass

    def XTestFakeButtonEvent(self, _display, button, down, _delay):
        self.buttons.append((button, down))


class ClickTest(unittest.TestCase):
    def _input(self):
        pointer = verify_driver.XInput.__new__(verify_driver.XInput)
        pointer._xtst = RecordingXtst()
        pointer._x = type("X", (), {"XSync": lambda *a: None})()
        pointer._display = 1
        return pointer

    def test_a_click_is_the_left_button_by_default(self):
        pointer = self._input()
        pointer.click(5, 6)
        self.assertEqual([(1, 1), (1, 0)], pointer._xtst.buttons)

    def test_a_right_click_presses_and_releases_button_three(self):
        pointer = self._input()
        pointer.click(5, 6, button=3)
        self.assertEqual([(3, 1), (3, 0)], pointer._xtst.buttons)


class GeometryTest(unittest.TestCase):
    PAGE = {"screen_x": 100, "screen_y": 50, "dpr": 1}
    ELEMENT = {"x": 332.7, "y": 6.9, "width": 720, "height": 30.2}

    def test_the_centre_of_an_element_on_the_screen(self):
        self.assertEqual((793, 72), verify_driver.screen_point(
            self.PAGE, self.ELEMENT, (0, 0)))
        self.assertEqual((1033, 116), verify_driver.screen_point(
            self.PAGE, self.ELEMENT, (240, 44)))

    def test_a_scaled_page_blocks(self):
        with self.assertRaises(Blocked):
            verify_driver.screen_point(dict(self.PAGE, dpr=2), self.ELEMENT,
                                       (0, 0))

    def test_an_element_without_area_blocks(self):
        with self.assertRaises(Blocked):
            verify_driver.screen_point(self.PAGE,
                                       dict(self.ELEMENT, width=0), (0, 0))

    def window(self, wid, x, viewable=True):
        return verify_driver.Window(wid, 1, "w", x, 0, 100, 100, viewable)

    def test_the_window_under_a_point(self):
        windows = [self.window("0x1", 0), self.window("0x2", 500)]
        self.assertEqual("0x2",
                         verify_driver.window_at(windows, 550, 10).id)

    def test_a_point_outside_every_window_blocks(self):
        with self.assertRaises(Blocked):
            verify_driver.window_at([self.window("0x1", 0)], 300, 10)

    def test_a_point_in_two_overlapping_windows_blocks(self):
        windows = [self.window("0x1", 0), self.window("0x2", 50)]
        with self.assertRaises(Blocked):
            verify_driver.window_at(windows, 60, 10)

    def test_a_window_that_is_not_viewable_does_not_count(self):
        windows = [self.window("0x1", 0), self.window("0x2", 50, False)]
        self.assertEqual("0x1", verify_driver.window_at(windows, 60, 10).id)


class FakeCdp:
    """A WebSocket server for one connection: records the request and sends
    |reply| (None: never answers)."""

    def __init__(self, reply):
        self.reply = reply
        self.request = None
        self.server = socket.socket()
        self.server.bind(("127.0.0.1", 0))
        self.server.listen(1)
        self.url = "ws://127.0.0.1:%d/devtools/page/1" % (
            self.server.getsockname()[1])
        self.thread = threading.Thread(target=self.serve, daemon=True)
        self.thread.start()

    def serve(self):
        conn, _ = self.server.accept()
        self.server.close()
        with conn:
            head = b""
            while b"\r\n\r\n" not in head:
                head += conn.recv(4096)
            key = [line.split(b": ")[1] for line in head.split(b"\r\n")
                   if line.lower().startswith(b"sec-websocket-key")][0]
            accept = base64.b64encode(hashlib.sha1(
                key + b"258EAFA5-E914-47DA-95CA-C5AB0DC85B11").digest())
            conn.sendall(b"HTTP/1.1 101 Switching Protocols\r\n"
                         b"Upgrade: websocket\r\nConnection: Upgrade\r\n"
                         b"Sec-WebSocket-Accept: " + accept + b"\r\n\r\n")
            first = conn.recv(2)
            length = first[1] & 0x7F
            if length == 126:
                length = struct.unpack(">H", conn.recv(2))[0]
            mask = conn.recv(4)
            data = b""
            while len(data) < length:
                data += conn.recv(length - len(data))
            self.request = json.loads(bytes(
                b ^ mask[i % 4] for i, b in enumerate(data)))
            if self.reply is None:
                time.sleep(2)
                return
            payload = json.dumps(self.reply).encode()
            if len(payload) < 126:
                header = bytes([0x81, len(payload)])
            elif len(payload) < 65536:
                header = bytes([0x81, 126]) + struct.pack(">H", len(payload))
            else:
                header = bytes([0x81, 127]) + struct.pack(">Q", len(payload))
            conn.sendall(header + payload)


def value_reply(value):
    return {"id": 1, "result": {"result": {"type": "object", "value": value}}}


class CdpTest(unittest.TestCase):
    def test_evaluate_returns_the_value(self):
        fake = FakeCdp(value_reply({"a": 1}))
        self.assertEqual({"a": 1},
                         verify_driver.evaluate_read_only(fake.url, "1+1"))

    def test_every_evaluation_forbids_side_effects(self):
        fake = FakeCdp(value_reply(2))
        verify_driver.evaluate_read_only(fake.url, "1+1")
        fake.thread.join(2)
        self.assertEqual("Runtime.evaluate", fake.request["method"])
        self.assertIs(True, fake.request["params"]["throwOnSideEffect"])
        self.assertEqual("1+1", fake.request["params"]["expression"])

    def test_long_replies(self):
        for size in (200, 70000):
            fake = FakeCdp(value_reply("x" * size))
            self.assertEqual(
                "x" * size, verify_driver.evaluate_read_only(fake.url, "x"))

    def test_an_exception_in_the_page_is_an_error_with_its_text(self):
        fake = FakeCdp({"id": 1, "result": {
            "result": {"type": "object", "subtype": "error"},
            "exceptionDetails": {"text": "Uncaught", "exception": {
                "description": "EvalError: Possible side-effect"}}}})
        with self.assertRaisesRegex(verify_driver.CdpError, "side-effect"):
            verify_driver.evaluate_read_only(fake.url, "x")

    def test_a_page_that_never_answers_times_out(self):
        fake = FakeCdp(None)
        start = time.monotonic()
        with self.assertRaises(verify_driver.CdpError):
            verify_driver.evaluate_read_only(fake.url, "x", timeout=0.3)
        self.assertLess(time.monotonic() - start, 1.5)

    def test_nothing_listening_is_an_error_not_a_hang(self):
        server = socket.socket()
        server.bind(("127.0.0.1", 0))
        port = server.getsockname()[1]
        server.close()
        with self.assertRaises(verify_driver.CdpError):
            verify_driver.evaluate_read_only(
                "ws://127.0.0.1:%d/x" % port, "x", timeout=0.5)

    def test_a_selector_is_data_not_code(self):
        expression = verify_driver.query_expression('a"]);alert(1);//')
        self.assertIn(json.dumps('a"]);alert(1);//'), expression)

    def test_a_style_read_takes_selector_and_property_as_data(self):
        expression = verify_driver.style_expression('a"]);alert(1);//',
                                                    'color");alert(2);//')
        self.assertIn(json.dumps('a"]);alert(1);//'), expression)
        self.assertIn(json.dumps('color");alert(2);//'), expression)
        self.assertIn("getComputedStyle", expression)


def make_png(width, height, rows, colour=2, filters=None):
    """A PNG of |rows| (lists of (r, g, b[, a]) tuples), each line filtered
    with the filter type of |filters| (default 0): the encoder side of the
    filters the reader has to undo."""
    channels = 3 if colour == 2 else 4
    stride = width * channels
    out, prior = b"", bytearray(stride)
    for y, row in enumerate(rows):
        line = bytearray(b for pixel in row for b in pixel)
        kind = (filters or [0] * height)[y]
        coded = bytearray(stride)
        for i in range(stride):
            left = line[i - channels] if i >= channels else 0
            up = prior[i]
            corner = prior[i - channels] if i >= channels else 0
            if kind == 0:
                guess = 0
            elif kind == 1:
                guess = left
            elif kind == 2:
                guess = up
            elif kind == 3:
                guess = (left + up) // 2
            else:
                estimate = left + up - corner
                guess = min((abs(estimate - left), 0, left),
                            (abs(estimate - up), 1, up),
                            (abs(estimate - corner), 2, corner))[2]
            coded[i] = (line[i] - guess) & 255
        out += bytes([kind]) + bytes(coded)
        prior = line

    def chunk(kind, body):
        crc = zlib.crc32(kind + body) & 0xffffffff
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", crc)
    return (b"\x89PNG\r\n\x1a\n" +
            chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, colour,
                                       0, 0, 0)) +
            chunk(b"IDAT", zlib.compress(out)) + chunk(b"IEND", b""))


class PngTest(unittest.TestCase):
    ROWS = [[(255, 255, 255), (255, 133, 133), (0, 0, 0)],
            [(10, 20, 30), (40, 50, 60), (70, 80, 90)],
            [(1, 2, 3), (250, 251, 252), (7, 8, 9)]]

    def test_every_filter_type_is_undone(self):
        for kind in range(5):
            data = make_png(3, 3, self.ROWS, filters=[kind, kind, kind])
            self.assertEqual((255, 133, 133),
                             verify_driver.pixel_at(data, 1, 0), kind)
            self.assertEqual((250, 251, 252),
                             verify_driver.pixel_at(data, 1, 2), kind)
            self.assertEqual((70, 80, 90),
                             verify_driver.pixel_at(data, 2, 1), kind)

    def test_mixed_filters_and_an_alpha_channel(self):
        rows = [[p + (255,) for p in row] for row in self.ROWS]
        data = make_png(3, 3, rows, colour=6, filters=[1, 4, 2])
        self.assertEqual((40, 50, 60), verify_driver.pixel_at(data, 1, 1))

    def test_a_point_off_the_screen_or_a_png_it_cannot_read_is_an_error(self):
        data = make_png(3, 3, self.ROWS)
        with self.assertRaises(ValueError):
            verify_driver.pixel_at(data, 3, 0)
        with self.assertRaises(ValueError):
            verify_driver.pixel_at(b"GIF89a", 0, 0)
        with self.assertRaises(ValueError):  # 16 bit
            verify_driver.pixel_at(data.replace(b"\x08\x02\x00\x00\x00",
                                                b"\x10\x02\x00\x00\x00", 1),
                                   0, 0)


class WaitTest(unittest.TestCase):
    def test_returns_the_first_true_value(self):
        values = iter([None, 0, [], "ready"])
        self.assertEqual("ready", verify_driver.wait_until(
            lambda: next(values), 2, "ready", interval=0.01))

    def test_times_out_naming_what_and_the_last_value(self):
        start = time.monotonic()
        with self.assertRaisesRegex(StepFailed, "two windows.*last: 0"):
            verify_driver.wait_until(lambda: 0, 0.2, "two windows",
                                     interval=0.01)
        self.assertLess(time.monotonic() - start, 1)


class SettledTest(unittest.TestCase):
    def test_returns_the_value_once_two_reads_in_a_row_agree(self):
        values = iter([1, 2, 3, 3, 4])
        self.assertEqual(3, verify_driver.settled(
            lambda: next(values), 2, "the rectangle", interval=0.01))

    def test_a_value_that_keeps_moving_blocks(self):
        counter = iter(range(10 ** 6))
        with self.assertRaisesRegex(Blocked, "the rectangle"):
            verify_driver.settled(lambda: next(counter), 0.2,
                                  "the rectangle", interval=0.01)


class RecorderTest(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp(prefix="verify_driver_test.")
        self.addCleanup(shutil.rmtree, self.dir)
        self.failures = []
        self.recorder = verify_driver.Recorder(
            self.dir, "feature-x",
            on_trouble=lambda step: self.failures.append(step) or
            ["%s.png" % step])

    def result(self):
        with open(os.path.join(self.dir, "result.json"),
                  encoding="utf-8") as f:
            return json.load(f)

    def test_a_step_that_returns_passes(self):
        with self.recorder.step("E1", "one window"):
            self.recorder.note("windows", 1)
        self.recorder.finish()
        result = self.result()
        self.assertEqual("pass", result["result"])
        self.assertEqual("feature-x", result["feature"])
        step = result["steps"][0]
        self.assertEqual(("E1", "one window", "pass", {"windows": 1}),
                         (step["id"], step["text"], step["status"],
                          step["observed"]))

    def test_a_false_expectation_fails_with_evidence_and_stops(self):
        with self.assertRaises(verify_driver.Stop):
            with self.recorder.step("E1", "one window"):
                verify_driver.expect(1 == 2, "saw 2 windows")
        self.recorder.finish()
        step = self.result()["steps"][0]
        self.assertEqual("fail", step["status"])
        self.assertEqual("saw 2 windows", step["detail"])
        self.assertEqual(["E1.png"], step["evidence"])
        self.assertEqual(["E1"], self.failures)
        self.assertEqual("fail", self.result()["result"])

    def test_blocked_is_not_a_failure(self):
        with self.assertRaises(verify_driver.Stop):
            with self.recorder.step("E1", "one window"):
                raise Blocked("no window manager")
        self.recorder.finish()
        self.assertEqual("blocked", self.result()["steps"][0]["status"])
        self.assertEqual("blocked", self.result()["result"])

    def test_an_error_of_the_harness_is_blocked_with_its_traceback(self):
        with self.assertRaises(verify_driver.Stop):
            with self.recorder.step("E1", "one window"):
                raise KeyError("oops")
        self.recorder.finish()
        step = self.result()["steps"][0]
        self.assertEqual("blocked", step["status"])
        self.assertIn("KeyError", step["detail"])

    def test_fail_outranks_blocked_and_pass(self):
        with self.recorder.step("E1", "a"):
            pass
        try:
            with self.recorder.step("E2", "b"):
                raise StepFailed("no")
        except verify_driver.Stop:
            pass
        self.assertEqual("fail", self.recorder.finish())

    def test_no_step_at_all_is_blocked_not_pass(self):
        self.assertEqual("blocked", self.recorder.finish())

    def test_the_result_is_on_disk_after_every_step(self):
        with self.recorder.step("E1", "a"):
            pass
        self.assertEqual("E1", self.result()["steps"][0]["id"])
        self.assertEqual("running", self.result()["result"])

    def test_an_evidence_hook_that_fails_does_not_hide_the_failure(self):
        recorder = verify_driver.Recorder(
            self.dir, "f", on_trouble=lambda step: 1 / 0)
        with self.assertRaises(verify_driver.Stop):
            with recorder.step("E1", "a"):
                raise StepFailed("no")
        self.assertEqual("fail", recorder.finish())


class SecondLaunchTest(unittest.TestCase):
    """Session.launch_again: a launch from another program."""

    def setUp(self):
        self.dir = tempfile.mkdtemp(prefix="verify_driver_test.")
        self.addCleanup(shutil.rmtree, self.dir)
        self.run_id = "test-%d-%s" % (os.getpid(), self.id().split(".")[-1])
        self.processes = verify_driver.Processes(
            self.run_id, self.dir, crash_dir=os.path.join(self.dir, "crash"))
        self.addCleanup(self.processes.teardown)
        self.recorder = verify_driver.Recorder(self.dir, "f")
        os.makedirs(os.path.join(self.dir, "scratch", "home"))

    def session(self, chrome_body):
        chrome = os.path.join(self.dir, "chrome")
        with open(chrome, "w", encoding="utf-8") as f:
            f.write("#!/bin/sh\n" + chrome_body)
        os.chmod(chrome, 0o755)
        # A font directory to give every launch (EmojiFontTest covers it).
        fonts = os.path.join(self.dir, "fonts")
        os.makedirs(fonts, exist_ok=True)
        open(os.path.join(fonts, verify_driver.EMOJI_FONT_FILE), "wb").close()
        session = verify_driver.Session(self.recorder, self.processes, chrome,
                                        emoji_font_dir=fonts)
        session.display = ":99"
        return session

    def running_browser(self, session):
        session.browser = self.processes.spawn("running", ["sleep", "30"])

    def test_the_arguments_and_the_user_data_dir_reach_the_new_process(self):
        record = os.path.join(self.dir, "args")
        session = self.session('echo "$@" > %s\nexit 3\n' % record)
        self.running_browser(session)
        self.assertEqual(3, session.launch_again("http://x/y"))
        with open(record, encoding="utf-8") as f:
            args = f.read()
        self.assertIn("--user-data-dir=" + session.user_data_dir, args)
        self.assertIn("http://x/y", args)
        # It is a hand-over, not a second browser with a port of its own.
        self.assertNotIn("--remote-debugging-port", args)

    def test_the_second_launch_writes_its_dumps_into_the_runs_directory(self):
        record = os.path.join(self.dir, "env")
        session = self.session('echo "$BREAKPAD_DUMP_LOCATION" > %s\n' % record)
        self.running_browser(session)
        session.launch_again()
        with open(record, encoding="utf-8") as f:
            self.assertEqual(os.path.join(self.dir, "crash") + "\n", f.read())

    def test_nothing_running_to_hand_to_blocks(self):
        session = self.session("exit 0\n")
        with self.assertRaisesRegex(Blocked, "no running browser"):
            session.launch_again("http://x/")

    def test_a_process_that_does_not_end_blocks(self):
        session = self.session("sleep 30\n")
        self.running_browser(session)
        with self.assertRaisesRegex(Blocked, "second launch"):
            session.launch_again("http://x/", timeout=0.5)


class DataCoreOverrideTest(unittest.TestCase):
    """One start of a run can go on the old store (or on the data core in an
    old-store run): data_core=False / True on launch and launch_again (a
    first start on the old store, the next on the core, over one user data
    directory). The data core is the default and PHI_LINUX_DATA_CORE=0 asks
    for the old store. The run's
    own environment is not changed."""

    VARIABLE = verify_driver.DATA_CORE_VARIABLE

    def setUp(self):
        self.dir = tempfile.mkdtemp(prefix="verify_driver_test.")
        self.addCleanup(shutil.rmtree, self.dir)
        self.run_id = "test-%d-%s" % (os.getpid(), self.id().split(".")[-1])
        self.processes = verify_driver.Processes(self.run_id, self.dir)
        self.addCleanup(self.processes.teardown)
        self.recorder = verify_driver.Recorder(self.dir, "f")
        os.makedirs(os.path.join(self.dir, "scratch", "home"))
        self.record = os.path.join(self.dir, "record")
        saved = os.environ.get(self.VARIABLE)
        self.addCleanup(self.restore_variable, saved)
        os.environ.pop(self.VARIABLE, None)

    def restore_variable(self, saved):
        if saved is None:
            os.environ.pop(self.VARIABLE, None)
        else:
            os.environ[self.VARIABLE] = saved

    def session(self, chrome_body):
        chrome = os.path.join(self.dir, "chrome")
        with open(chrome, "w", encoding="utf-8") as f:
            f.write("#!/bin/sh\n" + chrome_body)
        os.chmod(chrome, 0o755)
        session = verify_driver.Session(self.recorder, self.processes, chrome)
        session.display = ":99"
        return session

    def recorded(self):
        with open(self.record, encoding="utf-8") as f:
            return f.read().splitlines()

    def again(self, **kwargs):
        session = self.session('echo "[${%s-unset}]" >> %s\n'
                               % (self.VARIABLE, self.record))
        session.browser = self.processes.spawn("running", ["sleep", "30"])
        session.launch_again(emoji_font=False, **kwargs)
        return session

    def test_by_default_a_start_has_the_runs_switch(self):
        os.environ[self.VARIABLE] = "0"
        self.again()
        self.assertEqual(["[0]"], self.recorded())

    def test_data_core_false_starts_on_the_old_store(self):
        self.again(data_core=False)
        self.assertEqual(["[0]"], self.recorded())
        self.assertNotIn(self.VARIABLE, os.environ)

    def test_data_core_true_clears_an_old_store_runs_switch(self):
        os.environ[self.VARIABLE] = "0"
        self.again(data_core=True)
        self.assertEqual(["[unset]"], self.recorded())
        self.assertEqual("0", os.environ[self.VARIABLE])

    def test_the_first_launch_takes_it_and_its_command_file_says_so(self):
        session = self.session('echo "[${%s-unset}]" >> %s\nexit 1\n'
                               % (self.VARIABLE, self.record))
        with self.assertRaisesRegex(StepFailed, "exited"):
            session.launch(emoji_font=False, data_core=False)
        self.assertEqual(["[0]"], self.recorded())
        with open(os.path.join(self.dir, "browser-0.command"),
                  encoding="utf-8") as f:
            self.assertTrue(f.read().startswith("%s=0 " % self.VARIABLE))
        with self.assertRaisesRegex(StepFailed, "exited"):
            session.launch(emoji_font=False)
        self.assertEqual(["[0]", "[unset]"], self.recorded())
        with open(os.path.join(self.dir, "browser-1.command"),
                  encoding="utf-8") as f:
            self.assertFalse(f.read().startswith(self.VARIABLE))


class DataCoreRunTest(unittest.TestCase):
    """data_core_run: whether an environment is a data-core run, as the
    library reads the switch (core_space_source.cc PhiDataCoreEnabled):
    only exactly "0" is the old store."""

    def test_only_zero_is_the_old_store(self):
        variable = verify_driver.DATA_CORE_VARIABLE
        self.assertTrue(verify_driver.data_core_run({}))
        for value in ("", "1", "true", "00", " 0"):
            self.assertTrue(verify_driver.data_core_run({variable: value}),
                            value)
        self.assertFalse(verify_driver.data_core_run({variable: "0"}))


class LayoutPinTest(unittest.TestCase):
    """Session.layout_mode: a launch pins the layout in the preferences file
    when it holds none; launch_again never touches it."""

    def setUp(self):
        self.dir = tempfile.mkdtemp(prefix="verify_driver_test.")
        self.addCleanup(shutil.rmtree, self.dir)
        self.run_id = "test-%d-%s" % (os.getpid(), self.id().split(".")[-1])
        self.processes = verify_driver.Processes(self.run_id, self.dir)
        self.addCleanup(self.processes.teardown)
        self.recorder = verify_driver.Recorder(self.dir, "f")
        os.makedirs(os.path.join(self.dir, "scratch", "home"))
        chrome = os.path.join(self.dir, "chrome")
        with open(chrome, "w", encoding="utf-8") as f:
            f.write("#!/bin/sh\nexit 0\n")
        os.chmod(chrome, 0o755)
        fonts = os.path.join(self.dir, "fonts")
        os.makedirs(fonts)
        open(os.path.join(fonts, verify_driver.EMOJI_FONT_FILE), "wb").close()
        self.session = verify_driver.Session(
            self.recorder, self.processes, chrome, emoji_font_dir=fonts)
        self.session.display = ":99"
        self.path = os.path.join(self.session.user_data_dir, "Phi",
                                 "PhiPreferences.json")

    def launch(self):
        # The stand-in browser exits at once: launch raises, after the pin.
        with self.assertRaises(StepFailed):
            self.session.launch()

    def stored(self):
        with open(self.path, encoding="utf-8") as f:
            return json.load(f)

    def seed(self, data):
        os.makedirs(os.path.dirname(self.path), exist_ok=True)
        with open(self.path, "w", encoding="utf-8") as f:
            json.dump(data, f)

    def test_the_default_is_performance(self):
        self.assertEqual("performance", self.session.layout_mode)
        self.launch()
        self.assertEqual({"layoutMode": "performance"}, self.stored())

    def test_a_feature_may_choose_balanced(self):
        self.session.layout_mode = "balanced"
        self.launch()
        self.assertEqual("balanced", self.stored()["layoutMode"])

    def test_the_keys_a_feature_wrote_are_kept(self):
        self.seed({"schema": 1, "guestModeEnabled": True})
        self.launch()
        self.assertEqual({"schema": 1, "guestModeEnabled": True,
                          "layoutMode": "performance"}, self.stored())

    def test_a_layout_mode_already_in_the_file_is_kept(self):
        self.seed({"layoutMode": "balanced"})
        self.launch()
        self.assertEqual("balanced", self.stored()["layoutMode"])

    def test_none_writes_nothing(self):
        self.session.layout_mode = None
        self.launch()
        self.assertFalse(os.path.exists(self.path))

    def test_none_leaves_a_features_file_as_it_is(self):
        self.session.layout_mode = None
        self.seed({"schema": 1})
        self.launch()
        self.assertEqual({"schema": 1}, self.stored())

    def test_a_restart_keeps_the_mode_the_run_chose(self):
        self.launch()
        self.seed({"layoutMode": "balanced"})
        self.launch()
        self.assertEqual({"layoutMode": "balanced"}, self.stored())

    def test_a_start_after_the_file_was_wiped_pins_again(self):
        # A feature that emulates a first run removes the file (or the whole
        # user data directory): the next start is a fresh directory.
        self.launch()
        os.remove(self.path)
        self.launch()
        self.assertEqual({"layoutMode": "performance"}, self.stored())
        shutil.rmtree(self.session.user_data_dir)
        self.launch()
        self.assertEqual({"layoutMode": "performance"}, self.stored())

    def test_none_pins_no_restart_either(self):
        self.session.layout_mode = None
        self.launch()
        self.launch()
        self.assertFalse(os.path.exists(self.path))

    def test_a_phi_directory_that_is_a_file_is_a_loud_block_naming_the_way_out(self):
        # overlay-store E2 puts a file where the store directory belongs.
        os.makedirs(self.session.user_data_dir)
        with open(os.path.join(self.session.user_data_dir, "Phi"), "w") as f:
            f.write("a file")
        with self.assertRaisesRegex(Blocked, "layout_mode = None"):
            self.session.launch()

    def test_none_launches_over_a_phi_that_is_a_file(self):
        self.session.layout_mode = None
        os.makedirs(self.session.user_data_dir)
        with open(os.path.join(self.session.user_data_dir, "Phi"), "w") as f:
            f.write("a file")
        self.launch()

    def test_launch_again_does_not_pin(self):
        self.session.browser = self.processes.spawn("running", ["sleep", "30"])
        self.session.launch_again("http://x/")
        self.assertFalse(os.path.exists(self.path))


def real_font_dir():
    """The colour emoji font of the framework's checkout (its test copy), or
    None without a checkout."""
    try:
        src = framework_base.chromium_src()
    except framework_base.FrameworkBaseError:
        return None
    return os.path.join(src, "third_party", "blink", "web_tests",
                        "third_party", "NotoColorEmoji")


FONT_DIR = real_font_dir()


class EmojiFontTest(unittest.TestCase):
    """The tested browser sees the system's fonts plus a colour emoji font
    (space-emoji E5), through a fontconfig file of the run's own; a launch
    can ask for the system's fonts alone."""

    def setUp(self):
        self.dir = tempfile.mkdtemp(prefix="verify_driver_test.")
        self.addCleanup(shutil.rmtree, self.dir)
        self.run_id = "test-%d-%s" % (os.getpid(), self.id().split(".")[-1])
        self.processes = verify_driver.Processes(self.run_id, self.dir)
        self.addCleanup(self.processes.teardown)
        self.recorder = verify_driver.Recorder(self.dir, "f")
        os.makedirs(os.path.join(self.dir, "scratch", "home"))
        self.fonts = os.path.join(self.dir, "fonts")
        os.makedirs(self.fonts)
        open(os.path.join(self.fonts, "NotoColorEmoji.ttf"), "wb").close()
        self.record = os.path.join(self.dir, "record")

    def session(self, chrome_body, font_dir=None):
        chrome = os.path.join(self.dir, "chrome")
        with open(chrome, "w", encoding="utf-8") as f:
            f.write("#!/bin/sh\n" + chrome_body)
        os.chmod(chrome, 0o755)
        session = verify_driver.Session(
            self.recorder, self.processes, chrome,
            emoji_font_dir=font_dir or self.fonts)
        session.display = ":99"
        session.browser = self.processes.spawn("running", ["sleep", "30"])
        return session

    def recorded(self):
        with open(self.record, encoding="utf-8") as f:
            return f.read().strip()

    def outside_files(self):
        """The files under the test directory that are not in the run's
        scratch directory, the fake fonts, the record or the logs."""
        found = []
        for root, _, names in os.walk(self.dir):
            for name in names:
                path = os.path.join(root, name)
                if not (path.startswith(os.path.join(self.dir, "scratch")) or
                        path.startswith(self.fonts) or
                        path in (self.record,
                                 os.path.join(self.dir, "chrome")) or
                        name.endswith((".log", ".command", ".json"))):
                    found.append(path)
        return found

    def test_a_launch_gets_a_fontconfig_file_in_the_run_with_the_font(self):
        session = self.session('echo "$FONTCONFIG_FILE" > %s\n' % self.record)
        session.launch_again()
        config = self.recorded()
        scratch = os.path.join(self.dir, "scratch")
        self.assertTrue(config.startswith(scratch + os.sep), config)
        with open(config, encoding="utf-8") as f:
            text = f.read()
        # The system's configuration first, then the one directory added;
        # the cache in the run.
        self.assertIn('<include ignore_missing="no">/etc/fonts/fonts.conf'
                      "</include>", text)
        self.assertIn("<dir>%s</dir>" % self.fonts, text)
        cache = re.search(r"<cachedir>([^<]+)</cachedir>", text).group(1)
        self.assertTrue(cache.startswith(scratch + os.sep), cache)
        self.assertEqual([], self.outside_files())

    def test_the_first_launch_gets_it_too(self):
        session = self.session('echo "$FONTCONFIG_FILE" > %s\nexit 1\n'
                               % self.record)
        session.browser = None
        with self.assertRaisesRegex(StepFailed, "exited"):
            session.launch()
        self.assertTrue(self.recorded().endswith("fonts.conf"))

    def test_the_fontconfig_file_is_well_formed_for_any_path(self):
        import xml.etree.ElementTree as ElementTree
        fonts = os.path.join(self.dir, "a&b <fonts>")
        os.makedirs(fonts)
        open(os.path.join(fonts, verify_driver.EMOJI_FONT_FILE), "wb").close()
        session = self.session('echo "$FONTCONFIG_FILE" > %s\n' % self.record,
                               font_dir=fonts)
        session.launch_again()
        root = ElementTree.parse(self.recorded()).getroot()
        self.assertEqual([fonts], [d.text for d in root.iter("dir")])

    def test_a_launch_without_the_font_has_the_systems_fonts_alone(self):
        os.environ.pop("FONTCONFIG_FILE", None)
        session = self.session('echo "[$FONTCONFIG_FILE]" > %s\n'
                               % self.record)
        session.launch_again(emoji_font=False)
        self.assertEqual("[]", self.recorded())
        self.assertFalse(os.path.exists(os.path.join(self.dir, "scratch",
                                                     "fonts")))

    def test_the_run_says_which_fonts_a_launch_had(self):
        session = self.session("exit 0\n")
        session.launch_again()
        self.assertEqual(self.fonts, self.recorder.info["emoji_font"])
        session.launch_again(emoji_font=False)
        self.assertEqual("none", self.recorder.info["emoji_font"])

    def test_a_missing_font_blocks_the_launch(self):
        session = self.session("exit 0\n",
                               font_dir=os.path.join(self.dir, "nowhere"))
        with self.assertRaisesRegex(Blocked, "colour emoji font"):
            session.launch_again()
        # Without the font it is not needed.
        session.launch_again(emoji_font=False)

    def test_fontconfig_finds_the_real_font_only_with_it(self):
        if not shutil.which("fc-match"):
            self.skipTest("no fc-match on this machine")
        if FONT_DIR is None:
            self.skipTest("no framework checkout")
        if not os.path.exists(os.path.join(FONT_DIR, "NotoColorEmoji.ttf")):
            self.skipTest("no test font at %s" % FONT_DIR)
        session = self.session("fc-match emoji >> %s\n" % self.record,
                               font_dir=FONT_DIR)
        session.launch_again()
        session.launch_again(emoji_font=False)
        with_font, without = self.recorded().splitlines()
        self.assertIn("Noto Color Emoji", with_font)
        self.assertNotIn("Noto Color Emoji", without)


class ProcessesTest(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp(prefix="verify_driver_test.")
        self.addCleanup(shutil.rmtree, self.dir)
        self.run_id = "test-%d-%s" % (os.getpid(), self.id().split(".")[-1])
        self.processes = verify_driver.Processes(self.run_id, self.dir)
        self.addCleanup(self.processes.teardown)

    def test_teardown_stops_what_was_started(self):
        proc = self.processes.spawn("stand-in", ["sleep", "600"])
        self.assertTrue(alive(proc.pid))
        self.processes.teardown()
        self.assertFalse(alive(proc.pid))
        self.assertEqual([], verify_driver.strays(self.run_id))

    def test_teardown_kills_a_tree_that_ignores_sigterm(self):
        pid_file = os.path.join(self.dir, "child.pid")
        self.processes.spawn("stubborn", [
            "sh", "-c", "trap '' TERM; (trap '' TERM; echo $$ > /dev/null; "
            "sleep 600 & echo $! > %s; wait) & wait" % pid_file])
        verify_driver.wait_until(lambda: os.path.exists(pid_file) and
                                 os.path.getsize(pid_file), 5, "child pid")
        with open(pid_file, encoding="utf-8") as f:
            grandchild = int(f.read())
        start = time.monotonic()
        self.processes.teardown(grace=0.3)
        self.assertFalse(alive(grandchild))
        self.assertLess(time.monotonic() - start, 5)
        self.assertEqual([], verify_driver.strays(self.run_id))

    def test_teardown_finds_a_process_that_left_its_group(self):
        pid_file = os.path.join(self.dir, "child.pid")
        self.processes.spawn("escapee", [
            "sh", "-c", "setsid sleep 600 & echo $! > %s" % pid_file])
        verify_driver.wait_until(lambda: os.path.exists(pid_file) and
                                 os.path.getsize(pid_file), 5, "child pid")
        with open(pid_file, encoding="utf-8") as f:
            escapee = int(f.read())
        self.assertIn(escapee, verify_driver.strays(self.run_id))
        self.processes.teardown()
        self.assertFalse(alive(escapee))

    def test_the_output_of_a_process_is_its_log(self):
        proc = self.processes.spawn("talker", ["sh", "-c", "echo hello"])
        proc.wait(5)
        with open(os.path.join(self.dir, "talker.log"),
                  encoding="utf-8") as f:
            self.assertEqual("hello\n", f.read())

    def test_a_process_gets_the_runs_crash_directory(self):
        crash = os.path.join(self.dir, "crash")
        processes = verify_driver.Processes(self.run_id, self.dir,
                                            crash_dir=crash)
        self.addCleanup(processes.teardown)
        processes.spawn("env", ["sh", "-c", "echo $BREAKPAD_DUMP_LOCATION"
                                ]).wait(5)
        with open(os.path.join(self.dir, "env.log"), encoding="utf-8") as f:
            self.assertEqual(crash + "\n", f.read())

    def test_without_a_crash_directory_the_environment_is_not_touched(self):
        self.processes.spawn("env", ["sh", "-c",
                                     "echo x${BREAKPAD_DUMP_LOCATION}x"]
                             ).wait(5)
        with open(os.path.join(self.dir, "env.log"), encoding="utf-8") as f:
            self.assertEqual("xx\n", f.read().replace(
                os.environ.get("BREAKPAD_DUMP_LOCATION", ""), ""))

    def test_the_start_of_the_teardown_is_recorded(self):
        self.assertIsNone(self.processes.teardown_began)
        before = time.time()
        self.processes.teardown()
        self.assertTrue(before <= self.processes.teardown_began <=
                        time.time())

    def test_the_leader_is_told_before_its_group_is(self):
        # The browser should end first and ask its zygote about its
        # children while the zygote is still there.
        stamps = os.path.join(self.dir, "stamps")
        script = (
            'trap \'echo leader $(date +%%s%%N) >> %(f)s; sleep 0.6; exit 0\''
            ' TERM; (trap \'echo member $(date +%%s%%N) >> %(f)s; exit 0\''
            ' TERM; while :; do sleep 0.05; done) & wait' % {"f": stamps})
        self.processes.spawn("group", ["sh", "-c", script])
        time.sleep(0.5)
        self.processes.teardown()
        with open(stamps, encoding="utf-8") as f:
            marks = dict(line.split() for line in f)
        self.assertGreater(
            (int(marks["member"]) - int(marks["leader"])) / 1e9, 0.3)
        self.assertEqual([], verify_driver.strays(self.run_id))

    def test_a_member_that_ignores_sigterm_dies_after_its_leader_ended(self):
        pid_file = os.path.join(self.dir, "member.pid")
        self.processes.spawn("group", [
            "sh", "-c", "trap 'exit 0' TERM; (trap '' TERM; echo $BASHPID_ "
            "> /dev/null; sleep 600 & echo $! > %s; wait) & wait" % pid_file])
        verify_driver.wait_until(lambda: os.path.exists(pid_file) and
                                 os.path.getsize(pid_file), 5, "member pid")
        with open(pid_file, encoding="utf-8") as f:
            member = int(f.read())
        self.processes.teardown(grace=0.3)
        self.assertFalse(alive(member))
        self.assertEqual([], verify_driver.strays(self.run_id))

    def test_strays_of_another_run_are_not_ours(self):
        self.processes.spawn("stand-in", ["sleep", "600"])
        self.assertEqual([], verify_driver.strays(self.run_id + "-other"))


PROXY_NAMES = ("http_proxy", "https_proxy", "all_proxy", "HTTP_PROXY",
               "HTTPS_PROXY", "ALL_PROXY")


EXEMPT = "127.0.0.1,localhost,::1,192.0.2.55"


class OutsideTrapTest(unittest.TestCase):
    """No process of a run reaches a host outside the machine."""

    def setUp(self):
        self.dir = tempfile.mkdtemp(prefix="verify_driver_test.")
        self.addCleanup(shutil.rmtree, self.dir)
        self.run_id = "test-%d-%s" % (os.getpid(), self.id().split(".")[-1])
        self.processes = verify_driver.Processes(self.run_id, self.dir)
        self.addCleanup(self.processes.teardown)
        # A fixed own address (TEST-NET-1, never routed): the tests do not
        # depend on the machine they run on.
        patch = mock.patch.object(verify_driver, "own_addresses",
                                  return_value=["192.0.2.55"])
        patch.start()
        self.addCleanup(patch.stop)

    def child_env(self, env=None):
        self.processes.spawn("env", ["env"], env=env).wait(5)
        with open(os.path.join(self.dir, "env.log"), encoding="utf-8") as f:
            return dict(line.split("=", 1) for line in f.read().splitlines()
                        if "=" in line)

    def test_a_child_gets_the_six_variables_and_the_exemption(self):
        got = self.child_env()
        values = {got[name] for name in PROXY_NAMES}
        self.assertEqual(1, len(values))
        self.assertRegex(values.pop(), r"^http://127\.0\.0\.1:\d+$")
        self.assertEqual(EXEMPT, got["no_proxy"])
        self.assertEqual(EXEMPT, got["NO_PROXY"])

    def test_the_callers_values_do_not_win(self):
        env = {name: "http://proxy.example:3128" for name in PROXY_NAMES}
        env.update(no_proxy="", NO_PROXY="*.example")
        got = self.child_env(env)
        self.assertTrue(all("127.0.0.1" in got[n] for n in PROXY_NAMES))
        self.assertEqual(EXEMPT, got["no_proxy"])
        self.assertEqual(EXEMPT, got["NO_PROXY"])

    def test_the_drivers_own_environment_is_not_changed(self):
        before = {n: os.environ.get(n) for n in PROXY_NAMES}
        self.child_env()
        self.assertEqual(before, {n: os.environ.get(n) for n in PROXY_NAMES})

    def ask(self, request):
        got = self.child_env()
        port = int(got["http_proxy"].rsplit(":", 1)[1])
        with socket.create_connection(("127.0.0.1", port), 5) as conn:
            conn.sendall(request)
            return conn.recv(4096)

    def test_a_request_is_refused_and_its_host_recorded_once(self):
        self.assertIn(b"403", self.ask(
            b"GET http://a.example.org/x HTTP/1.1\r\nHost: a\r\n\r\n"))
        self.ask(b"CONNECT b.example.org:443 HTTP/1.1\r\n\r\n")
        self.ask(b"CONNECT b.example.org:443 HTTP/1.1\r\n\r\n")
        self.assertEqual(["a.example.org", "b.example.org:443"],
                         self.processes.outside_hosts())

    def test_the_machines_own_address_is_exempt_and_not_listed(self):
        # A client that sends such a request to the trap anyway is
        # not an outside host; a neighbour's address still is.
        self.ask(b"GET http://192.0.2.55:8080/ HTTP/1.1\r\n\r\n")
        self.ask(b"CONNECT 192.0.2.55:443 HTTP/1.1\r\n\r\n")
        self.ask(b"GET http://192.0.2.56:8080/ HTTP/1.1\r\n\r\n")
        self.assertEqual(["192.0.2.56:8080"], self.processes.outside_hosts())

    def test_own_addresses_finds_the_route_address_and_no_loopback(self):
        found = REAL_OWN_ADDRESSES()
        self.assertFalse([a for a in found if a.startswith("127.")])
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock:
            try:
                sock.connect(("192.0.2.1", 9))
            except OSError:
                self.skipTest("the machine has no route")
            lan = sock.getsockname()[0]
        if not lan.startswith("127."):
            self.assertIn(lan, found)

    def test_nothing_is_recorded_without_a_request(self):
        self.child_env()
        self.assertEqual([], self.processes.outside_hosts())

    def test_teardown_closes_the_trap(self):
        self.child_env()
        threads = threading.active_count()
        trap = self.processes._trap
        self.processes.teardown()
        self.assertFalse(trap._thread.is_alive())
        self.assertEqual(-1, trap._socket.fileno())
        self.assertLess(threading.active_count(), threads)

    def test_the_run_record_carries_the_hosts(self):
        script = os.path.join(self.dir, "scenario.py")
        with open(script, "w", encoding="utf-8") as f:
            f.write(textwrap.dedent("""
                import os, socket, sys
                sys.path.insert(0, %(tools)r)
                import verify_driver

                def body(recorder, processes):
                    processes.spawn("env", ["env"]).wait(5)
                    with open(os.path.join(%(dir)r, "env.log")) as f:
                        port = [l for l in f if l.startswith("http_proxy=")
                                ][0].strip().rsplit(":", 1)[1]
                    for host in ("z.example.org", "a.example.org",
                                 "z.example.org"):
                        c = socket.create_connection(
                            ("127.0.0.1", int(port)), 5)
                        c.sendall(b"CONNECT " + host.encode() +
                                  b":443 HTTP/1.1\\r\\n\\r\\n")
                        c.recv(100)
                        c.close()
                    with recorder.step("E1", "x"):
                        pass

                sys.exit(verify_driver.run_guarded(%(dir)r, "f", 30, body,
                                                   run_id=%(run_id)r))
                """) % {"tools": TOOLS_DIR, "dir": self.dir,
                        "run_id": self.run_id})
        subprocess.run([sys.executable, script], check=True, timeout=60)
        with open(os.path.join(self.dir, "result.json"),
                  encoding="utf-8") as f:
            info = json.load(f)["info"]
        self.assertEqual(["a.example.org:443", "z.example.org:443"],
                         info["outside_hosts"])


GUARDED = """
import os, sys, time
sys.path.insert(0, %(tools)r)
import verify_driver

def body(recorder, processes):
    proc = processes.spawn("stand-in", ["sleep", "600"])
    with open(os.path.join(%(dir)r, "pid"), "w") as f:
        f.write(str(proc.pid))
    with recorder.step("E1", "first"):
        pass
    with recorder.step("E2", "second"):
        %(action)s

sys.exit(verify_driver.run_guarded(%(dir)r, "f", %(timeout)s, body,
                                   run_id=%(run_id)r))
"""


class RunGuardedTest(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp(prefix="verify_driver_test.")
        self.addCleanup(shutil.rmtree, self.dir)
        self.run_id = "test-%d-%s" % (os.getpid(), self.id().split(".")[-1])

    def run_body(self, action, timeout=30, kill_after=None):
        script = os.path.join(self.dir, "scenario.py")
        with open(script, "w", encoding="utf-8") as f:
            f.write(textwrap.dedent(GUARDED) % {
                "tools": TOOLS_DIR, "dir": self.dir, "action": action,
                "timeout": timeout, "run_id": self.run_id})
        proc = subprocess.Popen([sys.executable, script])
        if kill_after is not None:
            time.sleep(kill_after)
            proc.kill()
        code = proc.wait(30)
        with open(os.path.join(self.dir, "pid"), encoding="utf-8") as f:
            stand_in = int(f.read())
        with open(os.path.join(self.dir, "result.json"),
                  encoding="utf-8") as f:
            return code, stand_in, json.load(f)

    def gone(self, pid):
        verify_driver.wait_until(lambda: not alive(pid), 5, "process gone")
        self.assertEqual([], verify_driver.strays(self.run_id))

    def test_pass_exits_0_and_leaves_no_process(self):
        code, stand_in, result = self.run_body("pass")
        self.assertEqual((0, "pass"), (code, result["result"]))
        self.gone(stand_in)

    def test_failure_exits_1_and_leaves_no_process(self):
        code, stand_in, result = self.run_body(
            "verify_driver.expect(False, 'wrong')")
        self.assertEqual((1, "fail"), (code, result["result"]))
        self.gone(stand_in)

    def test_blocked_exits_2(self):
        code, stand_in, result = self.run_body(
            "raise verify_driver.Blocked('no tool')")
        self.assertEqual((2, "blocked"), (code, result["result"]))
        self.gone(stand_in)

    def test_an_error_outside_a_step_is_blocked_and_leaves_no_process(self):
        script_action = "pass\n    raise RuntimeError('harness bug')"
        code, stand_in, result = self.run_body(script_action)
        self.assertEqual((2, "blocked"), (code, result["result"]))
        self.assertIn("harness bug", result["error"])
        self.gone(stand_in)

    def test_the_global_timeout_fails_the_step_and_leaves_no_process(self):
        start = time.monotonic()
        code, stand_in, result = self.run_body("time.sleep(600)", timeout=1)
        self.assertLess(time.monotonic() - start, 15)
        self.assertEqual((1, "fail"), (code, result["result"]))
        self.assertEqual(("E2", "fail"), (result["steps"][1]["id"],
                                          result["steps"][1]["status"]))
        self.assertIn("global timeout", result["steps"][1]["detail"])
        self.gone(stand_in)

    def test_killing_the_driver_takes_its_processes_with_it(self):
        _, stand_in, _ = self.run_body("time.sleep(600)", kill_after=1.5)
        self.gone(stand_in)


# A stand-in browser: writes its DevTools port into the user data directory
# and answers the two reads launch() and capture() make; records its HOME.
STAND_IN_BROWSER = """#!/usr/bin/env python3
import http.server, os, sys
data = [a.split("=", 1)[1] for a in sys.argv
        if a.startswith("--user-data-dir=")][0]
os.makedirs(data, exist_ok=True)
with open(os.path.join(data, "home"), "w") as f:
    f.write(os.environ.get("HOME", ""))


class Answer(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        body = b"[]" if self.path == "/json/list" else b'{"Browser": "x"}'
        self.send_response(200)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *_):
        pass


server = http.server.HTTPServer(("127.0.0.1", 0), Answer)
with open(os.path.join(data, "DevToolsActivePort"), "w") as f:
    f.write("%d\\n/devtools/browser/x\\n" % server.server_port)
server.serve_forever()
"""


def write_stand_in_browser(directory):
    path = os.path.join(directory, "chrome")
    with open(path, "w", encoding="utf-8") as f:
        f.write(STAND_IN_BROWSER)
    os.chmod(path, 0o755)
    return path


class PeerSessionTest(unittest.TestCase):
    """Session.peer: a second browser of the same run, with a display,
    scratch directory and names of its own."""

    def setUp(self):
        self.dir = tempfile.mkdtemp(prefix="verify_driver_test.")
        self.addCleanup(shutil.rmtree, self.dir)
        self.run_id = "test-%d-%s" % (os.getpid(), self.id().split(".")[-1])
        self.processes = verify_driver.Processes(
            self.run_id, self.dir, crash_dir=os.path.join(self.dir, "crash"))
        self.addCleanup(self.processes.teardown)
        self.recorder = verify_driver.Recorder(self.dir, "f")
        self.chrome = write_stand_in_browser(self.dir)
        self.first = verify_driver.Session(self.recorder, self.processes,
                                           self.chrome)
        # No X server here: a display name that nothing answers on.
        self.first.display = ":98"
        os.makedirs(os.path.join(self.dir, "scratch", "home"))

    def peer(self, label="b"):
        other = self.first.peer(label)
        other.display = ":99"
        os.makedirs(os.path.join(self.dir, "scratch", label, "home"))
        return other

    def files(self):
        return sorted(os.listdir(self.dir))

    def test_a_session_without_a_peer_keeps_its_names(self):
        scratch = os.path.join(self.dir, "scratch")
        self.assertEqual(os.path.join(scratch, "profile"),
                         self.first.user_data_dir)
        self.first.launch(emoji_font=False)
        self.assertIn("browser-0.log", self.files())
        self.assertIn("browser-0.command", self.files())
        with open(os.path.join(self.first.user_data_dir, "home"),
                  encoding="utf-8") as f:
            self.assertEqual(os.path.join(scratch, "home"), f.read())
        self.assertEqual(self.first.capture, self.recorder.on_trouble)
        self.assertEqual(
            [os.path.join(self.dir, "trouble-E1.json"),
             os.path.join(self.dir, "browser-0.log")],
            self.first.capture("E1"))

    def test_the_peer_has_its_own_scratch_and_prefixed_names(self):
        other = self.peer()
        scratch = os.path.join(self.dir, "scratch", "b")
        self.assertEqual(os.path.join(scratch, "profile"),
                         other.user_data_dir)
        self.first.launch(emoji_font=False)
        other.launch(emoji_font=False)
        self.assertTrue(self.first.browser_running())
        self.assertTrue(other.browser_running())
        self.assertNotEqual(self.first.browser.pid, other.browser.pid)
        self.assertIn("browser-0.log", self.files())
        self.assertIn("b-browser-0.log", self.files())
        self.assertIn("b-browser-0.command", self.files())
        self.assertNotIn("browser-1.log", self.files())
        with open(os.path.join(other.user_data_dir, "home"),
                  encoding="utf-8") as f:
            self.assertEqual(os.path.join(scratch, "home"), f.read())

    def test_the_peer_shares_the_runs_records(self):
        other = self.peer()
        with self.recorder.step("E1", "a"):
            other.note("seen", 1)
        self.assertEqual({"seen": 1}, self.recorder._steps[0]["observed"])
        # The first session keeps the trouble hook.
        self.assertEqual(self.first.capture, self.recorder.on_trouble)
        self.assertEqual(self.first.layout_mode, other.layout_mode)

    def test_trouble_captures_both_sessions(self):
        other = self.peer()
        self.first.launch(emoji_font=False)
        other.launch(emoji_font=False)
        with self.assertRaises(verify_driver.Stop):
            with self.recorder.step("E1", "a"):
                raise StepFailed("no")
        evidence = self.recorder._steps[0]["evidence"]
        self.assertEqual(
            [os.path.join(self.dir, name) for name in (
                "trouble-E1.json", "browser-0.log",
                "b-trouble-E1.json", "b-browser-0.log")], evidence)
        with open(os.path.join(self.dir, "b-trouble-E1.json"),
                  encoding="utf-8") as f:
            self.assertTrue(json.load(f)["browser_running"])

    def test_a_peer_whose_capture_fails_leaves_the_first_ones(self):
        other = self.peer()
        other.capture = lambda step: 1 / 0
        evidence = self.first.capture("E1")
        self.assertIn(os.path.join(self.dir, "trouble-E1.json"), evidence)
        failed = os.path.join(self.dir, "b-trouble-error.txt")
        self.assertEqual(failed, evidence[-1])
        with open(failed, encoding="utf-8") as f:
            self.assertIn("ZeroDivisionError", f.read())

    def test_labels_are_checked(self):
        self.peer("b")
        for label in ("b", "", "B", "x-y", "../x", None):
            with self.assertRaises(ValueError, msg=label):
                self.first.peer(label)
        with self.assertRaises(ValueError):
            self.first.peer("c").peer("d")


PEERED = """
import os, sys, time
sys.path.insert(0, %(tools)r)
import verify_driver

def body(recorder, processes):
    first = verify_driver.Session(recorder, processes, %(chrome)r)
    first.display = ":98"
    other = first.peer("b")
    other.display = ":99"
    for session in (first, other):
        os.makedirs(os.path.join(session._scratch, "home"))
        session.launch(emoji_font=False)
    with open(os.path.join(%(dir)r, "pids"), "w") as f:
        f.write("%%d %%d" %% (first.browser.pid, other.browser.pid))
    with recorder.step("E1", "both up"):
        %(action)s

sys.exit(verify_driver.run_guarded(%(log)r, "f", 30, body,
                                   run_id=%(run_id)r))
"""


class PeerRunTest(unittest.TestCase):
    """Both browsers of a run end with it: after a pass, a failure and when
    the driver is killed."""

    def setUp(self):
        self.dir = tempfile.mkdtemp(prefix="verify_driver_test.")
        self.addCleanup(shutil.rmtree, self.dir)
        self.log = os.path.join(self.dir, "log")
        self.run_id = "test-%d-%s" % (os.getpid(), self.id().split(".")[-1])

    def run_body(self, action, kill_after=None, sig=signal.SIGKILL):
        script = os.path.join(self.dir, "scenario.py")
        with open(script, "w", encoding="utf-8") as f:
            f.write(textwrap.dedent(PEERED) % {
                "tools": TOOLS_DIR, "dir": self.dir, "log": self.log,
                "chrome": write_stand_in_browser(self.dir),
                "action": action, "run_id": self.run_id})
        proc = subprocess.Popen([sys.executable, script])
        if kill_after is not None:
            verify_driver.wait_until(
                lambda: os.path.exists(os.path.join(self.dir, "pids")), 20,
                "both stand-ins")
            proc.send_signal(sig)
        code = proc.wait(60)
        with open(os.path.join(self.dir, "pids"), encoding="utf-8") as f:
            pids = [int(p) for p in f.read().split()]
        return code, pids

    def gone(self, pids):
        for pid in pids:
            verify_driver.wait_until(lambda: not alive(pid), 10,
                                     "process %d gone" % pid)
        self.assertEqual([], verify_driver.strays(self.run_id))

    def test_both_end_after_a_pass(self):
        code, pids = self.run_body("pass")
        self.assertEqual(0, code)
        self.gone(pids)
        self.assertFalse(os.path.exists(os.path.join(self.log, "scratch")))

    def test_both_end_after_a_failure(self):
        code, pids = self.run_body("verify_driver.expect(False, 'wrong')")
        self.assertEqual(1, code)
        self.gone(pids)
        with open(os.path.join(self.log, "result.json"),
                  encoding="utf-8") as f:
            evidence = json.load(f)["steps"][0]["evidence"]
        self.assertIn(os.path.join(self.log, "b-trouble-E1.json"), evidence)

    def test_both_end_when_the_driver_is_told_to_stop(self):
        _, pids = self.run_body("time.sleep(600)", kill_after=True,
                                sig=signal.SIGTERM)
        self.gone(pids)
        self.assertFalse(os.path.exists(os.path.join(self.log, "scratch")))

    def test_both_end_when_the_driver_is_killed(self):
        _, pids = self.run_body("time.sleep(600)", kill_after=True)
        self.gone(pids)


CRASHING = """
import os, sys, time
sys.path.insert(0, %(tools)r)
import minidump_fixture
import verify_driver

def body(recorder, processes):
    crash = %(dir)r + "/crash"
    processes.spawn("stand-in", ["sleep", "600"])
    with recorder.step("E1", "first"):
        pass
    %(action)s

sys.exit(verify_driver.run_guarded(%(dir)r, "f", 30, body,
                                   run_id=%(run_id)r))
"""


class CrashRunTest(unittest.TestCase):
    """What a run does with the dumps its browsers left."""

    def setUp(self):
        self.dir = tempfile.mkdtemp(prefix="verify_driver_test.")
        self.addCleanup(shutil.rmtree, self.dir)
        self.run_id = "test-%d-%s" % (os.getpid(), self.id().split(".")[-1])

    def run_with(self, action):
        script = os.path.join(self.dir, "scenario.py")
        with open(script, "w", encoding="utf-8") as f:
            f.write(textwrap.dedent(CRASHING) % {
                "tools": TOOLS_DIR, "dir": self.dir, "action": action,
                "run_id": self.run_id})
        code = subprocess.Popen([sys.executable, script]).wait(60)
        with open(os.path.join(self.dir, "result.json"),
                  encoding="utf-8") as f:
            return code, json.load(f)

    DUMP = ("os.makedirs(crash + '/pending', exist_ok=True); "
            "open(crash + '/pending/a.dmp', 'wb').write("
            "minidump_fixture.build(%s, %s, top=%s, module=%s))")

    def write_dump(self, code, when, top="{}", module="{}"):
        return self.DUMP % (code, when, top, module)

    def test_the_runs_crash_directory_is_its_own(self):
        code, result = self.run_with(
            "recorder.note('d', os.environ.get('BREAKPAD_DUMP_LOCATION'))\n"
            "    processes.spawn('env', ['sh', '-c', 'echo $BREAKPAD_DUMP_"
            "LOCATION > ' + crash + '.env']).wait(5)")
        with open(os.path.join(self.dir, "crash.env"),
                  encoding="utf-8") as f:
            self.assertEqual(os.path.join(self.dir, "crash"),
                             f.read().strip())
        self.assertEqual("pass", result["result"])

    def test_a_real_crash_before_the_teardown_fails_the_run(self):
        code, result = self.run_with(self.write_dump(
            11, "int(time.time()) - 5", module="{'ptype': 'renderer'}"))
        self.assertEqual((1, "fail"), (code, result["result"]))
        self.assertEqual(1, len(result["crash"]["failures"]))
        self.assertIn("renderer", result["crash"]["failures"][0])
        self.assertIn("SIGSEGV", result["crash"]["failures"][0])
        self.assertTrue(os.path.exists(
            os.path.join(self.dir, "crash", "pending", "a.dmp")))

    def test_a_dump_without_crashing_is_listed_and_passes(self):
        code, result = self.run_with(self.write_dump(
            "0xffffffff", "int(time.time()) - 5",
            top="{'DumpWithoutCrashing-file': 'a.cc', "
                "'DumpWithoutCrashing-line': '7'}"))
        self.assertEqual((0, "pass"), (code, result["result"]))
        self.assertEqual([{"where": "a.cc:7", "count": 1}],
                         result["crash"]["without_crashing"])

    def test_a_real_crash_after_the_teardown_began_passes(self):
        code, result = self.run_with(self.write_dump(
            11, "int(time.time()) + 100"))
        self.assertEqual((0, "pass"), (code, result["result"]))
        self.assertEqual(1, result["crash"]["after_teardown"])

    def test_a_real_crash_fails_a_run_that_was_blocked_too(self):
        code, result = self.run_with(
            self.write_dump(11, "int(time.time()) - 5") +
            "\n    raise RuntimeError('harness')")
        self.assertEqual("fail", result["result"])

    def test_no_crash_directory_content_is_a_clean_record(self):
        code, result = self.run_with("pass")
        self.assertEqual((0, "pass"), (code, result["result"]))
        self.assertEqual([], result["crash"]["failures"])
        self.assertEqual(0, result["crash"]["total"])


if __name__ == "__main__":
    unittest.main()
