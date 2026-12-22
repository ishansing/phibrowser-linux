# Linux changes to the skill

This directory is the Windows client's skill at `phibrowser-win`
`origin/dev` `84bf7da` (see `SOURCE.json`), plus the hunks below and nothing
else. `tools/phi_skill_source_test.py` fails when a file differs from the
recorded source and is not named here.

## `scripts/lib/cdp.mjs`

- Import `homedir` from `node:os` (for the default config home).
- `CANDIDATE_DIRS` (source lines 33-46): `PHI_USER_DATA_DIR`, then
  `<config home>/phi-browser-canary`, then `<config home>/phi-browser`
  where the config home is `$CHROME_CONFIG_HOME`, else `$XDG_CONFIG_HOME`,
  else `~/.config` (framework `chrome/common/chrome_paths_linux.cc:80-90`).
  These are the names the package's `phi-browser` launcher passes
  (`tools/phi-browser.sh.in`); `<config home>/chromium`
  is the system Chromium's directory and is not looked at. No
  `LOCALAPPDATA` paths and no `C:\phi-fx-test`.
- `LAUNCH_EXE_CANDIDATES` (source lines 62-74): only `PHI_CLIENT_EXE`; the
  package has no fixed install path. Without it nothing is started.
- `NOT_FOUND_MESSAGE` (source lines 76-81): no pipe or `phi_client.exe` in
  the text; it says Phi is not running and how the skill could be told.
- `DENIED_MESSAGE` (source lines 84-88): names
  where the switches are on Linux (Settings, Advanced, "Developer mode"; then
  Developer, "Allow agents to control Phi (CDP)") instead of Windows's blocked
  agents list, and what a refusal means now that Phi asks first ("Agent
  access request": Deny, no answer, or no Phi window; a Deny stands until
  Phi restarts or the switch changes).
- The comments above those four blocks say "LINUX". The file's other
  comments (pipe, `phi_client.exe`) are kept as in the source.

Unchanged on purpose: the Unix socket connection (`net.connect({path})`
serves a socket path as it served a pipe name),
`agent-process.mjs` (works with procps here), `helpers.mjs` except the
hunks below, `runner.mjs` and the selftests.

## `scripts/lib/helpers.mjs`

- `readerArticle` (source comment above line 2023): a "LINUX" paragraph
  added to its comment: no accessibility path, `complete` has no effect,
  `htmlLength` counts code points, only the task's own pages
  (`unknown_target`), and the Distiller answer when the extension stays
  silent for 15 s (`rung` `distiller`, `pageCount`, no `coverage`;
  10 s per extraction, 40 s in all).
- `saveArticle` (source comment above line 4172): a "LINUX" paragraph
  added to its comment: which images are inlined, the
  limits, no field for a left-out image, 110 s, `complete` without effect.
- `deleteSpace` (source comment above line 6491): one "LINUX" sentence: an
  agent cannot delete a user's Space, the call answers `test_rig_only`
  while the user's switch is on.
- `updateUrlRule` (source lines 6552-6553): the settled read is
  "the id is gone OR the row with this id carries every field that was
  sent" (host trimmed, without trailing dots, lowercased; the path
  without its outer slashes and percent-decoded, blank or not a string as
  none; a field that is not a string is not compared). Windows gives a rule a new id on every
  write; Linux (`client/agent_url_rules.cc` `Update`) and Mac
  (`AgentSpaceRouter+Management.swift` `urlRuleUpdateEdits`) keep it, so the
  source's "id gone" alone waited the full 4 s and answered
  `settled:false`.
- `removeBookmark` (source comment above line 6730): one
  "LINUX" sentence: a folder is never removed, the call answers
  `test_rig_only` while the user's switch is on, empty or not; a single
  bookmark is removed. The helper's code is unchanged: a
  refusal throws at once (`phiSend`), and a removal's answer carries the
  `spaceId` its settled read lists.
- `listPinnedTabs` (source comment above line 6568): one
  "LINUX" sentence: as on Mac, pinned tabs belong to the scope the user
  chose (Space, Profile or App), the list is what the profile's current
  Space shows under it, each row with its `spaceId`. The
  source's "per-profile" is kept.
No other helper is changed.

## `SKILL.md`

- One section, "On Linux", added at the top, right after the title. No
  other line is changed outside it but those of "Reading an article"
  named below and the one "LINUX" sentence of the user's
  browser rules (below). Its first "served" and its "not
  served" bullets name areas, not verbs; the bullet of the
  user's browser (below) names the helpers, because their
  Linux limits are per helper. Served are finding Phi and connecting, an agent task with a hidden
  Browser of its own (`agentSpace.create`), its pages over CDP with
  screenshots, its JavaScript dialogs, and its entry in the Space strip (while Spaces are on)
  that the user can open to watch, and giving control to the user and
  taking it back (the pill's buttons, `agentSpace.handoff`,
  `agentSpace.takeover`, the ownership event; at a handoff the user sees
  the card "The agent needs you" in the host Phi window, and a
  window that already shows your Space has no card, only the pill saying
  "Agent paused"), and the agent's cursor and input effects over a watched Space
  (`agentSpace.cursor`, `agentSpace.effect`), and asking the user with
  `notifyUser` (`notification.show`, the card in the
  sidebar of every Phi window without the hide button and the Pop up /
  Mute menu, the `notification.response` event). The exact verbs are left
  to `references/verbs.md`. A change that serves one of the "not served"
  areas edits that bullet. Its refusal bullet says that Phi asks first and
  what a 403 then means; its last sentence says that
  `references/install.md` starts with the Linux install. Its default-directory sentence names
  `phi-browser-canary` and `phi-browser` and the launcher, and says to
  set `PHI_USER_DATA_DIR` for a Phi started with its own data directory.
  Its last bullet says that Phi echoes the agent pid on
  `/phi-agent`, so a foreground round is not taken for an orphan. A bullet
  after the "Served today" one says what
  `screenshotBrowser()` (`agentSpace.captureWindow`) holds on Linux: the
  whole window only while the user watches the agent's Space, else the
  agent's page on the ground colour; no overlay; `outPath` refused.
- A bullet "Served while the user allows agents to operate their
  Spaces": the switch and
  its refusal; the Space reads; `openSpaceTab`, `activateSpace`;
  `createSpace`, `updateSpace`;
  `createProfile`, one creation at a time and answered once the profile
  is listed, `renameProfile` of any profile; the four URL rule
  helpers; the bookmark helpers, `index` ignored, `removeBookmark`
  for a single bookmark; the four pinned tab
  helpers, `index` ignored, by the user's pinned tab scope; the
  `{space}` option of the tab group and split view helpers, a group closed
  with its tabs, two panes; the `{space}` option of
  the download helpers, no file opened or deleted;
  and that `references/management.md` has the Linux notes.
- A bullet "The user context, `enterContext({kind:'user'})`":
  served while
  the switch is on, else `user_space_operations_disabled`; an open Space
  binds to the user's selected tab; a Space with no window gets one that
  is not shown; entering an agent context leaves it; CDP sees only the
  named Spaces' tabs, a verb carrying a user Space with an open window
  names it (reads included; `listSpaces`, `userFocus`, `activateSpace`
  and an `openSpaceTab` that opens the window do not), a name
  lasts until Phi exits and counts only while the switch is on, an unnamed
  Space's tab gives `-1` from `resolveTabIds` and `unknown_target` from the
  two dialog commands, Incognito never.
- The "Not served yet" bullet names only what is not
  served: shadow windows; deleting a Space or a bookmark folder (`test_rig_only`)
  or a profile (no verb);
  credentials; the transcript.
- The user's browser rules, after the source's `deleteSpace` /
  `removeBookmark` DESTRUCTIVE bullet: one "LINUX"
  sentence: an agent can do neither, both answer `test_rig_only`; a
  single bookmark is removed.
- "Reading an article": the ladder sentence says there is no
  accessibility path on Linux (no PDF) and that only the task's own pages
  are read (`unknown_target`); the `rung` sentence says never
  `accessibility`; one paragraph added after it on the Distiller answer
  when the extension stays silent; the `saveArticle`
  sentence says which images are inlined on Linux. "The same text the user
  sees when they press Ctrl+Alt+R" is kept:
  Linux has that chord (`client/shortcut_table.cc`).

## `references/observation.md`

- `saveArticle` (source lines 121-130): one sentence on
  which images Linux inlines, the limits (3 MB and 10 s
  each, 24 MB together), no field for a left-out image and 110 s;
  `{complete: true}` has no effect on Linux.

## `references/management.md`

- `deleteSpace` bullet (source lines 47-50): one sentence:
  on Linux it is always refused (`test_rig_only` while the switch is on).
  A second sentence after the source's
  `removeBookmark` one: on Linux a folder is refused the
  same way, empty or not, and a single bookmark is removed.
- `createSpace` / `updateSpace` bullet (source lines 35-46):
  a "LINUX" sentence: a catalog name counts only in its own case, as on Mac
  (`PhiIconCatalog.icon(named:)` is an exact lookup).
- URL rules bullet (source lines 53-59): a parenthesis that the
  ids are regenerated on Windows, while on Linux, as on Mac, a rule keeps
  its id until it is deleted (the core's `LocalStore::ApplyUrlRuleEdits`
  finds a row by its id).
- The switch paragraph (source lines 105-110): off by default on
  Linux too, where its row shows only after "Developer mode" and "Allow
  agents to control Phi (CDP)"; which helpers it refuses on Linux
  (the Space reads and changes, the URL rule ones, the bookmark ones, the
  profile and pinned tab ones, the `{space}` path of tab groups and
  split view, the `{space}` path of downloads).
- Tab groups and split view (after the source's last bullet of that
  section): a "LINUX" paragraph: integer `tabId`s from
  `listSpaceTabs` with `{space}`; two panes (`wider_split_not_supported`);
  `closeTabGroup` closes the group and its tabs in the user's window
  (Windows refuses it); a change to a tab the user took
  back fails `invalid_payload` (`create_failed` for a new group or split).
- The data model (source lines 19-23): a "LINUX"
  paragraph after it: as on Mac, pinned tabs belong to the pinned tab
  scope the user chose (Space, Profile, App; Mac
  `LocalStore+PinnedTabScope.swift:9-22`); what `listPinnedTabs` lists,
  that `updatePinnedTab` / `removePinnedTab` take only a record of the
  current scope (`unknown_pinned_tab`). The source's "per-profile" is kept.
- Profiles bullet (source lines 51-52): a "LINUX"
  paragraph: one creation at a time, answered once the profile is listed;
  ASCII trimming and case; `invalid_or_duplicate_name`,
  `unknown_profile`; no verb to delete a profile (`unknown_verb`).
- `openSpaceTab` bullet: a "LINUX" paragraph: no session to
  restore (Phi quits with its last window); with only an Incognito window
  open, a background open's new Phi window does not take the keyboard but
  is not placed behind.
- The `test_rig_only` paragraph: a "LINUX" sentence: among
  the user-Space operations, on Linux it answers deleting a Space and removing a bookmark folder;
  deleting a URL rule works, as on Mac.
- "Working in a user Space": one "LINUX" paragraph after
  its first: the user context is served while the switch is on, what was
  checked on Linux, that CDP sees only the named Spaces' tabs, and that
  the other page helpers in a user Space are not checked on Linux yet.

## `references/install.md`

- One section, "On Linux", added right after the title: the
  install from Settings (Developer mode, "Allow agents to control Phi (CDP)",
  "Add skill to..."), the same link by hand, Node >= 22, the question
  Phi asks while the switches are off and what a 403 means,
  and `PHI_USER_DATA_DIR` for a Phi with its own data directory.
  Developer mode is under Settings, Advanced.
  The Windows sections below it are unchanged.

## `references/verbs.md`

- Regenerated from the Linux registry (`client/agent_verbs.cc`) by
  `tools/gen_agent_verbs_md.py`, which replaces the Windows generator
  `tools/gen-verbs-md.py`. `tools/gen_agent_verbs_md_test.py` fails when the
  committed file is not the generator's output.
- Its verb table has a column for the payload key a row needs
  (`agentSpace.ping` has two rows, with and without `taskId`), and lists the
  task verbs `agentSpace.list`, `agentSpace.create`, `agentSpace.complete`.
- It lists the verbs an ordinary round uses:
  `agentSpace.getOwnership`, `agentSpace.setState`, `agentSpace.log`,
  `agentSpace.markError`, `agentSpace.readUserMessages`,
  `agentSpace.openTab`, `agentSpace.panelSize`.
- It lists `agentSpace.listProfiles`.
- It lists the two JavaScript-dialog verbs the skill calls on every attach:
  `agentSpace.getJavaScriptDialogState`,
  `agentSpace.handleJavaScriptDialog`.
- It lists `agentSpace.cursor` and `agentSpace.effect`.
- It lists `agentSpace.handoff` and `agentSpace.takeover`, and its wire
  section shows the pushed `agentSpace.ownershipChanged` event in both
  protocols, as the Windows generator does (`tools/gen-verbs-md.py:324`,
  `:336`), with an ASCII "..." for its ellipsis.
- It lists `agentSpace.resolveTabIds` and `agentSpace.app.info`.
- It lists the seven tab group verbs on the agent's own task:
  `agentSpace.tabGroups.list`, `create`, `update`, `addTabs`,
  `removeTabs`, `ungroup`, `close`; with `spaceId` they act on a user
  Space's window while the switch is on (the registry's rows
  are unchanged).
- It lists the six download verbs on the agent's own task:
  `agentSpace.downloads.list`, `get`, `pause`, `resume`, `cancel`,
  `remove`; with `spaceId` they act on a user Space's window while the
  switch is on (the registry's rows are unchanged).
- It lists the five split view verbs on the agent's own task:
  `agentSpace.splitView.list`, `create`, `update`, `swap`, `remove`,
  for splits of two panes; `create` with three or four tabs is refused
  with the reason `wider_split_not_supported`.
- It lists `agentSpace.captureWindow` on the agent's own task.
- It lists `agentSpace.readerArticle` and `agentSpace.readerDocument`
  on the agent's own task. What the skill's text says about
  them on Linux is in the `SKILL.md` and `helpers.mjs` hunks above.
- It lists the four URL rule verbs on the user's Spaces, refused while
  "Allow agents to operate your Spaces" is off:
  `agentSpace.urlRules.list`, `add`, `update`, `delete`.
- It lists six bookmark verbs on the user's Spaces, refused while
  "Allow agents to operate your Spaces" is off:
  `agentSpace.bookmarks.list`, `add`, `addFolder`, `update`, `move`, and
  `remove` (a single bookmark; a folder answers `test_rig_only`).
- It lists the four pinned tab verbs, refused while "Allow agents to
  operate your Spaces" is off: `agentSpace.pinnedTabs.list`,
  `add`, `update`, `remove`; under the table a line says that `add`
  ignores `index` (the generator's `LINUX_NOTES`).
- It lists `notification.show`, and its wire section names the pushed
  `notification.response` event.
- It lists `agentSpace.spaces.list`, `agentSpace.spaces.listTabs` and
  `agentSpace.spaces.focus`, the reads of the user's own Spaces, refused
  while "Allow agents to operate your Spaces" is off.
- It lists `agentSpace.spaces.openTab` and `agentSpace.spaces.activate`,
  in the user's Spaces behind "Allow agents to operate your Spaces".
- It lists `agentSpace.spaces.create`, `agentSpace.spaces.update` and
  `agentSpace.spaces.delete`: the first two work while the
  user's "Allow agents to operate your Spaces" is on; delete is always
  refused with `test_rig_only`.
- It lists `agentSpace.profiles.create` and `agentSpace.profiles.rename`,
  behind "Allow agents to operate your Spaces": create makes
  an ordinary profile only and refuses `agentOnly: true` with the reason
  `agent_only_not_supported`; `agentSpace.profiles.delete`
  is not listed (it answers `unknown_verb`).

## `references/lifecycle.md`

- The switch's name, quoted twice (source lines 62 and 158), is written as
  Linux's Settings shows it, which is Mac's: "Allow agents to control Phi
  (CDP)" (Mac `DeveloperSettingsView.swift:139`). No other
  line is changed.

## The switch's name in the other files

- Every quote of the switch's name in `SKILL.md`, `references/install.md`,
  `references/management.md` and `scripts/lib/cdp.mjs` (`DENIED_MESSAGE`
  and its comment) says "Allow agents to control Phi (CDP)", as Linux's
  Settings shows it (Mac `DeveloperSettingsView.swift:139`). Besides the
  quotes inside the Linux hunks named above, this
  changes three source lines: `references/install.md` source lines 6 and
  48, `references/management.md` source line 127 ("Admission").
