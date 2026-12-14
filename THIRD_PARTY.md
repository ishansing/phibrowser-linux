# Third-party material

What this repository contains, or fetches when it builds, that is not covered by its own [LICENSE](LICENSE).

## Fetched or checked out, not part of this tree

| What | Where | Licence |
|---|---|---|
| [phibrowser-client-core](https://github.com/phibrowser/phibrowser-client-core), the code the Linux and Windows clients share | the submodule `phi-client-core/` | Apache License 2.0 (its `LICENSE`). It bundles SQLite (public domain, `third_party/sqlite/README.phi.md`) and BoringSSL's crypto library (ISC and Apache licences, `third_party/boringssl/src/LICENSE`). |
| [phi-data-core](https://github.com/phibrowser/phi-data-core), the data core | fetched at the revision `datacore.lock` pins, into `out/datacore-src/`; linked into the library | Apache License 2.0, with a `NOTICE` (its `LICENSE` and `NOTICE`). The Rust crates it depends on are listed in its `Cargo.lock` and fetched with it; their own licences apply to the built library. At the revision pinned when this was written, `cargo vendor` takes 104 crates: most under MIT or Apache-2.0 (as a choice or one of them), 18 under the Unicode License v3 (`Unicode-3.0`), 3 under BSD-3-Clause, and four more that offer MIT among other choices. |
| The npm packages of the page | installed into `ui/node_modules/` by `npm ci` from `ui/package-lock.json` | Only `react`, `react-dom` and `scheduler` (MIT) are built into the page the library embeds; every other package is a tool of the build and the checks. When this was written, the lock file listed 401 packages: 329 MIT, 21 Apache-2.0, 14 ISC, 13 MPL-2.0, 9 BSD-2-Clause, 3 BSD-3-Clause, 3 MIT-0, 3 BlueOak-1.0.0, 2 CC0-1.0, one each under CC-BY-4.0 (`caniuse-lite`, data) and 0BSD, and two under the Python licences (Python-2.0 and PSF-2.0). Each package carries its own licence file. |
| googletest | not in this tree: the unit tests compile it from the system's `libgtest-dev` (or the directory `PHI_GTEST_SRC` names) | BSD-3-Clause (its `LICENSE`, installed with it) |
| The Phi Browser framework | the prebuilt kit `tools/fetch-framework.py` unpacks into `out/framework-<arch>/` | Phi's own Chromium-based build, distributed as a binary and not covered by this repository's licence. Chromium's components and their licences are listed by the browser itself at `chrome://credits`. |

## In this tree

**Other companies' marks.** `ui/src/shared/assets/agents/` holds images of the marks of AI agent tools (among
them OpenAI, Claude, GitHub Copilot, Cursor, Grok, Qwen Code, OpenCode and CodeBuddy), copied from the Phi Browser
Mac client; [its README](ui/src/shared/assets/agents/README.md) says which and where from. The pages show them
where they name one of these tools: beside an agent that drives the browser and in the developer settings. The marks are trademarks of
their owners; their use here names the tool and implies no endorsement.

The Grok, GitHub Copilot, OpenCode, Qwen Code and CodeBuddy marks among them are the Mac client's renderings of
MIT-licensed monochrome icon sets, [simple-icons](https://github.com/simple-icons/simple-icons) and
[lobehub icons-static-svg](https://github.com/lobehub/lobe-icons) (the Mac client's commit `3d8de8ac`, which made
seven marks that way; the other two, Deep Code and Gemini CLI, are not in this tree; it names no source for the
Antigravity mark). The MIT licences of those sets cover the drawings; the marks remain trademarks of their owners as
above.

**A commercial font.** `ui/src/onboarding/assets/IvyPrestoDisplay-SemiBoldItalic.otf` is the typeface Ivy Presto
Display SemiBold Italic, a commercial font, used by the onboarding page only. It is the same file as the one in
the Phi Browser clients for macOS and Windows. It is not covered by this repository's licence, and this repository
carries no licence for it: its use outside Phi Browser needs a licence from its owner.

**The emoji catalog.** `client/emoji_catalog.generated.h` and `ui/src/app/emoji-catalog.generated.ts` list the
emoji, their order, groups and English names as Unicode's `emoji-test.txt` gives them, through the Mac client's
catalog (`tools/gen-emoji-catalog.py` says how they are made). That data is under the
[Unicode License v3](https://www.unicode.org/license.txt) (`Unicode-3.0`), Copyright Unicode, Inc.

**The Space icons.** The paths of `ui/src/app/phi-icons.generated.ts` come from the Mac client's icon picker
(`tools/gen-phi-icons.py`), whose picture icons are [Heroicons](https://github.com/tailwindlabs/heroicons) v2
mini (the Mac client's `Sources/UserInterface/Common/IconPicker/README.md`), MIT licence, Copyright Tailwind Labs,
Inc.

**From the Phi Browser clients for macOS and Windows.** Some material is taken from Phi's other clients, which
are published under the same licence: the onboarding's images (through the Windows client; `ui/src/onboarding/assets/README.md`), the default icon of Phi's own pages (`ui/src/app/assets/`, from the Mac client), the agent images above,
and `tools/phi-browser-skill/`, the Windows client's skill for AI agents with the changes `LINUX-CHANGES.md`
lists.
