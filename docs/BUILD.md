# Building Phi Browser for Linux

This is the way from a new machine to a running browser built from this repository. The commands are written for
Ubuntu 24.04; on another distribution, install the same tools with its package manager.

What you build is the client library, `libphi_client.so`. The browser around it, the Phi Browser framework, is
prebuilt: you download it as a kit and start its `chrome` with your library. The README says what such a build is
and is not ("A build you make yourself").

This guide builds natively: x64 (x86_64) on an x64 machine, arm64 (aarch64) on an arm64 machine. Below, `<arch>`
stands for `x64` or `arm64`; every tool takes the machine's own architecture when `--arch` is not given.

## 1. Install the tools

```
sudo apt install build-essential clang lld llvm git python3 libgtest-dev
```

- **clang** (`clang++`) compiles the client; **lld** and **llvm** give the linker `ld.lld` and `llvm-ar`,
  `llvm-nm` and `llvm-objcopy`. The build looks for each tool on `PATH` under its plain name, else under the
  highest versioned name (`ld.lld-18`, `llvm-ar-18`). Other places: see "Where the build finds its tools" below.
- **build-essential** gives the C library's and the C++ standard library's development files, `readelf` (the build
  checks the library with it) and `cc`, which Rust uses to link the data core's build scripts. The library links
  the build machine's own C++ standard library.
- **libgtest-dev** is needed only for the unit tests (section 6).
- **Python 3** runs the build scripts; they use its standard library only.

**Node.js 24 or newer** builds the client's page. Ubuntu 24.04's own `nodejs` package is older (18), so install a
current one from [nodejs.org](https://nodejs.org/en/download) and check:

```
node --version
```

**Rust** builds the data core, at the exact version `datacore.lock` names as `toolchain` (1.96.0 at the time of
writing). Install [rustup](https://rustup.rs), then that toolchain:

```
rustup toolchain install 1.96.0 --profile minimal
```

The build calls that toolchain's `cargo` and `rustc` by path (`$RUSTUP_HOME`, else `~/.rustup`); a `cargo` and
`rustc` on `PATH` are taken only when that `rustc` is the same version. The build installs nothing itself.

## 2. Get the source

```
git clone --recurse-submodules https://github.com/phibrowser/phibrowser-linux.git
cd phibrowser-linux
```

In a clone made without `--recurse-submodules`, run `git submodule update --init phi-client-core`: the build
stops with that command when the submodule is missing.

## 3. Fetch the framework

```
python3 tools/fetch-framework.py
```

It downloads the framework kit that `framework.lock` names (`release`: the repository
[phibrowser/phibrowser-framework](https://github.com/phibrowser/phibrowser-framework), the tag, and per
architecture the file's name and SHA-256), checks the file's SHA-256 and every file of the kit against the kit's
own `SHA256SUMS`, checks that the kit is for this architecture and these interface versions, and unpacks it into
`out/framework-<arch>/`. The kit holds the browser (`chrome` and its files), the interface headers the client
compiles against (`include/`) and `phi-framework.json`, which names its framework commit, its Chromium version and
its interface versions.

When `framework.lock` names no published kit for your architecture yet, the tool says so and stops. A kit you
already have on disk is taken with `--tarball`:

```
python3 tools/fetch-framework.py --tarball phi-browser-framework-linux-<arch>.tar.gz
```

When the lock pins no SHA-256 for that architecture, `--tarball` also needs `--no-verify-sha256`: you vouch for the
file yourself. Where the lock pins one, the file is always checked.

## 4. Build

```
python3 build-client.py
```

The library is `out/<arch>/libphi_client.so`. The build:

- installs the page's packages once (`npm ci` in `ui/`, when `ui/node_modules` is missing) and builds the page
  (`npm run build`), which the library embeds;
- compiles the shared core (`phi-client-core/`) and the client against the kit's headers and links them with the
  data core;
- checks the library (its exports, the system libraries it needs, the symbols it imports, recorded in
  `client/imports.txt` and `client/imports-arm64.txt`) and loads it once in a small test program.

**What the first build downloads.** Besides the page's npm packages: the data core's source, fetched with `git`
from the repository `datacore.lock` names at the revision it pins (`out/datacore-src/<revision>`), and the Rust
crates it depends on (`cargo vendor --locked`, beside it). The build checks the digests the lock records for the
data core's files, then builds the data core with cargo offline. Its build directory is shared by every clone
on the machine: `${XDG_CACHE_HOME:-~/.cache}/phi-linux-client/datacore/`. Later builds download nothing and
recompile only what changed.

How long the steps took in one run: see the table at the end.

The build compares the kit with `framework.lock`. A kit of another framework commit builds with a warning
(`--strict-lock` makes it an error); a kit of other interface versions is refused.

### The channels

`build-client.py --channel` takes one of three values:

- `opensource`: a build without sign-in. The browser always runs as a guest and keeps its data on this machine;
  it does not sync and sends no usage statistics or crash reports. This is what a clone builds by default: the
  default for a build against the framework kit, which is what this guide does.
- `canary`: the development build of the Phi team. It signs in against Phi's staging service and accepts the
  switches our tests use (`--skip-onboarding`, and `--phi-auth-test-origin`, which takes a loopback address
  only). It is the default for a build against a checkout of the framework's source (see "What needs the
  framework's source").
- `release`: the build we distribute. It signs in against the production service and leaves the test switches
  out.

The default channel builds into `out/<arch>/`, another one into `out/<arch>-<channel>/` (for example
`out/<arch>-release/`).

## 5. Start the browser

```
out/framework-<arch>/chrome --phi-client="$PWD/out/<arch>/libphi_client.so" --user-data-dir="$PWD/out/profile"
```

- The framework loads the library `--phi-client=` names, else `libphi_client.so` beside
  `chrome`. `python3 build-client.py --install out/framework-<arch>` copies it there instead; then the switch is
  not needed.
- Give the browser a user data directory of its own (`--user-data-dir=`), so that a development build never
  touches the data of another Chromium-based browser or of an installed Phi Browser.
- If `chrome` does not start, see "Troubleshooting".

## 6. Run the unit tests

```
python3 build-client.py --test
```

It builds the client's unit tests (`client/test/`) for the machine's architecture with googletest and runs them,
then the shared core's own tests. googletest comes from `libgtest-dev` (`/usr/src/googletest/googletest`), or from
the googletest source directory `PHI_GTEST_SRC` names. `python3 build-client.py --sanitize` runs the same unit
tests under AddressSanitizer and UndefinedBehaviorSanitizer, building in `out/<arch>-sanitize/`.

The page has its own tests: `npm --prefix ui test`. [`DEVELOPMENT.md`](DEVELOPMENT.md) lists the other checks.

## Where the build finds its tools

| Tool | Where it is looked for |
|---|---|
| `clang++` | `PATH` |
| `ld.lld`, `llvm-ar`, `llvm-nm`, `llvm-objcopy` | the directory `PHI_LLVM_BIN` names (all four must be there); else the linker from `PHI_LLD` (a path); else `PATH`, the plain name or else the highest `-<N>` name |
| googletest (`--test`, `--sanitize`) | `PHI_GTEST_SRC`, else `/usr/src/googletest/googletest` |
| `cargo`, `rustc` | `$RUSTUP_HOME/toolchains/<toolchain>-<host triple>/bin` (default `~/.rustup`), else `PATH` when that `rustc` is the lock's version |
| `npm`, `node` | `PATH` |
| the data core's source and crates | the export file `PHI_DATACORE_EXPORT` names, else `out/datacore-src/` (fetched there once) |
| the data core's build directory | `${XDG_CACHE_HOME:-~/.cache}/phi-linux-client/datacore/` |

The export file is for a machine that builds without a network: a JSON file
`{"revision", "source", "vendor", "cargo_config"}` with absolute paths to the data core's source at the lock's
revision, its vendored crates and a cargo configuration that replaces crates.io by them. With one, nothing is
fetched.

## What needs the framework's source

A few modes check the client against the framework's source tree, which is not published: `--check-shell`,
`--tidy` and `--stamp-build`, the packaging tools such as `tools/make_package.py`, and `tools/verify.py`. Without
that tree they stop with one line that says so. `--check-fast` and `--check` take clang-format and clang-tidy from
it: without it they leave those two out, each named in one line, and run every other part; `--check` then ends
with a line saying that the check was partial. [`DEVELOPMENT.md`](DEVELOPMENT.md) says which checks you can run
without it.

## Troubleshooting

**A tool is missing.** The build stops at the first missing tool and names it, with the package to install:

| The build says | Do |
|---|---|
| `no clang++ on PATH` | `sudo apt install clang` |
| `no ld.lld on PATH (apt install lld llvm), and neither PHI_LLVM_BIN nor PHI_LLD is set` (or `llvm-ar`, `llvm-nm`, `llvm-objcopy`) | `sudo apt install lld llvm`, or point `PHI_LLVM_BIN` at a directory that holds all four |
| `no npm on PATH (ui/ needs Node 24)` | install Node.js 24 or newer (section 1) |
| `no Rust 1.96.0: the data core needs it with the target of the library (rustup toolchain install ...)` | run the `rustup` command it prints |
| `no googletest sources at /usr/src/googletest/googletest (apt install libgtest-dev, or set PHI_GTEST_SRC ...)` | `sudo apt install libgtest-dev` |
| `no framework: ... run tools/fetch-framework.py (or pass --framework DIR)` | section 3 |
| `phi-client-core is not checked out; run: git submodule update --init phi-client-core` | that command |

**`chrome` says it cannot find a library.** List what it lacks, as the install script does, and install those
libraries with your package manager:

```
ldd out/framework-<arch>/chrome | grep 'not found'
```

**`chrome` does not start because it has no sandbox.** Ubuntu 24.04 and later let a program use unprivileged
user namespaces, which Chromium's sandbox needs, only when an AppArmor profile allows it: the restriction is on
when `/proc/sys/kernel/apparmor_restrict_unprivileged_userns` reads `1` and AppArmor is in force. The installed
Phi Browser gets such a profile from its install script; a kit you unpacked yourself has none. Give it one, written
like Ubuntu's own `/etc/apparmor.d/chrome` and the profile the install script writes, for the `chrome` of your
clone (run this in the clone; its path must not contain spaces):

```
sudo tee /etc/apparmor.d/phi-browser-dev >/dev/null <<EOF
abi <abi/4.0>,
include <tunables/global>

profile phi-browser-dev $PWD/out/framework-*/chrome flags=(unconfined) {
  userns,
}
EOF
sudo apparmor_parser -r /etc/apparmor.d/phi-browser-dev
```

The profile allows everything, as Ubuntu's own profile for Chrome does: any program that runs as a user who can
write into `out/framework-*/` can put a `chrome` there and get the same permission. To remove it again:
`sudo apparmor_parser -R /etc/apparmor.d/phi-browser-dev`, then `sudo rm /etc/apparmor.d/phi-browser-dev`.
The other way is the distribution's own setting, for the whole machine: `sudo sysctl
kernel.apparmor_restrict_unprivileged_userns=0`. Do not start the browser with `--no-sandbox`.

## Timings of one run

One run on a shared x64 build machine (Ubuntu 24.04, other builds running beside it), with the
page's packages and the data core's source and crates already on disk, so without the downloads:

| Step | Time |
|---|---|
| `tools/fetch-framework.py --tarball` (a kit of a development build, 287 MB) | 4 s |
| `build-client.py`, first build (the data core from scratch, the page, the client) | 2 min 20 s |
| `build-client.py` again, nothing changed | 3 s |
| `build-client.py --test` (the unit tests and the core's tests) | 7 min |
| `npm --prefix ui test` | 8 s |

The downloads come on top: the kit (about 290 MB for x64), the page's packages and the data core's source and
crates.
