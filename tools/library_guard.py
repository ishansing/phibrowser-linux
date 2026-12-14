#!/usr/bin/env python3
# Copyright 2026 Phinomenon Inc.
# Licensed under the Apache License, Version 2.0; see the LICENSE file.
"""Is the libphi_client.so beside the browser the one the sources build?

The framework loads libphi_client.so from beside its chrome, and the shell
page is embedded in that library; only build-client.py --install copies a
new one there. A feature run against an older library would report a pass
for code it never ran. check() gives the reasons a run must be blocked.

The rule, for a chrome inside the framework's checkout
(tools/framework_base.py):
  1. the installed library has the hash of out/<arch>/libphi_client.so;
  2. that build is newer than every input of the library: client/*.cc|h,
     protocol/, phi-client-core/ (not tests, demo), ui/src (not tests), the
     page's entry files and exports.map;
  3. the built page (ui/dist) is newer than the page sources and not newer
     than the library (a --skip-ui link leaves the page old).
Staleness is judged by mtime: a false "stale" is fixed by running
build-client.py (it always relinks); a false "fresh" needs a source edited
with a timestamp older than the last link. Cost: one stat per source file
(a few hundred) and one hash of the library, per feature run.

A chrome outside the framework checkout (a package under dist/, smoked with
--chrome) is not guarded: its library is the package's own, there is no
build to compare with. The run record says so.
"""

import hashlib
import os

import framework_base

LIBRARY = "libphi_client.so"
# Directories whose files are not inputs of the library.
SKIP_DIRS = {"test", "tests", "demo", "node_modules", "__pycache__", ".git",
             "docs", "third_party_tests"}
CODE_SUFFIXES = (".cc", ".h", ".c", ".inc", ".proto", ".map", ".json")
PAGE_SUFFIXES = (".ts", ".tsx", ".css", ".html", ".svg", ".js", ".json",
                 ".png")
PAGE_FILES = ("index.html", "overlay.html", "onboarding.html", "vite.config.ts", "package.json",
              "package-lock.json", "tsconfig.json")


def sha256(path):
    digest = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            digest.update(block)
    return digest.hexdigest()


def newest(root, suffixes, skip_test_files=False, skip_dirs=SKIP_DIRS):
    """(mtime, path) of the newest file under |root| with a suffix, or
    (0, None)."""
    found = (0, None)
    for directory, dirs, files in os.walk(root):
        dirs[:] = [d for d in dirs if d not in skip_dirs]
        for name in files:
            if not name.endswith(suffixes):
                continue
            if skip_test_files and (".test." in name or ".spec." in name):
                continue
            path = os.path.join(directory, name)
            try:
                found = max(found, (os.path.getmtime(path), path))
            except OSError:
                pass
    return found


def is_stale(newer, library_time, repo):
    mtime, path = newer
    if path and mtime > library_time:
        return "%s is newer than the built library" % os.path.relpath(
            path, repo)
    return None


def inside(path, directory):
    path, directory = os.path.realpath(path), os.path.realpath(directory)
    return path == directory or path.startswith(directory + os.sep)


def check(chrome, repo, lock_path, arch):
    """Returns (info, problems) for the browser |chrome|."""
    info, problems = {}, []
    try:
        framework_base.read_lock(lock_path)
        src = framework_base.chromium_src(lock_path)
    except framework_base.FrameworkBaseError as error:
        info["library_guard"] = "blocked"
        return info, ["cannot read the framework checkout (%s): the library "
                      "check needs it" % error]
    if not inside(chrome, src):
        info["library_guard"] = ("skipped: chrome is outside the framework "
                                 "checkout")
        return info, problems
    install_dir = os.path.dirname(chrome)
    fix = "run: python3 build-client.py --install " + install_dir
    installed = os.path.join(install_dir, LIBRARY)
    built = os.path.join(repo, "out", arch, LIBRARY)
    if not os.path.exists(installed):
        info["library_guard"] = "no installed library"
        return info, problems  # verify_driver.doctor reports it.
    if not os.path.exists(built):
        problems.append("no built library %s; %s" % (built, fix))
    elif sha256(built) != sha256(installed):
        problems.append("the installed library differs from the built one "
                        "(%s); %s" % (built, fix))
    else:
        library_time = os.path.getmtime(built)
        stale = []
        for root, suffixes in (("client", CODE_SUFFIXES),
                               ("protocol", CODE_SUFFIXES),
                               ("phi-client-core", CODE_SUFFIXES)):
            found = newest(os.path.join(repo, root), suffixes)
            if not found[1]:  # A check that looked at nothing is no pass.
                stale.append("no sources found in " + root)
            stale.append(is_stale(found, library_time, repo))
        ui = os.path.join(repo, "ui")
        page_src = newest(os.path.join(ui, "src"), PAGE_SUFFIXES, True)
        for name in PAGE_FILES:
            path = os.path.join(ui, name)
            if os.path.exists(path):
                page_src = max(page_src, (os.path.getmtime(path), path))
        stale.append(is_stale(page_src, library_time, repo))
        if page_src[1]:
            dist = newest(os.path.join(ui, "dist"), PAGE_SUFFIXES)
            if not dist[1]:
                stale.append("no built page (ui/dist)")
            else:
                if dist[0] > library_time:
                    stale.append("the built page ui/dist is newer than the "
                                 "library")
                if page_src[0] > dist[0]:
                    stale.append("%s is newer than the built page ui/dist" %
                                 os.path.relpath(page_src[1], repo))
        stale = [s for s in stale if s]
        if stale:
            problems.append("the built library is stale: %s; %s" %
                            ("; ".join(stale), fix))
    info["library_guard"] = "blocked" if problems else "fresh"
    return info, problems


INTERFACE_HEADER = os.path.join("chrome", "browser", "phinomenon",
                                "phi_framework", "phi_linux_shell_api.h")


def check_demo(repo, lock_path, arch):
    """The reasons the overlay demo library out/<arch>-overlay-demo (built by
    build-client.py --overlay-demo, named with --phi-client by the features
    that open menus and dialogs) must not be used, or []. It is never beside
    chrome, so no installed copy to compare with: it is stale when it is
    missing or older than any source of the client (the demo's too), the
    page, framework.lock, the checkout description or the framework's
    interface header: after an interface version change the old demo
    library is refused by the new browser and every feature that needs it
    ends blocked, late."""
    fix = "run: python3 build-client.py --overlay-demo"
    demo = os.path.join(repo, "out", arch + "-overlay-demo", LIBRARY)
    if not os.path.exists(demo):
        return ["no overlay demo library %s; %s" % (demo, fix)]
    library_time = os.path.getmtime(demo)
    stale = []
    skip = SKIP_DIRS - {"demo"}
    for root in ("client", "protocol", "phi-client-core"):
        found = newest(os.path.join(repo, root), CODE_SUFFIXES,
                       skip_dirs=skip)
        if not found[1]:
            stale.append("no sources found in " + root)
        stale.append(is_stale(found, library_time, repo))
    ui = os.path.join(repo, "ui")
    page = newest(os.path.join(ui, "src"), PAGE_SUFFIXES, True)
    for name in PAGE_FILES:
        path = os.path.join(ui, name)
        if os.path.exists(path):
            page = max(page, (os.path.getmtime(path), path))
    stale.append(is_stale(page, library_time, repo))
    extra = [lock_path, framework_base.checkout_path(lock_path)]
    try:
        framework_base.read_lock(lock_path)
        extra.append(os.path.join(framework_base.chromium_src(lock_path),
                                  INTERFACE_HEADER))
    except framework_base.FrameworkBaseError as error:
        stale.append("cannot read the framework checkout (%s)" % error)
    for path in extra:
        if os.path.exists(path) and os.path.getmtime(path) > library_time:
            stale.append("%s is newer than the demo library" %
                         (os.path.relpath(path, repo)
                          if inside(path, repo) else path))
    stale = [s for s in stale if s]
    return (["the overlay demo library is stale: %s; %s" %
             ("; ".join(stale), fix)] if stale else [])
