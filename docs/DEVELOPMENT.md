# Working on the Linux client

How the repository is laid out, what its tools check, and what they expect of new code. To build and run the
client first, read [`BUILD.md`](BUILD.md).

## Layout

| Path | What |
|---|---|
| `build-client.py` | Builds `libphi_client.so` (the shared core, `client/`, `datacore/` and the embedded page), checks it and loads it once in a test program; `--test` and `--sanitize` run the unit tests. `python3 build-client.py --help` lists every mode. |
| `client/` | The client's C++ sources: the delegate the framework creates, the shell controller, the store and the rest of the model. `client/test/` holds its googletest unit tests, `client/load_test/` the program that loads the built library, `client/seed_tool/` a test tool that seeds Spaces into a user data directory. |
| `datacore/` | The host side of the data core that any desktop client could share: the message codec, the runtime adapter and the read model. Its rule is in [`datacore/README.md`](../datacore/README.md). |
| `ui/` | The shell page: React, TypeScript, Vite (see [`ui/README.md`](../ui/README.md)). |
| `protocol/` | The JSON protocol between the client and the page: [`protocol/README.md`](../protocol/README.md) describes it, `protocol/fixtures/` holds samples that the client's and the page's tests both read. |
| `i18n/` | The text catalogs: English texts by key; the rules are in [`i18n/README.md`](../i18n/README.md). |
| `phi-client-core/` | The code the Linux and Windows clients share, as a git submodule ([phibrowser-client-core](https://github.com/phibrowser/phibrowser-client-core)). Its sources are compiled by `build-client.py` with the client's flags; `tools/core_build.py` reads the source lists and flags from the core's own `build/build.py`. Never edited here: a change to it is made in that repository and the submodule is moved. |
| `framework.lock` | The framework the client is built against: the prebuilt kit of each architecture (repository, tag, file name and SHA-256) and the two interface versions the client is built for. |
| `datacore.lock` | The data core the library links: its repository, the revision, the Rust toolchain, the interface and schema versions, and the SHA-256 of the files the client reads from it. |
| `client/imports.txt`, `client/imports-arm64.txt` | The recorded undefined dynamic symbols of the x64 and the arm64 library; see "Library checks". |
| `tools/` | The build's helpers and their tests (`tools/<name>_test.py`), the framework kit fetcher, and the packaging tools (below). |
| `.clang-format`, `.clang-tidy`, `.editorconfig` | C++ style and the clang-tidy checks. `.clang-format` and `.clang-tidy` are byte for byte the core's: change the core's copy, then copy it here. |

## Checks you can run

A plain clone builds against the prebuilt framework kit ([`BUILD.md`](BUILD.md)); the framework's source tree is
not published. The last column says what each check does without it.

| Command | What it checks | In a plain clone |
|---|---|---|
| `python3 build-client.py` | The build itself, with the library checks and the load test (below). | Runs. |
| `python3 build-client.py --test` | The client's unit tests and the shared core's own tests. The unit tests run as googletest shards side by side (`PHI_TEST_SHARDS=<n>` sets how many; 1 runs them in one process). | Runs; needs googletest (`BUILD.md`, section 6). |
| `python3 build-client.py --test --filter '<pattern>'` | Only the unit tests the googletest pattern matches, for a red-green loop; the whole set belongs to the final check. Builds like `--test`, and `--sanitize` and `--channel` take it too; write `--filter=<pattern>` when the pattern starts with `-`. The shared core's own tests do not run. Prints `filtered run: <n> of <m> tests (not a record)`, fails when no test matches, and `--check` and `--check-fast` refuse it. A whole run refuses a `GTEST_FILTER` left in the environment. | Runs; needs googletest. |
| `python3 build-client.py --sanitize` | The unit tests under AddressSanitizer and UndefinedBehaviorSanitizer. | Runs; needs googletest. |
| `python3 build-client.py --check-fast` | What the pre-commit hook checks, building nothing: clang-format, ASCII, the text catalogs, the data core's includes, that `.clang-format` and `.clang-tidy` equal the shared core's, and the page's types, ESLint, Stylelint and Prettier check. | Runs everything but clang-format, which is the framework's; one line says it was left out. |
| `python3 build-client.py --check` | The check before review: `--check-fast`, then the cheap steps (shellcheck, the quick `tools/*_test.py` and `datacore/tools/*_test.py`), the x64 library, then the long steps: the unit tests, the sanitized unit tests, clang-tidy, the slow tool tests and the page tests with coverage. A long step is not run again when a clean run with the same inputs is recorded (see below). | Runs everything but clang-format and clang-tidy, one line each, and ends with a line saying the check was partial. Needs shellcheck and googletest. |
| `python3 build-client.py --tidy`, `--check-shell` | clang-tidy alone; the shell page in the framework's browser build. | Refused: they need the framework's source. |
| `npm --prefix ui run check` | The page: types, ESLint, Stylelint, the Prettier check and the page tests. | Runs. |
| `npm --prefix ui run test:coverage` | The page tests with coverage: the files under `ui/src/bridge/`, the page's half of the protocol, must stay at 90% of lines and 85% of branches. | Runs. |
| `python3 tools/check_ascii.py client` | Every tracked text file is ASCII (but for third-party and generated files). | Runs. |
| `python3 tools/check_i18n.py` | The text catalogs follow `i18n/README.md`. | Runs. |
| `python3 tools/check_datacore_includes.py` | `datacore/` includes nothing of the client or of a platform. | Runs. |
| `python3 tools/<name>_test.py` | The tests of one tool. | Runs. The cases that run `tools/make_package.py` or `tools/verify.py`, which need the framework's source, and those of the framework's commit hook skip, each with its reason. |
| `python3 tools/check_sh_test.py` | The shellcheck step (`tools/check_sh.py`). | Needs shellcheck: on `PATH` (`apt install shellcheck`) or named by `PHI_SHELLCHECK`; without it, it fails. |
| `python3 datacore/tools/gen_host_codec_test.py` | The data core's message codec generator. | Needs the data core's source: run `python3 build-client.py` once first (it fetches it), or name an export file with `PHI_DATACORE_EXPORT`. |

### What `--check` does not run again

Each step of `--check` prints one line: `ran`, or `unchanged since a clean run`; the same lines, after the commit
checked out, are appended to `out/check-record.txt`. The unit tests (also sanitized), the page tests and the tool
tests that take long (`SLOW_TOOL_TESTS` in `build-client.py`) have a key: a SHA-256 over the files under the step's
input roots as the working tree has them (tracked, and untracked but not ignored; an uncommitted edit counts), the
versions of the tools it uses, its command line, the values of the environment variables it reads and facts such
as the channel and the framework's commit. A `PHI_` variable counts when one of the step's input files names it
(in code or in a comment); one that no input names is no input, whatever is set. After a clean run the key is
recorded in `$PHI_CHECK_CACHE`, else `${XDG_CACHE_HOME:-~/.cache}/phi-linux-client/check`, shared by every checkout;
a step whose key is recorded does not run again. A failed or interrupted run records nothing, and neither does a
run during which an input changed.
The other steps run every time: they take a few seconds, the library build is incremental, and clang-tidy leaves
out by itself each unit of which nothing it reads changed.

- The roots of each step are in `build-client.py` (`UNIT_TEST_ROOTS`, `PAGE_TEST_ROOTS` with what the page's
  files import from elsewhere, `SLOW_TOOL_TESTS`). A step that starts to read something new needs a new root, or
  a change there passes unseen; when in doubt, a root goes in.
- System headers and libraries count through the compiler's version text, as for clang-tidy.
- `PHI_CHECK_ALL=1` runs every step and clang-tidy on every unit (`PHI_TIDY_ALL=1`); a step recorded clean that
  fails then loses its record, named in one line. Run it before a release.

Format changed C++ lines with `clang-format` and the repository's `.clang-format` before you send them; in a plain
clone `--check-fast` does not check them.

## The data core

The library and the unit tests link the data core: the C interface (`phi_core.h`) of
[phi-data-core](https://github.com/phibrowser/phi-data-core), built from the Rust source that `datacore.lock`
pins.

- `datacore.lock` names the data core's repository and revision, the Rust `toolchain`, the interface version
  `abi` (what `phi_core_info_v1` reports), the store's `data_schema`, and the SHA-256 of the source's `Cargo.lock`,
  `include/phi_core.h` and `include/phi_host.proto`. Every build that compiles the client reads it and stops,
  naming the file, when a digest differs: a new revision comes with a deliberate change of the lock.
- `tools/datacore_build.py` builds the crate `phi-ffi` for the library's architecture with the toolchain's
  `cargo` and `rustc` (by path, no rustup proxy), `--offline --locked`, with every proxy variable pointed at a port
  nothing listens on and `CARGO_HOME` inside its build directory. The source and the vendored crates come from
  an export file or from a fetch made once (`BUILD.md`, "Where the build finds its tools"); the build itself never
  fetches.
- The bundled SQLite is compiled by the same clang and target as the client's own C code. In the archive handed
  to the linker (`out/<arch>/datacore/libphi_ffi.a`) every global name of that copy is renamed to
  `phidc_sqlite3_*`, because the shared core bundles another SQLite under the plain names; the build fails when
  a `sqlite3` name is left.
- Every link names the system libraries before the archive, so that the archive's own copies of compiler
  helpers do not replace the system's for the client's code. After the link the build fails unless the library
  holds every function `phi_core.h` declares.
- Every object of the library, the unit tests and the seed tool is compiled with `-ffunction-sections
  -fdata-sections` and linked with `--gc-sections`: what nothing reaches is dropped. Each function `phi_core.h`
  declares is a root of the library's link (`-Wl,--undefined=`). A datum that only a tool reads out of the
  library (the channel and build markers) needs `__attribute__((used, retain))`: `used` alone keeps it from the
  compiler, not from the linker.

Before compiling, every build runs `datacore/tools/gen_host_codec.py` on the lock's `include/phi_host.proto`,
which writes C++ structs with `Encode` / `Decode<M>` for every message into `out/<mode>/gen-datacore/` (never
committed); for the unit tests it also writes the data core's reference cases as a table, after checking their
digest (`host_corpus_sha256`). The generated files are seen only by `client/store/data_core/*.cc` and the unit
tests named `client/test/datacore_*.cc` and `client/test/data_core_*.cc`.

## Library checks

Every build runs, after the link, `tools/check_library.py` and the load test. The library is built with `-fPIC
-fvisibility=hidden -fvisibility-inlines-hidden`, a version script (`client/exports.map`, `local: *`) and `-z
defs`: a library that contains the shared core would otherwise bind its references to Chromium's functions of the
same names (BoringSSL, `base::`) once loaded into the browser.

- exports: the defined dynamic symbols are exactly the four entry points the framework looks for:
  `PhiClientAbiVersion` and `PhiClientCreateDelegate` (`phi_framework_api.h`), `PhiClientLinuxShellAbiVersion` and
  `PhiClientBindLinuxShell` (`phi_linux_shell_api.h`).
- needed: the libraries the library needs (`DT_NEEDED`) are system libraries only.
- imports: every undefined dynamic symbol is recorded in `client/imports.txt` (x64) or `client/imports-arm64.txt`
  as `name kind [reason]`, kind `system`, `weak`, or `chromium` (it resolves in a Chromium object in the browser
  process; a reason is required), and the file names nothing the library no longer imports. A new import fails
  the build. `python3 tools/check_library.py out/x64/libphi_client.so --imports client/imports.txt
  --update-imports` rewrites the file (keeping kinds and reasons, adding `new`, dropping stale names), so that a
  reviewer sees the change as a diff; a `new` line fails until it is classified. A new import goes into both
  lists, each measured from its own library: every library build compares the two and fails on a name only one
  has, or on a different kind, apart from the names `ARCH_ONLY_IMPORTS` in `build-client.py` lists with their
  reason.
- load test: `client/load_test/phi_load_test_main.cc` loads the library with `RTLD_NOW | RTLD_LOCAL`, resolves
  the four entry points, checks both interface versions against the headers, creates the delegate, binds a
  recording host and drives a profile load, the page's hello and a close request.

The library and the unit tests link the build machine's own C++ standard library (`SYSTEM_STDLIB` in
`build-client.py`): the shared core needs floating-point `std::from_chars` and `std::to_chars`. So a library runs
where its glibc and libstdc++ versions are present. On an x64 host, `--arch arm64` cross-compiles against the
system's cross packages (`libstdc++-13-dev-arm64-cross`, `libc6-dev-arm64-cross`); the load test, which has to
run the library, is then skipped with one printed line.

## What the tools expect of new code

- `client/*.cc`, `client/session_restore/*.cc` and `client/store/data_core/*.cc` are the library's sources;
  `client/test/*.cc` are its googletest unit tests, which link every client source (`--test` fails when `client/`
  has sources and `client/test` has no test). Only `client/store/data_core/*.cc`,
  `datacore/runtime/phi_core_api.cc` and the unit tests named `client/test/data_core_*.cc` see `phi_core.h`.
- `datacore/codec/*.cc`, `datacore/runtime/*.cc`, `datacore/model/*.cc` and `datacore/sync/*.cc` are compiled
  apart from the client's sources, with the shared core's warnings, into the library and the unit tests
  (`datacore/runtime/fake_core_api.cc` into the tests only).
- `client/seed_tool/`: the test tool `phi_seed_spaces` (`--test` builds it into `out/<arch>/`). Its `*_main.cc`
  is the program; its other files are its logic, linked into the unit tests too.
- `client/exports.map`: the linker version script. The build fails unless the library exports exactly the four
  entry points above (`EXPORTS` in `tools/check_library.py`).
- `client/resources.h` declares `phi_client::FindEmbeddedResource`, which `tools/gen-resources.py` defines from
  the built page (`ui/dist`). The unit tests embed their own small page, `client/test/page/`, so they do not
  depend on the page build.
- `ui/src/bridge/`: the page's half of the protocol with the client (parsing and checking every message). ESLint
  lets only this directory use `chrome.*` and `window.phiShell`, and the coverage gate applies to it by this path.
- `ui/index.html`, `ui/src/`: the page (`npm run build` writes `ui/dist`); tests are
  `ui/src/**/*.test.{ts,tsx}`, set up by `ui/vitest.setup.ts`.
- `i18n/`: a page's words are not written in its code. The code names a key, the English text is in
  `i18n/en/<area>.json`, and each page reads it through its own `i18n.ts`. The client's C++ reads its texts the
  same way, by key through `client/i18n.h`, from `i18n/en/client.json`, which `tools/gen-i18n-catalog.py` builds
  into the library.
- Files directly under `client/` may include the shared core's `base/` headers and none of its other directories.
  A `base::` function that the core's Linux port does not define is defined in `client/base_port.cc`, with its
  test.

## Channels

A library is built for one of three channels (`build-client.py --channel`; [`BUILD.md`](BUILD.md), "The
channels", says what each does). A clone, which builds against the framework kit, builds `opensource` by
default: no sign-in, no sync, no usage statistics or crash reports. A build against a checkout of the
framework's source gets `canary` by default; `release` is the build we distribute. The library
carries its channel as a marker that `tools/library_channel.py` reads, and the packaging tools refuse a library
of the wrong channel.

## Packages

The tools that make what we publish are here too: `tools/make_package.py` (a package of the framework build and
the client library), `tools/release_layout.py` (the release's files), `tools/install.sh` (the install script and
updater), `tools/make_framework_kit.py` (the framework kit `tools/fetch-framework.py` fetches) and
`tools/upload_symbols.py` (the debug files of a release, for crash reports; it takes the Sentry organisation
and project from `SENTRY_ORG` and `SENTRY_PROJECT` in the environment and stops when either is not set). They
work on a build of the framework from its source, so they need that source.

A release library carries the build number: `python3 build-client.py --channel release --stamp-build N` (it also
needs the framework's source) compiles in the number N given for that package, and `tools/make_package.py
--build-number N` refuses a library stamped with another number. The number is given when a package is made; it
goes up by one for each numbered package and is not reset with a new version.
