# Copyright 2026 Phinomenon Inc.
# Licensed under the Apache License, Version 2.0; see the LICENSE file.
"""Drives the real browser for the verify-phi-linux skill (x64, X11).

A library; tools/verify.py is the command. One scenario runs in one
run_guarded() call, which owns everything the scenario starts:

- Processes: every process is started in its own session with the run's id
  in its environment, dies with the driver, and is stopped by teardown()
  whatever the scenario did. Nothing is ever killed by name.
- Recorder: one record per step (pass, fail or blocked, what was observed,
  evidence paths), written to result.json in the run's log directory after
  every step.
- A global timeout: when it expires the running step fails, evidence is
  captured, everything is stopped and the driver exits.

Session is the scenario's view of the browser: its own Xvfb (the display
number comes from Xvfb -displayfd), a window manager, the browser on a fresh
user data directory with its DevTools port chosen by the browser, real input
through XTest, and reads. The rules it enforces:

- Input is real: keys and clicks are XTest events on the X server. CDP is
  never used to act: the only CDP call is Runtime.evaluate with
  throwOnSideEffect, on expressions this file fixes; a feature passes CSS
  selectors, never code.
- No coordinates in a scenario: click_element() reads the element's
  rectangle and the page's position until they hold still, and refuses to
  click where two of the browser's windows overlap or none is.
- Every wait, tool and socket has a timeout.

Nothing here knows the product's pages, selectors, log lines or files: those
belong to the feature files. The browser is driven as any Chromium is
(--user-data-dir, --remote-debugging-port, DevToolsActivePort).
"""

import base64
import collections
import contextlib
import ctypes
import datetime
import fcntl
import hashlib
import json
import os
import re
import select
import shlex
import shutil
import signal
import socket
import struct
import subprocess
import sys
import threading
import time
import zlib
import traceback
import urllib.request
import xml.sax.saxutils

import crash_dumps

RUN_VARIABLE = "PHI_VERIFY_RUN"
# Where Chromium's crash handler writes its dumps (chrome/app/
# chrome_crash_reporter_client.cc): without it, always under the real home's
# config directory, whatever --user-data-dir says.
CRASH_VARIABLE = "BREAKPAD_DUMP_LOCATION"
# The data core's run-time switch (client/store/data_core_host.h). The data
# core is the default; "0" opens the old store: verify.py sets it for an
# old-store run (--old-store), launch(data_core=...) overrides it for one
# start.
DATA_CORE_VARIABLE = "PHI_LINUX_DATA_CORE"
OLD_STORE_VALUE = "0"


def data_core_run(env=None):
    """Whether |env| (default: this process's) is a data-core run: anything
    but exactly "0", as the library reads it (core_space_source.cc
    PhiDataCoreEnabled). The seed tool and the browser inherit it."""
    env = os.environ if env is None else env
    return env.get(DATA_CORE_VARIABLE) != OLD_STORE_VALUE
TOOLS = ("Xvfb", "openbox", "xprop", "xwininfo", "scrot")
TOOL_TIMEOUT = 10  # Seconds, for xprop, xwininfo and scrot.
EXIT_CODES = {"pass": 0, "fail": 1, "blocked": 2}

_LIBC = ctypes.CDLL(None, use_errno=True)
_PR_SET_PDEATHSIG = 1


class StepFailed(Exception):
    """An expectation is false: the product did not do what the step says."""


class Blocked(Exception):
    """The step cannot be judged: the harness or its environment is short."""


class Stop(Exception):
    """A step failed or was blocked; the scenario ends here."""


class CdpError(Exception):
    """A read over the DevTools protocol did not give a value."""


def expect(condition, detail):
    if not condition:
        raise StepFailed(detail)


def wait_until(probe, timeout, what, interval=0.1, show=repr):
    """Polls |probe| until it returns something true and returns that;
    StepFailed after |timeout| seconds, naming |what| and the last value."""
    deadline = time.monotonic() + timeout
    while True:
        value = probe()
        if value:
            return value
        if time.monotonic() >= deadline:
            raise StepFailed("timed out after %gs waiting for %s; last: %s" %
                             (timeout, what, show(value)))
        time.sleep(interval)


def settled(read, timeout, what, interval=0.15):
    """Returns read() once two reads |interval| apart agree: a layout that
    is still moving is not clicked. Blocked after |timeout| seconds."""
    deadline = time.monotonic() + timeout
    value = read()
    while True:
        time.sleep(interval)
        again = read()
        if again == value:
            return value
        if time.monotonic() >= deadline:
            raise Blocked("%s did not hold still for %gs" % (what, timeout))
        value = again


# Records.


class Recorder:
    """The step records of one scenario, kept on disk in result.json."""

    def __init__(self, log_dir, feature, on_trouble=None):
        self.log_dir = log_dir
        self.on_trouble = on_trouble  # step id -> evidence paths
        self.info = {}
        self._feature = feature
        self._steps = []
        self._current = None
        self._started = time.monotonic()
        self._started_at = datetime.datetime.now(
            datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")
        self._lock = threading.RLock()

    def _write(self, result, error=None, strays=(), crashes=None):
        record = {"feature": self._feature, "result": result,
                  "started": self._started_at,
                  "seconds": round(time.monotonic() - self._started, 1),
                  "info": self.info, "steps": self._steps}
        if error:
            record["error"] = error
        if strays:
            record["strays_killed"] = list(strays)
        if crashes is not None:
            record["crash"] = crashes
        path = os.path.join(self.log_dir, "result.json")
        with open(path + ".tmp", "w", encoding="utf-8") as f:
            json.dump(record, f, indent=1)
            f.write("\n")
        os.replace(path + ".tmp", path)

    def _close(self, status, detail=""):
        step = self._current
        if step is None:
            return
        self._current = None
        step["status"] = status
        step["seconds"] = round(time.monotonic() - step.pop("_start"), 1)
        if detail:
            step["detail"] = detail
        if status != "pass" and self.on_trouble:
            try:
                step["evidence"] = list(self.on_trouble(step["id"]))
            except Exception:
                step["evidence_error"] = traceback.format_exc()
        self._write("running")

    @contextlib.contextmanager
    def step(self, step_id, text):
        """One step of a scenario: passes when the block returns."""
        with self._lock:
            self._current = {"id": step_id, "text": text, "status": "running",
                             "observed": {}, "_start": time.monotonic()}
            self._steps.append(self._current)
        try:
            yield
        except StepFailed as failure:
            status, detail = "fail", str(failure)
        except Blocked as blocked:
            status, detail = "blocked", str(blocked)
        except Exception:
            status, detail = "blocked", ("error in the harness or the "
                                         "scenario:\n" +
                                         traceback.format_exc())
        else:
            status, detail = "pass", ""
        with self._lock:
            self._close(status, detail)
        if status != "pass":
            raise Stop()

    def note(self, key, value):
        """Records what the running step observed."""
        with self._lock:
            if self._current is not None:
                self._current["observed"][key] = value

    def fail_running(self, detail):
        """Fails the step that is running; a record of its own if none is."""
        with self._lock:
            if self._current is None:
                self._current = {"id": "(between steps)", "text": "",
                                 "status": "running", "observed": {},
                                 "_start": time.monotonic()}
                self._steps.append(self._current)
            self._close("fail", detail)

    def finish(self, error=None, strays=(), crashes=None):
        """Writes the final record; returns pass, fail or blocked. A real
        crash in |crashes| (crash_dumps.scan) fails the run."""
        with self._lock:
            statuses = {step["status"] for step in self._steps}
            if "fail" in statuses or (crashes or {}).get("failures"):
                result = "fail"
            elif error or statuses != {"pass"}:
                result = "blocked"
            else:
                result = "pass"
            self._write(result, error, strays, crashes)
            return result


# Processes.


def _die_with_parent():
    _LIBC.prctl(_PR_SET_PDEATHSIG, signal.SIGKILL)


def _alive(pid):
    try:
        with open("/proc/%d/stat" % pid, encoding="utf-8") as f:
            return f.read().rsplit(")", 1)[1].split()[0] != "Z"
    except OSError:
        return False


def strays(run_id):
    """The pids of the live processes started for the run |run_id|, by the
    run's id in their environment."""
    marker = ("%s=%s" % (RUN_VARIABLE, run_id)).encode()
    found = []
    for name in os.listdir("/proc"):
        if not name.isdigit() or int(name) == os.getpid():
            continue
        try:
            with open("/proc/%s/environ" % name, "rb") as f:
                environ = f.read().split(b"\0")
        except OSError:
            continue
        if marker in environ and _alive(int(name)):
            found.append(int(name))
    return found


def _group_alive(pgid):
    """True while some process of the process group |pgid| exists."""
    try:
        os.killpg(pgid, 0)
    except OSError:
        return False
    return True


SIOCGIFADDR = 0x8915  # linux/sockios.h; the address is at bytes 20-23.


def own_addresses():
    """The machine's own non-loopback IPv4 addresses, sorted: the address of
    the default route (no packet is sent; what features' lan_address() finds)
    and the address of every interface (SIOCGIFADDR, no new dependency). A
    request to one of them never leaves the machine."""
    found = set()
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock:
        try:
            sock.connect(("192.0.2.1", 9))
            found.add(sock.getsockname()[0])
        except OSError:
            pass
        for _, name in socket.if_nameindex():
            try:
                request = struct.pack("256s", name.encode()[:15])
                reply = fcntl.ioctl(sock.fileno(), SIOCGIFADDR, request)
                found.add(socket.inet_ntoa(reply[20:24]))
            except OSError:
                pass  # An interface without an IPv4 address.
    return sorted(a for a in found if not a.startswith("127."))


class OutsideTrap:
    """A local listener that stands in for every host outside the
    machine. spawn() points the six proxy variables of each process at it
    and exempts only the loopback hosts (Chromium and the client's libcurl
    leave loopback out of a proxy anyway; the exemption is for the tool's
    own reads of the debugging port) and the machine's own
    addresses (a page served to the machine's own address is how a plain
    http page looks "not secure"; such a request never leaves the machine).
    It keeps the host of each request
    line (never a header or a body) and refuses the request with 403."""

    NAMES = ("http_proxy", "https_proxy", "all_proxy", "HTTP_PROXY",
             "HTTPS_PROXY", "ALL_PROXY")
    LOOPBACK = ("127.0.0.1", "localhost", "::1")

    def __init__(self):
        self.own = own_addresses()
        self.exempt = ",".join(self.LOOPBACK + tuple(self.own))
        self.seen = []
        self.when = []  # Seconds since the trap opened, one per seen entry.
        self._opened = time.time()
        self._lock = threading.Lock()
        self._socket = socket.socket()
        self._socket.bind(("127.0.0.1", 0))
        self._socket.listen(16)
        self._socket.settimeout(0.5)
        self._done = threading.Event()
        self.address = "http://127.0.0.1:%d" % self._socket.getsockname()[1]
        self._thread = threading.Thread(target=self._serve, daemon=True)
        self._thread.start()

    def environment(self):
        env = {name: self.address for name in self.NAMES}
        env["no_proxy"] = env["NO_PROXY"] = self.exempt
        return env

    def _record(self, host):
        with self._lock:
            self.seen.append(host)
            self.when.append(round(time.time() - self._opened, 1))

    def _serve(self):
        while not self._done.is_set():
            try:
                conn, _ = self._socket.accept()
            except OSError:
                continue
            try:
                conn.settimeout(2)
                line = conn.recv(4096).split(b"\r\n", 1)[0].decode(
                    errors="replace").split(" ")
                target = line[1] if len(line) > 1 else "?"
                # The host only: CONNECT host:port, or the host of a URL.
                if "://" in target:
                    target = target.split("://", 1)[1].split("/", 1)[0]
                self._record(target.split("@")[-1])
                conn.sendall(b"HTTP/1.1 403 Forbidden\r\n"
                             b"Content-Length: 0\r\n\r\n")
            except OSError:
                self._record("?")
            finally:
                conn.close()

    def _is_own(self, host):
        # host or host:port; an IPv4 address of this machine.
        return host.rsplit(":", 1)[0] in self.own

    def hosts(self):
        with self._lock:
            return sorted(h for h in set(self.seen) if not self._is_own(h))

    def close(self):
        self._done.set()
        self._thread.join(5)
        self._socket.close()


class Processes:
    """The processes of one run."""

    def __init__(self, run_id, log_dir, crash_dir=None):
        self.run_id = run_id
        self.log_dir = log_dir
        # Every process gets this as its crash directory: the dumps of a run
        # stay in the run and nothing is written under the real home.
        self.crash_dir = crash_dir
        self.teardown_began = None  # time.time() when teardown() started.
        self._started = []
        self._trap = None  # Opened by the first spawn().

    @property
    def trap(self):
        if self._trap is None:
            self._trap = OutsideTrap()
        return self._trap

    def outside_hosts(self):
        """The hosts outside the machine that processes asked for, sorted,
        each once (recorded, not judged here)."""
        return self._trap.hosts() if self._trap else []

    def spawn(self, name, argv, env=None, pass_fds=(), unset=()):
        """Starts |argv| in its own session; its output is <name>.log.
        |unset|: names removed from the inherited environment."""
        full_env = dict(os.environ)
        full_env.update(env or {})
        for variable in unset:
            full_env.pop(variable, None)
        # Last, so neither the caller nor a step can open a way out.
        full_env.update(self.trap.environment())
        full_env[RUN_VARIABLE] = self.run_id
        if self.crash_dir:
            full_env[CRASH_VARIABLE] = self.crash_dir
        with open(os.path.join(self.log_dir, name + ".log"), "wb") as log:
            # The child must die with this process even when it is killed
            # outright; nothing else here runs between fork and exec.
            proc = subprocess.Popen(
                argv, env=full_env, stdin=subprocess.DEVNULL, stdout=log,
                stderr=subprocess.STDOUT, start_new_session=True,
                pass_fds=pass_fds, preexec_fn=_die_with_parent)
        self._started.append(proc)
        return proc

    def _signal_all(self, sig):
        for proc in reversed(self._started):
            try:
                os.killpg(proc.pid, sig)
            except OSError:
                pass

    def _end_leaders(self, settle):
        """SIGTERM to each process spawn() started (the last first, the
        browser before the display), not to its group, and a wait of up to
        |settle| seconds in all for each to end. A browser ended alone asks
        its zygote about its children while the zygote is still there; a
        whole group stopped at once makes it report (and dump) that it
        could not ask."""
        deadline = time.monotonic() + settle
        for proc in reversed(self._started):
            if proc.poll() is not None:
                continue
            try:
                os.kill(proc.pid, signal.SIGTERM)
            except OSError:
                continue
            try:
                proc.wait(max(0, deadline - time.monotonic()))
            except subprocess.TimeoutExpired:
                pass

    def teardown(self, grace=5, settle=2):
        """Stops everything spawn() started and whatever those started:
        SIGTERM to the leaders (see _end_leaders), then to their groups,
        SIGKILL after |grace| seconds. Returns the pids that had left their
        process group and were killed by the run's id."""
        self.teardown_began = time.time()
        self._end_leaders(settle)
        self._signal_all(signal.SIGTERM)
        deadline = time.monotonic() + grace
        for proc in self._started:
            try:
                proc.wait(max(0, deadline - time.monotonic()))
            except subprocess.TimeoutExpired:
                pass
            # The leader may have ended before the group was told (see
            # _end_leaders): wait for the others of its group too.
            while _group_alive(proc.pid) and time.monotonic() < deadline:
                time.sleep(0.02)
        self._signal_all(signal.SIGKILL)
        for proc in self._started:
            try:
                proc.wait(5)
            except subprocess.TimeoutExpired:
                pass
        self._started = []
        if self._trap is not None:
            self._trap.close()
        left = strays(self.run_id)
        for pid in left:
            try:
                os.kill(pid, signal.SIGKILL)
            except OSError:
                pass
        deadline = time.monotonic() + 5
        while strays(self.run_id) and time.monotonic() < deadline:
            time.sleep(0.05)
        return left


def run_guarded(log_dir, feature, timeout, body, run_id=None):
    """Runs body(recorder, processes) as one scenario and returns its exit
    code (EXIT_CODES). Whatever body does, the processes are stopped, the
    scratch directory (<log_dir>/scratch) is removed and result.json is
    written; after |timeout| seconds the running step fails and the driver
    exits from the watchdog thread, also when body is stuck in a call."""
    os.makedirs(log_dir, exist_ok=True)
    run_id = run_id or "%d-%d" % (os.getpid(), time.time())
    recorder = Recorder(log_dir, feature)
    crash_dir = os.path.join(log_dir, "crash")
    os.makedirs(crash_dir, exist_ok=True)
    processes = Processes(run_id, log_dir, crash_dir=crash_dir)
    lock = threading.Lock()
    state = {"over": False}

    def clean_up():
        """Stops everything; returns the strays killed and what the dumps
        of the run's crash directory say (read after the teardown, when
        nothing writes any more; the handler is given time to finish a dump
        before it)."""
        crash_dumps.wait_for_writers(crash_dir)
        killed = processes.teardown()
        recorder.info["outside_hosts"] = processes.outside_hosts()
        crashes = crash_dumps.scan(crash_dir, processes.teardown_began)
        shutil.rmtree(os.path.join(log_dir, "scratch"), ignore_errors=True)
        return killed, crashes

    def on_timeout():
        with lock:
            if state["over"]:
                return
            state["over"] = True
        recorder.fail_running("global timeout of %gs" % timeout)
        killed, crashes = clean_up()
        recorder.finish(strays=killed, crashes=crashes)
        os._exit(EXIT_CODES["fail"])

    def on_sigterm(_signum, _frame):
        raise KeyboardInterrupt("SIGTERM")

    watchdog = threading.Timer(timeout, on_timeout)
    watchdog.daemon = True
    watchdog.start()
    previous = signal.signal(signal.SIGTERM, on_sigterm)
    error = None
    try:
        body(recorder, processes)
    except Stop:
        pass
    except BaseException:
        error = traceback.format_exc()
    with lock:
        timed_out, state["over"] = state["over"], True
    if timed_out:
        time.sleep(600)  # The watchdog is cleaning up and exits for us.
    watchdog.cancel()
    killed, crashes = clean_up()
    signal.signal(signal.SIGTERM, previous)
    return EXIT_CODES[recorder.finish(error=error, strays=killed,
                                      crashes=crashes)]


# Reads of the X server.

Window = collections.namedtuple("Window",
                                "id pid name x y width height viewable")


def parse_client_list(xprop_output):
    """The window ids of xprop -root _NET_CLIENT_LIST: the top-level windows
    the window manager manages."""
    return re.findall(r"0x[0-9a-f]+", xprop_output.partition("#")[2])


def parse_window(window_id, xprop_output, xwininfo_output):
    """A Window from xprop -id ID _NET_WM_PID WM_NAME and xwininfo -id ID."""
    def number(label):
        match = re.search(r"%s:\s+(-?\d+)" % label, xwininfo_output)
        return int(match.group(1)) if match else 0

    pid = re.search(r"_NET_WM_PID\(CARDINAL\) = (\d+)", xprop_output)
    name = re.search(r'WM_NAME\(\w+\) = "(.*)"', xprop_output)
    return Window(window_id, int(pid.group(1)) if pid else None,
                  name.group(1) if name else "",
                  number("Absolute upper-left X"),
                  number("Absolute upper-left Y"), number("Width"),
                  number("Height"),
                  "Map State: IsViewable" in xwininfo_output)


def window_at(windows, x, y):
    """The one viewable window of |windows| that has the point; Blocked when
    there is none or more than one (which one is on top is not known here:
    raise the window first)."""
    hit = [w for w in windows if w.viewable and
           w.x <= x < w.x + w.width and w.y <= y < w.y + w.height]
    if len(hit) != 1:
        raise Blocked("the point %d,%d is in %d of the browser's viewable "
                      "windows (%s); a click there could land anywhere" %
                      (x, y, len(hit), ", ".join(w.id for w in hit) or "-"))
    return hit[0]


def screen_point(page, element, viewport_at):
    """The screen position of the centre of |element| (a query() item) in
    |page| (a page() value). |viewport_at| is where the page's viewport is
    inside its top-level window, in pixels: (0, 0) for a page that fills its
    window."""
    if page["dpr"] != 1:
        raise Blocked("the page's devicePixelRatio is %s; only 1 is handled"
                      % page["dpr"])
    if element["width"] <= 0 or element["height"] <= 0:
        raise Blocked("the element has no area: %r" % (element,))
    return (round(page["screen_x"] + viewport_at[0] + element["x"] +
                  element["width"] / 2),
            round(page["screen_y"] + viewport_at[1] + element["y"] +
                  element["height"] / 2))


# Reads of the screen: what the user sees is the pixels. A page's own
# computed style can be read too (Session.computed_style): getComputedStyle
# and reading a property of its result pass the no-side-effect rule, while
# getPropertyValue() does not ("Possible side-effect"; both checked on x64,
# 2026-11-27).

def png_pixels(data):
    """(width, height, channels, rows) of a PNG (8 bits, RGB or RGBA, not
    interlaced: what scrot writes); rows are bytes of width * channels.
    ValueError for any other PNG."""
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError("not a PNG")
    pos, header, idat = 8, None, b""
    while pos + 8 <= len(data):
        length, kind = struct.unpack(">I4s", data[pos:pos + 8])
        body = data[pos + 8:pos + 8 + length]
        pos += 12 + length
        if kind == b"IHDR":
            header = struct.unpack(">IIBBBBB", body)
        elif kind == b"IDAT":
            idat += body
        elif kind == b"IEND":
            break
    if not header:
        raise ValueError("no IHDR")
    width, height, depth, colour, _, _, interlace = header
    if depth != 8 or colour not in (2, 6) or interlace != 0:
        raise ValueError("unsupported PNG: depth %d colour %d interlace %d" %
                         (depth, colour, interlace))
    channels = 3 if colour == 2 else 4
    stride = width * channels
    raw = zlib.decompress(idat)
    if len(raw) != height * (stride + 1):
        raise ValueError("the PNG data has the wrong size")
    rows, prior = [], bytearray(stride)
    for y in range(height):
        kind = raw[y * (stride + 1)]
        line = bytearray(raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)])
        for i in range(stride):
            left = line[i - channels] if i >= channels else 0
            up = prior[i]
            corner = prior[i - channels] if i >= channels else 0
            if kind == 1:
                line[i] = (line[i] + left) & 255
            elif kind == 2:
                line[i] = (line[i] + up) & 255
            elif kind == 3:
                line[i] = (line[i] + (left + up) // 2) & 255
            elif kind == 4:
                estimate = left + up - corner
                near = min((abs(estimate - left), 0, left),
                           (abs(estimate - up), 1, up),
                           (abs(estimate - corner), 2, corner))[2]
                line[i] = (line[i] + near) & 255
            elif kind != 0:
                raise ValueError("unknown PNG filter %d" % kind)
        rows.append(bytes(line))
        prior = line
    return width, height, channels, rows


def pixel_at(data, x, y):
    """(r, g, b) of the PNG pixel at (x, y)."""
    width, height, channels, rows = png_pixels(data)
    if not (0 <= x < width and 0 <= y < height):
        raise ValueError("(%d, %d) is outside the %dx%d screen" %
                         (x, y, width, height))
    at = x * channels
    return tuple(rows[y][at:at + 3])


# Reads over the DevTools protocol.

PAGE_EXPRESSION = (
    "({url: location.href, title: document.title,"
    " has_focus: document.hasFocus(), visibility: document.visibilityState,"
    " screen_x: screenX, screen_y: screenY, inner_width: innerWidth,"
    " inner_height: innerHeight, outer_width: outerWidth,"
    " outer_height: outerHeight, dpr: devicePixelRatio})")

QUERY_EXPRESSION = """(() => {
  const out = [];
  for (const e of document.querySelectorAll(%s)) {
    const r = e.getBoundingClientRect();
    const attributes = {};
    for (const a of e.attributes) attributes[a.name] = a.value;
    out.push({x: r.x, y: r.y, width: r.width, height: r.height,
              text: e.textContent,
              value: typeof e.value === "string" ? e.value : null,
              focused: document.activeElement === e,
              attributes: attributes});
  }
  return out;
})()"""


def query_expression(selector):
    return QUERY_EXPRESSION % json.dumps(selector)


STYLE_EXPRESSION = """(() => {
  const e = document.querySelector(%s);
  return e ? getComputedStyle(e)[%s] : null;
})()"""


def style_expression(selector, name):
    return STYLE_EXPRESSION % (json.dumps(selector), json.dumps(name))


def parse_devtools_port(text):
    """The port in the browser's DevToolsActivePort file, None if not yet."""
    first = text.split("\n")[0].strip()
    return int(first) if first.isdigit() else None


def _receive(sock, count):
    data = b""
    while len(data) < count:
        chunk = sock.recv(count - len(data))
        if not chunk:
            raise CdpError("the browser closed the connection")
        data += chunk
    return data


def _receive_message(sock):
    payload = b""
    while True:
        first, second = _receive(sock, 2)
        length = second & 0x7F
        if length == 126:
            length = struct.unpack(">H", _receive(sock, 2))[0]
        elif length == 127:
            length = struct.unpack(">Q", _receive(sock, 8))[0]
        data = _receive(sock, length)
        opcode = first & 0x0F
        if opcode == 8:
            raise CdpError("the browser closed the connection")
        if opcode in (0, 1, 2):
            payload += data
            if first & 0x80:
                return payload


def evaluate_read_only(websocket_url, expression, timeout=3):
    """Evaluates |expression| in the page behind |websocket_url| with
    throwOnSideEffect, so that it cannot change the page, and returns its
    value. CdpError when the page throws, does not answer in |timeout|
    seconds or is gone. This is the only DevTools call the driver makes."""
    match = re.match(r"ws://([^:/]+):(\d+)(/.*)", websocket_url)
    if not match:
        raise CdpError("not a ws:// address: %r" % websocket_url)
    host, port, path = match.groups()
    request = json.dumps({"id": 1, "method": "Runtime.evaluate", "params": {
        "expression": expression, "returnByValue": True,
        "throwOnSideEffect": True}}).encode()
    try:
        with socket.create_connection((host, int(port)), timeout) as sock:
            sock.settimeout(timeout)
            key = base64.b64encode(os.urandom(16)).decode()
            sock.sendall(("GET %s HTTP/1.1\r\nHost: %s:%s\r\n"
                          "Upgrade: websocket\r\nConnection: Upgrade\r\n"
                          "Sec-WebSocket-Key: %s\r\n"
                          "Sec-WebSocket-Version: 13\r\n\r\n" %
                          (path, host, port, key)).encode())
            head = b""
            while b"\r\n\r\n" not in head:
                head += _receive(sock, 1)
            if b" 101 " not in head.split(b"\r\n")[0]:
                raise CdpError("no WebSocket upgrade: %r" % head[:80])
            mask = os.urandom(4)
            if len(request) < 126:
                header = bytes([0x81, 0x80 | len(request)])
            else:
                header = bytes([0x81, 0x80 | 126]) + struct.pack(
                    ">H", len(request))
            sock.sendall(header + mask + bytes(
                b ^ mask[i % 4] for i, b in enumerate(request)))
            while True:
                reply = json.loads(_receive_message(sock))
                if reply.get("id") == 1:
                    break
    except (OSError, ValueError) as error:
        raise CdpError("no answer from %s: %s" % (websocket_url, error))
    result = reply.get("result", {})
    if "error" in reply or "exceptionDetails" in result:
        details = result.get("exceptionDetails", {})
        raise CdpError("the page threw: %s" % (
            details.get("exception", {}).get("description") or
            details.get("text") or reply.get("error")))
    return result.get("result", {}).get("value")


# Real input.

# US layout, as Xvfb starts with. A character that is not here is not typed.
_SHIFTED = {"_": "minus", "?": "slash", ":": "semicolon", "+": "equal",
            "&": "7", "%": "5", "#": "3"}
_PLAIN = {"-": "minus", "=": "equal", ".": "period", "/": "slash",
          " ": "space", ";": "semicolon", ",": "comma"}


def keys_of(char):
    """The X keysym names to hold down together to type |char|."""
    if char.isascii() and char.isalnum():
        return ["Shift_L", char.lower()] if char.isupper() else [char]
    if char in _PLAIN:
        return [_PLAIN[char]]
    if char in _SHIFTED:
        return ["Shift_L", _SHIFTED[char]]
    raise Blocked("no key is known for the character %r" % char)


class XInput:
    """Key and pointer events through the XTest extension: the X server
    delivers them as it delivers a user's."""

    def __init__(self, display):
        try:
            self._x = ctypes.CDLL("libX11.so.6")
            self._xtst = ctypes.CDLL("libXtst.so.6")
        except OSError as error:
            raise Blocked("libX11 / libXtst cannot be loaded: %s" % error)
        self._x.XOpenDisplay.restype = ctypes.c_void_p
        self._x.XOpenDisplay.argtypes = [ctypes.c_char_p]
        self._x.XStringToKeysym.restype = ctypes.c_ulong
        self._x.XStringToKeysym.argtypes = [ctypes.c_char_p]
        self._x.XKeysymToKeycode.restype = ctypes.c_ubyte
        self._x.XKeysymToKeycode.argtypes = [ctypes.c_void_p, ctypes.c_ulong]
        self._x.XSync.argtypes = [ctypes.c_void_p, ctypes.c_int]
        self._xtst.XTestFakeKeyEvent.argtypes = [
            ctypes.c_void_p, ctypes.c_uint, ctypes.c_int, ctypes.c_ulong]
        self._xtst.XTestFakeButtonEvent.argtypes = [
            ctypes.c_void_p, ctypes.c_uint, ctypes.c_int, ctypes.c_ulong]
        self._xtst.XTestFakeMotionEvent.argtypes = [
            ctypes.c_void_p, ctypes.c_int, ctypes.c_int, ctypes.c_int,
            ctypes.c_ulong]
        self._display = self._x.XOpenDisplay(display.encode())
        if not self._display:
            raise Blocked("cannot open the X display %s" % display)

    def _key(self, name, down):
        keysym = self._x.XStringToKeysym(name.encode())
        keycode = self._x.XKeysymToKeycode(self._display, keysym)
        if not keysym or not keycode:
            raise Blocked("no key named %r (X keysym names: Control_L, "
                          "Shift_L, Return, t, ...)" % name)
        self._xtst.XTestFakeKeyEvent(self._display, keycode, down, 0)
        self._x.XSync(self._display, 0)

    def _chord(self, names):
        for name in names:
            self._key(name, 1)
            time.sleep(0.03)
        for name in reversed(names):
            self._key(name, 0)
            time.sleep(0.03)

    def key(self, chord):
        """Presses a chord of X keysym names joined by +: Control_L+t."""
        self._chord(chord.split("+"))

    def type_text(self, text):
        for char in text:
            self._chord(keys_of(char))

    def click(self, x, y, hold=(), button=1):
        """A click at (x, y) with |button| (1 left, 3 right), with the keys
        of |hold| (X keysym names, Shift_L) down around it."""
        self._xtst.XTestFakeMotionEvent(self._display, -1, x, y, 0)
        self._x.XSync(self._display, 0)
        time.sleep(0.1)
        for name in hold:
            self._key(name, 1)
        self._xtst.XTestFakeButtonEvent(self._display, button, 1, 0)
        self._x.XSync(self._display, 0)
        time.sleep(0.06)
        self._xtst.XTestFakeButtonEvent(self._display, button, 0, 0)
        self._x.XSync(self._display, 0)
        for name in reversed(hold):
            self._key(name, 0)

    def move(self, x, y):
        """Moves the pointer to (x, y) in a few steps, as a hand does, and
        leaves it there."""
        self._xtst.XTestFakeMotionEvent(self._display, -1, x, y, 0)
        self._x.XSync(self._display, 0)
        time.sleep(0.1)

    def press(self, x, y):
        """Moves to (x, y) and presses the left button; does not let go."""
        self.move(x, y)
        self._xtst.XTestFakeButtonEvent(self._display, 1, 1, 0)
        self._x.XSync(self._display, 0)
        time.sleep(0.1)

    def release(self):
        """Lets go of the left button."""
        self._xtst.XTestFakeButtonEvent(self._display, 1, 0, 0)
        self._x.XSync(self._display, 0)
        time.sleep(0.1)

    def wheel(self, x, y, clicks):
        """|clicks| notches of the wheel at (x, y): positive scrolls down
        (button 5), negative up (button 4)."""
        self.move(x, y)
        button = 5 if clicks > 0 else 4
        for _ in range(abs(clicks)):
            self._xtst.XTestFakeButtonEvent(self._display, button, 1, 0)
            self._xtst.XTestFakeButtonEvent(self._display, button, 0, 0)
            self._x.XSync(self._display, 0)
            time.sleep(0.05)
        time.sleep(0.1)

    def drag(self, x, y, to_x, to_y):
        """Presses the button at (x, y), moves to (to_x, to_y) in steps and
        lets go."""
        self._xtst.XTestFakeMotionEvent(self._display, -1, x, y, 0)
        self._x.XSync(self._display, 0)
        time.sleep(0.1)
        self._xtst.XTestFakeButtonEvent(self._display, 1, 1, 0)
        self._x.XSync(self._display, 0)
        time.sleep(0.1)
        # A first short step: a window the desktop starts to move at the
        # first motion is then off by about this much, not by a twelfth of
        # the whole drag.
        first_x = x + max(-10, min(10, to_x - x))
        first_y = y + max(-10, min(10, to_y - y))
        self._xtst.XTestFakeMotionEvent(self._display, -1, first_x, first_y,
                                        0)
        self._x.XSync(self._display, 0)
        time.sleep(0.05)
        steps = 12
        for step in range(1, steps + 1):
            self._xtst.XTestFakeMotionEvent(
                self._display, -1, first_x + (to_x - first_x) * step // steps,
                first_y + (to_y - first_y) * step // steps, 0)
            self._x.XSync(self._display, 0)
            time.sleep(0.03)
        time.sleep(0.1)
        self._xtst.XTestFakeButtonEvent(self._display, 1, 0, 0)
        self._x.XSync(self._display, 0)


# The scenario's view.


def sha256(path):
    digest = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            digest.update(block)
    return digest.hexdigest()


def doctor(chrome):
    """Is this machine and this build worth driving? Returns (info,
    problems): the build pair with hashes, and what is missing."""
    info, problems = {"chrome": chrome}, []
    for tool in TOOLS:
        if not shutil.which(tool):
            problems.append("%s is not on PATH" % tool)
    for library in ("libX11.so.6", "libXtst.so.6"):
        try:
            ctypes.CDLL(library)
        except OSError:
            problems.append("%s cannot be loaded" % library)
    if not os.access(chrome, os.X_OK):
        problems.append("no browser at %s (pass --chrome)" % chrome)
        return info, problems
    info["chrome_sha256"] = sha256(chrome)
    client = os.path.join(os.path.dirname(chrome), "libphi_client.so")
    if os.path.exists(client):
        info["client"] = client
        info["client_sha256"] = sha256(client)
    else:
        problems.append("no libphi_client.so beside the browser: it would "
                        "run as plain Chromium")
    return info, problems


OPENBOX_CONFIG = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                              "openbox-no-keys.xml")


def window_manager_command():
    """The window manager's command line: openbox with the driver's own
    config (no key bindings), whatever the caller's environment says."""
    return ["openbox", "--config-file", OPENBOX_CONFIG]


# How far a window dragged by the page's drag area ends short of the pointer:
# the drag threshold of the desktop.
MOVE_LAG = 40


def moved_by(have, want):
    """Whether a window that moved by |have| on one axis followed a drag of
    |want|: the desktop starts the move after the drag threshold, so it ends
    short of the pointer by up to MOVE_LAG, never past it, never the other
    way, and a drag that asked for a move is a window that moved."""
    if want == 0:
        return have == 0
    return have != 0 and have * want > 0 and \
        abs(want) - MOVE_LAG <= abs(have) <= abs(want)


def pointer_reaches(move, hovered, timeout, interval=0.1):
    """Moves the pointer by |move|(0 or 1: a one pixel nudge, alternating)
    until |hovered|() says the page has seen it; StepFailed after |timeout|
    seconds. A pointer moved while a window is still coming up can be dropped
    and nothing moves it again, so the wait nudges it: the condition is that
    the page knows where the pointer is."""
    nudge = [0]

    def arrived():
        move(nudge[0])
        nudge[0] ^= 1
        return hovered() or None
    wait_until(arrived, timeout, "the page to see the pointer", interval)


def read_display_number(read_fd, timeout):
    """The display number Xvfb reports on its -displayfd pipe: the digits
    and a newline, which Xvfb writes in two steps. The pipe must stay open
    until the newline is in: a reader that closes it after the digits makes
    Xvfb's second write fail ("Cannot write display number to fd"), Xvfb
    exits, and its number goes to the next run. "" when nothing
    complete came in |timeout| seconds."""
    deadline = time.monotonic() + timeout
    data = b""
    while b"\n" not in data:
        left = deadline - time.monotonic()
        if left <= 0:
            return ""
        ready, _, _ = select.select([read_fd], [], [], left)
        if not ready:
            return ""
        chunk = os.read(read_fd, 16)
        if not chunk:
            return ""
        data += chunk
    return data.decode().strip()


EMOJI_FONT_FILE = "NotoColorEmoji.ttf"


def font_config(font_dir, cache_dir):
    """A fontconfig file: the system's configuration with |font_dir| added,
    its cache in |cache_dir| (fontconfig writes to the first writable
    cachedir)."""
    return ('<?xml version="1.0"?>\n'
            '<!DOCTYPE fontconfig SYSTEM "urn:fontconfig:fonts.dtd">\n'
            "<fontconfig>\n"
            "  <cachedir>%s</cachedir>\n"
            '  <include ignore_missing="no">/etc/fonts/fonts.conf</include>\n'
            "  <dir>%s</dir>\n"
            "</fontconfig>\n" % (xml.sax.saxutils.escape(cache_dir),
                                  xml.sax.saxutils.escape(font_dir)))


PEER_LABEL = re.compile(r"[a-z0-9]+\Z")


class Session:
    """One scenario's X server, window manager and browser. A second browser
    of the same run (another device of one account) is a peer(): the same
    records and processes, a display, a scratch directory and names of its
    own."""

    def __init__(self, recorder, processes, chrome, screen="1400x900x24",
                 emoji_font_dir=None, label=None):
        self._recorder = recorder
        self._emoji_font_dir = emoji_font_dir
        self._processes = processes
        self._chrome = chrome
        self._screen = screen
        # The first session of a run has no label and the names it always
        # had; a peer's processes, logs and screenshots start with its label.
        self.label = label
        self._prefix = label + "-" if label else ""
        self._peers = []
        self._scratch = os.path.join(recorder.log_dir, "scratch",
                                     *([label] if label else []))
        self._launches = 0
        self._input = None
        self._port = None
        self.display = None
        self.browser = None
        self.browser_log = None
        self.user_data_dir = os.path.join(self._scratch, "profile")
        # The layout the run starts in: written into the
        # preferences file before a launch that finds no layoutMode there
        # (the first, and any after a feature wiped the directory to
        # emulate a first run; a mode chosen at run time is kept, its key
        # is in the file). "performance" is
        # the layout the older features' positions were written for;
        # "balanced" or None (the product's own default) are for a feature
        # that sets it before its first launch.
        self.layout_mode = "performance"
        self.step = recorder.step
        self.note = recorder.note
        if label is None:
            recorder.on_trouble = self.capture

    def _named(self, name):
        """|name| of a process, log or screenshot, with a peer's label."""
        return self._prefix + name

    def peer(self, label):
        """A second browser for this run, labelled |label| (lower-case
        letters and digits, once per run): on the same records and
        processes, so the run's end stops it with the first and a failed
        step's evidence holds both. Its display is started by the caller
        (start_display), as the first one's is."""
        if self.label is not None:
            raise ValueError("a peer is made from the run's first session")
        if not isinstance(label, str) or not PEER_LABEL.match(label) or \
                label in [p.label for p in self._peers]:
            raise ValueError("a peer's label: lower-case letters and "
                             "digits, once per run (%r)" % (label,))
        other = Session(self._recorder, self._processes, self._chrome,
                        self._screen, self._emoji_font_dir, label=label)
        other.layout_mode = self.layout_mode
        self._peers.append(other)
        return other

    def _tool(self, *argv):
        env = dict(os.environ, DISPLAY=self.display)
        try:
            return subprocess.run(argv, env=env, capture_output=True,
                                  text=True, timeout=TOOL_TIMEOUT,
                                  check=False).stdout
        except subprocess.TimeoutExpired:
            raise Blocked("%s did not finish in %ds" % (argv[0],
                                                        TOOL_TIMEOUT))

    def outside_hosts(self):
        """The hosts outside the machine the run's processes asked for so
        far (the run's trap holds them back; see OutsideTrap)."""
        return self._processes.outside_hosts()

    def outside_requests(self):
        """[(host, seconds after the trap opened)], in order."""
        trap = self._processes.trap
        with trap._lock:
            return [(h, t) for h, t in zip(trap.seen, trap.when)
                    if not trap._is_own(h)]

    def start_display(self):
        """Starts Xvfb on a display number it picks and the window manager."""
        os.makedirs(os.path.join(self._scratch, "home"))
        read_fd, write_fd = os.pipe()
        self._processes.spawn(
            # Without GLX: with it Xvfb crashes at startup on a machine with
            # the NVIDIA EGL libraries.
            self._named("xvfb"),
            ["Xvfb", "-displayfd", str(write_fd), "-screen", "0",
             self._screen, "-extension", "GLX", "-nolisten", "tcp"],
            pass_fds=[write_fd])
        os.close(write_fd)
        number = read_display_number(read_fd, 15)
        os.close(read_fd)
        if not number.isdigit():
            raise Blocked("Xvfb did not report a display (xvfb.log)")
        self.display = ":" + number
        self._processes.spawn(self._named("wm"), window_manager_command(),
                              env={"DISPLAY": self.display})
        try:
            wait_until(lambda: "window id" in self._tool(
                "xprop", "-root", "_NET_SUPPORTING_WM_CHECK"), 15,
                       "the window manager")
        except StepFailed as failure:
            raise Blocked(str(failure))
        self._input = XInput(self.display)

    def _browser_env(self, emoji_font):
        """The browser's environment: its display and home, and, unless
        |emoji_font| is false, a fontconfig file of the run's own that adds
        the colour emoji font's directory to the system's fonts (nothing is
        written outside the run, the system is not touched). Without it the
        browser sees the system's fonts alone, as before the font was
        added. Recorded as the run's "emoji_font"."""
        env = {"DISPLAY": self.display,
               "HOME": os.path.join(self._scratch, "home")}
        if not emoji_font:
            self._recorder.info["emoji_font"] = "none"
            return env
        font_dir = self._emoji_font_dir
        if not font_dir or not os.path.isfile(
                os.path.join(font_dir, EMOJI_FONT_FILE)):
            raise Blocked("no colour emoji font for the browser (%s in %s); "
                          "a launch with emoji_font=False needs none" %
                          (EMOJI_FONT_FILE, font_dir))
        fonts = os.path.join(self._scratch, "fonts")
        os.makedirs(os.path.join(fonts, "cache"), exist_ok=True)
        config = os.path.join(fonts, "fonts.conf")
        with open(config, "w", encoding="utf-8") as f:
            f.write(font_config(font_dir, os.path.join(fonts, "cache")))
        env["FONTCONFIG_FILE"] = config
        self._recorder.info["emoji_font"] = font_dir
        return env

    @staticmethod
    def _data_core_env(env, data_core):
        """|env| with the data core's switch as |data_core| asks for this
        start: None keeps the run's, True removes it (the data core, the
        default), False sets it to the old store's "0". Returns (env, names
        to unset, the command file's prefix)."""
        if data_core is None:
            return env, (), ""
        if data_core:
            return env, (DATA_CORE_VARIABLE,), \
                "env -u %s " % DATA_CORE_VARIABLE
        return dict(env, **{DATA_CORE_VARIABLE: OLD_STORE_VALUE}), (), \
            "%s=%s " % (DATA_CORE_VARIABLE, OLD_STORE_VALUE)

    def launch(self, *arguments, emoji_font=True, data_core=None):
        """Starts the browser on the scenario's user data directory (fresh
        at the first launch, kept for a restart) and waits until its
        DevTools port answers. |emoji_font|: see _browser_env.
        |data_core|: see _data_core_env (a start on the old store in a
        data-core run); the command file shows it."""
        if self.browser_running():
            raise Blocked("the browser of this scenario is still running")
        self._pin_layout_mode()
        port_file = os.path.join(self.user_data_dir, "DevToolsActivePort")
        if os.path.exists(port_file):
            os.remove(port_file)
        name = self._named("browser-%d" % self._launches)
        self._launches += 1
        self.browser_log = os.path.join(self._recorder.log_dir,
                                        name + ".log")
        command = self._browser_command(
            ["--remote-debugging-port=0"] + list(arguments))
        env, unset, prefix = self._data_core_env(
            self._browser_env(emoji_font), data_core)
        with open(os.path.join(self._recorder.log_dir, name + ".command"),
                  "w", encoding="utf-8") as f:
            f.write(prefix + " ".join(command) + "\n")
        self.browser = self._processes.spawn(name, command, env=env,
                                             unset=unset)

        def port():
            if self.browser.poll() is not None:
                raise StepFailed("the browser exited with %d at startup (%s)"
                                 % (self.browser.returncode,
                                    self.browser_log))
            try:
                with open(port_file, encoding="utf-8") as f:
                    self._port = parse_devtools_port(f.read())
            except OSError:
                return None
            return self._port and self._get("/json/version")

        wait_until(port, 60, "the browser's DevTools port")

    def _pin_layout_mode(self):
        """Makes Phi/PhiPreferences.json hold layoutMode = self.layout_mode,
        keeping every key a feature wrote and a layoutMode already there.
        A file that cannot be read or written blocks the run, naming the
        way out: a scenario that makes the store unopenable on purpose
        sets layout_mode = None (the product then reads its own default)."""
        if self.layout_mode is None:
            return
        path = os.path.join(self.user_data_dir, "Phi", "PhiPreferences.json")
        try:
            try:
                with open(path, encoding="utf-8") as f:
                    stored = json.load(f)
            except FileNotFoundError:
                stored = {}
            if not isinstance(stored, dict) or "layoutMode" in stored:
                return
            stored["layoutMode"] = self.layout_mode
            os.makedirs(os.path.dirname(path), exist_ok=True)
            with open(path, "w", encoding="utf-8") as f:
                json.dump(stored, f)
        except (OSError, ValueError) as error:
            raise Blocked("cannot pin the layout in %s (%s: %s); a scenario "
                          "that breaks the store on purpose sets "
                          "layout_mode = None" %
                          (path, type(error).__name__, error))
        self._recorder.info["layout_mode_pinned"] = self.layout_mode

    def launch_again(self, *arguments, timeout=30, emoji_font=True,
                     data_core=None):
        """Starts the browser a second time on the running one's user data
        directory, as a link from another program does: the new process hands
        its arguments (a URL) to the running browser and exits. Returns its
        exit code; Blocked when the browser is not running or the process
        does not end in |timeout| seconds. |data_core|: as for launch."""
        if not self.browser_running():
            raise Blocked("no running browser to hand the launch to")
        name = self._named("again-%d" % self._launches)
        self._launches += 1
        env, unset, _ = self._data_core_env(self._browser_env(emoji_font),
                                            data_core)
        process = self._processes.spawn(
            name, self._browser_command(arguments), env=env, unset=unset)
        try:
            wait_until(lambda: process.poll() is not None, timeout,
                       "the second launch to hand over and exit")
        except StepFailed as failure:
            raise Blocked(str(failure))
        return process.returncode

    def _browser_command(self, arguments):
        return [self._chrome, "--user-data-dir=" + self.user_data_dir,
                "--no-first-run", "--enable-logging=stderr",
                "--ozone-platform=x11"] + list(arguments) + \
            shlex.split(os.environ.get("PHI_VERIFY_BROWSER_ARGS", ""))

    def browser_running(self):
        return self.browser is not None and self.browser.poll() is None

    def wait_exit(self, timeout):
        """Waits for the browser to exit by itself; returns its exit code."""
        wait_until(lambda: not self.browser_running(), timeout,
                   "the browser to exit")
        return self.browser.returncode

    def _get(self, path):
        try:
            with urllib.request.urlopen(
                    "http://127.0.0.1:%d%s" % (self._port, path),
                    timeout=3) as response:
                return json.loads(response.read())
        except (OSError, ValueError):
            return None

    def targets(self, kind="page"):
        """The browser's DevTools targets of |kind| (each has url, title,
        id); empty when the browser is not there."""
        if not self.browser_running():
            return []
        return [t for t in self._get("/json/list") or []
                if t.get("type") == kind]

    def page(self, target):
        """What the page of |target| says about itself: url, title,
        has_focus, visibility, screen_x, screen_y, sizes, dpr."""
        return evaluate_read_only(target["webSocketDebuggerUrl"],
                                  PAGE_EXPRESSION)

    def query(self, target, selector):
        """The elements of |target|'s page matching the CSS |selector|, each
        with x, y, width, height (in the viewport), text, value, focused
        and attributes."""
        return evaluate_read_only(target["webSocketDebuggerUrl"],
                                  query_expression(selector))

    def computed_style(self, target, selector, name):
        """The computed value of the CSS property |name| of the first element
        of |target|'s page matching |selector| (e.g. "rgb(60, 60, 60)"), or
        None when nothing matches."""
        return evaluate_read_only(target["webSocketDebuggerUrl"],
                                  style_expression(selector, name))

    def pixel(self, x, y):
        """(r, g, b) of the screen at (x, y), from a screenshot: what the
        user sees there."""
        path = self.screenshot("pixel")
        if not path:
            raise Blocked("no screenshot (scrot)")
        with open(path, "rb") as image:
            try:
                return pixel_at(image.read(), x, y)
            except ValueError as error:
                raise Blocked(str(error))

    def all_windows(self):
        """Every top-level window the window manager manages."""
        windows = []
        for window_id in parse_client_list(
                self._tool("xprop", "-root", "_NET_CLIENT_LIST")):
            windows.append(parse_window(
                window_id,
                self._tool("xprop", "-id", window_id, "_NET_WM_PID",
                           "WM_NAME"),
                self._tool("xwininfo", "-id", window_id)))
        return windows

    def windows(self):
        """The running browser's viewable top-level windows."""
        if not self.browser_running():
            return []
        return [w for w in self.all_windows()
                if w.viewable and w.pid == self.browser.pid]

    def key(self, chord):
        """A real key chord, X keysym names joined by +: Control_L+t."""
        self._input.key(chord)

    def type_text(self, text):
        """Real key presses for each character of |text|."""
        self._input.type_text(text)

    def click_element(self, target, selector, viewport_at, hold=(), button=1):
        """A real click on the centre of the one element matching
        |selector| in |target|'s page; see screen_point() for |viewport_at|.
        |hold| are keys held down for the click (a Shift+click); |button| is
        1 (left) or 3 (right, the context menu). Returns the screen point."""
        elements, page = settled(
            lambda: (self.query(target, selector), self.page(target)), 5,
            "the layout around %s" % selector)
        expect(elements, "no element matches %s" % selector)
        if len(elements) > 1:
            raise Blocked("%d elements match %s; the handle must name one" %
                          (len(elements), selector))
        x, y = screen_point(page, elements[0], viewport_at)
        window_at(self.windows(), x, y)
        self._input.click(x, y, hold, button)
        return x, y

    def _point_of(self, target, selector, viewport_at):
        elements, page = settled(
            lambda: (self.query(target, selector), self.page(target)), 5,
            "the layout around %s" % selector)
        expect(elements, "no element matches %s" % selector)
        if len(elements) > 1:
            raise Blocked("%d elements match %s; the handle must name one" %
                          (len(elements), selector))
        x, y = screen_point(page, elements[0], viewport_at)
        window_at(self.windows(), x, y)
        return x, y

    def wait_pointer_seen(self, target, selector, x, y, timeout=10):
        """Puts the real pointer on the screen point (x, y), which is over
        the element matching |selector| in |target|'s page, and waits until
        the page reports that element hovered. The point is given, not
        looked up, so that windows laid over each other are no obstacle."""
        probe = "!!document.querySelector(%r + ':hover')" % selector
        pointer_reaches(
            lambda n: self._input.move(x + n, y),
            lambda: evaluate_read_only(target["webSocketDebuggerUrl"], probe),
            timeout)

    def hover_element(self, target, selector, viewport_at):
        """Moves the real pointer onto the centre of the one element matching
        |selector| and leaves it there. Returns the screen point."""
        x, y = self._point_of(target, selector, viewport_at)
        self._input.move(x, y)
        return x, y

    def press_element(self, target, selector, viewport_at):
        """Presses the left button on the centre of the one element matching
        |selector| and keeps it down until release(). Returns the point."""
        x, y = self._point_of(target, selector, viewport_at)
        self._input.press(x, y)
        return x, y

    def release(self):
        """Lets go of the left button (after press_element)."""
        self._input.release()

    def wheel_element(self, target, selector, viewport_at, clicks):
        """|clicks| wheel notches over the centre of the one element matching
        |selector| (positive: down, negative: up)."""
        x, y = self._point_of(target, selector, viewport_at)
        self._input.wheel(x, y, clicks)
        return x, y

    def move_window(self, window, dx, dy=0, timeout=10, grab_dy=-10,
                    grab=None):
        """Drags the window on top at |window|'s place by its handle: the
        screen point |grab| (a Phi window with the page-drawn frame: its head
        row's empty part) or else |grab_dy| px below the window's top at its
        horizontal middle (-10: the system title bar)
        (|window| is any window there: with two on one spot the top one
        moves) by (dx, dy) pixels with the real pointer, and waits until a
        window of the browser has moved by that. Returns the window that
        moved. Blocked when none does."""
        before = {w.id: (w.x, w.y) for w in self.windows()}
        title = grab or (window.x + window.width // 2, window.y + grab_dy)
        self._input.drag(title[0], title[1], title[0] + dx, title[1] + dy)

        def moved():
            for w in self.windows():
                if w.id in before and moved_by(w.x - before[w.id][0], dx) and \
                        moved_by(w.y - before[w.id][1], dy):
                    return w
            return None
        try:
            return wait_until(moved, timeout, "a window to move",
                              show=lambda _: [(w.id, w.x, w.y)
                                              for w in self.windows()])
        except StepFailed as failure:
            raise Blocked(str(failure))

    def screenshot(self, name):
        """The whole screen as <log dir>/<name>.png; returns the path."""
        path = os.path.join(self._recorder.log_dir, self._named(name) + ".png")
        self._tool("scrot", "-o", path)
        return path if os.path.exists(path) else None

    def capture(self, step_id):
        """Evidence of the state a step failed or was blocked in: a
        screenshot, the windows and targets, the browser's log; then each
        peer's (one that cannot be captured does not take the others)."""
        evidence = []
        if self.display:
            name = re.sub(r"[^A-Za-z0-9]+", "-", step_id).strip("-")
            evidence.append(self.screenshot("trouble-" + name))
            state = os.path.join(self._recorder.log_dir,
                                 self._named("trouble-%s.json" % name))
            with open(state, "w", encoding="utf-8") as f:
                json.dump({
                    "browser_running": self.browser_running(),
                    "exit_code": self.browser and self.browser.returncode,
                    "windows": [w._asdict() for w in self.all_windows()],
                    "targets": [{k: t.get(k) for k in ("type", "url",
                                                       "title")}
                                for t in (self._port and self._get(
                                    "/json/list")) or []]}, f, indent=1)
            evidence.append(state)
        evidence.append(self.browser_log)
        for other in self._peers:
            try:
                evidence.extend(other.capture(step_id))
            except Exception:  # noqa: BLE001 - keep the evidence gathered
                failed = os.path.join(self._recorder.log_dir,
                                      "%s-trouble-error.txt" % other.label)
                with open(failed, "a", encoding="utf-8") as f:
                    f.write("%s\n%s" % (step_id, traceback.format_exc()))
                evidence.append(failed)
        return [path for path in evidence if path]


def main():
    sys.exit("verify_driver.py is a library; run tools/verify.py")


if __name__ == "__main__":
    main()
