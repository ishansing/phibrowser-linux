# Phi Browser for Linux

**A crafted front door to the internet.**

*Simple until asked for more, made for humans and whichever AI tools they use, and local first so data and privacy stay where they belong.*

Phi Browser for Linux is a Chromium-based browser. It is a clean everyday browser first, with the power tools one reach away. AI is welcome and never required: AI agents can work in it beside you.

> **Early access.** The Linux client is young. The core browser works, some features are still landing, and the macOS version is further along. If something feels off, please tell us.

For macOS, see [**phibrowser.com**](https://phibrowser.com). Like it? A star helps a lot.

<br>

## Install

To install the latest release of Phi Browser for Linux, run one line:

```
curl -fsSL https://phi.to/linux/install | bash
```

It works on Linux on x86_64 or aarch64 with glibc 2.38 or newer (for example Ubuntu 24.04).

`phi.to/linux/install` is a short address for the install script in this repository, [`tools/install.sh`](tools/install.sh). If you like to read a script before you run it, that is the file. The same command with the full address:

```
curl -fsSL https://raw.githubusercontent.com/phibrowser/phibrowser-linux/main/tools/install.sh | bash
```

The script downloads the latest release from the [Releases](../../releases) page, checks its SHA-256 and installs it into your home directory. It needs no root. On a system that restricts user namespaces with AppArmor (Ubuntu 24.04 and later) it asks before the one step that uses `sudo`. Start the browser with `phi-browser`; `phi-browser update` moves to the latest release and `phi-browser uninstall` removes it.

<br>

## Why Phi Browser

- **Simple.** It opens clean and fast. Nothing in your way.
- **Powerful when you ask.** Spaces, profiles, split views, tab groups, URL rules, shortcuts, incognito spaces. All there. None of it in your face.
- **AI is optional.** On or off, your call. It is a great browser either way.
- **Any AI is welcome.** Let the AI tools you already use drive Phi Browser for you.
- **No lock-in.** No ad business. No search business. We win only if you like the browser.
- **Open source.** Read it, build it, fix it.

<br>

## What this repository is

This is the source of the Phi Browser Linux client, published under Apache 2.0: `libphi_client.so`, the client library, and the shell page it serves, the browser's outer UI (the sidebar, the tabs, the Spaces, settings and the other pages of Phi's own).

We publish it for a fairly simple reason. A browser sees everything you do, and we would rather you could read the code that runs it than take our word for how it behaves. Developing in the open tends to produce better software too: bugs get found that we would have missed, and people who care about one detail more than we ever could come and fix it properly.

Not all of Phi Browser is here, and we would rather point at the line than let you discover it. The browser engine is our own Chromium build, the Phi Browser framework. We release it as a built binary that runs the client, and you need it to build and run this repository, but its source is not published. The server side stays with us as well. Phinomenon Inc. is a company rather than a foundation, and that shapes where the boundary sits. Section 1 of our [Terms of Use](https://phibrowser.com/terms/) sets out the same boundary in legal language.

### A build you make yourself

The Apache licence gives you the right to build this source, change it, and ship it. A build you make is your own browser. It is not the Phi Browser we distribute, and the two are not interchangeable.

A Phi Browser you build from this repository with the default settings does not sign in to a Phi account, does not reach Phi Cloud, and does not sync: it always runs as a guest and keeps its data on your machine. It is not installed by our install script and does not receive our updates: the Phi Browser we distribute is installed and updated by its install script (`tools/install.sh`), from the packages we publish. [`docs/BUILD.md`](docs/BUILD.md) says what `python3 build-client.py` builds by default.

Our [Terms of Use](https://phibrowser.com/terms/) and [Privacy Statement](https://phibrowser.com/privacy/) cover the application we distribute. They do not cover a build you made.

Do not present a build of your own as the application we distribute.

<br>

## Architecture

Phi Browser on Linux is a **framework + client** split. The Phi Browser framework is our Chromium build, shipped as a binary. `libphi_client.so` is the Linux client: the framework's `chrome` loads it at startup, from the path `--phi-client=<path>` names or else from beside `chrome`, and checks that it was built for the same interface versions. The client owns the browser's model (Spaces, tabs, windows, sessions, preferences) and drives the browser through the framework's interface (`phi_framework_api.h` and the Linux shell interface `phi_linux_shell_api.h`, both in the framework kit's `include/`). Its UI is a React and TypeScript page (`ui/`), which the client embeds and serves as `chrome://phi-shell/`; client and page talk through the JSON protocol described in [`protocol/README.md`](protocol/README.md).

The code the Linux and Windows clients share (the sync engine, the account's local store, SQLite and BoringSSL) is the submodule `phi-client-core/`, which is [phibrowser/phibrowser-client-core](https://github.com/phibrowser/phibrowser-client-core). The library also links the data core, [phibrowser/phi-data-core](https://github.com/phibrowser/phi-data-core), built from the Rust source that `datacore.lock` pins.

How the repository is laid out and what its tools check: [`docs/DEVELOPMENT.md`](docs/DEVELOPMENT.md).

<br>

## Build from source

The client builds without a Chromium checkout, against the prebuilt framework kit of the commit `framework.lock` names. It builds natively on x64 and on arm64 Linux.

### Requirements

- Linux on x86_64 or aarch64 with glibc 2.38 or newer (for example Ubuntu 24.04)
- clang, lld and the LLVM tools, git, Python 3
- Node.js 24 or newer
- Rust, at the version `datacore.lock` names

### Steps

```
git clone --recurse-submodules https://github.com/phibrowser/phibrowser-linux.git
cd phibrowser-linux
python3 tools/fetch-framework.py
python3 build-client.py
out/framework-x64/chrome --phi-client="$PWD/out/x64/libphi_client.so" --user-data-dir="$PWD/out/profile"
```

On arm64, read `arm64` for `x64`. [`docs/BUILD.md`](docs/BUILD.md) has the whole way from a new Ubuntu 24.04 machine: the packages to install, what the first build downloads, the unit tests, and what to do when the browser does not start.

<br>

## Contributing

Contributions are welcome: bug reports, feature requests, documentation, and pull requests. Being early, the Linux client has plenty of room for both polish and new ground. Found a bug or have an idea? Open an issue first. To contribute code, send a PR with a clear description of the change and the motivation behind it. A change to the code shared with the Windows client is a PR to [phibrowser-client-core](https://github.com/phibrowser/phibrowser-client-core), a change to the data core a PR to [phi-data-core](https://github.com/phibrowser/phi-data-core); once it is merged there, a commit here moves the submodule or `datacore.lock` to it.

### Getting in touch

- **Discord** for community chat, and for talking to the people who build Phi Browser in something close to real time: [discord.com/invite/aj7rumAMgC](https://discord.com/invite/aj7rumAMgC)
- **X** for development news as it happens: [@phibrowser](https://x.com/phibrowser)
- **Security issues: please tell us privately first, at [hi@phi.cc](mailto:hi@phi.cc).** Not in an issue, not in a PR, not on Discord. Give us the chance to fix it before it is public.

### Translations

The Linux client shows its texts in English for now. They live in [`i18n/`](i18n/), under the Mac client's keys wherever the Mac has the same sentence, so that the translations of the Phi product family can be taken by key. Those translations are made in [phibrowser/phi-i18n](https://github.com/phibrowser/phi-i18n), each string with context on where it appears and what it does. If you can read a JSON file, you can help there. Prefer a web UI over git? Our Weblate is live at [i18n.phibrowser.com](https://i18n.phibrowser.com): browse every string without an account, sign in to translate, with a shared glossary and context for each one.

<br>

## License

Apache License 2.0. See [LICENSE](LICENSE). The Phi Browser framework (our Chromium build) that runs the client is not covered by that licence; it is our proprietary build, redistributed to you as a binary. What this repository contains or uses that is not ours is listed in [THIRD_PARTY.md](THIRD_PARTY.md), and the Chromium engine's own components at `chrome://credits`.
