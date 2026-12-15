#!/usr/bin/env python3
# Copyright 2026 Phinomenon Inc.
# Licensed under the Apache License, Version 2.0; see the LICENSE file.
"""Tests of datacore_build.py. Run: python3 tools/datacore_build_test.py
"""

import hashlib
import json
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
import unittest.mock
import types

TOOLS_DIR = os.path.dirname(os.path.abspath(__file__))
sys.dont_write_bytecode = True
sys.path.insert(0, TOOLS_DIR)
import datacore_build  # noqa: E402

REVISION = "a64c90f90df64c6053f85198d798d7c2d887cb91"


def write_text(path, text):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w") as f:
        f.write(text)
    return hashlib.sha256(text.encode()).hexdigest()


def git(repo, *args):
    return subprocess.run(
        ["git", "-C", repo, "-c", "user.name=test",
         "-c", "user.email=test@example.com"] + list(args),
        check=True, capture_output=True, text=True).stdout.strip()


FAKE_RUST_CARGO = """#!/bin/sh
# Records "vendor" and "build"; vendor fills its last argument.
case "$1" in
  vendor) echo vendor >> "$FAKE_LOG"
          for last; do :; done
          mkdir -p "$last/libsqlite3-sys" ;;
  *) echo build >> "$FAKE_LOG"
     case " $* " in *" --offline "*) ;; *) exit 9 ;; esac
     while [ "$1" != "--target-dir" ]; do shift; done
     mkdir -p "$2/x86_64-unknown-linux-gnu/release"
     echo archive > "$2/x86_64-unknown-linux-gnu/release/libphi_ffi.a" ;;
esac
"""


class LockFixture(unittest.TestCase):
    """A data core lock, an export of its revision and, for a fetch, a
    local bare repository holding it."""

    def setUp(self):
        self.root = tempfile.mkdtemp(prefix="datacore_build_test.")
        self.addCleanup(shutil.rmtree, self.root)
        self.repo = os.path.join(self.root, "w", "client")
        os.makedirs(self.repo)
        self.source = os.path.join(self.root, "src")
        self.vendor = os.path.join(self.root, "vendor")
        os.makedirs(self.vendor)
        self.config = os.path.join(self.root, "cargo.toml")
        write_text(self.config, "[net]\noffline = true\n")
        digests = {}
        for name in datacore_build.DIGESTED:
            digests[name] = write_text(os.path.join(self.source, name),
                                       "contents of %s\n" % name)
        self.lock = {
            "kind": "git",
            "repository": "https://github.com/phibrowser/phi-data-core",
            "revision": REVISION,
            "toolchain": "1.96.0",
            "abi": "1.69",
            "data_schema": 13,
            "sha256": digests,
        }
        self.export = {"revision": REVISION, "source": self.source,
                       "vendor": self.vendor, "cargo_config": self.config}
        self.export_path = os.path.join(self.root, "export.json")
        self.environ = {"PHI_DATACORE_EXPORT": self.export_path,
                        "RUSTUP_HOME": os.path.join(self.root, "rustup"),
                        "FAKE_LOG": os.path.join(self.root, "log"),
                        "PATH": os.environ["PATH"]}
        patcher = unittest.mock.patch.dict(os.environ, self.environ,
                                           clear=True)
        patcher.start()
        self.addCleanup(patcher.stop)

    def lock_path(self):
        path = os.path.join(self.root, "datacore.lock")
        write_text(path, json.dumps(self.lock))
        write_text(self.export_path, json.dumps(self.export))
        return path

    def read(self):
        return datacore_build.read_lock(self.lock_path(), self.repo)

    # Without an export: the revision fetched from the repository.
    def bare_repository(self, contents=None):
        """A local bare repository holding one commit of the data core's
        digested files; returns (its path, the commit)."""
        work = tempfile.mkdtemp(prefix="dc-work.", dir=self.root)
        for name in datacore_build.DIGESTED:
            write_text(os.path.join(work, name), (contents or {}).get(
                name, "contents of %s\n" % name))
        write_text(os.path.join(work, "Cargo.toml"), "[workspace]\n")
        git(work, "init", "-q")
        git(work, "add", "-A")
        git(work, "commit", "-q", "-m", "data core")
        commit = git(work, "rev-parse", "HEAD")
        bare = work + ".git"
        subprocess.run(["git", "clone", "-q", "--bare", work, bare],
                       check=True)
        git(bare, "config", "uploadpack.allowReachableSHA1InWant", "true")
        return bare, commit

    def fake_rust(self):
        tools = os.path.join(self.root, "rustup", "toolchains",
                             "1.96.0-%s" % datacore_build.host_triple(),
                             "bin")
        for name, text in (("cargo", FAKE_RUST_CARGO),
                           ("rustc", "#!/bin/sh\necho rustc 1.96.0\n")):
            write_text(os.path.join(tools, name), text)
            os.chmod(os.path.join(tools, name), 0o755)

    def calls(self):
        try:
            with open(os.environ["FAKE_LOG"]) as f:
                return f.read().split()
        except FileNotFoundError:
            return []

    def fetched(self):
        del os.environ["PHI_DATACORE_EXPORT"]
        self.lock["repository"], self.lock["revision"] = \
            self.bare_repository()
        self.fake_rust()
        path = os.path.join(self.root, "datacore.lock")
        write_text(path, json.dumps(self.lock))
        return path


class LockTest(LockFixture):
    """read_lock: the pinned revision, resolved to a local source through
    an export file or a fetch, and the digests of its files."""

    def test_the_export_gives_source_vendor_and_configuration(self):
        lock = self.read()
        self.assertEqual((self.source, self.vendor, self.config),
                         (lock["source"], lock["vendor"],
                          lock["cargo_config"]))
        self.assertEqual((1, 69), datacore_build.abi(lock))

    def test_without_the_variable_the_export_beside_the_repository_is_used(
            self):
        del os.environ["PHI_DATACORE_EXPORT"]
        self.export_path = os.path.join(self.root, "w", "rust-offline",
                                        "export.json")
        self.assertEqual(self.source, self.read()["source"])

    def test_a_variable_naming_no_file_stops_the_build(self):
        path = self.lock_path()
        os.environ["PHI_DATACORE_EXPORT"] = os.path.join(self.root, "none")
        with self.assertRaisesRegex(datacore_build.DataCoreError,
                                    "PHI_DATACORE_EXPORT"):
            datacore_build.read_lock(path, self.repo)

    def test_an_export_of_another_revision_fails_and_fetches_nothing(self):
        self.export["revision"] = "1" * 40
        with unittest.mock.patch.object(datacore_build.subprocess,
                                        "run") as run, \
                self.assertRaisesRegex(datacore_build.DataCoreError,
                                       "1111111111.*" + REVISION):
            self.read()
        run.assert_not_called()

    def test_an_export_path_that_is_missing_or_relative_stops_the_build(self):
        for value in (os.path.join(self.root, "none"), "vendor"):
            with self.subTest(value):
                self.export["vendor"] = value
                with self.assertRaisesRegex(datacore_build.DataCoreError,
                                            "vendor"):
                    self.read()

    def test_a_changed_header_stops_the_build_naming_it(self):
        write_text(os.path.join(self.source, "include", "phi_core.h"),
                   "edited\n")
        with self.assertRaisesRegex(datacore_build.DataCoreError,
                                    r"sha256 of include/phi_core\.h differs"):
            self.read()

    def test_a_digest_the_lock_leaves_out_stops_the_build(self):
        del self.lock["sha256"]["Cargo.lock"]
        with self.assertRaisesRegex(datacore_build.DataCoreError,
                                    r"no sha256 of Cargo\.lock"):
            self.read()

    def test_a_missing_lock_stops_the_build(self):
        with self.assertRaisesRegex(datacore_build.DataCoreError,
                                    "cannot read"):
            datacore_build.read_lock(os.path.join(self.root, "none.lock"),
                                     self.repo)

    def test_another_kind_stops_the_build(self):
        self.lock["kind"] = "local-export"
        with self.assertRaisesRegex(datacore_build.DataCoreError,
                                    "kind 'local-export'"):
            self.read()

    def test_a_lock_without_a_repository_stops_the_build(self):
        del self.lock["repository"]
        with self.assertRaisesRegex(datacore_build.DataCoreError,
                                    "repository"):
            self.read()

    def test_a_short_revision_stops_the_build(self):
        self.lock["revision"] = "a64c90f"
        with self.assertRaisesRegex(datacore_build.DataCoreError,
                                    "revision"):
            self.read()

    def test_the_cargo_directory_is_named_by_revision_and_toolchain(self):
        lock = self.read()
        self.assertEqual(
            os.path.join("/cache", "phi-linux-client", "datacore",
                         "a64c90f90df6-1.96.0"),
            datacore_build.target_dir(lock, "/cache"))

    def test_without_an_export_the_revision_is_fetched_and_vendored(self):
        lock = datacore_build.read_lock(self.fetched(), self.repo)
        base = os.path.join(self.repo, "out", "datacore-src",
                            self.lock["revision"])
        self.assertEqual(base, lock["source"])
        self.assertEqual(base + "-vendor", lock["vendor"])
        self.assertTrue(os.path.isdir(lock["vendor"]))
        self.assertEqual(self.lock["revision"],
                         git(lock["source"], "rev-parse", "HEAD"))
        with open(lock["cargo_config"]) as f:
            config = f.read()
        self.assertIn('replace-with = "vendored-sources"', config)
        self.assertIn('directory = "%s"' % lock["vendor"], config)
        self.assertIn("offline = true", config)
        self.assertEqual(["vendor"], self.calls())

    def test_a_fetched_revision_is_reused(self):
        path = self.fetched()
        datacore_build.read_lock(path, self.repo)
        with unittest.mock.patch.object(datacore_build.subprocess,
                                        "run") as run:
            datacore_build.read_lock(path, self.repo)
        run.assert_not_called()
        self.assertEqual(["vendor"], self.calls())

    def test_a_fetched_tree_with_another_digest_fails(self):
        path = self.fetched()
        bare, commit = self.bare_repository(
            {"include/phi_core.h": "another header\n"})
        self.lock.update(repository=bare, revision=commit)
        write_text(path, json.dumps(self.lock))
        with self.assertRaisesRegex(datacore_build.DataCoreError,
                                    r"sha256 of include/phi_core\.h"):
            datacore_build.read_lock(path, self.repo)

    def test_the_fetched_core_is_built_offline(self):
        lock = datacore_build.read_lock(self.fetched(), self.repo)
        os.environ["XDG_CACHE_HOME"] = os.path.join(self.root, "cache")
        datacore_build.build(lock, "x64", os.path.join(self.repo, "out",
                                                         "x64"),
                             "cc", [], BuildTest.fake_llvm(self.root))
        self.assertEqual(["vendor", "build", "objcopy"], self.calls())
        argv, env = datacore_build.cargo_invocation(
            lock, "x64", datacore_build.rust_tools(lock), "/t", "cc", [],
            "ar")
        self.assertEqual(lock["cargo_config"],
                         argv[argv.index("--config") + 1])
        self.assertEqual("http://127.0.0.1:9", env["https_proxy"])


class LocalSourceTest(LockFixture):
    """local_source(): the resolved source for the tests, never fetched."""

    def test_the_export_is_the_source(self):
        self.assertEqual(self.source, datacore_build.local_source(
            self.lock_path(), self.repo))

    def test_a_fetched_revision_is_the_source(self):
        path = self.fetched()
        datacore_build.read_lock(path, self.repo)
        self.assertEqual(
            os.path.join(self.repo, "out", "datacore-src",
                         self.lock["revision"]),
            datacore_build.local_source(path, self.repo))

    def test_nothing_resolved_fails_naming_the_build_and_fetches_nothing(
            self):
        path = self.fetched()
        with self.assertRaisesRegex(datacore_build.DataCoreError,
                                    "python3 build-client.py"):
            datacore_build.local_source(path, self.repo)
        self.assertEqual([], self.calls())
        self.assertFalse(os.path.exists(os.path.join(self.repo, "out")))


class RustToolsTest(unittest.TestCase):
    """rust_tools(): the lock's toolchain by path, else on PATH."""

    LOCK = {"toolchain": "1.96.0"}

    def setUp(self):
        self.root = tempfile.mkdtemp(prefix="datacore_build_test.")
        self.addCleanup(shutil.rmtree, self.root)
        self.bin = os.path.join(self.root, "bin")
        patcher = unittest.mock.patch.dict(
            os.environ, {"RUSTUP_HOME": os.path.join(self.root, "rustup"),
                         "PATH": self.bin}, clear=True)
        patcher.start()
        self.addCleanup(patcher.stop)

    def tool(self, directory, name, text="#!/bin/sh\n"):
        write_text(os.path.join(directory, name), text)
        os.chmod(os.path.join(directory, name), 0o755)

    def test_the_toolchain_is_taken_by_path_for_the_host_triple(self):
        for machine, triple in (("x86_64", "x86_64-unknown-linux-gnu"),
                                ("aarch64", "aarch64-unknown-linux-gnu")):
            with self.subTest(machine), unittest.mock.patch.object(
                    datacore_build.platform, "machine",
                    return_value=machine):
                tools = os.path.join(self.root, "rustup", "toolchains",
                                     "1.96.0-" + triple, "bin")
                self.tool(tools, "cargo")
                self.tool(tools, "rustc")
                rust = datacore_build.rust_tools(self.LOCK)
                self.assertEqual(os.path.join(tools, "cargo"), rust.cargo)
                self.assertEqual(os.path.join(tools, "rustc"), rust.rustc)

    def test_a_rustc_on_path_of_the_locked_version_is_taken(self):
        self.tool(self.bin, "cargo")
        self.tool(self.bin, "rustc",
                  "#!/bin/sh\necho 'rustc 1.96.0 (aaaaaaaaa 2026-01-01)'\n")
        rust = datacore_build.rust_tools(self.LOCK)
        self.assertEqual(os.path.join(self.bin, "rustc"), rust.rustc)

    def test_another_rustc_fails_naming_the_install_command(self):
        self.tool(self.bin, "cargo")
        self.tool(self.bin, "rustc", "#!/bin/sh\necho 'rustc 1.80.0 (x)'\n")
        with unittest.mock.patch.object(datacore_build.platform, "machine",
                                        return_value="aarch64"), \
                self.assertRaisesRegex(
                    datacore_build.DataCoreError,
                    "rustup toolchain install 1.96.0 --target "
                    "aarch64-unknown-linux-gnu"):
            datacore_build.rust_tools(self.LOCK)

    def test_the_hint_names_the_librarys_target(self):
        self.tool(self.bin, "rustc", "#!/bin/sh\necho 'rustc 1.80.0 (x)'\n")
        with unittest.mock.patch.object(datacore_build.platform, "machine",
                                        return_value="x86_64"), \
                self.assertRaisesRegex(
                    datacore_build.DataCoreError,
                    "rustup toolchain install 1.96.0 --target "
                    "aarch64-unknown-linux-gnu"):
            datacore_build.rust_tools(self.LOCK, "arm64")


# llvm-nm -A --format=posix lines of an archive: a SQLite member, a Rust
# member that calls it and defines its own names.
NM = """\
/a/libphi_ffi.a[1234-sqlite3.o]: sqlite3_libversion T 0 10
/a/libphi_ffi.a[1234-sqlite3.o]: sqlite3_open_v2 T 10 20
/a/libphi_ffi.a[1234-sqlite3.o]: sqlite3_version R 0 7
/a/libphi_ffi.a[1234-sqlite3.o]: sqlite3_temp_directory B 0 8
/a/libphi_ffi.a[1234-sqlite3.o]: sqlite3Malloc t 30 40
/a/libphi_ffi.a[1234-sqlite3.o]: malloc U
/a/libphi_ffi.a[rusqlite.rcgu.o]: sqlite3_open_v2 U
/a/libphi_ffi.a[rusqlite.rcgu.o]: _ZN8rusqlite7sqlite34openE T 0 10
/a/libphi_ffi.a[rusqlite.rcgu.o]: phi_core_info_v1 T 0 10
/a/libphi_ffi.a[rusqlite.rcgu.o]: memcpy U
"""


class RenameTest(unittest.TestCase):
    """rename_table: the data core's SQLite gets names of its own."""

    def test_every_sqlite_global_is_renamed_and_nothing_else(self):
        self.assertEqual(
            {"sqlite3_libversion": "phidc_sqlite3_libversion",
             "sqlite3_open_v2": "phidc_sqlite3_open_v2",
             "sqlite3_version": "phidc_sqlite3_version",
             "sqlite3_temp_directory": "phidc_sqlite3_temp_directory"},
            datacore_build.rename_table(datacore_build.parse_nm(NM)))

    def test_a_sqlite_global_without_the_prefix_stops_the_build(self):
        text = NM + "/a/libphi_ffi.a[1234-sqlite3.o]: fts5_api T 0 1\n"
        with self.assertRaisesRegex(datacore_build.DataCoreError,
                                    "fts5_api"):
            datacore_build.rename_table(datacore_build.parse_nm(text))

    def test_a_sqlite_name_defined_elsewhere_stops_the_build(self):
        text = NM + "/a/libphi_ffi.a[other.o]: sqlite3_extra T 0 1\n"
        with self.assertRaisesRegex(datacore_build.DataCoreError,
                                    "sqlite3_extra.*other.o"):
            datacore_build.rename_table(datacore_build.parse_nm(text))

    def test_an_archive_without_sqlite_stops_the_build(self):
        text = "/a/libphi_ffi.a[x.o]: phi_core_info_v1 T 0 10\n"
        with self.assertRaisesRegex(datacore_build.DataCoreError,
                                    "no member defines sqlite3_libversion"):
            datacore_build.rename_table(datacore_build.parse_nm(text))

    def test_a_renamed_archive_with_a_sqlite_name_left_fails(self):
        renamed = ("/a/x.a[s.o]: phidc_sqlite3_open_v2 T 0 1\n"
                   "/a/x.a[r.o]: sqlite3_close U\n")
        with self.assertRaisesRegex(datacore_build.DataCoreError,
                                    "sqlite3_close"):
            datacore_build.check_renamed(datacore_build.parse_nm(renamed),
                                         {"sqlite3_open_v2": "x"})

    def test_a_weak_sqlite_reference_left_fails(self):
        renamed = ("/a/x.a[s.o]: phidc_sqlite3_open_v2 T 0 1\n"
                   "/a/x.a[r.o]: sqlite3_close w\n")
        with self.assertRaisesRegex(datacore_build.DataCoreError,
                                    "sqlite3_close"):
            datacore_build.check_renamed(datacore_build.parse_nm(renamed),
                                         {"sqlite3_open_v2":
                                          "phidc_sqlite3_open_v2"})

    def test_a_renamed_archive_short_of_a_definition_fails(self):
        renamed = "/a/x.a[s.o]: phidc_sqlite3_open_v2 T 0 1\n"
        with self.assertRaisesRegex(datacore_build.DataCoreError,
                                    "phidc_sqlite3_close"):
            datacore_build.check_renamed(
                datacore_build.parse_nm(renamed),
                {"sqlite3_libversion": "phidc_sqlite3_libversion",
             "sqlite3_open_v2": "phidc_sqlite3_open_v2",
                 "sqlite3_close": "phidc_sqlite3_close"})

    def test_a_complete_rename_passes(self):
        # A file-local name (static in sqlite3.c) takes no part in linking.
        renamed = ("/a/x.a[s.o]: phidc_sqlite3_open_v2 T 0 1\n"
                   "/a/x.a[s.o]: sqlite3VdbeExec t 0 1\n"
                   "/a/x.a[r.o]: phidc_sqlite3_open_v2 U\n"
                   "/a/x.a[r.o]: _ZN8rusqlite7sqlite34openE T 0 10\n")
        datacore_build.check_renamed(
            datacore_build.parse_nm(renamed),
            {"sqlite3_open_v2": "phidc_sqlite3_open_v2"})


class CargoTest(unittest.TestCase):
    """cargo_invocation: offline, locked, pinned, behind the proxy trap."""

    LOCK = {"source": "/w/src", "cargo_config": "/w/cargo.toml",
            "toolchain": "1.96.0"}

    def invocation(self, arch="x64"):
        return datacore_build.cargo_invocation(
            self.LOCK, arch, types.SimpleNamespace(cargo="/tc/bin/cargo",
                                                   rustc="/tc/bin/rustc"),
            "/cache/dc", "/usr/bin/clang",
            ["--target=aarch64-linux-gnu" if arch == "arm64"
             else "--target=x86_64-linux-gnu"], "/llvm/llvm-ar")

    def test_the_command_is_offline_locked_and_configured(self):
        argv, _ = self.invocation()
        self.assertEqual("/tc/bin/cargo", argv[0])
        for flag in ("--offline", "--locked", "--release"):
            self.assertIn(flag, argv)
        self.assertEqual("/w/cargo.toml", argv[argv.index("--config") + 1])
        self.assertEqual("/w/src/Cargo.toml",
                         argv[argv.index("--manifest-path") + 1])
        self.assertEqual("phi-ffi", argv[argv.index("-p") + 1])
        self.assertEqual("16", argv[argv.index("-j") + 1])
        self.assertEqual("x86_64-unknown-linux-gnu",
                         argv[argv.index("--target") + 1])
        self.assertEqual("/cache/dc", argv[argv.index("--target-dir") + 1])

    def test_every_proxy_points_at_the_trap(self):
        _, env = self.invocation()
        for name in ("http_proxy", "https_proxy", "all_proxy", "HTTP_PROXY",
                     "HTTPS_PROXY", "ALL_PROXY"):
            self.assertEqual("http://127.0.0.1:9", env[name])

    def test_the_toolchain_is_called_by_path(self):
        _, env = self.invocation()
        self.assertEqual("/tc/bin/rustc", env["RUSTC"])
        self.assertEqual("/cache/dc/cargo-home", env["CARGO_HOME"])

    def test_the_arm64_c_code_gets_the_clients_compiler_and_target(self):
        argv, env = self.invocation("arm64")
        self.assertEqual("aarch64-unknown-linux-gnu",
                         argv[argv.index("--target") + 1])
        self.assertEqual("/usr/bin/clang",
                         env["CC_aarch64_unknown_linux_gnu"])
        self.assertEqual("--target=aarch64-linux-gnu",
                         env["CFLAGS_aarch64_unknown_linux_gnu"])
        self.assertEqual("/llvm/llvm-ar", env["AR_aarch64_unknown_linux_gnu"])


HEADER = """\
uint32_t phi_core_abi_version(void);
// phi_core_old_v1 is gone; see phi_core_info_v1(PhiBuffer*).
uint32_t phi_core_merge_v1(const uint8_t* local, size_t local_len,
                           PhiBuffer* out);
void phi_core_buffer_free_v1(PhiBuffer* buffer);
"""


class InterfaceTest(unittest.TestCase):
    """The C interface the library must carry, from the pinned header."""

    def test_the_names_are_the_declared_functions(self):
        self.assertEqual(
            ["phi_core_abi_version", "phi_core_merge_v1",
             "phi_core_buffer_free_v1"],
            datacore_build.interface_names(HEADER))

    def test_a_return_type_on_its_own_line_is_read(self):
        self.assertEqual(
            ["phi_core_poll_v1"],
            datacore_build.interface_names(
                "uint32_t\nphi_core_poll_v1(uint64_t handle);\n"
                "/* phi_core_gone_v1(void) */\n"))

    def test_a_library_without_one_name_is_short_of_it(self):
        symbols = datacore_build.parse_nm(
            "/o/libphi_client.so: phi_core_abi_version t 0 1\n"
            "/o/libphi_client.so: phi_core_merge_v1 t 0 1\n"
            "/o/libphi_client.so: phi_core_buffer_free_v1 U\n")
        self.assertEqual(["phi_core_buffer_free_v1"],
                         datacore_build.missing_interface(
                             symbols, datacore_build.interface_names(HEADER)))

    def test_a_library_with_every_name_is_short_of_none(self):
        symbols = datacore_build.parse_nm("".join(
            "/o/libphi_client.so: %s t 0 1\n" % name
            for name in datacore_build.interface_names(HEADER)))
        self.assertEqual([], datacore_build.missing_interface(
            symbols, datacore_build.interface_names(HEADER)))


FAKE_CARGO = """#!/bin/sh
# Records its call; FAKE_CARGO=fail fails, =none builds nothing.
echo cargo >> "$FAKE_LOG"
case "$FAKE_CARGO" in fail) exit 3 ;; none) exit 0 ;; esac
while [ "$1" != "--target-dir" ]; do shift; done
mkdir -p "$2/x86_64-unknown-linux-gnu/release"
[ -e "$2/x86_64-unknown-linux-gnu/release/libphi_ffi.a" ] ||
  echo archive > "$2/x86_64-unknown-linux-gnu/release/libphi_ffi.a"
"""
FAKE_NM = """#!/bin/sh
# The table's input for the cargo archive, the renamed names otherwise.
for last; do :; done
case "$last" in
  */release/libphi_ffi.a*|*.from-cargo)
    echo "$last[s.o]: sqlite3_libversion T 0 1" ;;
  *) echo "$last[s.o]: phidc_sqlite3_libversion T 0 1" ;;
esac
"""
FAKE_OBJCOPY = """#!/bin/sh
# --redefine-syms=TABLE INPUT OUTPUT
echo objcopy >> "$FAKE_LOG"
cp "$2" "$3"
"""


class BuildTest(unittest.TestCase):
    """build(): cargo, the rename and its reuse, with stand-in tools."""

    @staticmethod
    def fake_llvm(root):
        """Stand-ins for llvm-nm and llvm-objcopy, in the namespace build()
        takes (llvm-ar is only handed to cargo)."""
        llvm = os.path.join(root, "llvm")
        for name, text in (("llvm-nm", FAKE_NM),
                           ("llvm-objcopy", FAKE_OBJCOPY)):
            write_text(os.path.join(llvm, name), text)
            os.chmod(os.path.join(llvm, name), 0o755)
        return types.SimpleNamespace(
            ar=os.path.join(llvm, "llvm-ar"),
            nm=os.path.join(llvm, "llvm-nm"),
            objcopy=os.path.join(llvm, "llvm-objcopy"))

    def setUp(self):
        self.root = tempfile.mkdtemp(prefix="datacore_build_test.")
        self.addCleanup(shutil.rmtree, self.root)
        tools = os.path.join(self.root, "rustup", "toolchains",
                             "1.96.0-" + datacore_build.host_triple(), "bin")
        for name, text in (("cargo", FAKE_CARGO), ("rustc", "#!/bin/sh\n")):
            write_text(os.path.join(tools, name), text)
            os.chmod(os.path.join(tools, name), 0o755)
        self.llvm = self.fake_llvm(self.root)
        self.log = os.path.join(self.root, "log")
        self.environ = {"RUSTUP_HOME": os.path.join(self.root, "rustup"),
                        "XDG_CACHE_HOME": os.path.join(self.root, "cache"),
                        "FAKE_LOG": self.log, "FAKE_CARGO": "ok"}
        patcher = unittest.mock.patch.dict(os.environ, self.environ)
        patcher.start()
        self.addCleanup(patcher.stop)
        self.lock = {"source": "/src", "cargo_config": "/cfg.toml",
                     "revision": REVISION, "toolchain": "1.96.0"}
        self.out = os.path.join(self.root, "out", "x64")

    def build(self):
        return datacore_build.build(self.lock, "x64", self.out, "cc", [],
                                    self.llvm)

    def calls(self):
        with open(self.log) as f:
            return f.read().split()

    def test_the_renamed_archive_is_written_into_out(self):
        self.assertEqual(os.path.join(self.out, "datacore", "libphi_ffi.a"),
                         self.build())
        self.assertEqual(["cargo", "objcopy"], self.calls())

    def test_an_unchanged_archive_is_not_renamed_again(self):
        self.build()
        self.build()
        self.assertEqual(["cargo", "objcopy", "cargo"], self.calls())

    def test_a_rebuilt_archive_is_renamed_again(self):
        self.build()
        built = os.path.join(datacore_build.target_dir(self.lock),
                             "x86_64-unknown-linux-gnu", "release",
                             "libphi_ffi.a")
        with open(built, "w") as f:
            f.write("a rebuilt archive\n")
        self.build()
        self.assertEqual(["cargo", "objcopy", "cargo", "objcopy"],
                         self.calls())

    def test_a_missing_toolchain_stops_the_build(self):
        shutil.rmtree(os.path.join(self.root, "rustup"))
        os.environ["PATH"] = os.path.join(self.root, "empty")
        with self.assertRaisesRegex(datacore_build.DataCoreError,
                                    "no Rust 1.96.0.*rustup toolchain install "
                                    "1.96.0.*installs nothing"):
            self.build()

    def test_a_failed_cargo_stops_the_build(self):
        os.environ["FAKE_CARGO"] = "fail"
        with self.assertRaisesRegex(datacore_build.DataCoreError,
                                    r"cargo failed \(3\)"):
            self.build()

    def test_a_cargo_that_leaves_no_archive_stops_the_build(self):
        os.environ["FAKE_CARGO"] = "none"
        with self.assertRaisesRegex(datacore_build.DataCoreError,
                                    "no archive"):
            self.build()


class SqliteVersionTest(unittest.TestCase):
    def test_the_version_is_read_from_the_header(self):
        with tempfile.NamedTemporaryFile("w", suffix=".h") as header:
            header.write('#define SQLITE_VERSION        "3.9.1"\n'
                         '#define SQLITE_VERSION_NUMBER 3009001\n')
            header.flush()
            self.assertEqual("3.9.1",
                             datacore_build.sqlite_version(header.name))


if __name__ == "__main__":
    unittest.main()
