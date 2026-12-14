# Text catalogs

The texts a page shows are not written in its code. The code names a key;
the English text lives here, in JSON. Translations taken from the Mac
client and a language setting come later: `setLanguage()` of
`ui/src/shared/i18n/` is the one entry they will use.

## Rules

1. **Catalogs**: `i18n/en/<area>.json`, one flat JSON object, key -> English
   text. One file per area (a page, the client), so that parallel work does
   not edit the same file. A key lives in exactly one PAGE catalog. It may
   ALSO be in `client.json` when the client's C++ shows the same sentence (the
   same Mac key shown by a page and by a client dialog, such as
   `settings.spaces.deleteConfirmation.title`); the two English texts must
   then be identical, and a page still never imports `client.json`. The
   files are ASCII: write any other character as `\uXXXX` (`\u00a9` for the
   copyright sign).
2. **Keys**: the Mac client's key where Mac has the same sentence (its
   `Resources/Localizable.xcstrings`; translations are taken by key), and
   then the English text is Mac's, character for character. A text only
   Linux has gets a key that starts with `linux.`. A key is
   `word.word[.word...]`: letters and digits, each part starting with a
   letter. A product name ("Phi") is not a text to translate and stays a
   constant in the code.
3. **Placeholders**: positional, `{0}`, `{1}`, ... counted from 0 without a
   gap (Mac's `%1$@` is `{0}`, `%2$@` is `{1}`; a plain `%@` or `%d` takes
   the next position). No named `{version}`, no `%@`.
4. **Plurals**: two keys, `<base>.one` and `<base>.other`, never one without
   the other. The count is not inserted by itself: a text that shows it
   takes it as an argument.
5. **Notes**: where a text needs its source or its meaning stated (the Mac
   file and line, what each placeholder is, when it is shown), write it in
   `i18n/notes/<area>.json`, key -> note. Optional per key.

## A page's texts

Each page directory has one `i18n.ts` that imports its catalogs and exports
the lookup of `ui/src/shared/i18n/`:

```ts
import about from '../../../i18n/en/about.json';
import { makeI18n } from '../shared/i18n';

export const { t, tn, tParts } = makeI18n(about);
```

- `t(key, ...args)`: the text with each `{n}` filled (a number is written
  with `String`).
- `tn(base, count, ...args)`: the `.one` or `.other` text by the plural
  rules of the current language.
- `tParts(key, args)`: the pieces of the text with `args[n]` at each `{n}`,
  for a sentence with elements inside (a link): render the pieces in order.
- `formatCount(count)`: the count with a thousands separator. Pass its
  result as the argument where Mac writes the count with
  `String.localizedStringWithFormat`, not where Mac uses `String(format:)`
  (`tn` still takes the number as its plural count).

The key is typed on the imported JSON: a key the catalog lacks fails
`npm run typecheck`.

To add a text: add the key and its English to the area's catalog (and a
note when the text needs one), and use it through `t`. To convert a page:
add its `i18n.ts`, move its texts here, and add its directory to
`i18nDirs` in `ui/eslint.config.js`.

## The client's texts (C++)

The texts the client's C++ puts on the screen (menus, dialogs) live in
`i18n/en/client.json`, by the same rules. `build-client.py` builds every
`i18n/<language>/client.json` into the library and into the unit tests as
a sorted table (`tools/gen-i18n-catalog.py` writes it next to the page's
`resources.cc`; `client/i18n_catalog.h`): nothing is read from disk or
parsed at run time. The code reads them through `client/i18n.h`, namespace
`phi_client::i18n`:

```cpp
#include "client/i18n.h"

dialog.title =
    i18n::Tf("settings.spaces.deleteConfirmation.title", {space->name});
ok.label = i18n::T("localData.compatibilityAlert.dismissButton");
```

- `T(key)`: the text in the current language; a key the language lacks
  gives English, a key English lacks gives the key itself.
- `Tf(key, {args...})`: each `{n}` filled with `args[n]`; a position
  without an argument becomes empty.
- `Tn(base, count, {args...})`: the `.one` or `.other` text by the current
  language's plural rule, filled like `Tf`; a text that shows the count
  gets it as an argument.

The texts are UTF-8 and live in static storage for the life of the
process; every function may be called on any thread. `SetLanguage(tag)`
is the one entry a language setting will call (`"en"` at start; a tag
without a catalog means English).

To add a text: add the key and its English to `i18n/en/client.json` (and a
note to `i18n/notes/client.json` when it needs one), and call
`i18n::T("<key>")`, `i18n::Tf` or `i18n::Tn` with the key written as a
string literal, so that the check can see it. A page never imports
`client.json`: its texts are in its own area's catalog.

## What the checks refuse

- ESLint (`npm run lint`), in the directories listed in `i18nDirs` of
  `ui/eslint.config.js` (test files aside): JSX text with a letter, and a
  string or template literal with a letter shown as a JSX child or given
  to `aria-label`, `title`, `placeholder` or `alt`, directly or as an
  operand of `??`, `||`, `&&` or `? :`.
- `tools/check_i18n.py` (the `i18n` item of `build-client.py
  --check-fast`), naming file and key: a catalog that is not a flat object
  of strings or not ASCII; a key not of the form above or in two page catalogs (or in `client.json` and a
  page catalog with two different texts);
  placeholders that are not `{0}`, `{1}`, ... without a gap, any other
  text in braces (`{version}`, `{}`), or a Mac format (`%@`, `%d`, `%lld`, `%1$@`); a `.one` without its
  `.other` or the other way round; a key that no non-test file under
  `ui/src/` holds as a string literal (a plural pair: its base); a note for
  a key its catalog lacks; no catalog at all.
- The same check for the client's catalog: a key of `client.json` that no
  non-test `.cc` or `.h` under `client/` holds as a string literal (a
  plural pair: its base); a string literal given directly as the key of
  `i18n::T(`, `i18n::Tf(` or `i18n::Tn(` in any file under `client/`
  (tests included) that `client.json` lacks (for `Tn`: its `.one` or its
  `.other`); a file under `ui/src/` that imports `client.json`. A key
  that is not a literal (a variable, a call written without `i18n::`) is
  not seen by the check.
- The header the client's texts were once written in (`client/ui_strings.h`) is
  refused: the file, an include of it and a use of `ui_strings::` under
  `client/` (tests included), naming file and line.
