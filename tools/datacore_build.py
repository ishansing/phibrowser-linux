#!/usr/bin/env python3
# Copyright 2026 Phinomenon Inc.
# Licensed under the Apache License, Version 2.0; see the LICENSE file.
"""Builds the data core (phi-data-core's phi-ffi) as a static archive the
client library links.

datacore.lock pins the data core by its public repository and revision,
the Rust toolchain and the digests of the files the client reads. The lock
names no local path; read_lock() resolves the revision to a local source, its
vendored crates and the cargo configuration that replaces crates.io by them:

- an export file, PHI_DATACORE_EXPORT or else <repository>/../rust-offline/
  export.json, {"revision", "source", "vendor", "cargo_config"} with absolute
  paths, made by hand for a machine that builds offline; its revision must be
  the lock's, and nothing is fetched while one is there;
- else out/datacore-src/<revision>, fetched once with git (a shallow fetch of
  the revision) and vendored with cargo vendor --locked beside it, with a
  configuration that replaces crates.io by that directory and sets
  net.offline. Only this step uses the network.

Either way the lock's digests are checked on the source. The build itself
never fetches: cargo runs with --offline --locked and that configuration, is
called by path (the lock's toolchain under rustup, else a cargo and rustc on
PATH whose rustc is the lock's version; nothing is installed) and has every
proxy variable pointed at a port nothing listens on, so that an attempt to
reach the network fails at once. A missing crate, target or tool is an
error, never a download.

The data core bundles its own SQLite (rusqlite's "bundled" feature), which
defines the same global sqlite3_* names as the client core's SQLite. The
archive handed to the linker has every global name of the data core's copy
renamed to phidc_sqlite3_* (definitions and the Rust code's references
alike, llvm-objcopy --redefine-syms), and the result is checked: no name
that starts with sqlite3 is left in it. The client core's names are not
touched.

cargo's target directory is shared by every checkout (one per revision and
toolchain, under ${XDG_CACHE_HOME:-~/.cache}/phi-linux-client/datacore/);
cargo's own lock on it serialises two builds. The renamed archive is written
into the checkout's out/<arch>/datacore/.
"""

import hashlib
import json
import os
import platform
import re
import shutil
import subprocess
import types

DIGESTED = ("Cargo.lock", "include/phi_core.h", "include/phi_host.proto")
KIND = "git"
PATHS = ("source", "vendor", "cargo_config")
EXPORT_ENV = "PHI_DATACORE_EXPORT"
# Under out/ of the checkout: the fetched revisions and their crates.
FETCH_DIR = "datacore-src"
TRIPLES = {"x64": "x86_64-unknown-linux-gnu",
           "arm64": "aarch64-unknown-linux-gnu"}
# Other people build on this machine.
JOBS = 16
PROXY_TRAP = "http://127.0.0.1:9"
PROXY_VARIABLES = ("http_proxy", "https_proxy", "all_proxy", "HTTP_PROXY",
                   "HTTPS_PROXY", "ALL_PROXY")
PREFIX = "phidc_"
SQLITE = "sqlite3"
# The name that marks the archive member(s) holding the bundled SQLite.
SQLITE_MARK = "sqlite3_libversion"
ARCHIVE = "libphi_ffi.a"
HOST_TRIPLES = {"x86_64": "x86_64-unknown-linux-gnu",
                "aarch64": "aarch64-unknown-linux-gnu"}
# The bundled SQLite's header in the vendored crates.
SQLITE_HEADER = os.path.join("libsqlite3-sys", "sqlite3", "sqlite3.h")


class DataCoreError(Exception):
    pass


def digest(path):
    with open(path, "rb") as f:
        return hashlib.sha256(f.read()).hexdigest()


def read_pin(path):
    """The lock at |path| as a dict, its fields checked; no path resolved."""
    try:
        with open(path) as f:
            lock = json.load(f)
    except (OSError, ValueError) as error:
        raise DataCoreError("cannot read %s: %s" % (path, error))
    if not isinstance(lock, dict):
        raise DataCoreError("%s is not a JSON object" % path)
    if lock.get("kind") != KIND:
        raise DataCoreError("%s: kind %r is not supported (%r is)" % (
            path, lock.get("kind"), KIND))
    if not isinstance(lock.get("repository"), str) or not lock["repository"]:
        raise DataCoreError('%s needs "repository": the data core\'s git '
                            "repository" % path)
    if not re.fullmatch(r"[0-9a-f]{40}", str(lock.get("revision", ""))):
        raise DataCoreError('%s needs "revision": the full commit of the '
                            "data core" % path)
    for key in ("toolchain", "abi", "data_schema"):
        if key not in lock:
            raise DataCoreError('%s needs "%s"' % (path, key))
    abi(lock)
    return lock


def export_path(repo):
    """The export file that applies: PHI_DATACORE_EXPORT, which must
    exist, else <repo>/../rust-offline/export.json when it exists; None
    when there is none."""
    named = os.environ.get(EXPORT_ENV)
    if named:
        if not os.path.isfile(named):
            raise DataCoreError("%s names %s, which is not a file" % (
                EXPORT_ENV, named))
        return named
    default = os.path.join(os.path.dirname(os.path.abspath(repo)),
                           "rust-offline", "export.json")
    return default if os.path.isfile(default) else None


def read_export(path, revision):
    """{source, vendor, cargo_config} of the export file |path|, which must
    be of |revision|."""
    try:
        with open(path) as f:
            export = json.load(f)
    except (OSError, ValueError) as error:
        raise DataCoreError("cannot read the export %s: %s" % (path, error))
    if not isinstance(export, dict):
        raise DataCoreError("the export %s is not a JSON object" % path)
    if export.get("revision") != revision:
        raise DataCoreError(
            "the export %s is of revision %s, datacore.lock pins %s: update "
            "the export, or unset %s to fetch the pinned revision" % (
                path, export.get("revision"), revision, EXPORT_ENV))
    paths = {}
    for key in PATHS:
        value = export.get(key)
        if not isinstance(value, str) or not os.path.isabs(value):
            raise DataCoreError('the export %s needs "%s", an absolute path'
                                % (path, key))
        if not os.path.exists(value):
            raise DataCoreError("the export %s: %s %s does not exist" % (
                path, key, value))
        paths[key] = value
    return paths


def fetched_paths(repo, revision):
    """{source, vendor, cargo_config} of |revision| under out/ of |repo|,
    and the marker of a complete fetch."""
    source = os.path.join(repo, "out", FETCH_DIR, revision)
    return {"source": source, "vendor": source + "-vendor",
            "cargo_config": source + "-cargo.toml"}, source + ".done"


CARGO_CONFIG = """[source.crates-io]
replace-with = "vendored-sources"

[source.vendored-sources]
directory = %s

[net]
offline = true
"""


def fetch(lock, repo, lock_path):
    """Fetches the lock's revision into out/<FETCH_DIR> of |repo| and
    vendors its crates, unless a complete fetch is there; returns its
    paths. The only step that uses the network."""
    paths, done = fetched_paths(repo, lock["revision"])
    if os.path.exists(done):
        return paths
    for path in paths.values():
        if os.path.isdir(path):
            shutil.rmtree(path)
        elif os.path.exists(path):
            os.remove(path)
    source = paths["source"]
    os.makedirs(source)

    def run(argv, **kwargs):
        result = subprocess.run(argv, capture_output=True, text=True,
                                **kwargs)
        if result.returncode:
            raise DataCoreError("%s failed (%d): %s" % (
                " ".join(argv), result.returncode, result.stderr.strip()))
        return result.stdout

    print("datacore_build: fetching %s %s" % (lock["repository"],
                                              lock["revision"]))
    run(["git", "-C", source, "init", "-q"])
    run(["git", "-C", source, "fetch", "-q", "--depth", "1",
         lock["repository"], lock["revision"]])
    run(["git", "-C", source, "-c", "advice.detachedHead=false",
         "checkout", "-q", "FETCH_HEAD"])
    check_digests(lock, source, lock_path)
    rust = rust_tools(lock)
    env = dict(os.environ, RUSTC=rust.rustc, CARGO_HOME=os.path.join(
        os.path.dirname(source), "cargo-home"))
    run([rust.cargo, "vendor", "--locked", "--manifest-path",
         os.path.join(source, "Cargo.toml"), paths["vendor"]], env=env)
    with open(paths["cargo_config"], "w") as f:
        f.write(CARGO_CONFIG % json.dumps(paths["vendor"]))
    with open(done, "w") as f:
        f.write(lock["revision"] + "\n")
    return paths


def check_digests(lock, source, path):
    """Fails unless the files DIGESTED of |source| have the lock's
    digests (|path| is the lock's, for the message)."""
    digests = lock.get("sha256") or {}
    for name in DIGESTED:
        if name not in digests:
            raise DataCoreError("%s has no sha256 of %s" % (path, name))
        file_path = os.path.join(source, name)
        try:
            found = digest(file_path)
        except OSError as error:
            raise DataCoreError("%s: cannot read %s: %s" % (path, file_path,
                                                            error))
        if found != digests[name]:
            raise DataCoreError(
                "%s: the sha256 of %s differs from the lock (%s, locked %s);"
                " the source was changed, or update the lock deliberately" % (
                    path, name, found, digests[name]))


def read_lock(path, repo):
    """The lock at |path| as a dict with "source", "vendor" and
    "cargo_config" set: from the export file that applies, else from a
    fetch of the revision into |repo|'s out/ (see the module's text); the
    digests of the source's files checked."""
    lock = read_pin(path)
    export = export_path(repo)
    if export:
        lock.update(read_export(export, lock["revision"]))
    else:
        lock.update(fetch(lock, repo, path))
    check_digests(lock, lock["source"], path)
    return lock


def local_source(path, repo):
    """The data core's source the lock at |path| resolves to, for tests:
    the export's, else a complete fetch's. Never fetches."""
    lock = read_pin(path)
    export = export_path(repo)
    if export:
        return read_export(export, lock["revision"])["source"]
    paths, done = fetched_paths(repo, lock["revision"])
    if os.path.exists(done):
        return paths["source"]
    raise DataCoreError(
        "no data core source of %s here: run python3 build-client.py once "
        "(it fetches it), or name an export with %s" % (lock["revision"],
                                                        EXPORT_ENV))


def abi(lock):
    """(major, minor) of the lock's "abi", e.g. "1.64"."""
    match = re.fullmatch(r"(\d+)\.(\d+)", str(lock.get("abi", "")))
    if not match:
        raise DataCoreError('the lock\'s "abi" %r is not MAJOR.MINOR' %
                            lock.get("abi"))
    return int(match.group(1)), int(match.group(2))


def cache_root():
    return (os.environ.get("XDG_CACHE_HOME") or
            os.path.join(os.path.expanduser("~"), ".cache"))


def target_dir(lock, root=None):
    """cargo's target directory, shared by every checkout."""
    return os.path.join(root or cache_root(), "phi-linux-client", "datacore",
                        "%s-%s" % (lock["revision"][:12], lock["toolchain"]))


def host_triple():
    machine = platform.machine()
    if machine not in HOST_TRIPLES:
        raise DataCoreError("no Rust host triple is known for %s" % machine)
    return HOST_TRIPLES[machine]


def rust_tools(lock, arch=None):
    """cargo and rustc of the lock's toolchain, by path: rustup's
    <toolchain>-<host triple>, else the ones on PATH when that rustc is the
    lock's version. Never installs anything. The failure names the target
    of |arch| (the library's), else the host's."""
    home = os.environ.get("RUSTUP_HOME") or os.path.join(
        os.path.expanduser("~"), ".rustup")
    tools = os.path.join(home, "toolchains", "%s-%s" % (
        lock["toolchain"], host_triple()), "bin")
    if all(os.path.exists(os.path.join(tools, tool))
           for tool in ("cargo", "rustc")):
        return types.SimpleNamespace(cargo=os.path.join(tools, "cargo"),
                                     rustc=os.path.join(tools, "rustc"))
    cargo, rustc = shutil.which("cargo"), shutil.which("rustc")
    if cargo and rustc:
        try:
            version = subprocess.run([rustc, "--version"], capture_output=True,
                                     text=True).stdout.split()
        except OSError:
            version = []
        if version[1:2] == [lock["toolchain"]]:
            return types.SimpleNamespace(cargo=cargo, rustc=rustc)
    raise DataCoreError(
        "no Rust %s: the data core needs it with the target of the library "
        "(rustup toolchain install %s --target %s); the build installs "
        "nothing" % (lock["toolchain"], lock["toolchain"],
                     TRIPLES[arch] if arch else host_triple()))


def cargo_invocation(lock, arch, rust, target, cc, cflags, ar):
    """(argv, environment additions) of the cargo build of |arch|: |rust|
    holds the toolchain's cargo and rustc, |target| is cargo's target
    directory;
    the bundled C code is compiled by |cc| with |cflags| and archived by
    |ar|, as the client's own C code of that architecture."""
    triple = TRIPLES[arch]
    argv = [rust.cargo, "--config", lock["cargo_config"],
            "build", "--offline", "--locked", "--release", "--quiet",
            "--manifest-path", os.path.join(lock["source"], "Cargo.toml"),
            "-p", "phi-ffi", "--target", triple, "--target-dir", target,
            "-j", str(JOBS)]
    variable = triple.replace("-", "_")
    env = {name: PROXY_TRAP for name in PROXY_VARIABLES}
    env.update({
        "RUSTC": rust.rustc,
        # Not the user's ~/.cargo: its configuration could name a mirror.
        "CARGO_HOME": os.path.join(target, "cargo-home"),
        "CC_" + variable: cc,
        "CFLAGS_" + variable: " ".join(cflags),
        "AR_" + variable: ar,
    })
    return argv, env


# llvm-nm --format=posix: "file[member]: name type [value size]", or
# "file: name type ..." for a file that is not an archive.
NM_LINE = re.compile(r"^(?P<file>.*?)(?:\[(?P<member>[^\]]*)\])?: "
                     r"(?P<name>\S+) (?P<type>\S)(?: .*)?$")


def parse_nm(text):
    """(member, name, type) of each line of llvm-nm -A --format=posix."""
    symbols = []
    for line in text.splitlines():
        match = NM_LINE.match(line)
        if match:
            symbols.append((match.group("member") or match.group("file"),
                            match.group("name"), match.group("type")))
    return symbols


def defined_global(kind):
    """Whether an llvm-nm type letter is a global definition (upper case
    is global; U is a reference)."""
    return kind.isupper() and kind != "U"


def rename_table(symbols):
    """{old: new} for every global the SQLite member(s) of an archive
    define (|symbols| from parse_nm). Stops when the rename cannot be
    complete and exact: a SQLite global without the sqlite3 prefix, or a
    sqlite3 name defined by another member."""
    members = {member for member, name, kind in symbols
               if name == SQLITE_MARK and defined_global(kind)}
    if not members:
        raise DataCoreError("no member defines %s: no bundled SQLite in the "
                            "archive" % SQLITE_MARK)
    table = {}
    for member, name, kind in symbols:
        if not defined_global(kind):
            continue
        if member in members:
            if not name.startswith(SQLITE):
                raise DataCoreError(
                    "the SQLite member %s defines %s, which does not start "
                    "with %s: the rename would not be complete" % (
                        member, name, SQLITE))
            table[name] = PREFIX + name
        elif name.startswith(SQLITE):
            raise DataCoreError(
                "%s is defined by %s, outside the SQLite member: the rename "
                "would not be exact" % (name, member))
    return table


def linked(kind):
    """Whether a symbol of this llvm-nm type takes part in linking: a
    global definition or a reference (w, v: weak), not a file-local name."""
    return kind.isupper() or kind in "wv"


def check_renamed(symbols, table):
    """Fails unless the renamed archive (|symbols|) neither defines nor
    references a name that starts with sqlite3 and defines every new name
    of |table|."""
    left = sorted({name for _, name, kind in symbols
                   if linked(kind) and name.startswith(SQLITE)})
    if left:
        raise DataCoreError("the renamed archive still has %s" %
                            ", ".join(left))
    defined = {name for _, name, kind in symbols if defined_global(kind)}
    missing = sorted(set(table.values()) - defined)
    if missing:
        raise DataCoreError("the renamed archive does not define %s" %
                            ", ".join(missing))


COMMENT = re.compile(r"//[^\n]*|/\*.*?\*/", re.S)
DECLARATION = re.compile(r"\b(phi_core_\w+)\s*\(")


def interface_names(text):
    """The functions the header |text| declares, in order: every
    phi_core_* name followed by "(" outside the comments (the header
    declares functions only, and calls nothing)."""
    names = []
    for name in DECLARATION.findall(COMMENT.sub(" ", text)):
        if name not in names:
            names.append(name)
    return names


def missing_interface(symbols, names):
    """The |names| that |symbols| (a library's static table) do not
    define."""
    defined = {name for _, name, kind in symbols if kind not in "Uw"}
    return [name for name in names if name not in defined]


def header_names(lock):
    with open(os.path.join(lock["source"], "include", "phi_core.h")) as f:
        return interface_names(f.read())


def include_dir(lock):
    """The directory of phi_core.h, for the files that include it."""
    return os.path.join(lock["source"], "include")


def sqlite_version(header):
    """SQLITE_VERSION of the SQLite header at |header|."""
    with open(header) as f:
        match = re.search(r'^#define SQLITE_VERSION\s+"([^"]+)"', f.read(),
                          re.M)
    if not match:
        raise DataCoreError("%s defines no SQLITE_VERSION" % header)
    return match.group(1)


def bundled_sqlite_version(lock):
    return sqlite_version(os.path.join(lock["vendor"], SQLITE_HEADER))


def nm(llvm_nm, path, *flags):
    result = subprocess.run(
        [llvm_nm, "-A", "--format=posix", *flags,
         path], capture_output=True, text=True)
    if result.returncode:
        raise DataCoreError("llvm-nm %s failed: %s" % (path, result.stderr))
    return parse_nm(result.stdout)


def build(lock, arch, out, cc, cflags, llvm):
    """Builds the data core for |arch| and returns the path of the renamed
    archive under |out| (out/<arch> of the checkout). |llvm| holds the
    paths of llvm-ar, llvm-nm and llvm-objcopy (ar, nm, objcopy)."""
    rust = rust_tools(lock, arch)
    target = target_dir(lock)
    os.makedirs(target, exist_ok=True)
    argv, extra = cargo_invocation(lock, arch, rust, target, cc, cflags,
                                   llvm.ar)
    env = dict(os.environ)
    env.update(extra)
    result = subprocess.run(argv, env=env)
    if result.returncode:
        raise DataCoreError("cargo failed (%d): %s" % (result.returncode,
                                                       " ".join(argv)))
    built = os.path.join(target, TRIPLES[arch], "release", ARCHIVE)
    directory = os.path.join(out, "datacore")
    renamed = os.path.join(directory, ARCHIVE)
    stamp = renamed + ".from"

    def identity():
        try:
            state = os.stat(built)
        except OSError as error:
            raise DataCoreError("cargo left no archive at %s: %s" % (built,
                                                                     error))
        return "%s %d %d %s %s" % (built, state.st_mtime_ns, state.st_size,
                                   llvm.nm, llvm.objcopy)

    source_id = identity()
    try:
        with open(stamp) as f:
            if f.read() == source_id and os.path.exists(renamed):
                return renamed
    except OSError:
        pass
    os.makedirs(directory, exist_ok=True)
    # The rename reads a private copy: another checkout's cargo may rewrite
    # the shared archive once cargo's lock is released.
    copy = renamed + ".from-cargo"
    shutil.copyfile(built, copy)
    if identity() != source_id:
        raise DataCoreError("%s changed while it was copied (another "
                            "checkout's build); run again" % built)
    table = rename_table(nm(llvm.nm, copy, "--defined-only",
                            "--extern-only"))
    table_path = os.path.join(directory, "redefine-syms.txt")
    with open(table_path, "w") as f:
        f.writelines("%s %s\n" % pair for pair in sorted(table.items()))
    partial = renamed + ".partial"
    result = subprocess.run(
        [llvm.objcopy,
         "--redefine-syms=" + table_path, copy, partial],
        capture_output=True, text=True)
    if result.returncode:
        raise DataCoreError("llvm-objcopy failed: %s" % result.stderr)
    check_renamed(nm(llvm.nm, partial), table)
    os.replace(partial, renamed)
    os.remove(copy)
    with open(stamp, "w") as f:
        f.write(source_id)
    return renamed
