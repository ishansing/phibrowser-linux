#!/usr/bin/env python3
# Copyright 2026 Phinomenon Inc.
# Licensed under the Apache License, Version 2.0; see the LICENSE file.
"""Runs features of the verification map against the real browser (x64).

  verify.py doctor [--chrome PATH]
  verify.py list
  verify.py run [--core | --all | FEATURE ...] [--chrome PATH]
                [--timeout SECONDS] [--log-root DIR]

The map is .claude/skills/verify-phi-linux/features/ (--features names
another): FEATURE.md says what the feature is and what is expected,
FEATURE.py drives it (def drive(s), with s a verify_driver.Session).

doctor: is this machine and build worth driving (tools, libraries, the
browser and the client library with their sha256). Read-only.

list: the features, the core set, and the problems of the map itself (a
feature missing from the index, an expectation without a reference tag or
without a step); exits 1 when there is a problem. A map without a feature
is in order (exit 0) and is reported as "nothing to verify yet".

run: each feature in a driver process of its own, on its own X server, user
data directory and log directory (<log root>/<time>-<feature>/, default
out/verify/). Prints one line per step and per feature; exits 0 when every
feature passed, 1 when one failed, 2 when none failed but one was blocked
(could not be judged), 3 when there was nothing to run: the map has no
feature, or --core was asked of an empty core set. 3 is "nothing to verify
yet", never a pass. The features a change needs:
verify.py run $(tools/verify_scope.py --ids --client-range A..B).

--features DIR reads another map than the skill's features/. The skill's
examples/m1 is one: a demonstration of the mechanism against the frozen
milestone 1 build and a self-test of the driver, not requirements.

--timeout is the global timeout of one feature (default: TIMEOUT in its
drive file, else 120): when it expires the driver fails the running step,
captures evidence and stops everything; a driver that cannot even do that
is killed by this process a minute later.
"""

import argparse
import collections
import datetime
import time
import importlib.util
import json
import os
import platform
import re
import signal
import subprocess
import sys

import library_guard
import verify_driver
import verify_scope
import framework_base

REPO_DIR = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
LOCK = os.path.join(REPO_DIR, "framework.lock")
FEATURES_DIR = verify_scope.FEATURES_DIR
DEFAULT_TIMEOUT = 120
NOTHING_TO_VERIFY = 3
SECTIONS = ("Mac baseline", "Expectations", "How to get to it (user POV)",
            "Depends on", "Driving it on x64 (X11)",
            "Driving it in the arm64 Wayland VM", "Gotchas")
STATUS_SECTIONS = SECTIONS[4:6]
TAGS = ("Mac: ", "Linux-differs: ")

Run = collections.namedtuple("Run", "feature result log_dir run_id")


def host_arch():
    machine = platform.machine()
    return {"x86_64": "x64", "aarch64": "arm64"}.get(machine, machine)


def doctor(chrome):
    """verify_driver.doctor plus the library guard (library_guard.py): a
    library that does not correspond to the current sources blocks the run."""
    info, problems = verify_driver.doctor(chrome)
    guard_info, guard_problems = library_guard.check(
        chrome, REPO_DIR, LOCK, host_arch())
    info.update(guard_info)
    return info, problems + guard_problems


def default_chrome():
    return framework_base.chrome_path(LOCK)


def emoji_font_dir(lock_path=LOCK):
    """The colour emoji font the tested browser sees besides the system's
    fonts: the framework checkout's test copy (Shipped: no), read in place;
    nothing is copied into this repository or the package."""
    return os.path.join(framework_base.chromium_src(lock_path), "third_party",
                        "blink", "web_tests", "third_party", "NotoColorEmoji")


def demo_features(features_dir, names):
    """The features of |names| whose drive file, or a helper module it
    imports, starts the browser with the overlay demo library."""
    return [n for n in names if any(
        "launch_with_demo" in verify_scope.read(os.path.join(
            features_dir, os.path.basename(p)))
        for p in verify_scope.own_files(features_dir, n))]


def framework_warnings(client_repo, framework_repo):
    """What a framework range cannot see: the framework checkout is not at
    the commit its description names, or has uncommitted changes in tracked
    files. The browser is built from the working tree."""
    try:
        locked = framework_base.read_lock(
            os.path.join(client_repo, "framework.lock"))["commit"]
        head = subprocess.run(
            ["git", "-C", framework_repo, "rev-parse", "HEAD"],
            capture_output=True, text=True, check=True).stdout.strip()
        dirty = subprocess.run(
            ["git", "-C", framework_repo, "status", "--porcelain",
             "--untracked-files=no"], capture_output=True, text=True,
            check=True).stdout.strip()
    except (OSError, KeyError, framework_base.FrameworkBaseError,
            subprocess.CalledProcessError):
        return []
    found = []
    if head != locked:
        found.append("the framework checkout is not at the commit "
                     "its description names (%s, locked %s): changes between "
                     "them are not in the selection" % (head[:12],
                                                        locked[:12]))
    if dirty:
        found.append("the framework checkout has uncommitted changes in "
                     "tracked files: they are not in the selection")
    return found


def select_since(features_dir, client_repo, since, framework_repo=None,
                 framework_since=None):
    """The features a change since the client ref |since| needs (the working
    tree included), as a record for the terminal and for result.json: mode,
    the refs, selected and skipped ids, the reasons of each selected one,
    the files that change nothing in the binary and those no rule names.
    The framework range is |framework_since|..HEAD of the framework when
    given, else the one the locked commits move through."""
    feature_map = verify_scope.load_map(features_dir)
    files, hunks = verify_scope.changed_in(client_repo, "client", since)
    framework_range = (
        "%s..HEAD" % framework_since if framework_since
        else verify_scope.lock_range(client_repo, since))
    if framework_range:
        found, more = verify_scope.changed_in(
            framework_repo or verify_scope.framework_dir(), "framework",
            framework_range)
        files += found
        hunks.update(more)
    result = verify_scope.scope(feature_map, files, hunks,
                                framework_covered=bool(framework_range))
    warnings = []
    if framework_repo or os.path.exists(framework_base.checkout_path(
            os.path.join(client_repo, "framework.lock"))):
        warnings = framework_warnings(
            client_repo, framework_repo or verify_scope.framework_dir())
    return {"mode": "since", "client_since": since,
            "framework_range": framework_range,
            "selected": result.features, "skipped": result.skipped,
            "reasons": {f: result.reasons[f] for f in result.features},
            "ignored": result.ignored, "unmatched": result.unmatched,
            "everything": result.everything, "unplaced": result.unplaced,
            "warnings": warnings}


def print_selection(selection):
    """The selection of select_since() for the terminal: each selected
    feature with why, then what was skipped and why nothing else."""
    print("selected %d of %d features since %s%s:" % (
        len(selection["selected"]),
        len(selection["selected"]) + len(selection["skipped"]),
        selection["client_since"],
        " (framework %s)" % selection["framework_range"]
        if selection["framework_range"] else ""))
    for feature in selection["selected"]:
        why = selection["reasons"][feature]
        print("  %-24s %s" % (feature, " ".join(why[:3]) + (
            " (+%d more)" % (len(why) - 3) if len(why) > 3 else "")))
    print("skipped: %s" % (", ".join(selection["skipped"]) or "none"))
    if selection["ignored"]:
        print("change nothing in the binary: %s" %
              " ".join(selection["ignored"]))
    if selection.get("unplaced"):
        print("unplaced (no rule names the function; its file's area was "
              "selected): %s" % " ".join(selection["unplaced"]))
    for warning in selection.get("warnings", []):
        print("WARNING: " + warning)
    if selection["unmatched"]:
        print("no rule matches (everything was selected): %s" %
              " ".join(selection["unmatched"]))
    sys.stdout.flush()


def features(features_dir):
    return sorted(name[:-3] for name in os.listdir(features_dir)
                  if name.endswith(".md") and name != "README.md")


def sections(text):
    """The text of each "## " section of a markdown file, by heading."""
    found, heading = {}, None
    for line in text.split("\n"):
        if line.startswith("## "):
            heading = line[3:].strip()
            found[heading] = ""
        elif heading is not None:
            found[heading] += line + "\n"
    return found


def map_problems(features_dir):
    """What is wrong with the feature map itself, one line each."""
    problems = []
    try:
        verify_scope.load_map(features_dir)
    except ValueError as error:
        problems.append(str(error))
    readme = verify_scope.read(os.path.join(features_dir, "README.md"))
    indexed = set(re.findall(r"\]\(\./([^)]+\.md)\)",
                             sections(readme).get("Features", "")))
    names = features(features_dir)
    for name in names:
        if name + ".md" not in indexed:
            problems.append("README.md: %s.md is not in the Features list" %
                            name)
    for entry in sorted(indexed - {name + ".md" for name in names}):
        problems.append("README.md: the Features list names %s, which does "
                        "not exist" % entry)
    for name in names:
        found = sections(verify_scope.read(
            os.path.join(features_dir, name + ".md")))
        for heading in SECTIONS:
            if heading not in found:
                problems.append('%s.md: no "## %s" section' % (name, heading))
        for heading in STATUS_SECTIONS:
            if heading in found and not re.search(r"^Status: ",
                                                  found[heading], re.M):
                problems.append('%s.md: "## %s" has no "Status:" line' %
                                (name, heading))
        expected = []
        for line in found.get("Expectations", "").split("\n"):
            match = re.match(r"- \*\*(\w+)\*\* ?(.*)", line)
            if match:
                expected.append(match.group(1))
                if match.group(2).startswith("No-reference"):
                    problems.append(
                        "%s.md: %s is tagged No-reference: an expectation "
                        "is written only for a confirmed requirement" %
                        (name, match.group(1)))
                elif not match.group(2).startswith(TAGS):
                    problems.append(
                        "%s.md: %s is not tagged Mac: or Linux-differs:" %
                        (name, match.group(1)))
        for step in sorted(e for e, n in collections.Counter(expected).items()
                           if n > 1):
            problems.append("%s.md: the expectation %s is listed twice" %
                            (name, step))
        drive_file = os.path.join(features_dir, name + ".py")
        if not os.path.exists(drive_file):
            problems.append("%s.md: no %s.py to drive it" % (name, name))
            continue
        steps = re.findall(r'\.step\(\s*"([^"]+)"',
                           verify_scope.read(drive_file))
        for step in sorted(x for x, n in collections.Counter(steps).items()
                           if n > 1):
            problems.append("%s.py: the step %s is in the drive file twice" %
                            (name, step))
        for step in expected:
            if step not in steps:
                problems.append("%s.py: no step for the expectation %s" %
                                (name, step))
        for step in steps:
            if step not in expected:
                problems.append("%s.py: the step %s is not an expectation "
                                "of %s.md" % (name, step, name))
    return problems


def load_drive_file(features_dir, feature):
    """The module of |feature|'s drive file; the feature files import the
    handles they share from their own directory."""
    path = os.path.join(features_dir, feature + ".py")
    if not os.path.exists(path):
        raise verify_driver.Blocked("no feature %r (no %s)" % (feature, path))
    if features_dir not in sys.path:
        sys.path.insert(0, features_dir)
    spec = importlib.util.spec_from_file_location(
        "feature_" + feature.replace("-", "_"), path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def drive(args):
    """The driver process of one feature (verify.py _drive)."""
    def body(recorder, processes):
        module = load_drive_file(args.features, args.feature)
        info, problems = doctor(args.chrome)
        recorder.info.update(info)
        if problems:
            raise verify_driver.Blocked("; ".join(problems))
        # A feature with several windows declares a screen they fit side by
        # side on (SCREEN = "2800x900x24"); the default is one window's.
        session = verify_driver.Session(
            recorder, processes, args.chrome, emoji_font_dir=emoji_font_dir(),
            **({"screen": module.SCREEN} if hasattr(module, "SCREEN")
               else {}))
        session.start_display()
        module.drive(session)

    def timeout():
        declared = declared_timeout(args.features, args.feature)
        return args.timeout or declared or DEFAULT_TIMEOUT

    return verify_driver.run_guarded(args.log_dir, args.feature, timeout(),
                                     body, run_id=args.run_id)


def declared_timeout(features_dir, feature):
    """The feature file's own `TIMEOUT = <n>`, or None. Read, not imported:
    the drive file runs under the guard only. The child and the runner's
    outer limit both take it from here."""
    try:
        declared = re.search(r"^TIMEOUT = (\d+)$", verify_scope.read(
            os.path.join(features_dir, feature + ".py")), re.M)
    except OSError:
        return None
    return int(declared.group(1)) if declared else None


# The data core's run-time switch (client/store/data_core_host.h).
DATA_CORE_VARIABLE = verify_driver.DATA_CORE_VARIABLE


def declared_data_core(features_dir, feature):
    """Whether the feature file declares `data_core = True` (read, not
    imported, as declared_timeout): its launches run with the data core
    even in an old-store run (--old-store). The data core is the
    default, so the declaration changes nothing else (kept until the old
    store is removed)."""
    try:
        text = verify_scope.read(os.path.join(features_dir, feature + ".py"))
    except OSError:
        return False
    return re.search(r"^data_core = True[ \t\r]*(#.*)?$", text,
                     re.M) is not None


def driver_env(base, run_id, features_dir, feature, data_core,
               old_store=False):
    """The driver's environment: |base| with the run's id and without an
    inherited switch, so that an exported variable cannot change the
    store of a run: a run is on the data core (the default; |data_core|,
    the old --data-core, changes nothing),
    and on the old store (PHI_LINUX_DATA_CORE=0) when |old_store| asks
    for it and the feature does not declare the data core."""
    del data_core  # Kept as a no-op until the old store is removed.
    env = dict(base, **{verify_driver.RUN_VARIABLE: run_id})
    env.pop(DATA_CORE_VARIABLE, None)
    if old_store and not declared_data_core(features_dir, feature):
        env[DATA_CORE_VARIABLE] = verify_driver.OLD_STORE_VALUE
    return env


def read_result(log_dir):
    try:
        with open(os.path.join(log_dir, "result.json"),
                  encoding="utf-8") as f:
            return json.load(f)
    except (OSError, ValueError):
        return None


def make_log_dir(log_root, stamp, feature):
    """Creates the log directory of a run: <log_root>/<stamp>-<feature>, with
    a -2, -3 ... suffix when that exists. The creation itself is the claim:
    two runs that start in the same second cannot both get one name.

    The root is made absolute with realpath before anything is created: the
    run's HOME and user data directory are under it, and a ".." or a symlink
    in that path changes what Chromium does (it fell back to HOME as the
    download folder). realpath, not abspath: abspath folds "a/link/.."
    lexically, which is not the directory the browser's kernel resolves."""
    log_root = os.path.realpath(log_root)
    os.makedirs(log_root, exist_ok=True)
    suffix = 1
    while True:
        name = "%s-%s" % (stamp, feature)
        if suffix > 1:
            name += "-%d" % suffix
        log_dir = os.path.join(log_root, name)
        try:
            os.mkdir(log_dir)
            return log_dir
        except FileExistsError:
            suffix += 1


def run_features(names, features_dir, chrome, log_root, timeout, grace=60,
                 out=sys.stdout, detail=None, selection=None,
                 data_core=False, old_store=False):
    """Runs each feature of |names| in a driver process; returns the exit
    code and a Run for each. A driver still running |grace| seconds after
    its global timeout is killed here, with everything it started.

    |out| gets one progress line per finished feature, `[i/n hh:mm:ss]
    RESULT feature seconds log-dir`; the steps of each go to |detail| (a
    file object; default |out|). |selection| (a dict, default: the names)
    is written into each result.json under "selection". |old_store| runs
    every feature that does not declare the data core on the old store
    (driver_env; |data_core| is a no-op); each result.json records under
    "data_core" whether the run was on the data core."""
    runs = []
    detail = detail or out
    started = time.monotonic()
    selection = selection or {"mode": "names", "selected": list(names)}
    for feature in names:
        stamp = datetime.datetime.now().strftime("%Y%m%d-%H%M%S")
        log_dir = make_log_dir(log_root, stamp, feature)
        run_id = "%d-%s" % (os.getpid(), os.path.basename(log_dir))
        command = [sys.executable, os.path.abspath(__file__), "_drive",
                   feature, "--features", features_dir, "--chrome", chrome,
                   "--log-dir", log_dir, "--run-id", run_id]
        if timeout:
            command += ["--timeout", str(timeout)]
        # Without --timeout: the larger of five default timeouts and what
        # the feature declares (session-restore declares 1500).
        limit = (timeout or max(
            DEFAULT_TIMEOUT * 5,
            declared_timeout(features_dir, feature) or 0)) + grace
        env = driver_env(os.environ, run_id, features_dir, feature, data_core,
                         old_store)
        with open(os.path.join(log_dir, "driver.log"), "wb") as log:
            # A session of its own, so that a key typed at the terminal
            # stops this process first and it can still clean up.
            # The run's id in the driver's own environment marks whatever
            # it starts, also what a feature file starts by itself.
            driver = subprocess.Popen(
                command, stdout=log, stderr=subprocess.STDOUT,
                start_new_session=True,
                env=env)
            hung = False
            try:
                driver.wait(limit)
            except subprocess.TimeoutExpired:
                hung = True
            finally:
                driver.kill()
                driver.wait()
                for pid in verify_driver.strays(run_id):
                    try:
                        os.kill(pid, 9)
                    except OSError:
                        pass
        result = read_result(log_dir)
        if hung or result is None or result["result"] == "running":
            result = result or {"feature": feature, "steps": []}
            result["result"] = "fail" if hung else "blocked"
            result["error"] = (
                "the driver did not finish in %ds and was killed by the "
                "runner" % limit if hung else
                "the driver ended without a result (driver.log)")
            with open(os.path.join(log_dir, "result.json"), "w",
                      encoding="utf-8") as f:
                json.dump(result, f, indent=1)
        result["selection"] = selection
        result["data_core"] = verify_driver.data_core_run(env)
        with open(os.path.join(log_dir, "result.json"), "w",
                  encoding="utf-8") as f:
            json.dump(result, f, indent=1)
        for step in result["steps"]:
            detail.write("  %-7s %s %s\n" % (step["status"], step["id"],
                                             step["text"]))
            if step.get("detail"):
                detail.write("          %s\n" %
                             step["detail"].replace("\n", "\n          "))
            for path in step.get("evidence", []):
                detail.write("          evidence: %s\n" % path)
        if result.get("error"):
            detail.write("  %s\n" % result["error"].strip().replace(
                "\n", "\n  "))
        for line in (result.get("crash") or {}).get("failures", []):
            detail.write("  crash: %s\n" % line)
        if detail is not out:
            detail.write("%s %s %ss %s\n" % (
                result["result"].upper(), feature, result.get("seconds", "?"),
                log_dir))
            detail.flush()
        elapsed = int(time.monotonic() - started)
        out.write("%s%s %s %ss %s\n" % (
            "[%d/%d %02d:%02d:%02d] " % (
                len(runs) + 1, len(names), elapsed // 3600,
                elapsed // 60 % 60, elapsed % 60),
            result["result"].upper(), feature,
            result.get("seconds", "?"), log_dir))
        out.flush()
        runs.append(Run(feature, result["result"], log_dir, run_id))
    results = {run.result for run in runs}
    code = 1 if "fail" in results else 2 if results - {"pass"} else 0
    out.write("%d passed, %d failed, %d blocked\n" % tuple(
        sum(run.result == r for run in runs)
        for r in ("pass", "fail", "blocked")))
    return code, runs


def main():
    parser = argparse.ArgumentParser(
        description=__doc__.split("\n")[0])
    commands = parser.add_subparsers(dest="command", required=True)

    def common(command):
        command.add_argument("--features", default=FEATURES_DIR,
                             metavar="DIR", help="the feature map to read "
                             "(default: the skill's features/)")
        command.add_argument("--chrome", help="the browser to drive "
                             "(default: chrome in the gn_out of the "
                             "framework's checkout)")
        return command

    common(commands.add_parser("doctor"))
    common(commands.add_parser("list"))
    run = common(commands.add_parser("run"))
    run.add_argument("feature", nargs="*")
    run.add_argument("--core", action="store_true",
                     help="the core set of the map")
    run.add_argument("--all", action="store_true", help="every feature")
    run.add_argument("--since", metavar="CLIENT_REF",
                     help="run what the changes since this client ref (the "
                     "working tree included) need: verify_scope.py's "
                     "selection, printed with its reasons")
    run.add_argument("--framework-since", metavar="FRAMEWORK_REF",
                     help="with --since: the framework ref the change "
                     "started from (default: the locked framework commits "
                     "it moved through)")
    run.add_argument("--client-repo", default=REPO_DIR, help=argparse.SUPPRESS)
    run.add_argument("--framework-repo", help=argparse.SUPPRESS)
    run.add_argument("--detail-file", metavar="FILE",
                     help="write each feature's steps to this file; the "
                     "terminal gets one progress line per feature")
    run.add_argument("--timeout", type=int,
                     help="global timeout of one feature, seconds")
    store = run.add_mutually_exclusive_group()
    store.add_argument("--data-core", action="store_true",
                       help="accepted and ignored: the data core is the "
                       "default")
    store.add_argument("--old-store", action="store_true",
                       help="run the browser and the seed tool on the old "
                       "store (PHI_LINUX_DATA_CORE=0), except a feature "
                       "that declares data_core = True; without it an "
                       "inherited value is dropped")
    run.add_argument("--log-root",
                     default=os.path.join(REPO_DIR, "out", "verify"))
    internal = common(commands.add_parser("_drive"))
    internal.add_argument("feature")
    internal.add_argument("--log-dir", required=True)
    internal.add_argument("--run-id", required=True)
    internal.add_argument("--timeout", type=int)
    args = parser.parse_args()
    try:
        framework_base.require_checkout("tools/verify.py", LOCK)
    except framework_base.FrameworkBaseError as error:
        sys.exit("verify: %s" % error)
    args.chrome = args.chrome or default_chrome()

    if args.command == "_drive":
        sys.exit(drive(args))
    if args.command == "doctor":
        info, problems = doctor(args.chrome)
        for key in sorted(info):
            print("%s: %s" % (key, info[key]))
        demo = library_guard.check_demo(REPO_DIR, LOCK, host_arch())
        print("overlay_demo_library: %s" % ("stale or missing" if demo
                                            else "fresh"))
        # Only the features that start the demo library need it: a problem
        # of its own, not one of the browser's.
        for problem in problems + demo:
            print("PROBLEM: %s" % problem)
        sys.exit(2 if problems or demo else 0)
    if args.command == "list":
        problems = map_problems(args.features)
        try:
            core = verify_scope.load_map(args.features).core
        except ValueError:
            core = []  # Reported by map_problems().
        for feature in features(args.features):
            print("%s%s" % (feature, "\tcore" if feature in core else ""))
        if not features(args.features):
            print("nothing to verify yet: the feature map %s has no feature" %
                  args.features)
        for problem in problems:
            print("PROBLEM: %s" % problem)
        sys.exit(1 if problems else 0)
    names = list(args.feature)
    selection = None
    if args.since:
        if names or args.all or args.core:
            parser.error("--since selects the features itself")
        selection = select_since(args.features, args.client_repo, args.since,
                                 args.framework_repo, args.framework_since)
        names = selection["selected"]
        print_selection(selection)
        if not names:
            print("NOTHING TO RUN: the change since %s touches nothing a "
                  "feature verifies in the real binary; nothing was run" %
                  args.since)
            sys.exit(NOTHING_TO_VERIFY)
    elif args.framework_since:
        parser.error("--framework-since goes with --since")
    elif args.all:
        names = features(args.features)
        selection = {"mode": "all", "selected": names, "skipped": []}
    elif args.core:
        names = verify_scope.load_map(args.features).core + names
    if not names:
        if features(args.features) and not (args.all or args.core):
            parser.error("name a feature, or pass --core or --all")
        # Not a pass: nothing ran, so nothing may be claimed as verified.
        print("NOTHING TO VERIFY YET: %s; nothing was run" % (
            "the core set of the feature map %s is empty" % args.features
            if features(args.features) else
            "the feature map %s has no feature" % args.features))
        sys.exit(NOTHING_TO_VERIFY)

    needing = demo_features(args.features, names)
    if needing:
        problems = library_guard.check_demo(REPO_DIR, LOCK, host_arch())
        if problems:
            print("BLOCKED before anything ran: %s needs the overlay demo "
                  "library\n  %s" % (", ".join(needing), problems[0]))
            sys.exit(2)

    def on_sigterm(_signum, _frame):
        raise KeyboardInterrupt("SIGTERM")

    # So that run_features() stops the driver on its way out.
    signal.signal(signal.SIGTERM, on_sigterm)
    detail = open(args.detail_file, "w", encoding="utf-8") if (
        args.detail_file) else None
    try:
        code, _ = run_features(names, args.features, args.chrome,
                               args.log_root, args.timeout, detail=detail,
                               selection=selection,
                               data_core=args.data_core,
                               old_store=args.old_store)
    except KeyboardInterrupt:
        sys.exit("verify: interrupted; the running driver was stopped")
    finally:
        if detail:
            detail.close()
    sys.exit(code)


if __name__ == "__main__":
    main()
