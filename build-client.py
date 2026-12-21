#!/usr/bin/env python3
# Copyright 2026 Phinomenon Inc.
# Licensed under the Apache License, Version 2.0; see the LICENSE file.
"""Builds libphi_client.so, the Linux client the Phi framework loads.

  build-client.py [--arch x64|arm64] [--out DIR] [--skip-ui]
                  [--install CHROME_OUT_DIR] [--strict-lock] [--check-shell]
                  [--framework DIR]
  build-client.py --test | --sanitize | --tidy
                  [--arch x64|arm64] [--out DIR] [--strict-lock]
                  [--framework DIR]
  build-client.py --test | --sanitize  --filter PATTERN  [...]
  build-client.py --check-fast
  build-client.py --check

A combination in which an option would be ignored is refused.

Steps: build the shell page (ui/, npm), embed ui/dist into the library
(tools/gen-resources.py) and the client's text catalogs i18n/*/client.json
(tools/gen-i18n-catalog.py), compile client/ against the framework's ABI
headers, link, and check that the library exports exactly the loader's entry
points.
framework.lock pins the framework's ABI versions. A checkout of the
framework's source, described in .claude/framework-checkout.json
(tools/framework_base.py), is used when it is there: its headers are the
contract (never a copy here) and their ABI versions must match the lock. The
description also pins the framework commit the client was last tested
against: a framework without that commit fails the build, a framework ahead
of it builds with a warning (--strict-lock: fails).

The toolchain is the system clang with the framework's Debian sysroot, so the
library runs on the distributions Chromium supports, and the framework's lld
(the build machine has no system lld). The library links the sysroot's libstdc++
dynamically; no standard-library type crosses the ABI, so it coexists with
Chromium's own libc++ (phi_framework_api.h, rule 6).

Without the checkout (a plain clone of this repository), the build uses
a prebuilt framework kit instead: --framework DIR, else out/framework-<arch>
(tools/fetch-framework.py puts it there). The kit's include/ holds the
interface headers, its phi-framework.json the framework commit (compared with
the description's as above when there is one, without git: another commit
warns, or fails with --strict-lock) and the Chromium version; the ABI numbers of the headers, the
lock and phi-framework.json must agree. ld.lld, llvm-ar, llvm-nm and
llvm-objcopy come from the directory PHI_LLVM_BIN names, else the linker from
PHI_LLD, else PATH (the plain name, else the highest name-<N>; apt install
lld llvm), and googletest from PHI_GTEST_SRC, else /usr/src/googletest/
googletest (apt install libgtest-dev). --check-shell, --tidy and
--stamp-build need the checkout and are refused in kit mode. --check-fast
and --check need it for clang-format and clang-tidy: without a checkout
description (a plain clone) they leave those out, saying so in one line
each, and run the rest; a description that names a checkout that is not
there is refused.

--install copies the library next to the chrome binary in CHROME_OUT_DIR,
where the framework looks for it. --test builds and runs the client's unit
tests on the host instead (googletest from the framework's checkout).
They run as TEST_SHARDS googletest shards side by side; the environment
variable PHI_TEST_SHARDS, a positive integer, sets the number, and 1 runs
the binary as one process. Each shard's output is printed whole, in shard
order; a shard that fails, crashes, outlasts TEST_SHARD_TIMEOUT or runs no
test fails the run, and so does a total other than the tests the binary
lists.
--sanitize runs them under AddressSanitizer and UndefinedBehaviorSanitizer
instead (-fno-sanitize-recover=all: any report fails the run), building in
out/<host arch>-sanitize (or <--out>-sanitize) so the normal objects stay as
they are.
--filter PATTERN, with --test or --sanitize, builds the same and runs only
the unit tests the pattern matches, for a red-green loop
(--gtest_filter=PATTERN, to every shard). It does not run the core's own test
programs, says "filtered run: <n> of <m> tests (not a record)" and fails
when the pattern matches no test. --check and --check-fast refuse it: a check
covers the whole set.
--check-fast builds nothing: it checks the tree as the pre-commit hook does
(tools/install-hooks.py): clang-format (the framework's, check only), ASCII
(tools/check_ascii.py), the text catalogs (tools/check_i18n.py, rules in
i18n/README.md), and the page's typecheck, eslint, stylelint
(ui/src/**/*.css) and prettier check (ui/ and protocol/fixtures/); when
.claude/tools/check_public_text.py is present, also that check. It reads the
working tree, so stage everything you have changed.
--check is the check before review: --check-fast, then the x64 library build,
the unit tests, the sanitized unit tests (--sanitize), clang-tidy (--tidy),
shellcheck over the shell scripts and the launcher (tools/check_sh.py), the
script tests (tools/*_test.py, node --test tools/check_shell_test.mjs)
and the page tests with coverage (npm run test:coverage; report in
ui/coverage/; ui/src/bridge below 90% of lines or 85% of branches fails).
The cheap steps run first, then the library build, then the long ones. Every
step runs, the failed ones are named at the end, but for a long step of
which a clean run with the same inputs is recorded: the unit tests (also
sanitized), the page tests and the slow tool tests have a key (step_key: the
files under the step's input roots as the working tree has them, its tools'
versions, its command line, the environment it reads (a PHI_ variable when
an input file names it), the channel and the framework), recorded after a
clean run in $PHI_CHECK_CACHE, else
${XDG_CACHE_HOME:-~/.cache}/phi-linux-client/check, shared by all
checkouts. One line per step says "ran" or "unchanged since a clean run",
and out/check-record.txt gets the same lines. PHI_CHECK_ALL=1 runs every
step, clang-tidy on every unit. In a plain clone the last line says that the
check was partial and which parts did not run.
When the optional directory .claude/ is present (local additions, not part
of this repository), the unit tests in .claude/tests/client/ are built and
run with the others, and the script tests in .claude/tests/tools/ and
.claude/tools/ run after this repository's; without .claude/ nothing names
it.
--check-shell builds the x64 library and runs tools/check_shell.mjs with it
and the framework's chrome (the checkout's gn_out): the shell page check, which fails on
CSP or Trusted Types violations in the shell page or the overlay.
--tidy compiles nothing: it runs clang-tidy-18 (.clang-tidy) on the library's
and the tests' sources and the repository headers they include, with the
compile database below. --check runs it. It runs at most TIDY_JOBS_CAP
processes at a time (fewer on fewer CPUs); the environment variable
PHI_TIDY_JOBS, a positive integer, sets the number for one run.
It leaves out a unit found clean before when nothing clang-tidy reads for it
has changed: clang-tidy's version and options, the unit's compile command,
the bytes of the source, of every file the compiler lists for it and of the
.clang-tidy files above those. Each run says how many units it ran. The
results are in $PHI_TIDY_CACHE, else ${XDG_CACHE_HOME:-~/.cache}/
phi-linux-client/tidy, shared by all checkouts; PHI_TIDY_ALL=1 runs every
unit and fails, naming it, on one that was recorded clean and is not.
The list of files is exact for the repository and the framework checkout as
the compiler sees them with __clang_analyzer__; the compiler need not be
clang-tidy's version, so toolchain headers rest on the version text and on a
complete run with PHI_TIDY_ALL=1.
Every run writes a compile_commands.json for editors to the repository root,
covering the library's sources and the tests'. An object is recompiled when an
input or its compile command changes. The script's own tests are
tools/build_client_test.py.

A repository without client sources (no client/*.cc) has nothing to build:
the build, --test, --sanitize, --tidy and --check-shell say so and exit 0
without reading the lock or the framework, --install fails (there is no
library), and --check names the steps it skipped. --check also skips the page
tests while ui/src has no file. --check-fast checks whatever is there.
"""

import argparse
import collections
import concurrent.futures
import contextlib
import hashlib
import json
import os
import platform
import re
import shutil
import signal
import subprocess
import sys
import tempfile
import time
import types

REPO_DIR = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(REPO_DIR, "tools"))
import build_number  # noqa: E402  (tools/, on the path just above)
import check_library  # noqa: E402
import core_build  # noqa: E402
import datacore_build  # noqa: E402
import framework_base  # noqa: E402
import framework_version  # noqa: E402
import library_channel  # noqa: E402
CLIENT_DIR = os.path.join(REPO_DIR, "client")
UI_DIR = os.path.join(REPO_DIR, "ui")
LOCK = os.path.join(REPO_DIR, "framework.lock")
# The data core the library links (tools/datacore_build.py).
DATACORE_LOCK = os.path.join(REPO_DIR, "datacore.lock")
# The client's sources that see the data core's C header (phi_core.h): those
# of DATA_CORE_DIR (a module of the library), and the unit tests whose file
# name starts with DATA_CORE_TEST_PREFIX.
DATA_CORE_DIR = ("client", "store", "data_core")
DATA_CORE_TEST_PREFIX = "data_core_"
# What the data core's Rust standard library links against (rustc
# --print native-static-libs for phi-ffi); --as-needed keeps what is used.
# Every link names them BEFORE the data core's archive: the archive's
# compiler_builtins defines weak copies of libgcc and libm functions
# (__udivti3, floor, ...), and lld takes an archive member only for a name
# no shared library defined yet, so the client's code keeps binding to the
# system's functions as before.
DATACORE_LIBRARIES = ["-lgcc_s", "-lutil", "-lrt", "-lpthread", "-lm",
                      "-ldl", "-lc"]
# datacore/ (datacore/README.md): code any client could share, which
# depends on nothing of this one. Its codec, datacore/codec/*.cc and the
# host message codec its generator writes from the lock's phi_host.proto,
# is compiled apart from the client's sources, with the core's warnings
# (-Wall -Wextra -Werror: unused parameters are not let go), from the
# repository root and the generated files' root (a system root: clang-tidy
# leaves the generated header alone), into the library and the unit tests.
# Only client/store/data_core (DATA_CORE_DIR) and the unit tests named
# DATACORE_TEST_PREFIX or DATA_CORE_TEST_PREFIX see the generated files.
CODEC_DIR = ("datacore", "codec")
CODEC_GENERATOR = os.path.join(REPO_DIR, "datacore", "tools",
                               "gen_host_codec.py")
CODEC_WARNINGS = ["-Wunused-parameter"]
DATACORE_TEST_PREFIX = "datacore_"
# datacore/runtime: the runtime adapter kernel, compiled like the codec into
# the library and the unit tests, but for RUNTIME_TEST_ONLY (the fake core,
# tests only). RUNTIME_CORE_SOURCE is its one file that includes the data
# core's phi_core.h. The unit tests named DATA_CORE_RUNTIME_TEST_PREFIX
# drive the kernel on the real core: they see both the data core's header
# and the generated codec.
RUNTIME_DIR = ("datacore", "runtime")
RUNTIME_TEST_ONLY = ("fake_core_api.cc",)
RUNTIME_CORE_SOURCE = "phi_core_api.cc"
DATA_CORE_RUNTIME_TEST_PREFIX = "data_core_runtime_"
# datacore/model: the read model, compiled like the runtime into
# the library and the unit tests.
MODEL_DIR = ("datacore", "model")
# datacore/sync: the sync host layer and the sync models, compiled like the
# model.
SYNC_DIR = ("datacore", "sync")
# Under out/<mode>: the root of the generated files, which lie under it as
# datacore/codec/<name>.
GEN_DATACORE = "gen-datacore"
HOST_PROTO = "include/phi_host.proto"  # Also its key in the lock's sha256.
HOST_CORPUS = os.path.join("compatibility", "host", "v1")
LIBRARY = "libphi_client.so"
# Defined for a Release build (client/channel.h); Canary is the default.
RELEASE_DEFINE = "PHI_CLIENT_RELEASE_CHANNEL"
# Defined for an open-source build: no sign-in, no sync, no reporting
# (client/build_capabilities.h; the Mac client's name for the same switch).
OSS_DEFINE = "PHI_OSS_BUILD"
# The build number a package build compiles into the library (--stamp-build).
BUILD_DEFINE = build_number.DEFINE
# What a Release library must not carry: the test switches
# and the staging tenant (tools/library_channel.py has the list and why).
RELEASE_FORBIDDEN = library_channel.RELEASE_FORBIDDEN
TEST_BINARY = "phi_client_tests"
# The unit tests run as this many googletest shards side by side unless the
# environment variable names another number (1: one process, one test after
# the other, as when chasing one failure).
TEST_SHARDS = 16
TEST_SHARDS_ENV = "PHI_TEST_SHARDS"
# A shard still running after this many seconds is killed and fails the run.
TEST_SHARD_TIMEOUT = 900
# googletest's last line of a run: "[==========] 12 tests from 3 test suites
# ran. (40 ms total)".
TEST_RAN_LINE = re.compile(
    r"^\[==========\] (\d+) tests? from \d+ test suites? ran\.", re.M)
# The system package (apt install clang-tidy-18); .clang-tidy configures it.
CLANG_TIDY = "clang-tidy-18"
# The most clang-tidy processes one run starts at a time, unless the
# environment variable names another number.
TIDY_JOBS_CAP = 32
TIDY_JOBS_ENV = "PHI_TIDY_JOBS"
# The recipe of the key under which a clean unit is remembered (tidy_key);
# a changed recipe gets another string.
TIDY_CACHE_FORMAT = "phi-tidy-1"
# How the lines of --tidy's own start; --check shows them also on success.
TIDY_SAYS = "build-client: tidy: "
TIDY_STORE_ENV = "PHI_TIDY_CACHE"
TIDY_ALL_ENV = "PHI_TIDY_ALL"
# What a store's file of a key holds (CleanStore).
CLEAN = b"clean\n"
# The recorded imports of the library (tools/check_library.py), one file per
# architecture: x64 in imports.txt, the others in imports-<arch>.txt. The lists
# can differ (outline atomics, builtins), so each is regenerated from its own
# library with --update-imports and reviewed.
IMPORTS = os.path.join(CLIENT_DIR, "imports.txt")


def imports_path(arch):
    if arch == "x64":
        return IMPORTS
    return os.path.join(CLIENT_DIR, "imports-%s.txt" % arch)


# The names one architecture's library imports and the other's does not, each
# with why. Every other name is in both lists with the same kind:
# imports_drift() fails a library build otherwise, so that an import recorded
# from one library is not forgotten for the other.
ARCH_ONLY_IMPORTS = {
    "x64": {
        "__tls_get_addr": "x86-64 reaches the library's thread-local "
        "variables through it; aarch64 uses TLS descriptors",
        "floor": "a libm call on baseline x86-64, one instruction on aarch64",
        "round": "a libm call on baseline x86-64, one instruction on aarch64",
        "trunc": "a libm call on baseline x86-64, one instruction on aarch64",
    },
    "arm64": {
        "__getauxval": "libgcc's outline atomics ask the CPU for LSE",
        "__stack_chk_guard": "the stack protector's guard is a variable on "
        "aarch64, in thread-local storage on x86-64",
    },
}


def imports_drift():
    """The problems between the two recorded import lists."""
    return check_library.check_drift(*[
        (arch, imports_path(arch), set(ARCH_ONLY_IMPORTS[arch]))
        for arch in ARCH_ONLY_IMPORTS])


# DEVELOPMENT ONLY. True: the library and the tests link the build machine's
# own libstdc++ (no sysroot), because the core needs floating-point
# std::from_chars / std::to_chars, which the Debian bullseye sysroot's GCC 10
# libstdc++ lacks (core-basics report 02, section 13). The price: the library
# needs the build machine's glibc and libstdc++ versions, and only the host
# architecture builds. False: build against the sysroots of TARGETS, as
# milestone 1 did; that needs a standard library there that has the core's
# functions. This is the one place that choice is made.
SYSTEM_STDLIB = True

# With SYSTEM_STDLIB a cross build uses the system clang's own lookup of the
# cross GCC and glibc (apt: libstdc++-13-dev-arm64-cross, libc6-dev-arm64-cross):
# headers under /usr/aarch64-linux-gnu/include, libraries under
# /usr/aarch64-linux-gnu/lib and /usr/lib/gcc-cross/aarch64-linux-gnu/13. No
# --sysroot: the cross glibc's linker scripts (libm.so) name absolute paths that
# a sysroot prefix would break. arch: (paths that must exist, packages).
CROSS_SYSTEM = {
    "arm64": (("/usr/aarch64-linux-gnu/include/c++/13",
               "/usr/aarch64-linux-gnu/lib/libc.so.6",
               "/usr/lib/gcc-cross/aarch64-linux-gnu/13/libstdc++.so"),
              "libstdc++-13-dev-arm64-cross libc6-dev-arm64-cross"),
}

TARGETS = {
    "x64": ("x86_64-linux-gnu", "debian_bullseye_amd64-sysroot"),
    "arm64": ("aarch64-linux-gnu", "debian_bullseye_arm64-sysroot"),
}

# SECTION_FLAGS put every function and datum in a section of its own, so
# that a link with GC_LINK_FLAGS drops what nothing reaches. The objects of
# the library, the unit tests and the seed tool all get them (COMMON_FLAGS,
# and the core's, store's and vendored code through their target flags),
# and all three links use GC_LINK_FLAGS, so the tests link the code as the
# library does. The core's own test programs (run_core_tests) are the core's
# check and keep its flags. The data core's archive needs nothing: Rust puts
# each function in its own section by default.
SECTION_FLAGS = ["-ffunction-sections", "-fdata-sections"]
GC_LINK_FLAGS = ["-Wl,--gc-sections"]
COMMON_FLAGS = [
    "-std=c++20", "-O2", "-g", "-fPIC", "-fno-exceptions", "-fno-rtti",
    "-fvisibility=hidden", "-fvisibility-inlines-hidden",
    "-Wall", "-Wextra", "-Werror", "-Wno-unused-parameter",
    # Hardening, close to what Chromium gives its own code.
    "-D_GLIBCXX_ASSERTIONS", "-D_FORTIFY_SOURCE=2",
    "-fstack-protector-strong", "-ftrivial-auto-var-init=pattern",
] + SECTION_FLAGS
# __fastfail is an MSVC intrinsic that the core's base/containers/span.h calls
# outside any _WIN32 guard: whatever includes that header needs the name.
FASTFAIL_FLAG = "-D__fastfail(x)=__builtin_trap()"
# googletest follows the client's -fno-exceptions -fno-rtti.
GTEST_FLAGS = ["-DGTEST_HAS_EXCEPTIONS=0", "-DGTEST_HAS_RTTI=0"]
# --sanitize: the unit tests under ASan and UBSan, where any report is fatal.
# FORTIFY wrappers would hide calls from ASan's interceptors.
SANITIZE_LINK_FLAGS = ["-fsanitize=address,undefined",
                       "-fno-sanitize-recover=all"]
SANITIZE_FLAGS = SANITIZE_LINK_FLAGS + ["-fno-omit-frame-pointer",
                                        "-U_FORTIFY_SOURCE"]
LINK_FLAGS = [
    "-Wl,-z,defs", "-Wl,-z,now", "-Wl,-z,relro", "-Wl,--as-needed",
    "-Wl,--build-id",
] + GC_LINK_FLAGS


def fail(message):
    sys.exit("build-client: " + message)


def run(cmd, cwd=None):
    result = subprocess.run(cmd, cwd=cwd)
    if result.returncode != 0:
        fail("failed (%d): %s" % (result.returncode, " ".join(cmd)))


def host_arch():
    machine = platform.machine()
    return {"x86_64": "x64", "aarch64": "arm64"}.get(machine, machine)


def check_framework_commit(src, locked, strict):
    """Compares the framework's HEAD with the commit the checkout
    description pins.

    The description names the framework commit the client was last built and tested
    against. A framework without that commit in its history is the wrong
    framework and fails. A framework that has moved ahead of it is normal while
    both sides are being developed: it builds with a warning, or fails under
    --strict-lock. Returns the framework's HEAD.
    """
    if not re.fullmatch(r"[0-9a-f]{40}", locked or ""):
        fail('%s needs "commit": the full hash of the framework commit it '
             "pins" % framework_base.CHECKOUT_FILE)

    def git(*args):
        return subprocess.run(["git", "-C", src] + list(args),
                              capture_output=True, text=True)

    result = git("rev-parse", "HEAD")
    if result.returncode != 0:
        fail("cannot read the framework's HEAD in %s: %s" % (
            src, result.stderr))
    head = result.stdout.strip()
    if head == locked:
        return head
    mismatch = "the framework in %s is at %s but %s pins %s" % (
        src, head, framework_base.CHECKOUT_FILE, locked)
    if git("merge-base", "--is-ancestor", locked, head).returncode != 0:
        fail(mismatch + ", which is not in the framework's history; check out "
             "a framework that contains it, or update the description "
             "deliberately")
    advice = ('; set "commit" in %s to the framework\'s HEAD once the client '
              "is tested against it" % framework_base.CHECKOUT_FILE)
    if strict:
        fail(mismatch + advice)
    sys.stderr.write("build-client: warning: " + mismatch + ", an ancestor; "
                     "building against the newer framework" + advice + "\n")
    return head


def read_lock(lock_path=LOCK, strict=False):
    try:
        lock = framework_base.read_lock(lock_path)
    except framework_base.FrameworkBaseError as error:
        fail(str(error))
    if lock.get("kind") != "local-checkout":
        fail("%s kind %r is not supported yet" % (
            framework_base.CHECKOUT_FILE, lock.get("kind")))
    src = lock["chromium_src"]
    head = check_framework_commit(src, lock.get("commit"), strict)
    check_abi(os.path.join(src, framework_base.API_DIR), lock)
    return src, head


def check_abi(api_dir, lock):
    """Fails unless the interface headers in |api_dir| (the checkout's or a
    kit's) have the ABI numbers the lock pins; returns them."""
    try:
        abi, shell_abi = framework_base.header_abi_versions(api_dir)
    except framework_base.FrameworkBaseError as error:
        fail(str(error))
    if abi != lock["abi_version"]:
        fail("phi_framework_api.h says kPhiFrameworkAbiVersion = %s but "
             "framework.lock pins %s; update the lock deliberately" % (
                 abi, lock["abi_version"]))
    if "linux_shell_abi_version" not in lock:
        fail('framework.lock needs "linux_shell_abi_version": the '
             "kPhiLinuxShellAbiVersion of phi_linux_shell_api.h (%s)" %
             shell_abi)
    if shell_abi != lock["linux_shell_abi_version"]:
        fail("phi_linux_shell_api.h says kPhiLinuxShellAbiVersion = %s but "
             "framework.lock pins %s; update the lock deliberately" % (
                 shell_abi, lock["linux_shell_abi_version"]))
    return abi, shell_abi


# Where the framework's own LLVM tools are in its checkout.
CHECKOUT_LLVM_BIN = "third_party/llvm-build/Release+Asserts/bin"
# (namespace key, file name) of the LLVM tools a build uses.
LLVM_TOOLS = (("lld", "ld.lld"), ("ar", "llvm-ar"), ("nm", "llvm-nm"),
              ("objcopy", "llvm-objcopy"))
LLVM_BIN_ENV = "PHI_LLVM_BIN"
LLD_ENV = "PHI_LLD"
LLVM_PACKAGES = "apt install lld llvm"
GTEST_ENV = "PHI_GTEST_SRC"
# Where libgtest-dev puts googletest's sources.
GTEST_SYSTEM = "/usr/src/googletest/googletest"
GTEST_PACKAGE = "libgtest-dev"
FRAMEWORK_DIR_PREFIX = "framework-"  # out/framework-<arch>


def checkout_framework(src):
    """The framework checkout |src| as a build reads it: its interface
    headers, its own LLVM tools and googletest."""
    llvm = os.path.join(src, CHECKOUT_LLVM_BIN)
    gtest = os.path.join(src, "third_party/googletest/src/googletest")
    return types.SimpleNamespace(
        kind="checkout", root=src, include=src,
        llvm=types.SimpleNamespace(**{key: os.path.join(llvm, name)
                                      for key, name in LLVM_TOOLS}),
        gtest=gtest, gtest_include=[os.path.join(gtest, "include")],
        tidy_root=src)


def kit_framework(kit, environ=None):
    """The framework kit in |kit| (tools/fetch-framework.py) as a build
    reads it: the interface headers of its include/, the system's LLVM
    tools (find_llvm_tools) and googletest (find_gtest)."""
    environ = os.environ if environ is None else environ
    gtest = find_gtest(environ)
    include = os.path.join(gtest, "include")
    return types.SimpleNamespace(
        kind="kit", root=kit, include=os.path.join(kit,
                                                   framework_base.KIT_INCLUDE),
        llvm=find_llvm_tools(environ), gtest=gtest,
        gtest_include=[include] if os.path.isdir(include) else [],
        tidy_root=None)


def is_executable(path):
    return os.path.isfile(path) and os.access(path, os.X_OK)


def path_tool(name, path):
    """|name| on |path|, else the executable name-<N> of the highest N there
    (the first directory wins a tie); None when there is neither."""
    found = shutil.which(name, path=path)
    if found:
        return found
    best = None
    for directory in (path or "").split(os.pathsep):
        try:
            entries = sorted(os.listdir(directory))
        except OSError:
            continue
        for entry in entries:
            match = re.fullmatch(re.escape(name) + r"-(\d+)", entry)
            candidate = os.path.join(directory, entry)
            if match and is_executable(candidate) and (
                    best is None or int(match.group(1)) > best[0]):
                best = (int(match.group(1)), candidate)
    return best[1] if best else None


def find_llvm_tools(environ):
    """The linker and LLVM tools of a kit build: all four from the directory
    PHI_LLVM_BIN names, else the linker PHI_LLD names, and from PATH the
    unversioned name or else the highest -<N> suffix."""
    directory = environ.get(LLVM_BIN_ENV)
    found = {}
    for key, name in LLVM_TOOLS:
        if directory:
            path = os.path.join(directory, name)
            if not is_executable(path):
                fail("%s=%s holds no %s" % (LLVM_BIN_ENV, directory, name))
        elif key == "lld" and environ.get(LLD_ENV):
            path = environ[LLD_ENV]
            if not is_executable(path):
                fail("%s=%s is not an executable" % (LLD_ENV, path))
        else:
            path = path_tool(name, environ.get("PATH", ""))
            if not path:
                fail("no %s on PATH (%s), and neither %s nor %s is set" % (
                    name, LLVM_PACKAGES, LLVM_BIN_ENV, LLD_ENV))
        found[key] = path
    return types.SimpleNamespace(**found)


def find_gtest(environ):
    """googletest's source directory (googletest/) for a kit build."""
    return environ.get(GTEST_ENV) or GTEST_SYSTEM


def check_gtest(framework):
    """Fails unless |framework|'s googletest has its sources."""
    source = os.path.join(framework.gtest, "src", "gtest-all.cc")
    if os.path.exists(source):
        return
    if framework.kind == "checkout":
        fail("missing %s (run gclient sync in the framework)" % source)
    fail("no googletest sources at %s (apt install %s, or set %s to a "
         "googletest source directory)" % (framework.gtest, GTEST_PACKAGE,
                                           GTEST_ENV))


def choose_framework(lock_path, arch, given, repo):
    """("kit", |given|) when a kit directory is given; else ("checkout",
    src) when the checkout description names a checkout that
    is there (framework_base.read_checkout); else ("kit",
    out/framework-<arch>) when a kit was fetched there; else fails."""
    if given:
        return "kit", os.path.abspath(given)
    try:
        checkout = framework_base.read_checkout(lock_path)
    except framework_base.FrameworkBaseError as error:
        fail(str(error))
    src = checkout and checkout["chromium_src"]
    if src and os.path.isdir(src):
        return "checkout", src
    kit = os.path.join(repo, "out", FRAMEWORK_DIR_PREFIX + arch)
    if os.path.isfile(os.path.join(kit, framework_base.KIT_INFO)):
        return "kit", kit
    fail("no framework: %s%s holds no framework kit; run "
         "tools/fetch-framework.py (or pass --framework DIR)" % (
             "the checkout %s is not here, and " % src if src else "", kit))


def read_kit(kit, lock_path, arch, strict):
    """Checks the framework kit in |kit| against the lock at |lock_path|
    and returns (its framework commit, its Chromium version). A kit of
    another commit than the checkout description's builds with a warning,
    or fails with |strict|; without a description the release pins it."""
    try:
        lock = framework_base.read_lock(lock_path)
        framework_base.release(lock, arch)
        info = framework_base.read_kit_info(
            os.path.join(kit, framework_base.KIT_INFO))
    except framework_base.FrameworkBaseError as error:
        fail(str(error))
    if info["arch"] != arch:
        fail("the framework kit in %s is %s, not %s" % (kit, info["arch"],
                                                        arch))
    found = check_abi(os.path.join(kit, framework_base.KIT_INCLUDE,
                                   framework_base.API_DIR), lock)
    for field, value in zip(("abi_version", "linux_shell_abi_version"),
                            found):
        if info[field] != value:
            fail("%s in %s says %s %s, its headers %s" % (
                framework_base.KIT_INFO, kit, field, info[field], value))
    head = info["framework_commit"]
    locked = lock.get("commit")  # Only a checkout description names one.
    if locked is not None and head != locked:
        mismatch = ("the framework kit in %s is of commit %s but %s pins "
                    "%s" % (kit, head, framework_base.CHECKOUT_FILE, locked))
        if strict:
            fail(mismatch)
        sys.stderr.write("build-client: warning: " + mismatch + "\n")
    return head, info["chrome_version"]


def toolchain(framework, arch):
    """Where the toolchain of |arch| is; check_toolchain() says if it is.
    |framework| (checkout_framework, kit_framework) gives the LLVM tools."""
    target, sysroot = TARGETS[arch]
    target_flags = ["--target=" + target]
    if SYSTEM_STDLIB:
        sysroot = None
    else:
        sysroot = os.path.join(framework.root, "build/linux", sysroot)
        target_flags.append("--sysroot=" + sysroot)
    clang = shutil.which("clang++")
    if not clang:
        fail("no clang++ on PATH")
    return types.SimpleNamespace(
        clang=clang, sysroot=sysroot, arch=arch, target_flags=target_flags,
        llvm=framework.llvm)


def embed_page(mode):
    """Writes |mode|.generated (client/resources.h's FindEmbeddedResource)
    from |mode|.page (the library's page_dir(); the unit tests' own page
    client/test/page, see plan_build)."""
    directory = mode.page
    if not directory:
        print("build-client: no page to embed (ui/src)")
        return
    run([sys.executable, os.path.join(REPO_DIR, "tools", "gen-resources.py"),
         directory, mode.generated])


def embed_catalog(mode):
    """Writes |mode|.catalog (client/i18n_catalog.h's tables) from the text
    catalogs in |mode|.i18n (i18n/<language>/client.json), when the plan
    compiles it. The library and the unit tests both build from the real
    catalogs: the tests assert the English texts. The file is rewritten
    only when a text changed."""
    if mode.catalog not in (source for source, _, _ in mode.jobs):
        return
    run([sys.executable, os.path.join(REPO_DIR, "tools",
                                      "gen-i18n-catalog.py"),
         mode.i18n, mode.catalog])


def generated_sources(plan):
    """The generated sources the plan compiles: not this repository's code,
    so clang-tidy leaves them out."""
    return [plan.library.generated, plan.library.catalog,
            plan.test.generated, plan.test.catalog] + [
                source for mode in (plan.library, plan.test)
                for source, _, _ in mode.datacore_jobs
                if source.startswith(mode.codec_root + os.sep)]


def codec_command(mode, datacore):
    """The command that writes |mode|'s generated codec from the lock's
    schema (|datacore|, digest checked by datacore_build.read_lock), and
    for the unit tests the table of the data core's reference cases, whose
    digest the lock records as host_corpus_sha256."""
    command = [sys.executable, CODEC_GENERATOR,
               "--proto", os.path.join(datacore["source"], HOST_PROTO),
               "--out-dir", os.path.join(mode.codec_root, *CODEC_DIR)]
    if mode.corpus:
        if not datacore.get("host_corpus_sha256"):
            fail('datacore.lock needs "host_corpus_sha256": the digest of '
                 "the data core's %s (datacore/tools/gen_host_codec.py "
                 "says how it is computed)" % HOST_CORPUS)
        command += ["--corpus", os.path.join(datacore["source"], HOST_CORPUS),
                    "--corpus-sha256", datacore["host_corpus_sha256"]]
    return command


def generate_codec(mode, datacore):
    """Writes |mode|'s generated codec when the plan compiles one (the
    generator rewrites a file only when its text changes)."""
    if mode.datacore_jobs and datacore:
        run(codec_command(mode, datacore))


def check_toolchain(mode):
    if SYSTEM_STDLIB and mode.arch != host_arch():
        paths, packages = CROSS_SYSTEM.get(mode.arch, ((), ""))
        if not paths:
            fail("no cross packages are known for a %s build with "
                 "SYSTEM_STDLIB (CROSS_SYSTEM)" % mode.arch)
        for path in paths:
            if not os.path.exists(path):
                fail("a %s build with the system standard library needs the "
                     "cross packages (apt install %s); missing %s" % (
                         mode.arch, packages, path))
    for path in (mode.sysroot, mode.llvm.lld):
        if path and not os.path.exists(path):
            fail("missing %s (run gclient sync in the framework)" % path)


def build_ui():
    if not shutil.which("npm"):
        fail("no npm on PATH (ui/ needs Node 24)")
    if not os.path.isdir(os.path.join(UI_DIR, "node_modules")):
        run(["npm", "ci"], cwd=UI_DIR)
    run(["npm", "run", "build"], cwd=UI_DIR)


def compile_jobs(clang, target_flags, include_dirs, extra_flags, sources,
                 obj_dir, repo=REPO_DIR, source_flags=None):
    """The (source, object, command) of each compilation, without running it.
    |source_flags| maps a source to the flags only its command gets."""
    jobs = []
    for source in sources:
        name = os.path.relpath(source, repo).replace(os.sep, "_")
        obj = os.path.join(obj_dir, name + ".o")
        cmd = ([clang] + target_flags + COMMON_FLAGS + extra_flags +
               (source_flags or {}).get(source, []) +
               ["-I" + d for d in include_dirs] +
               ["-MD", "-c", source, "-o", obj])
        jobs.append((source, obj, cmd))
    return jobs


def compile_all(jobs):
    # An object is current when it was built by this exact command (recorded
    # beside it in a .cmd file) and is newer than every input in its .d file.
    def up_to_date(obj, stamp, cmd):
        dep = obj[:-2] + ".d"
        if not all(os.path.exists(p) for p in (obj, dep, stamp)):
            return False
        with open(stamp) as f:
            if f.read() != json.dumps(cmd):
                return False
        with open(dep) as f:
            inputs = f.read().replace("\\\n", " ").split(":", 1)[1].split()
        built = os.path.getmtime(obj)
        return all(os.path.getmtime(i) <= built for i in inputs
                   if os.path.exists(i))

    def compile_one(job):
        source, obj, cmd = job
        stamp = obj + ".cmd"
        if up_to_date(obj, stamp, cmd):
            return obj, None
        os.makedirs(os.path.dirname(obj), exist_ok=True)
        if os.path.exists(stamp):
            os.remove(stamp)  # Never left describing another command's object.
        result = subprocess.run(cmd, capture_output=True, text=True)
        if result.returncode:
            return obj, result.stderr
        with open(stamp, "w") as f:
            f.write(json.dumps(cmd))
        return obj, None

    with concurrent.futures.ThreadPoolExecutor(os.cpu_count() or 4) as pool:
        results = list(pool.map(compile_one, jobs))
    errors = [err for _, err in results if err]
    if errors:
        sys.stderr.write("\n".join(errors))
        fail("compilation failed")
    return [obj for obj, _ in results]


def cc_files(directory):
    """The .cc files in |directory|, sorted; none when it does not exist."""
    if not os.path.isdir(directory):
        return []
    return sorted(os.path.join(directory, f) for f in os.listdir(directory)
                  if f.endswith(".cc"))


def client_sources(repo):
    """The client's sources in |repo|: the library's, and all but
    LIBRARY_ONLY the unit tests'. None means there is nothing to build.
    client/session_restore/ and client/store/data_core/ are modules of the
    library like client/ itself (compiled with the client's flags, unlike
    the rest of client/store/)."""
    return (cc_files(os.path.join(repo, "client")) +
            cc_files(os.path.join(repo, "client", "session_restore")) +
            cc_files(os.path.join(repo, *DATA_CORE_DIR)))


def store_sources(repo):
    """The sources of client/store: the client's code that sees the core's
    store types. They are compiled with the core's flags and include roots
    (core_build.plan_store), into the library and into the unit tests."""
    return cc_files(os.path.join(repo, "client", "store"))


def seed_tool_sources(repo):
    """(logic, main) of the test-only seed tool (client/seed_tool): its
    *_main.cc files make the program; the rest is its logic, which the unit
    tests link too. Both use the core's store types,
    so they are compiled as client/store is (core_build.plan_store)."""
    files = cc_files(os.path.join(repo, "client", "seed_tool"))
    main = [f for f in files if f.endswith("_main.cc")]
    return [f for f in files if f not in main], main


# The optional directory .claude/ (local additions, not part of this
# repository): when present, its unit tests (client/), script tests (tools/)
# and page tests (ui/) run with the others, and its tools' tests too.
# Without it everything here builds and checks the same.
LOCAL_TESTS_DIR = (".claude", "tests")
LOCAL_TOOLS_DIR = (".claude", "tools")


def test_sources(repo):
    """The sources of the client's unit tests in |repo|: client/test, and
    those of .claude/tests/client when that directory is present."""
    return (cc_files(os.path.join(repo, "client", "test")) +
            cc_files(os.path.join(repo, *LOCAL_TESTS_DIR, "client")))


def has_page_sources(repo):
    """Whether the shell page in |repo| has any source (a file in ui/src)."""
    return any(files for _, _, files in os.walk(os.path.join(repo, "ui",
                                                             "src")))


def page_dir(repo):
    """The directory whose files the library embeds as the shell page: the
    built page (ui/dist) once ui/src has sources, else None (nothing to
    embed)."""
    if has_page_sources(repo):
        return os.path.join(repo, "ui", "dist")
    return None


NO_CLIENT_SOURCES = "no client sources yet (client/*.cc)"


def data_core_flags(repo, datacore, test):
    """The flags of the sources that include the data core's phi_core.h,
    by source: the header's directory of the lock's source (|datacore|,
    datacore_build.read_lock) for client/store/data_core, and with |test|
    also for the unit tests named data_core_*, which get the lock's
    interface version and the bundled SQLite's version to compare with."""
    if not datacore:
        return {}
    include = ["-isystem", datacore_build.include_dir(datacore)]
    flags = {source: include
             for source in cc_files(os.path.join(repo, *DATA_CORE_DIR))}
    flags[os.path.join(repo, *RUNTIME_DIR, RUNTIME_CORE_SOURCE)] = include
    if test:
        major, minor = datacore_build.abi(datacore)
        defines = include + [
            "-DPHI_DATACORE_ABI_MAJOR=%d" % major,
            "-DPHI_DATACORE_ABI_MINOR=%d" % minor,
            '-DPHI_DATACORE_SQLITE_VERSION="%s"' %
            datacore_build.bundled_sqlite_version(datacore)]
        for source in test_sources(repo):
            if os.path.basename(source).startswith(DATA_CORE_TEST_PREFIX):
                flags[source] = defines
    return flags


def codec_test_flags(repo, mode, datacore):
    """The flags of the unit tests named DATACORE_TEST_PREFIX or
    DATA_CORE_TEST_PREFIX: the root of
    the generated codec of |mode| and, with the lock (|datacore|), the
    digest of the schema it pins, which the generated kProtoSha256 must
    equal."""
    flags = ["-isystem", mode.codec_root]
    digest = ((datacore or {}).get("sha256") or {}).get(HOST_PROTO)
    if digest:
        flags.append('-DPHI_DATACORE_PROTO_SHA256="%s"' % digest)
    return {source: flags for source in test_sources(repo)
            if os.path.basename(source).startswith(
                (DATACORE_TEST_PREFIX, DATA_CORE_TEST_PREFIX))}


def data_core_codec_flags(repo, mode):
    """The flags that give client/store/data_core (the client's side of the
    data core, which includes the kernel of datacore/runtime and so the
    generated codec) the root of |mode|'s generated codec."""
    return {source: ["-isystem", mode.codec_root]
            for source in cc_files(os.path.join(repo, *DATA_CORE_DIR))}


def merge_flags(*maps):
    """The per-source flags of |maps| (source -> flags), a source's lists
    joined in order."""
    merged = {}
    for flags in maps:
        for source, extra in flags.items():
            merged[source] = merged.get(source, []) + extra
    return merged


def plan_codec(mode, repo, sources, flags, corpus, source_flags=None):
    """Sets |mode|'s codec_root (the generated files' root), corpus
    (whether it is the unit tests' mode, with the reference cases and the
    runtime's RUNTIME_TEST_ONLY files) and datacore_jobs: the compilations
    of datacore/codec, the generated codec, datacore/runtime,
    datacore/model and datacore/sync, with
    |flags| and a source's own |source_flags|, when |repo| has client
    |sources| and datacore/codec."""
    mode.codec_root = os.path.join(mode.out, GEN_DATACORE)
    mode.corpus = corpus
    codec = cc_files(os.path.join(repo, *CODEC_DIR))
    if not (sources and codec):
        mode.datacore_jobs = []
        return
    generated = os.path.join(mode.codec_root, *CODEC_DIR)
    names = ["host_v1.cc"] + (["host_v1_corpus.cc"] if corpus else [])
    runtime = [source for source in cc_files(os.path.join(repo, *RUNTIME_DIR))
               if corpus or os.path.basename(source) not in RUNTIME_TEST_ONLY]
    model = cc_files(os.path.join(repo, *MODEL_DIR))
    sync = cc_files(os.path.join(repo, *SYNC_DIR))
    mode.datacore_jobs = compile_jobs(
        mode.clang, mode.target_flags, [repo],
        ["-isystem", mode.codec_root] + CODEC_WARNINGS + flags,
        codec + [os.path.join(generated, name) for name in names] + runtime +
        model + sync,
        os.path.join(mode.out, "datacore_obj"), repo, source_flags)


def default_channel(kind):
    """The channel of a build that names none, by the framework |kind|
    (choose_framework): a build against a prebuilt kit is the public tree's
    and cannot sign in; a build against a checkout of the framework's source
    keeps the development channel."""
    return "canary" if kind == "checkout" else "opensource"


def plan_build(framework, arch, out, sanitize=False, repo=REPO_DIR, core=None,
               demo=False, channel="canary", stamp=None, framework_flags=None,
               datacore=None, default_channel="canary"):
    """Plans the compilations of both modes against |framework|
    (checkout_framework, kit_framework): the library for |arch| and the
    unit tests for the host. Each mode builds in |out|, or out/<its arch>;
    |sanitize| builds the tests with SANITIZE_FLAGS in that directory plus
    "-sanitize", apart from the normal objects. With |core| (its build
    module, core_build.load_core) the plan also holds the core's, port's and
    vendored compilations of both modes and the core's tests. With
    |stamp| (digits, tools/build_number.py) the library, and only the
    library, is compiled with it as its build number, in <its out>-stamped:
    the unit tests and the default library keep build 0. |framework_flags|
    (tools/framework_version.py) go to framework_version.SOURCE alone, in
    the library and the unit tests alike. |datacore| (the data core's lock,
    datacore_build.read_lock) gives the sources that include its header
    their flags (data_core_flags). The |default_channel| builds in <its
    out>, every other channel apart, in <its out>-<channel>."""
    # client/channel.h, client/build_capabilities.h.
    channel_flags = {"release": ["-D" + RELEASE_DEFINE],
                     "opensource": ["-D" + OSS_DEFINE]}.get(channel, [])
    channel_suffix = "" if channel == default_channel else "-" + channel

    def mode(mode_arch, suffix=""):
        result = toolchain(framework, mode_arch)
        result.out = os.path.abspath(
            (out or os.path.join(repo, "out", mode_arch)) + suffix +
            channel_suffix)
        return result

    sources = client_sources(repo)
    version_flags = {os.path.join(repo, framework_version.SOURCE):
                     framework_flags or []}
    # client/demo/: samples the real-binary checks open (the overlay demo).
    # The unit tests compile them; only the demo library (--overlay-demo)
    # carries them, with its define, apart from the shipped one.
    demo_sources = cc_files(os.path.join(repo, "client", "demo"))

    def shim(mode):
        return (core_build.framework_include(framework.include, mode.out)
                if sources else "")

    library = mode(arch, "-overlay-demo" if demo else "")
    library_flags = channel_flags + (
        ["-D%s=%s" % (BUILD_DEFINE, stamp)] if stamp else [])
    if stamp:
        library.out += "-stamped"
    library.generated = os.path.join(library.out, "gen", "resources.cc")
    library.catalog = os.path.join(library.out, "gen", "i18n_catalog.cc")
    library.i18n = os.path.join(repo, "i18n")
    library.page = page_dir(repo)
    library.shim = shim(library)
    plan_codec(library, repo, sources, library_flags, corpus=False,
               source_flags=data_core_flags(repo, datacore, False))
    # The core's base/ stand-ins, and nothing else of the core: "client/x.h"
    # must keep meaning this repository's file.
    compat = os.path.join(repo, core_build.CORE_DIR, "core", "client",
                          "compat")
    library.jobs = compile_jobs(
        library.clang, library.target_flags, [repo],
        ["-isystem", library.shim, "-isystem", compat, FASTFAIL_FLAG] +
        library_flags +
        (["-DPHI_CLIENT_OVERLAY_DEMO"] if demo else []),
        sources + (demo_sources if demo else []) +
        ([library.generated] if library.page else []) +
        ([library.catalog] if sources else []),
        os.path.join(library.out, "obj"), repo,
        merge_flags(version_flags, data_core_flags(repo, datacore, False),
                    data_core_codec_flags(repo, library)))
    library.core_jobs, library.vendor_jobs = [], []
    if core and sources:
        sectioned_target_flags = library.target_flags + SECTION_FLAGS
        library.core_jobs, _ = core_build.plan_core(
            core, library.clang, sectioned_target_flags, library.shim,
            os.path.join(library.out, "core"), repo)
        library.core_jobs += core_build.plan_store(
            core, library.clang, sectioned_target_flags, library.shim,
            os.path.join(library.out, "store"), repo, store_sources(repo))
        library.vendor_jobs, _, _ = core_build.plan_vendor(
            core, library.clang, sectioned_target_flags,
            os.path.join(library.out, "vendor"))

    suffix, sanitize_flags, link_flags = "", [], []
    if sanitize:
        suffix, sanitize_flags = "-sanitize", SANITIZE_FLAGS
        link_flags = SANITIZE_LINK_FLAGS
    test = mode(host_arch(), suffix)
    test.shim = shim(test)
    test.generated = os.path.join(test.out, "gen-test", "resources.cc")
    test.catalog = os.path.join(test.out, "gen-test", "i18n_catalog.cc")
    test.i18n = os.path.join(repo, "i18n")
    # The tests embed their own small page, so they need no npm build and do
    # not change with the page.
    test_page = os.path.join(repo, "client", "test", "page")
    test.page = test_page if os.path.isdir(test_page) else None
    test.link_flags = GC_LINK_FLAGS + link_flags
    plan_codec(test, repo, sources, sanitize_flags, corpus=True,
               source_flags=data_core_flags(repo, datacore, False))
    gtest = framework.gtest
    test.jobs = compile_jobs(
        test.clang, test.target_flags, [repo] + framework.gtest_include,
        ["-isystem", test.shim, FASTFAIL_FLAG] + GTEST_FLAGS + sanitize_flags +
        channel_flags +
        (["-isystem", os.path.join(core.REPO, "core"), "-isystem", core.REPO,
          "-isystem", core.COMPAT] if core else []),
        sources + demo_sources + test_sources(repo) +
        ([test.generated] if test.page else []) +
        ([test.catalog] if sources else []),
        os.path.join(test.out, "test_obj"), repo,
        merge_flags(version_flags, data_core_flags(repo, datacore, True),
                    data_core_codec_flags(repo, test),
                    codec_test_flags(repo, test, datacore)))
    test.gtest_jobs = compile_jobs(
        test.clang, test.target_flags, [gtest] + framework.gtest_include,
        ["-Wno-error", "-w"] + GTEST_FLAGS + sanitize_flags,
        [os.path.join(gtest, "src/gtest-all.cc"),
         os.path.join(gtest, "src/gtest_main.cc")],
        os.path.join(test.out, "gtest_obj"), repo)
    # The program that dlopens the built library (a host program: it runs).
    test.host_jobs = compile_jobs(
        test.clang, test.target_flags, [repo], ["-isystem", test.shim],
        cc_files(os.path.join(repo, "client", "load_test")),
        os.path.join(test.out, "host_obj"), repo)
    test.core_jobs, test.core_links = [], []
    test.seed_jobs = []
    # The core and the store code the tests' binary links (the library's
    # sources, which the tests also compile, call them).
    test.link_jobs = []
    if core and sources:
        sectioned_target_flags = test.target_flags + SECTION_FLAGS
        seed_logic, seed_main = seed_tool_sources(repo)
        test.link_jobs, _ = core_build.plan_core(
            core, test.clang, sectioned_target_flags, test.shim,
            os.path.join(test.out, "core-link"), repo, sanitize_flags)
        test.link_jobs += core_build.plan_store(
            core, test.clang, sectioned_target_flags, test.shim,
            os.path.join(test.out, "store"), repo,
            store_sources(repo) + seed_logic, sanitize_flags)
        vendor_link, _, _ = core_build.plan_vendor(
            core, test.clang, sectioned_target_flags,
            os.path.join(test.out, "vendor-link"), sanitize=bool(sanitize))
        test.link_jobs += vendor_link
        # The test-only tool that seeds Spaces (client/seed_tool): its main;
        # its logic is among the tests' objects above.
        test.seed_jobs = core_build.plan_store(
            core, test.clang, sectioned_target_flags, test.shim,
            os.path.join(test.out, "seed"), repo, seed_main, sanitize_flags)
    if core and sources:
        jobs, crypto, sqlite = core_build.plan_vendor(
            core, test.clang, test.target_flags,
            os.path.join(test.out, "vendor"), sanitize=True)
        test.core_jobs, test.core_links = core_build.plan_core_tests(
            core, test.clang, test.target_flags, test.shim, test.out, repo,
            crypto, sqlite)
        test.core_jobs += jobs
    return types.SimpleNamespace(library=library, test=test)


def compile_database(plan):
    """One entry per file of the repository, whichever mode is being built:
    the library's command for its sources, the tests' for the test sources."""
    entries = {}
    for source, _, cmd in (plan.library.jobs + plan.library.datacore_jobs +
                           plan.test.jobs + plan.test.datacore_jobs +
                           plan.test.host_jobs):
        entries.setdefault(source, {"directory": REPO_DIR, "file": source,
                                    "arguments": cmd})
    return list(entries.values())


def check_core_source(core):
    """Fails unless the core's imported files still match its manifest."""
    try:
        core.step_source()
    except core.Failure as failure:
        fail("the core's own source check failed (%s); the phi-client-core "
             "checkout was edited" % failure)


def run_core_tests(core, test):
    """Builds and runs the core's test programs with the product flags, under
    ASan + UBSan (|test| is the host mode of plan_build)."""
    compile_all(test.core_jobs)  # Each test links the inputs the plan names.
    binaries = []
    for name, inputs, arguments, pattern in test.core_links:
        binary = os.path.join(test.out, "core-test", name)
        run([test.clang] + test.target_flags + core_build.SANITIZE_LINK +
            ["--ld-path=" + test.llvm.lld] + inputs +
            ["-lpthread", "-ldl", "-o", binary])
        binaries.append((name, binary, arguments, pattern))
    try:
        core.step_run(types.SimpleNamespace(repeat=1), test.out, binaries)
    except core.Failure as failure:
        fail("the core's tests failed (%s)" % failure)


def datacore_archive(datacore, mode):
    """Builds the data core for |mode|'s architecture with the C compiler
    and target flags of the client's own C code; returns the renamed
    archive (tools/datacore_build.py), in out/<arch> of this checkout."""
    try:
        return datacore_build.build(
            datacore, mode.arch, os.path.join(REPO_DIR, "out", mode.arch),
            os.path.join(os.path.dirname(mode.clang), "clang"),
            mode.target_flags, mode.llvm)
    except datacore_build.DataCoreError as error:
        fail("data core: %s" % error)


def data_core_link_roots(datacore):
    """The link flags that keep every function of the data core's C
    interface (|datacore|, datacore_build.read_lock) in the library under
    --gc-sections, the client's calls or not: the version script hides
    them, so nothing else roots those the client does not call, and
    check_data_core_linked wants the whole interface."""
    return ["-Wl,--undefined=" + name
            for name in datacore_build.header_names(datacore)]


def check_data_core_linked(datacore, mode, binary):
    """Fails unless the library |binary| holds every function of the data
    core's C interface (its static symbol table; the version script keeps
    them out of the exports)."""
    try:
        missing = datacore_build.missing_interface(
            datacore_build.nm(mode.llvm.nm, binary),
            datacore_build.header_names(datacore))
    except (datacore_build.DataCoreError, OSError) as error:
        fail("data core: cannot read the symbols of %s: %s" % (binary, error))
    if missing:
        fail("%s does not hold the data core's %s" % (binary,
                                                     ", ".join(missing)))


def load_test(plan, binary):
    """dlopens |binary| the way the framework's loader does, in a host
    program (client/load_test); a library of another arch cannot run here."""
    if plan.library.arch != host_arch():
        print("build-client: load test skipped: %s library on a %s host" % (
            plan.library.arch, host_arch()))
        return
    test = plan.test
    check_toolchain(test)
    objs = compile_all(test.host_jobs)
    host = os.path.join(test.out, "phi_load_test")
    run([test.clang] + test.target_flags + ["--ld-path=" + test.llvm.lld] +
        objs + ["-ldl", "-o", host])
    run([host, binary])


def run_all(commands, jobs):
    """Runs each (command, directory) of |commands|, |jobs| at a time, and
    returns (exit status, output) for each, in order: its stdout, then its
    stderr. A command that cannot start (missing, not executable) gives
    status 1 and the error.

    The output goes to temporary files, not pipes, and is read once the
    command has exited: a process the command left running (a test's helper)
    may hold a pipe open for ever, and waiting for its end of file would hang
    the check."""
    def run_one(command):
        cmd, cwd = command
        with tempfile.TemporaryFile("w+") as out, \
                tempfile.TemporaryFile("w+") as err:
            try:
                result = subprocess.run(cmd, cwd=cwd, stdout=out, stderr=err)
            except OSError as error:
                return 1, "%s\n" % error
            out.seek(0)
            err.seek(0)
            return result.returncode, out.read() + err.read()

    with concurrent.futures.ThreadPoolExecutor(max(1, jobs)) as pool:
        return list(pool.map(run_one, commands))


def test_shards(environ):
    """How many googletest shards the unit tests run in."""
    return positive_setting(environ, TEST_SHARDS_ENV, TEST_SHARDS)


def positive_setting(environ, name, default):
    """The positive integer the environment variable |name| holds, else
    |default|; anything else fails."""
    setting = environ.get(name)
    if setting is None:
        return default
    if not re.fullmatch("[0-9]+", setting) or int(setting) == 0:
        fail("%s must be a positive integer, not %r" % (name, setting))
    return int(setting)


def run_unit_tests(binary, shards, timeout=TEST_SHARD_TIMEOUT, pattern=None):
    """Runs the unit-test binary as |shards| googletest shards side by side
    (run_shards); 1 runs it alone, as one process. After shards that all
    passed, one line says the number of tests, the shards and the wall time.

    With |pattern| (--filter) only the tests it matches run, as
    --gtest_filter, in no more shards than tests match, and the run's line,
    printed whether they pass or fail, says that it was filtered instead."""
    if pattern is None:
        # The variable would narrow the listing too: the counts would agree.
        if "GTEST_FILTER" in os.environ:
            fail("GTEST_FILTER is set and would leave tests out of a whole "
                 "run; unset it, or name the tests with --filter")
        if shards == 1:
            run([binary])
            return
        started = time.monotonic()
        ran = run_shards(binary, shards, timeout, [], listed_tests(binary))
        print("build-client: %d tests ran in %d shards in %.1f s" % (
            ran, shards, time.monotonic() - started))
        return
    selection = ["--gtest_filter=" + pattern]
    matching = listed_tests(binary, selection)
    if not matching:
        fail("--filter '%s' matches no test" % pattern)
    total = listed_tests(binary, ["--gtest_filter=*"])
    try:
        if shards == 1 or matching == 1:
            run([binary] + selection)
        else:
            run_shards(binary, min(shards, matching), timeout, selection,
                       matching)
    finally:
        print("build-client: filtered run: %d of %d tests (not a record)" % (
            matching, total))


def run_shards(binary, shards, timeout, selection, expected):
    """Runs the unit-test binary with the arguments |selection| as |shards|
    googletest shards side by side (GTEST_TOTAL_SHARDS, GTEST_SHARD_INDEX)
    and returns how many tests they ran. Each shard's output (stdout and
    stderr in one file, in the order written) is printed whole, in shard
    order, as soon as it and the shards before it have ended. Fails on a
    shard that failed, crashed or outlasted |timeout| seconds, and when the
    shards together ran another number than |expected|, the tests the binary
    lists (a shard that ran nothing is a failure, not a pass)."""
    def run_shard(index):
        environ = dict(os.environ, GTEST_TOTAL_SHARDS=str(shards),
                       GTEST_SHARD_INDEX=str(index))
        # A byte that is not text (a test may print one) is shown escaped,
        # not fatal to the run.
        with tempfile.TemporaryFile("w+", errors="backslashreplace") as out:
            # A session of its own: a hung shard is killed with the helpers
            # its tests started.
            process = subprocess.Popen([binary] + selection, stdout=out,
                                       stderr=subprocess.STDOUT, env=environ,
                                       start_new_session=True)
            try:
                status = process.wait(timeout=timeout)
            except subprocess.TimeoutExpired:
                with contextlib.suppress(ProcessLookupError):
                    os.killpg(process.pid, signal.SIGKILL)
                process.wait()
                status = None
            out.seek(0)
            return status, out.read()

    failed = []
    ran = 0
    with concurrent.futures.ThreadPoolExecutor(shards) as pool:
        for index, future in enumerate(
                [pool.submit(run_shard, index) for index in range(shards)]):
            status, output = future.result()
            sys.stdout.write(output)
            sys.stdout.flush()
            counts = TEST_RAN_LINE.findall(output)
            if status is None:
                failed.append("shard %d of %d did not end within %d s" % (
                    index, shards, timeout))
            elif status != 0:
                failed.append("shard %d of %d failed (%s)" % (
                    index, shards, exit_text(status)))
            elif len(counts) != 1 or int(counts[0]) == 0:
                failed.append("shard %d of %d ran no tests" % (index, shards))
            ran += sum(int(count) for count in counts)
    if not failed and ran != expected:
        failed.append("the shards ran %d tests, the binary lists %d" % (
            ran, expected))
    if failed:
        fail("unit tests: " + "; ".join(failed))
    return ran


def exit_text(status):
    """A process's exit status in words: a signal by its name."""
    if status < 0:
        with contextlib.suppress(ValueError):
            return "signal %s" % signal.Signals(-status).name
        return "signal %d" % -status
    return "exit status %d" % status


def listed_tests(binary, selection=()):
    """The number of tests the binary runs with the arguments |selection|
    (a --gtest_filter): those --gtest_list_tests names, less the disabled
    ones (a suite or a test named DISABLED_...)."""
    listing = subprocess.run([binary, "--gtest_list_tests", *selection],
                             stdout=subprocess.PIPE, text=True)
    if listing.returncode != 0:
        fail("failed (%d): %s --gtest_list_tests" % (listing.returncode,
                                                     binary))
    count, suite_disabled = 0, False
    for line in listing.stdout.splitlines():
        if not line.strip():
            continue
        name = line.split("#")[0].strip()
        if not line.startswith(" "):
            suite_disabled = name.startswith("DISABLED_")
        elif not suite_disabled and not name.startswith("DISABLED_"):
            count += 1
    return count


def tidy_jobs():
    """How many clang-tidy processes to run at a time."""
    return positive_setting(os.environ, TIDY_JOBS_ENV,
                            min(os.cpu_count() or 4, TIDY_JOBS_CAP))


def store_dir(variable, name):
    """Where clean results are remembered, one for all checkouts: the
    directory the environment variable |variable| names, else |name| in
    the user's cache."""
    directory = os.environ.get(variable)
    if directory:
        return os.path.abspath(directory)
    cache = (os.environ.get("XDG_CACHE_HOME") or
             os.path.join(os.path.expanduser("~"), ".cache"))
    return os.path.join(cache, "phi-linux-client", name)


def tidy_store_dir():
    return store_dir(TIDY_STORE_ENV, "tidy")


class CleanStore:
    """The keys of what was found clean (a unit of clang-tidy's, a step of
    the check's), one file each. A store that cannot be read or written is
    not believed and remembers nothing; it says so once, after |says|."""

    def __init__(self, directory, says=TIDY_SAYS):
        self.directory = directory
        self.says = says
        self.complained = False

    def complain(self, error):
        if not self.complained:
            self.complained = True
            print(self.says + "cannot use the store %s: %s" % (
                self.directory, error))

    def holds(self, key):
        # A store that cannot be written could keep an entry found wrong.
        if os.path.isdir(self.directory) and not os.access(self.directory,
                                                           os.W_OK):
            self.complain("read-only")
            return False
        try:
            with open(os.path.join(self.directory, key), "rb") as f:
                return f.read() == CLEAN
        except FileNotFoundError:
            return False
        except OSError as error:
            self.complain(error)
            return False

    def record(self, key):
        # Moved into place whole: two runs may write at once.
        try:
            os.makedirs(self.directory, exist_ok=True)
            handle, temporary = tempfile.mkstemp(dir=self.directory)
            with os.fdopen(handle, "wb") as f:
                f.write(CLEAN)
            os.replace(temporary, os.path.join(self.directory, key))
        except OSError as error:
            self.complain(error)

    def forget(self, key):
        try:
            os.remove(os.path.join(self.directory, key))
        except OSError as error:
            self.complain(error)


def dependencies(arguments, directory):
    """The files the compilation |arguments|, run in |directory|, reads, the
    source and the system headers included, as the compiler lists them; None
    when it cannot."""
    command = []
    rest = iter(arguments)
    for argument in rest:
        if argument == "-o":
            next(rest, None)
        elif argument not in ("-c", "-MD"):
            command.append(argument)
    # clang-tidy parses with this defined; the compiler by itself does not.
    command += ["-D__clang_analyzer__", "-w", "-M", "-MT", "unit"]
    try:
        result = subprocess.run(command, cwd=directory, capture_output=True,
                                text=True)
    except OSError:
        return None
    if result.returncode != 0:
        return None
    # A make rule, "unit: a.cc b.h \<newline> c.h", with "\ ", "\#" and "$$".
    rule = result.stdout.replace("\\\n", " ").partition(":")[2]
    return [os.path.join(directory,
                         re.sub(r"\\([ #])", r"\1", name).replace("$$", "$"))
            for name in re.findall(r"(?:\\[ #]|\S)+", rule)]


def file_digest(path):
    with open(path, "rb") as f:
        return hashlib.sha256(f.read()).hexdigest()


def tidy_configs(path, root):
    """The .clang-tidy files from |path|'s directory up to |root|; none when
    |path| is not under |root|."""
    found = []
    directory = os.path.dirname(path)
    while directory == root or directory.startswith(root + os.sep):
        config = os.path.join(directory, ".clang-tidy")
        if os.path.isfile(config):
            found.append(config)
        if directory == root:
            break
        directory = os.path.dirname(directory)
    return found


def tidy_options(header_root):
    """clang-tidy's options that can change a finding; |header_root| is the
    regular expression of the directory whose headers are checked too."""
    return ["--quiet", "--header-filter=^" + header_root + "/"]


def tidy_roots(repo, framework):
    """The directories a key names by a placeholder, the longer first: one
    may lie inside the other."""
    roots = [(repo, "<repo>")] + ([(framework, "<framework>")]
                                  if framework else [])
    return sorted(roots, key=lambda root: -len(root[0]))


def placed(text, roots):
    """|text| with each of |roots| (tidy_roots) replaced by its placeholder:
    where a checkout is does not belong in a key."""
    for root, placeholder in roots:
        # The root as a whole path component, not as a prefix of one.
        text = re.sub(re.escape(root) + r"(?![^/\"'])",
                      lambda _: placeholder, text)
    return text


def tidy_key(entry, roots, version):
    """The key of one unit, of its compile database |entry|: a SHA-256 over
    what clang-tidy reads for it, as it is on disk now. None when that cannot
    be told. |roots| (tidy_roots) keep out of the key where a checkout is;
    |version| is clang-tidy's own."""
    files = dependencies(entry["arguments"], entry["directory"])
    # A list without the unit's own source is not the unit's: with -MF the
    # compiler succeeds and prints nothing.
    source = os.path.realpath(os.path.join(entry["directory"], entry["file"]))
    if files is None or not any(os.path.realpath(path) == source
                                for path in files):
        return None

    # Some checks (readability-identifier-naming) read the .clang-tidy of a
    # header's own directories, not only the unit's.
    configs = [config for path in files for root, _ in roots
               for config in tidy_configs(path, root)]
    try:
        contents = sorted([placed(path, roots), file_digest(path)]
                          for path in set(files + configs))
    except OSError:
        return None
    parts = [TIDY_CACHE_FORMAT, version, tidy_options("<repo>"),
             placed(entry["file"], roots),
             [placed(a, roots) for a in entry["arguments"]],
             contents]
    return hashlib.sha256(json.dumps(parts).encode()).hexdigest()


def tidy_keys(files, database, roots, clang_tidy):
    """The key of each of |files| with its entry of |database|, None for one
    that has none."""
    try:
        result = subprocess.run([clang_tidy, "--version"],
                                capture_output=True, text=True)
    except OSError:
        return [None] * len(files)
    if result.returncode != 0:
        return [None] * len(files)
    entries = {entry["file"]: entry for entry in database}

    def key(path):
        if path not in entries:
            return None
        return tidy_key(entries[path], roots, result.stdout)

    with concurrent.futures.ThreadPoolExecutor(tidy_jobs()) as pool:
        return list(pool.map(key, files))


def tidy_runs_every_unit():
    """Whether every unit is to be run, recorded as clean or not."""
    setting = os.environ.get(TIDY_ALL_ENV)
    if setting not in (None, "1"):
        fail("%s must be 1 or unset, not %r" % (TIDY_ALL_ENV, setting))
    return setting == "1"


def tidy(clang_tidy, repo, files, framework=None):
    """Runs clang-tidy on |files| with |repo|'s .clang-tidy and compile
    database, and on the headers of |repo| they include, leaving out the
    units a clean run is recorded for (tidy_key; |framework| is the
    framework's source root). Prints how many ran. True when every unit run
    was clean; otherwise also prints the findings and returns False."""
    run_every_unit = tidy_runs_every_unit()
    store = CleanStore(tidy_store_dir())
    roots = tidy_roots(repo, framework)
    # One reading of the database for the keys and for clang-tidy: another
    # run in this checkout rewrites the file.
    with tempfile.TemporaryDirectory(prefix="phi-tidy.") as snapshot:
        database, database_dir = [], repo  # Unreadable: no keys.
        try:
            with open(os.path.join(repo, "compile_commands.json")) as f:
                database = json.load(f)
            with open(os.path.join(snapshot, "compile_commands.json"),
                      "w") as f:
                json.dump(database, f)
            database_dir = snapshot
        except (OSError, ValueError):
            pass
        todo = []  # (path, its key, whether that is recorded as clean)
        keys = tidy_keys(files, database, roots, clang_tidy)
        for path, key in zip(files, keys):
            recorded = key is not None and store.holds(key)
            if run_every_unit or not recorded:
                todo.append((path, key, recorded))
        results = run_all(
            [([clang_tidy, "-p", database_dir] +
              tidy_options(re.escape(repo)) + [path], None)
             for path, _, _ in todo], tidy_jobs())
    clean = []  # (path, key) to record
    for (path, key, recorded), (status, output) in zip(todo, results):
        if status == 0:
            if key is not None:
                clean.append((path, key))
            continue
        sys.stdout.write(output)
        if recorded:
            store.forget(key)
            print(TIDY_SAYS + "%s failed although the store recorded it "
                  "clean; entry removed" % os.path.relpath(path, repo))
    # Keyed again: a file edited meanwhile may not be what was analysed.
    now = tidy_keys([path for path, _ in clean], database, roots, clang_tidy)
    for (_, key), key_now in zip(clean, now):
        if key == key_now:
            store.record(key)
    print(TIDY_SAYS + "%d of %d units run, %d unchanged since a clean run" % (
        len(todo), len(files), len(files) - len(todo)))
    return all(status == 0 for status, _ in results)


def clang_format_path(src):
    """The framework's clang-format, the one Chromium style is checked with."""
    return os.path.join(src, "buildtools/linux64-format/clang-format")


def tracked_files(repo, *patterns):
    """Files git tracks in |repo| that match |patterns| and are on disk."""
    result = subprocess.run(["git", "-C", repo, "ls-files", "-z", "--"] +
                            list(patterns), capture_output=True, text=True)
    if result.returncode != 0:
        fail("cannot list the files of %s: %s" % (repo, result.stderr))
    return [f for f in result.stdout.split("\0")
            if f and os.path.exists(os.path.join(repo, f))]


def report_failure(tier, name, output, fix):
    """Prints a failed item's output and a line naming it with its fix."""
    sys.stdout.write(output)
    sys.stdout.write("build-client: %s: %s failed; %s\n" % (tier, name, fix))


CORE_DIR_NAME = "phi-client-core"
# One copy in each repository: the core's is the source (its check.py applies
# it to port/), this repository's must be the same bytes.
SHARED_RULE_FILES = (".clang-format", ".clang-tidy")


def core_checkout_message(repo):
    """None when the core submodule is checked out in |repo|, else a message
    saying how to check it out."""
    if os.path.isfile(os.path.join(repo, CORE_DIR_NAME, "build", "build.py")):
        return None
    return ("%s is not checked out; run: git submodule update --init %s" % (
        CORE_DIR_NAME, CORE_DIR_NAME))


def check_rule_files(repo):
    """The problems of |repo|'s shared rule files, one line each; none when
    they equal the core's copies."""
    missing = core_checkout_message(repo)
    if missing:
        return [missing]
    problems = []
    for name in SHARED_RULE_FILES:
        theirs = os.path.join(CORE_DIR_NAME, name)
        try:
            with open(os.path.join(repo, name), "rb") as f, \
                    open(os.path.join(repo, theirs), "rb") as g:
                same = f.read() == g.read()
        except OSError as error:
            problems.append("cannot compare %s with %s: %s" % (
                name, theirs, error))
            continue
        if not same:
            problems.append("%s differs from %s; change the core's copy "
                            "there, then run: cp %s %s" % (
                                name, theirs, theirs, name))
    return problems


def left_out(tier, part):
    """Prints the line saying that |part| of the check |tier| did not run
    because it needs the framework's source."""
    sys.stdout.write("build-client: %s: left out: %s\n" % (
        tier, framework_base.needs_framework_source(part)))


def check_fast(repo, clang_format):
    """Runs the fast check on |repo|; returns the names of the failed items.

    Quiet when every item passes. A failed item prints its tool's output
    (file and line of each problem) and a line saying how to fix it. The
    items run in parallel and report in a fixed order. Without
    |clang_format| (no checkout of the framework's source, whose
    clang-format it is) one line says that clang-format was left out, and
    the other items run.
    """
    failed = []

    def report(name, output, fix):
        report_failure("check-fast", name, output, fix)
        failed.append(name)

    items = []
    sources = tracked_files(repo, "*.cc", "*.h")
    problems = check_rule_files(repo)
    if problems:
        report("rule-files", "", "; ".join(problems))
    if clang_format is None:
        left_out("check-fast", "clang-format")
    elif not os.path.exists(clang_format):
        report("clang-format", "",
               "missing %s (run gclient sync in the framework)" % clang_format)
    elif sources:
        items.append(("clang-format",
                      [clang_format, "--dry-run", "-Werror"] + sources, repo,
                      "run %s -i on the files above" % clang_format))
    items.append(("ascii",
                  [sys.executable, os.path.join(REPO_DIR, "tools",
                                                "check_ascii.py"),
                   "client", "--repo", repo], repo,
                  "replace each character as the line above says"))
    items.append(("i18n",
                  [sys.executable, os.path.join(REPO_DIR, "tools",
                                                "check_i18n.py"),
                   "--repo", repo], repo,
                  "fix each catalog problem above (rules: i18n/README.md)"))
    items.append(("datacore-includes",
                  [sys.executable, os.path.join(REPO_DIR, "tools",
                                                "check_datacore_includes.py"),
                   "--repo", repo], repo,
                  "datacore/ depends on nothing of the client: fix each line "
                  "above (rule: datacore/README.md)"))
    # The text check of the optional directory, when it is present; without
    # it the item is skipped silently.
    guard = os.path.join(repo, *LOCAL_TOOLS_DIR, "check_public_text.py")
    if os.path.isfile(guard):
        items.append(("public-text",
                      [sys.executable, guard, "--repo", repo], repo,
                      "reword each hit above, or allowlist a real false "
                      "positive in %s" % os.path.join(
                          *LOCAL_TOOLS_DIR, "public-text-rules.json")))
    ui = os.path.join(repo, "ui")
    npm = shutil.which("npm")
    if not npm:
        report("page", "", "no npm on PATH (ui/ needs Node 24)")
    elif not os.path.isdir(os.path.join(ui, "node_modules")):
        report("page", "", "no ui/node_modules; run npm ci in ui/")
    else:
        items += [
            ("typecheck", [npm, "run", "--silent", "typecheck"], ui,
             "fix the type errors above"),
            ("eslint", [npm, "run", "--silent", "lint"], ui,
             "run npm run lint:fix in ui/, then fix the rest by hand"),
            ("stylelint", [npm, "run", "--silent", "lint:css"], ui,
             "fix the CSS problems above (rules: ui/stylelint.config.js)"),
            ("prettier", [npm, "run", "--silent", "format:check"], ui,
             "run npm run format in ui/"),
        ]

    results = run_all([(cmd, cwd) for _, cmd, cwd, _ in items], len(items))
    for (name, _, _, fix), (status, output) in zip(items, results):
        if status != 0:
            report(name, output, fix)
    return failed


# --check does not run again a slow step of which a clean run with the same
# inputs is recorded (step_key), and runs the cheap steps first.
CHECK_CACHE_FORMAT = "phi-check-1"
CHECK_SAYS = "build-client: check: "
CHECK_STORE_ENV = "PHI_CHECK_CACHE"
CHECK_ALL_ENV = "PHI_CHECK_ALL"
UNCHANGED = "unchanged since a clean run"
CHECK_RECORD = ("out", "check-record.txt")
# The phases, in the order they run: the cheap steps (each well under ten
# seconds) first, so that what they catch is found at once, then the library
# build, then the long steps.
CHEAP, BUILD, LONG = range(3)

# One step of --check: |inputs| (Inputs) says what its key is made of; None
# runs it every time.
Step = collections.namedtuple("Step",
                              "name command directory fix inputs phase")
# |roots|: paths in the repository, files or directories, whose files count
# as the working tree has them (git lists them: tracked, and untracked but
# not ignored); a file of a directory root that |skip| (a regular expression
# over the path in the repository) matches does not count, a root named as a
# file always does. |paths|: files or directories outside the repository.
# |tools|: commands whose output is a tool's version. |env|: environment
# variables besides the PHI_ ones the inputs name (PHI_NAME). |facts|:
# other text the result depends on (the channel, the framework's commit).
Inputs = collections.namedtuple("Inputs", "roots skip paths tools env facts")

# A PHI_ variable is an input of a step when one of its input files names it
# (in code or in a comment: when in doubt it is in); a variable no input
# names is none, whatever is set. A name that is built at run time cannot be
# found so. The roots hold one such construction, and it reads nothing:
# tools/phi-browser-skill/scripts/lib/helpers.mjs (runWithCredential) sets
# PHI_CRED_<FIELD> for the program it starts.
PHI_NAME = re.compile(rb"PHI_[A-Z0-9_]+")
# The check's and clang-tidy's own variables: they choose what runs, not
# what a step computes.
CHECK_OWN_ENV = (CHECK_STORE_ENV, CHECK_ALL_ENV, TIDY_STORE_ENV, TIDY_ALL_ENV,
                 TIDY_JOBS_ENV)

PYTHON_VERSION = [sys.executable, "--version"]
# What npm installed for the page (git ignores node_modules).
PAGE_INSTALLED = os.path.join("ui", "node_modules", ".package-lock.json")
# The tool tests of tools/ that take long enough to be worth a key (the
# others run in a few seconds each and always run), with what each reads
# besides tools/ itself: the files they open, the programs they start.
SLOW_TOOL_TESTS = {
    "install_test.py": dict(
        roots=[], tools=[["bash", "--version"], ["curl", "--version"],
                         ["wget", "--version"], ["tar", "--version"],
                         ["sha256sum", "--version"]]),
    "verify_test.py": dict(
        roots=["framework.lock", os.path.join(".claude", "skills"),
               os.path.join(".claude", "framework-checkout.json")],
        tools=[]),
    "verify_driver_test.py": dict(
        roots=["framework.lock",
               os.path.join(".claude", "framework-checkout.json")],
        tools=[]),
    "build_client_test.py": dict(
        roots=["build-client.py", "client", CORE_DIR_NAME, "ui",
               PAGE_INSTALLED, ".clang-format", ".clang-tidy",
               "framework.lock",
               "datacore.lock",
               os.path.join(".claude", "framework-checkout.json")],
        tools=[["clang++", "--version"], [CLANG_TIDY, "--version"],
               ["node", "--version"], ["npm", "--version"],
               ["git", "--version"]]),
}
# Another tool test is not read by a tool test, unless it imports it.
OTHER_TOOL_TESTS = re.compile(r"^tools/[^/]*_test\.(py|mjs)$")
# What the unit tests read in this repository: the sources and the unit
# tests (with their data and the test page they embed), the text catalogs
# they embed, the protocol fixtures, the core, the data core's side, the
# build script with the tools it runs, the locks; and the optional
# directory's unit tests with the programs they start.
UNIT_TEST_ROOTS = ["build-client.py", "tools", "client", "datacore",
                   "protocol", "i18n", CORE_DIR_NAME, "framework.lock",
                   "datacore.lock", ".python-version",
                   os.path.join(*LOCAL_TESTS_DIR, "client"),
                   os.path.join(".claude", "framework-checkout.json")]
# What the page tests read: the page with its configuration and lock file,
# the protocol fixtures, the text catalogs, the optional directory's page
# tests, what these import from elsewhere (page_imports); and the packages
# npm installed.
PAGE_TEST_ROOTS = ["ui", "protocol", "i18n",
                   os.path.join(*LOCAL_TESTS_DIR, "ui")]
# An import, a dynamic import or a glob (import.meta.glob) of a relative
# path in a page source or test.
PAGE_IMPORT = re.compile(r"""(?:\bfrom|\bimport|\bglob(?:<[^>]*>)?)\s*"""
                         r"""\(?\s*['"](\.\.?/[^'"?]+)""")


def check_runs_every_step():
    """Whether every step is to be run, recorded as clean or not."""
    setting = os.environ.get(CHECK_ALL_ENV)
    if setting not in (None, "1"):
        fail("%s must be 1 or unset, not %r" % (CHECK_ALL_ENV, setting))
    return setting == "1"


def owning_repository(repo, path):
    """The directory of the git repository that holds |path| (a submodule
    or a repository inside |repo| has its own), |repo| at the latest."""
    directory = path
    while directory != repo and directory.startswith(repo + os.sep):
        if os.path.exists(os.path.join(directory, ".git")):
            return directory
        directory = os.path.dirname(directory)
    return repo


def listed_files(repo, root):
    """The files under |root| (a path in |repo|) as git lists them in the
    repository that holds it: tracked, also when deleted, and untracked
    but not ignored; paths in |repo|. A file named as |root| is listed
    as it is. [] when |root| is not there; None when git cannot list it."""
    path = os.path.join(repo, root)
    if not os.path.lexists(path):
        return []
    if os.path.isfile(path):  # Named: it counts, ignored or not.
        return [os.path.normpath(root)]
    owner = owning_repository(repo, path)
    result = subprocess.run(
        ["git", "-C", owner, "ls-files", "-z", "--cached", "--others",
         "--exclude-standard", "--", os.path.relpath(path, owner)],
        capture_output=True, text=True)
    if result.returncode != 0:
        return None
    files = []
    for name in result.stdout.split("\0"):
        full = os.path.join(owner, name)
        # A submodule is listed as a directory: its own root lists it.
        if name and not os.path.isdir(full):
            files.append(os.path.relpath(full, repo))
    return files


def outside_files(path):
    """The files under |path| (a file or directory outside the repository)
    in name order; [] when it is not there."""
    if os.path.isfile(path):
        return [path]
    found = []
    for directory, dirs, files in os.walk(path):
        dirs.sort()
        found += [os.path.join(directory, name) for name in sorted(files)]
    return found


def tool_version(command):
    """What |command| prints, with its exit status; "missing" when it cannot
    start."""
    try:
        result = subprocess.run(command, capture_output=True, text=True)
    except OSError:
        return "missing"
    return [result.returncode, result.stdout, result.stderr]


def step_key(repo, step):
    """The key of |step| (check_steps) in |repo|: a SHA-256 over what its
    inputs (Inputs) are now. None when the step has none or the files of a
    root cannot be listed or a file read: it then runs."""
    inputs = step.inputs
    if inputs is None:
        return None
    contents = {}
    outside = []
    named = set()  # The PHI_ variables the inputs name.

    def digest(path):
        with open(path, "rb") as f:
            data = f.read()
        named.update(name.decode() for name in PHI_NAME.findall(data))
        return hashlib.sha256(data).hexdigest()

    try:
        for root in inputs.roots:
            files = listed_files(repo, root)
            if files is None:
                return None
            whole = os.path.normpath(root) in files
            for name in files:
                if whole or not (inputs.skip and inputs.skip.match(name)):
                    path = os.path.join(repo, name)
                    # None: deleted, or not a file.
                    contents[name] = (digest(path)
                                      if os.path.isfile(path) else None)
        for path in inputs.paths:
            outside.append([path, [[name, digest(name)]
                                   for name in outside_files(path)]])
    except OSError:  # Unreadable, or gone while it was read.
        return None
    # The checkout's own path is no input: equal inputs share a key.
    roots = [(repo, "<repo>")]
    parts = [CHECK_CACHE_FORMAT, step.name,
             [placed(argument, roots) for argument in step.command],
             placed(step.directory, roots), sorted(contents.items()), outside,
             [[command, tool_version(command)] for command in inputs.tools],
             [[name, os.environ.get(name)] for name in
              sorted(set(inputs.env) | (named - set(CHECK_OWN_ENV)))],
             inputs.facts]
    return hashlib.sha256(json.dumps(parts).encode()).hexdigest()


def check_framework(src, repo, arch):
    """What of the framework the unit tests read, for their key, as kind,
    channel (the default one the check builds), paths (Inputs), tools and
    facts; None when no framework is found (the unit tests then run every
    time). |src| is the checkout of the framework's source, None without
    one (a kit in out/framework-<arch> is used then)."""
    if src:
        commit = subprocess.run(["git", "-C", src, "rev-parse", "HEAD"],
                                capture_output=True, text=True)
        if commit.returncode != 0:
            return None
        framework = checkout_framework(src)
        # The interface headers and googletest are what the compiler reads
        # of the checkout; the commit stands for the rest (its LLVM tools,
        # the colour emoji font the driver's tests read).
        paths = [os.path.join(src, framework_base.API_DIR), framework.gtest]
        tools = [[framework.llvm.lld, "--version"]]
        facts = ["framework commit " + commit.stdout.strip()]
    else:
        kit = os.path.join(repo, "out", FRAMEWORK_DIR_PREFIX + arch)
        if not os.path.isfile(os.path.join(kit, framework_base.KIT_INFO)):
            return None
        framework = types.SimpleNamespace(kind="kit")
        paths = [os.path.join(kit, framework_base.KIT_INCLUDE),
                 os.path.join(kit, framework_base.KIT_INFO),
                 find_gtest(os.environ)]
        tools = [["ld.lld", "--version"]]
        facts = []
    return types.SimpleNamespace(
        kind=framework.kind, channel=default_channel(framework.kind),
        paths=paths, tools=tools, facts=facts)


def unit_test_inputs(framework):
    """The inputs of the unit tests' steps with |framework|
    (check_framework); None without one."""
    if framework is None:
        return None
    return Inputs(
        roots=UNIT_TEST_ROOTS,
        # The tool tests are not part of the build.
        skip=OTHER_TOOL_TESTS, paths=framework.paths,
        tools=[["clang++", "--version"], PYTHON_VERSION] + framework.tools,
        env=["RUSTUP_HOME", "XDG_CACHE_HOME"],
        facts=framework.facts + ["kind " + framework.kind,
                                 "channel " + framework.channel])


def tool_test_inputs(name, directory, repo, framework):
    """The inputs of the tool test |name| in |directory|; None for one that
    always runs."""
    if directory != os.path.join(repo, "tools") or name not in SLOW_TOOL_TESTS:
        return None
    own = SLOW_TOOL_TESTS[name]
    test = "tools/" + name
    roots = ["tools", test, ".python-version"] + own["roots"]
    # A tool test may import another (its helpers).
    with open(os.path.join(directory, name), encoding="utf-8",
              errors="replace") as f:
        imported = re.findall(r"^\s*(?:import|from)\s+(\w+_test)\b", f.read(),
                              re.MULTILINE)
    roots += ["tools/%s.py" % module for module in imported]
    return Inputs(roots=roots, skip=OTHER_TOOL_TESTS,
                  paths=framework.paths if framework else [],
                  tools=[PYTHON_VERSION] + own["tools"],
                  env=[],
                  facts=framework.facts if framework else [])


def page_imports(repo):
    """What the page's sources and tests in |repo| (ui/src and the optional
    directory's page tests) import by a relative path from outside
    PAGE_TEST_ROOTS (a header of the client, a scenario's helper), as paths
    in |repo|; a glob gives the directory before its first *."""
    found = set()
    for top in (os.path.join(repo, "ui", "src"),
                os.path.join(repo, *LOCAL_TESTS_DIR, "ui")):
        for directory, dirs, files in os.walk(top):
            dirs[:] = [d for d in dirs if d != "node_modules"]
            for name in files:
                if not name.endswith((".ts", ".tsx", ".js", ".jsx", ".mjs")):
                    continue
                with open(os.path.join(directory, name), encoding="utf-8",
                          errors="replace") as f:
                    text = f.read()
                for target in PAGE_IMPORT.findall(text):
                    read = os.path.relpath(os.path.normpath(os.path.join(
                        directory, target.split("*")[0])), repo)
                    if not any(read == root or read.startswith(root + os.sep)
                               for root in PAGE_TEST_ROOTS):
                        found.add(read)
    return sorted(found)


def page_test_inputs(repo):
    """The inputs of the page tests in |repo|."""
    return Inputs(roots=PAGE_TEST_ROOTS + page_imports(repo) +
                  [PAGE_INSTALLED], skip=None,
                  paths=[], tools=[["node", "--version"],
                                   ["npm", "--version"]],
                  env=["NODE_OPTIONS"], facts=[])


def check_steps(repo, framework=None):
    """The steps --check runs after the fast check, in the order they run
    (Step: the cheap ones, the build, the long ones), and a line for each
    group of steps left out because |repo| has nothing for them yet.
    |framework| (check_framework) gives the unit tests a key. A new step is
    one more entry here."""
    script = os.path.join(repo, "build-client.py")
    tools = os.path.join(repo, "tools")
    tests_fix = "fix the failing tests above"
    skipped = []
    unit_tests = unit_test_inputs(framework)

    def have(sources, what, group):
        if not sources:
            skipped.append("%s; skipped: %s" % (
                what, ", ".join(step.name for step in group)))
        return group if sources else []

    steps = have(client_sources(repo), NO_CLIENT_SOURCES, [
        Step("x64 library", [sys.executable, script, "--arch", "x64"], repo,
             "fix the build errors above", None, BUILD),
        Step("unit tests", [sys.executable, script, "--test"], repo,
             tests_fix, unit_tests, LONG),
        Step("sanitizer unit tests", [sys.executable, script, "--sanitize"],
             repo, "fix the AddressSanitizer or UndefinedBehaviorSanitizer "
             "report above", unit_tests and unit_tests._replace(
                 env=unit_tests.env + ["ASAN_OPTIONS", "UBSAN_OPTIONS"]),
             LONG),
        # Not keyed here: it leaves out by itself each unit of which nothing
        # it reads changed (tidy_key).
        Step("clang-tidy", [sys.executable, script, "--tidy"], repo,
             "fix the findings above (checks: .clang-tidy)", None, LONG),
    ])
    # The shell scripts we ship and the launcher; the tool is looked up by
    # tools/check_sh.py, and not finding it fails the step.
    steps.append(Step("shellcheck",
                      [sys.executable, os.path.join(tools, "check_sh.py")],
                      repo, "fix the findings above, or silence one on its "
                      "own line with '# shellcheck disable=SCnnnn' and the "
                      "reason; no shellcheck: see tools/check_sh.py for "
                      "where it is looked for", None, CHEAP))
    # The tool tests, then the data core's, then those of the optional
    # directory when it is present: its script tests, its tools' tests and
    # the tests of its feature map's helper modules.
    for directory in (tools,
                      os.path.join(repo, "datacore", "tools"),
                      os.path.join(repo, *LOCAL_TESTS_DIR, "tools"),
                      os.path.join(repo, *LOCAL_TOOLS_DIR),
                      os.path.join(repo, ".claude", "skills",
                                   "verify-phi-linux", "features")):
        if os.path.isdir(directory):
            for test in sorted(os.listdir(directory)):
                if test.endswith("_test.py"):
                    inputs = tool_test_inputs(test, directory, repo,
                                              framework)
                    steps.append(Step(
                        test, [sys.executable, os.path.join(directory, test)],
                        repo, tests_fix, inputs,
                        CHEAP if inputs is None else LONG))
    # Not check_shell.mjs itself: it needs the framework's browser build
    # (--check-shell).
    steps.append(Step("check_shell_test.mjs",
                      ["node", "--test",
                       os.path.join(tools, "check_shell_test.mjs")], repo,
                      tests_fix, None, CHEAP))
    steps += have(has_page_sources(repo), "no page sources yet (ui/src)", [
        Step("page tests", ["npm", "run", "--silent", "test:coverage"],
             os.path.join(repo, "ui"),
             "fix the failing tests or the coverage the ERROR lines name; a "
             "missing package means npm ci in ui/", page_test_inputs(repo),
             LONG)])
    # Stable: within a phase the order above stays.
    return sorted(steps, key=lambda step: step.phase), skipped


def check_record(repo, lines):
    """Appends |lines| to |repo|'s out/check-record.txt, each after the
    commit checked out."""
    head = subprocess.run(["git", "-C", repo, "rev-parse", "HEAD"],
                          capture_output=True, text=True)
    commit = head.stdout.strip() if head.returncode == 0 else "no-commit"
    path = os.path.join(repo, *CHECK_RECORD)
    try:
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "a") as f:
            f.writelines("%s check step: %s\n" % (commit, line)
                         for line in lines)
    except OSError as error:
        print(CHECK_SAYS + "cannot write %s: %s" % (path, error))


def check_full(repo, clang_format, framework=None):
    """Runs the full check on |repo|; returns the names of the failed items.

    The fast check, then each of check_steps() in turn, every one whatever
    the others did, but for a keyed step of which a clean run with the same
    key (step_key) is recorded in the store (store_dir); with
    PHI_CHECK_ALL=1 every step runs, clang-tidy on every unit. One line per
    step says that it ran or that it is unchanged since a clean run, and so
    do lines appended to out/check-record.txt; clang-tidy's own lines
    follow its line. A failed step prints its output and a line naming it,
    and the steps |repo| has nothing for yet are named as skipped. Without
    |clang_format| (no checkout of the framework's source) clang-format and
    clang-tidy are left out, one line each, every other step runs, and a
    last line says that the check was partial.
    """
    run_every_step = check_runs_every_step()
    started = time.monotonic()
    failed = check_fast(repo, clang_format)
    record = ["fast check: %s in %d s" % ("failed" if failed else "ran",
                                         round(time.monotonic() - started))]
    if not failed:
        sys.stdout.write(CHECK_SAYS + "fast check: ran\n")
    has_source = clang_format is not None
    steps, skipped = check_steps(repo, framework)
    has_tidy_step = any(step.name == "clang-tidy" for step in steps)
    if not has_source:
        steps = [step for step in steps if step.name != "clang-tidy"]
        if has_tidy_step:
            left_out("check", "clang-tidy")
    for line in skipped:
        sys.stdout.write(CHECK_SAYS + line + "\n")
    store = CleanStore(store_dir(CHECK_STORE_ENV, "check"), CHECK_SAYS)
    # One at a time: the steps build into the same out/ directories.
    for step in steps:
        key = step_key(repo, step)
        recorded = key is not None and store.holds(key)
        if recorded and not run_every_step:
            sys.stdout.write("%s%s: %s\n" % (CHECK_SAYS, step.name,
                                             UNCHANGED))
            record.append("%s: %s" % (step.name, UNCHANGED))
            continue
        command = step.command
        if run_every_step and step.name == "clang-tidy":
            command = ["env", TIDY_ALL_ENV + "=1"] + command
        started = time.monotonic()
        status, output = run_all([(command, step.directory)], 1)[0]
        seconds = round(time.monotonic() - started)
        if status != 0:
            report_failure("check", step.name, output, step.fix)
            failed.append(step.name)
            record.append("%s: failed in %d s" % (step.name, seconds))
            if recorded:
                store.forget(key)
                print(CHECK_SAYS + "%s failed although a clean run with the "
                      "same inputs is recorded; record removed" % step.name)
            continue
        # Keyed again: a file edited meanwhile may not be what was checked.
        if key is not None and step_key(repo, step) == key:
            store.record(key)
        sys.stdout.write("%s%s: ran\n" % (CHECK_SAYS, step.name))
        record.append("%s: ran in %d s" % (step.name, seconds))
        if step.name == "clang-tidy":
            sys.stdout.write("".join(
                line for line in output.splitlines(True)
                if line.startswith(TIDY_SAYS)))
    check_record(repo, record)
    if not has_source:
        sys.stdout.write("build-client: check: partial: %s did not run\n" %
                         " and ".join(["clang-format"] +
                                      (["clang-tidy"] if has_tidy_step
                                       else [])))
    return failed


def forbidden_strings(binary, forbidden=RELEASE_FORBIDDEN):
    """The strings of |forbidden| found in the file |binary| (bytes)."""
    return library_channel.forbidden_strings(binary, forbidden)


def refuse_ignored_options(args):
    """Fails on a combination of options in which one would be ignored."""
    def given(*names):
        return ["--" + name.replace("_", "-") for name in names
                if getattr(args, name) not in (None, False)]

    def refuse(mode, others, why):
        if others:
            fail("%s %s; drop %s" % (mode, why, ", ".join(others)))

    if getattr(args, "stamp_build", None) is not None:
        try:
            build_number.stamp_number(args.stamp_build)
        except SystemExit as error:
            fail("--stamp-build: " + str(error))
    options = ("arch", "out", "skip_ui", "install", "test", "sanitize",
               "strict_lock", "check_fast", "check", "check_shell", "tidy",
               "overlay_demo", "channel", "stamp_build", "framework",
               "filter")
    # An empty pattern is one too.
    filtered = getattr(args, "filter", None) is not None
    for tier in given("check_fast", "check"):
        if filtered:
            fail("%s takes no --filter: a check covers the whole set of unit "
                 "tests, so that its pass means all of them; drop --filter" %
                 tier)
        refuse(tier, [o for o in given(*options) if o != tier],
               "takes no other option")
    if filtered and not (args.test or args.sanitize):
        fail("--filter picks unit tests, so it goes with --test or "
             "--sanitize; drop --filter")
    if args.check_shell and (args.arch or host_arch()) != "x64":
        fail("--check-shell runs the framework's chrome (the checkout's "
             "gn_out), an x64 build")
    modes = given("test", "sanitize", "tidy")
    for mode in modes:
        refuse(mode, [m for m in modes if m != mode],
               "is a mode of its own")
        refuse(mode, given("skip_ui", "install", "check_shell", "overlay_demo",
                           "stamp_build"),
               "builds no library")
    if getattr(args, "channel", None) == "release" and getattr(
            args, "overlay_demo", False):
        fail("--overlay-demo is a Canary development library; drop "
             "--channel release")
    if getattr(args, "stamp_build", None) is not None and getattr(
            args, "overlay_demo", False):
        fail("--stamp-build is for a package library: drop --overlay-demo")
    if args.overlay_demo and args.install:
        fail("--overlay-demo is a development library: it is never installed "
             "(the checks name it with --phi-client)")


# What a kit build cannot do: they need the framework checkout.
KIT_REFUSED = ("check_shell", "tidy", "stamp_build")


def resolve_framework(args):
    """(framework, its commit, the version flags) of this build: the
    framework's checkout or a framework kit (choose_framework).
    In kit mode the options of KIT_REFUSED are refused in one line."""
    kind, directory = choose_framework(LOCK, args.arch, args.framework,
                                       REPO_DIR)
    if kind == "checkout":
        src, head = read_lock(strict=args.strict_lock)
        framework = checkout_framework(src)
        try:
            lock = framework_base.read_lock(LOCK)
            if "release" in lock:
                framework_base.release(lock, args.arch)
        except framework_base.FrameworkBaseError as error:
            fail(str(error))
        try:
            return framework, head, framework_version.flags(src, head)
        except SystemExit as error:
            fail(str(error))
    for option in KIT_REFUSED:
        if getattr(args, option):
            fail(framework_base.needs_framework_source(
                "--" + option.replace("_", "-")))
    head, version = read_kit(directory, LOCK, args.arch, args.strict_lock)
    try:
        return (kit_framework(directory), head,
                framework_version.flags_for(version, head))
    except SystemExit as error:
        fail(str(error))


def main():
    parser = argparse.ArgumentParser(
        description=__doc__.splitlines()[0],
        formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--arch", choices=sorted(TARGETS),
                        help="default: the host's")
    parser.add_argument("--out", help="default: out/<arch>")
    parser.add_argument("--channel", choices=("canary", "release",
                                              "opensource"),
                        help="the build channel (canary: staging tenant, "
                        "test switches; release: production tenant, no test "
                        "switch; opensource: no sign-in, no sync, no "
                        "reporting). Default: opensource against a framework "
                        "kit, canary against a checkout of the framework's "
                        "source. The "
                        "default builds in out/<arch>, another channel in "
                        "out/<arch>-<channel>; a package takes a canary or "
                        "release library (make_package.py --client)")
    parser.add_argument("--skip-ui", action="store_true",
                        help="embed the existing ui/dist without rebuilding")
    parser.add_argument("--overlay-demo", action="store_true",
                        help="build the development library that also has "
                        "the overlay demo (client/demo/), in "
                        "out/<arch>-overlay-demo; never installed")
    parser.add_argument("--stamp-build", nargs="?", const="", metavar="N",
                        help="compile the build number N (a whole number of "
                        "1 or more, given when a package is made) in "
                        "(a package build; make_package.py refuses a "
                        "library stamped with another number, "
                        "make_package.py --dev-copy one with any). "
                        "Builds in out/<arch>[-release]-stamped")
    parser.add_argument("--install", metavar="CHROME_OUT_DIR",
                        help="copy the library next to chrome there")
    parser.add_argument("--test", action="store_true",
                        help="build and run the unit tests (host arch)")
    parser.add_argument("--sanitize", action="store_true",
                        help="build and run the unit tests under ASan and "
                        "UBSan, in out/<host arch>-sanitize")
    parser.add_argument("--filter", metavar="PATTERN",
                        help="with --test or --sanitize: run only the unit "
                        "tests the googletest pattern matches "
                        "(--gtest_filter; write --filter=PATTERN when it "
                        "starts with -)")
    parser.add_argument("--strict-lock", action="store_true",
                        help="fail unless the framework is exactly at the "
                        "commit the checkout description pins")
    parser.add_argument("--check-fast", action="store_true",
                        help="check formatting, ASCII and the page's types, "
                        "lint and CSS, as the pre-commit hook does; builds "
                        "nothing")
    parser.add_argument("--check", action="store_true",
                        help="the check before review: --check-fast, the x64 "
                        "library, the unit tests (also sanitized), clang-tidy, "
                        "the script tests and the page tests with coverage")
    parser.add_argument("--check-shell", action="store_true",
                        help="open the shell page with the built library in "
                        "the framework's chrome (the checkout's gn_out); fail on CSP or "
                        "Trusted Types violations (x64 only)")
    parser.add_argument("--tidy", action="store_true",
                        help="run clang-tidy (.clang-tidy) on the sources; "
                        "compiles nothing")
    parser.add_argument("--framework", metavar="DIR",
                        help="build against the framework kit in DIR "
                        "(tools/fetch-framework.py); default: the "
                        "framework's checkout, else out/framework-<arch>")
    args = parser.parse_args()
    refuse_ignored_options(args)
    args.arch = args.arch or host_arch()

    if args.check_fast or args.check:
        # A plain clone (no checkout description) leaves out the parts that
        # need the framework's source, each named in one line, and runs the
        # rest; a description that names no usable checkout is refused.
        src = None
        try:
            if framework_base.read_checkout(LOCK) is not None:
                src = framework_base.require_checkout(
                    "--check" if args.check else "--check-fast", LOCK)
        except framework_base.FrameworkBaseError as error:
            fail(str(error))
        tier = "check" if args.check else "check-fast"
        clang_format = clang_format_path(src) if src else None
        if args.check:
            failed = check_full(REPO_DIR, clang_format,
                                check_framework(src, REPO_DIR, host_arch()))
        else:
            failed = check_fast(REPO_DIR, clang_format)
        if failed:
            fail("%s failed: %s" % (tier, ", ".join(failed)))
        return

    if not client_sources(REPO_DIR):
        if args.install:
            fail(NO_CLIENT_SOURCES + ": no library to install")
        print("build-client: %s: nothing to %s" % (
            NO_CLIENT_SOURCES,
            "tidy" if args.tidy else
            "test" if args.test or args.sanitize else
            "build or check" if args.check_shell else "build"))
        return
    if (args.test or args.sanitize) and not test_sources(REPO_DIR):
        fail("client/ has sources but client/test has no unit tests (*.cc)")

    framework, head, framework_flags = resolve_framework(args)
    default = default_channel(framework.kind)
    channel = args.channel or default
    try:
        datacore = datacore_build.read_lock(DATACORE_LOCK, REPO_DIR)
    except datacore_build.DataCoreError as error:
        fail("data core: %s" % error)
    core = core_build.load_core(REPO_DIR)
    check_core_source(core)
    chrome = None
    if args.check_shell:
        try:
            chrome = framework_base.chrome_path(LOCK)
        except framework_base.FrameworkBaseError as error:
            fail("--check-shell: %s" % error)
        if not os.path.exists(chrome):
            fail("--check-shell: no browser build at %s; build chrome in "
                 "the framework's build directory first (gn_out of %s)" % (
                     chrome, framework_base.CHECKOUT_FILE))
    number = args.stamp_build
    plan = plan_build(framework, args.arch, args.out, core=core,
                      demo=args.overlay_demo, channel=channel,
                      stamp=number, framework_flags=framework_flags,
                      datacore=datacore, default_channel=default)
    database = compile_database(plan)
    with open(os.path.join(REPO_DIR, "compile_commands.json"), "w") as f:
        json.dump(database, f, indent=1)

    if args.tidy:
        clang_tidy = shutil.which(CLANG_TIDY)
        if not clang_tidy:
            fail("no %s on PATH (apt install %s)" % (CLANG_TIDY, CLANG_TIDY))
        check_toolchain(plan.library)
        check_toolchain(plan.test)
        # The sources clang-tidy reads include the generated headers.
        generate_codec(plan.library, datacore)
        generate_codec(plan.test, datacore)
        generated = generated_sources(plan)
        files = [entry["file"] for entry in database
                 if entry["file"] not in generated]
        if not tidy(clang_tidy, REPO_DIR, files, framework.tidy_root):
            fail("tidy: fix the findings above (checks: .clang-tidy)")
        return

    if args.test or args.sanitize:
        shards = test_shards(os.environ)
        test = plan.test
        if args.sanitize:  # The editor's database keeps the plain commands.
            test = plan_build(framework, args.arch, args.out, sanitize=True,
                              core=core, channel=channel,
                              framework_flags=framework_flags,
                              datacore=datacore,
                              default_channel=default).test
        check_toolchain(test)
        check_gtest(framework)
        embed_page(test)
        embed_catalog(test)
        generate_codec(test, datacore)
        objs = (compile_all(test.jobs) + compile_all(test.gtest_jobs) +
                compile_all(test.link_jobs))
        codec_objs = compile_all(test.datacore_jobs)
        archive = datacore_archive(datacore, test)
        binary = os.path.join(test.out, TEST_BINARY)
        run([test.clang] + test.target_flags + test.link_flags +
            ["--ld-path=" + test.llvm.lld, "-pthread"] + objs + codec_objs +
            DATACORE_LIBRARIES + [archive, "-o", binary])
        run_unit_tests(binary, shards, pattern=args.filter)
        if args.test:
            # The core's test programs are not googletest ones, which a
            # pattern could pick from: a filtered run leaves them out.
            if args.filter is None:
                run_core_tests(core, test)
            # Built beside the tests (never part of the library): the tool
            # real-binary checks use to seed Spaces.
            tests = set(test_sources(REPO_DIR))
            test_objs = {obj for source, obj, _ in test.jobs
                         if source in tests}
            seed_objs = compile_all(test.seed_jobs) + [
                o for o in objs if o not in test_objs and
                "gtest" not in o and "client_phi_client_main" not in o and
                "resources.cc" not in o]
            seed = os.path.join(test.out, "phi_seed_spaces")
            # The client's objects include the data core's side
            # (client/store/data_core), which needs the kernel and codec.
            run([test.clang] + test.target_flags + test.link_flags +
                ["--ld-path=" + test.llvm.lld, "-pthread"] + seed_objs +
                [o for o in codec_objs if "corpus" not in o and
                 "fake_core_api" not in o] +
                DATACORE_LIBRARIES + [archive, "-o", seed])
            print("built " + seed)
        return

    library = plan.library
    check_toolchain(library)
    if has_page_sources(REPO_DIR) and not args.skip_ui:
        build_ui()
    embed_page(library)
    embed_catalog(library)
    generate_codec(library, datacore)
    objs = compile_all(library.jobs + library.core_jobs + library.vendor_jobs +
                       library.datacore_jobs)
    archive = datacore_archive(datacore, library)
    binary = os.path.join(library.out, LIBRARY)
    run([library.clang] + library.target_flags +
        ["--ld-path=" + library.llvm.lld, "-shared", "-o", binary] + objs +
        ["-Wl,--version-script=" + os.path.join(CLIENT_DIR, "exports.map")] +
        LINK_FLAGS + data_core_link_roots(datacore) + DATACORE_LIBRARIES +
        [archive])
    check_data_core_linked(datacore, library, binary)
    if check_library.main([binary, "--imports", imports_path(library.arch)]):
        fail("%s failed the library checks above" % binary)
    drift = imports_drift()
    for problem in drift:
        print("build-client: FAILED: " + problem)
    if drift:
        fail("the recorded imports of x64 and arm64 differ, as said above")
    if library_channel.library_channel(binary) != channel:
        fail("%s does not carry the %s channel marker" % (binary, channel))
    stamped = build_number.library_build(binary)
    if stamped != (number or "0"):
        fail("%s carries build %s, not %s" % (binary, stamped, number or "0"))
    if channel == "release":
        found = forbidden_strings(binary)
        if found:
            fail("%s is a release library but carries %s" % (
                binary, ", ".join(found)))
    load_test(plan, binary)
    print("built " + binary)

    if args.check_shell:
        if not shutil.which("node"):
            fail("no node on PATH (the shell page check needs Node 24)")
        run(["node", os.path.join(REPO_DIR, "tools", "check_shell.mjs"),
             "--chrome", chrome, "--client", binary])

    if args.install:
        chrome = os.path.join(args.install, "chrome")
        if not os.path.exists(chrome):
            fail("no chrome in %s" % args.install)
        shutil.copy2(binary, os.path.join(args.install, LIBRARY))
        print("installed into " + args.install)


if __name__ == "__main__":
    main()
