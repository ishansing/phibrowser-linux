#!/usr/bin/env python3
# Copyright 2026 Phinomenon Inc.
# Licensed under the Apache License, Version 2.0; see the LICENSE file.
"""Plans the compilations of the shared core (phi-client-core/) for the client.

build-client.py compiles the core's sources itself, with the client's
protection flags, into the client library. The list of sources and the flags
of each group (what is relaxed for the vendored BoringSSL and SQLite, the
SQLite defines, which tests exist and how they are run) are not copied here:
they are read from the core repository's own build/build.py, which this module
imports, so a change there arrives here and a rename there fails loudly
instead of drifting. The core repository is not changed.

Every job is (source, object, command), the shape build-client.py's
compile_all() runs. This module compiles nothing; the planners only create
the include shims (symlinks) under the build directory.
"""

import importlib.util
import os
import sys

CORE_DIR = "phi-client-core"
STD = "-std=c++20"
# What makes the objects fit for a shared library that must not leak symbols
# into the browser process (core-basics report 02, section 6).
PIC = ["-fPIC", "-fvisibility=hidden"]
PIC_CXX = PIC + ["-fvisibility-inlines-hidden"]
# The core's ASan + UBSan set at the library's optimisation level (-O2)
# instead of the core's -O1: the tests then run the code as it is shipped.
SANITIZE_LINK = ["-fsanitize=address,undefined"]


def load_core(repo):
    """The core's build module, imported from |repo|'s submodule."""
    path = os.path.join(repo, CORE_DIR, "build", "build.py")
    if not os.path.isfile(path):
        sys.exit("build-client: %s is not checked out; run: git submodule "
                 "update --init %s" % (CORE_DIR, CORE_DIR))
    spec = importlib.util.spec_from_file_location("phi_core_build", path)
    module = importlib.util.module_from_spec(spec)
    written = sys.dont_write_bytecode
    sys.dont_write_bytecode = True  # No __pycache__ in the submodule.
    try:
        spec.loader.exec_module(module)
    finally:
        sys.dont_write_bytecode = written
    return module


def sanitize_flags(core):
    return [flag for flag in core.SANITIZE if flag != "-O1"] + ["-O2"]


def object_path(out, repo, source):
    return os.path.join(out, os.path.relpath(source, repo).replace(
        os.sep, "_") + ".o")


def job(compiler, flags, source, obj):
    return (source, obj,
            [compiler, *flags, "-MD", "-c", source, "-o", obj])


def core_flags(core, target_flags, shim, extra):
    """The flags of one core or port source: the core's own product flags
    and warnings, the framework header's include root, the protection."""
    return [*target_flags, STD, *core.CORE_FLAGS, "-O2", *core.WARNINGS,
            *core.INCLUDES, "-isystem", shim, *PIC_CXX, *extra]


def plan_core(core, compiler, target_flags, shim, out, repo, extra=()):
    """(jobs, objects) of the core's and port/'s sources."""
    flags = core_flags(core, target_flags, shim, extra)
    sources, _ = core.core_sources()
    paths = ([os.path.join(core.CLIENT, s) for s in sources]
             + [os.path.join(core.PORT, s) for s in core.port_sources()])
    jobs = [job(compiler, flags, path, object_path(out, repo, path))
            for path in paths]
    return jobs, [j[1] for j in jobs]


def plan_store(core, compiler, target_flags, shim, out, repo, sources,
               extra=()):
    """Jobs for the client's own sources that use the core's store types
    (client/store): the core's flags and include roots, plus the client
    repository's root (for client/space_host.h and the like; the core's
    roots come first, so client/phi_local_store.h is the core's)."""
    flags = [*core_flags(core, target_flags, shim, extra), "-I", repo]
    return [job(compiler, flags, path, object_path(out, repo, path))
            for path in sources]


def plan_vendor(core, compiler, target_flags, out, sanitize=False):
    """(jobs, BoringSSL objects, SQLite object) of the vendored libraries,
    compiled as the core compiles them, plus PIC. |sanitize| builds the
    SQLite of the tests: ASan + UBSan, at -O2."""
    with open(os.path.join(core.BORINGSSL, "sources.txt")) as f:
        names = f.read().split()
    jobs = []
    for name in names:
        source = os.path.join(core.BORINGSSL, "src", name)
        jobs.append(job(compiler, [*target_flags, *core.BORINGSSL_FLAGS,
                                   *PIC],
                        source, object_path(out, core.REPO, source)))
    sqlite = object_path(out, core.REPO, core.SQLITE)
    if sanitize:
        sqlite = sqlite[:-2] + ".san.o"
    optimise = sanitize_flags(core) if sanitize else ["-O2"]
    jobs.append(job(compiler, [*target_flags, "-x", "c", "-w", *optimise,
                               *core.SQLITE_DEFINES, *PIC],
                    core.SQLITE, sqlite))
    return jobs, [j[1] for j in jobs[:-1]], sqlite


def plan_core_tests(core, compiler, target_flags, shim, out, repo,
                    crypto_objects, sqlite_object):
    """(jobs, links) of the core's own test programs under ASan + UBSan, with
    the product flags. Each link is (test, inputs, arguments, last line of a
    passing run); the tests and their sources are the core's tables."""
    sanitize = sanitize_flags(core)
    product = core_flags(core, target_flags, shim, sanitize)
    directory = os.path.join(core.PORT, "tests")
    jobs, links = {}, []
    for test, sources, libraries, arguments, pattern in core.PORT_TESTS:
        inputs = []
        for source in sources:
            path = os.path.join(core.PORT, source)
            obj = object_path(os.path.join(out, "core-san"), repo, path)
            jobs[obj] = job(compiler, product, path, obj)
            inputs.append(obj)
        source = os.path.join(directory, test + ".cc")
        obj = object_path(os.path.join(out, "core-test"), repo, source)
        jobs[obj] = job(compiler, product, source, obj)
        inputs.append(obj)
        for library in libraries:
            inputs += (crypto_objects if library == "crypto"
                       else [sqlite_object])
        links.append((test, inputs, arguments, pattern))
    return list(jobs.values()), links


def framework_include(src, out):
    """An include root under |out| that shows only the framework's
    phi_framework directory of |src| (the framework checkout, or a
    framework kit's include/): the ABI header and nothing else of the
    checkout, so its base/ cannot shadow the core's stand-ins."""
    relative = "chrome/browser/phinomenon/phi_framework"
    root = os.path.join(out, "framework-include")
    link = os.path.join(root, *relative.split("/"))
    target = os.path.join(src, *relative.split("/"))
    if os.path.islink(link) and os.readlink(link) == target:
        return root
    os.makedirs(os.path.dirname(link), exist_ok=True)
    if os.path.islink(link):
        os.remove(link)
    os.symlink(target, link)
    return root
