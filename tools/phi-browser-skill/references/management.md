# Browser management — operating the USER's browser

Full semantics for the app-level surface: Spaces, profiles, URL rules, pinned
tabs, bookmarks, working in a user Space, tab groups, split view, and
downloads. Read this before your FIRST call into any of them.

These helpers operate the USER's real browser data — their Spaces, profiles,
URL rules, pinned tabs, and bookmarks — immediately and app-wide, not some
agent-private sandbox. They need no agent Space (callable before
`enterContext`) and ignore control ownership, since they don't touch the
agent window.

> The wire under these helpers — every verb name, the payload fields
> each one reads, the capability it costs and the errors it can
> answer — is generated from the client's verb registry into
> [verbs.md](verbs.md). Read that when a call refuses and the helper
> does not say why.

The data model, in one breath: a **Space** is a workspace bound to exactly one
**profile** (fixed at creation; one profile can back many Spaces).
**Bookmarks** are per-Space; **pinned tabs** are per-profile (shared by all of
that profile's Spaces); **URL rules** route matching navigations into a target
Space.
LINUX: as on Mac, pinned tabs belong to the pinned tab scope the user chose
in Settings, Spaces, "Pinned tab scope": Space (each Space has its own),
Profile (the default: shared by that profile's Spaces) or App (shared by
all). `listPinnedTabs({profile})` lists the records the profile's current
Space shows under that scope (the active Space when it is the profile's,
else the profile's first), each row with its `spaceId`; `updatePinnedTab`
and `removePinnedTab` take only a record of the current scope, any other
fails `unknown_pinned_tab`.

- References: every `space` parameter takes a spaceId or a Space name
  (case-insensitive; ambiguous names are refused); `profile` takes a
  profileId or display name. Enumerate with `listSpaces()` / `listProfiles()`.
  A Space open in SEVERAL windows resolves to its key (focused) window by
  default; the window-taking helpers (`enterContext({kind:'user', window})`,
  `openSpaceTab({window})`, `listSpaceTabs({window})`) accept a windowId to
  pick one exactly — ids come from `listSpaces()`'s per-Space `windowIds`
  (empty when the Space has no open window), `userFocus()`, or an earlier
  binding's return. A windowId that doesn't show the Space fails
  `window_not_open` — re-list rather than retrying.
- `createSpace(name, {profile, themeId, colorHex, iconName, activate})` /
  `updateSpace(space, {name, themeId, colorHex, iconName})` — a Space's color
  is one of the built-in themes (`pure`, `mist`, `mint`, `aqua`, `iris`,
  `petal`, `coral`, `amber`); pass `themeId`, or `colorHex` (`"#RRGGBB"`) to
  snap to the nearest theme by hue — report the returned `themeId`, not the
  hex you asked for. `iconName` is `"phi:phi-icon-<name>"` (e.g.
  `"phi:phi-icon-mail"`), a bare catalog name (`"mail"`),
  `"emoji:<hex codepoints>"` (e.g. `"emoji:1F977"`), or the emoji itself;
  anything else fails `invalid_icon` (an unknown theme `unknown_theme`, a
  malformed hex `invalid_color` — nothing is written when a field fails).
  LINUX: a catalog name must be the catalog's own, in its case (`"mail"`,
  not `"Mail"`). `{activate: true}` also surfaces the new
  Space in the user's focused window — leave it off unless the user asked to
  switch.
- `deleteSpace` closes the Space's windows and cascade-deletes its bookmarks
  and URL rules. It is refused for the default Space. DESTRUCTIVE — call it
  only on the user's explicit ask, never as cleanup. On Linux an agent cannot
  delete a user's Space at all: it is always refused (`test_rig_only`
  while the toggle is on). `removeBookmark` on a
  folder deletes the whole subtree — same rule. On Linux `removeBookmark`
  on a folder is refused the same way (`test_rig_only`, empty or not, and
  nothing is removed); a single bookmark is removed.
- Profiles can be created and renamed, not deleted (deliberate — profile
  deletion stays a user-driven UI flow).
  LINUX: `createProfile` makes an ordinary profile; creations go to Phi one
  at a time and each answers once its profile is in Phi's profile list. A
  name is compared with its ASCII white space trimmed and ASCII case
  ignored: an empty or taken one fails `invalid_or_duplicate_name`.
  `renameProfile` renames any profile; an unknown id fails
  `unknown_profile`, a taken name or a rename that did not take
  `invalid_or_duplicate_name`. There is no verb to delete a profile (it
  answers `unknown_verb`).
- URL rules: `host` matches exact (`"github.com"`), subdomain wildcard
  (`"*.figma.com"`), or contains (`"*git*"`); optional `pathPrefix` narrows to
  a path subtree; `{ask: true}` prompts instead of auto-routing; `space` may
  be `'incognito'` to route into an Incognito Space. Rule `id`s are
  REGENERATED on every rule write (on Windows; on Linux, as on Mac, a rule
  keeps its id until it is deleted) — always call `listUrlRules()` fresh in the
  same round before `updateUrlRule`/`deleteUrlRule`, never reuse ids from an
  earlier round (`addUrlRule` returns the new rule row, id included).
- `addPinnedTab` creates the pinned entry as a closed pinned tab (it opens
  when clicked). Mutation helpers settle before returning — they poll until
  their own write is readable — so a list right after a mutation reflects
  it. On a slow write the poll can lapse: the return then carries
  `settled: false` (or `deleted`/`closed`/`removed`/`ungrouped: false`) —
  the operation was SENT but unconfirmed, not failed; re-list to check
  before assuming either way.
- `openSpaceTab(space, url, {activate, window})` — open a URL as a new tab
  in a user Space's window ("open X in my space"), returning the new tab
  row `{tabId, targetId, url, title, active, windowId, windowOpened}`.
  `activate` defaults true (the tab is selected — the user asked to see
  it); pass `{activate: false}` for background bulk opens; `{window}` (a
  windowId) targets one specific window when several show the Space
  (`window_not_open` on a mismatch). A Space with NO open window gets one
  first — a closed window is not a closed Space, and this is the one way
  to reach a Space when the user has no browser window at all: surfaced
  when `activate` is true, opened BEHIND the user's windows when false, so
  a background open never moves their focus. With `activate` and no user
  window at all, Phi first restores the user's last session (when that
  setting is on), so the tab may land in a restored window. The row says
  `windowOpened: true` only when the open made a fresh window, which also
  carries its seed New Tab beside yours (on Windows the requested page takes
  the seed tab's place, so the window holds just your tab). On Windows a window cannot hold a
  Space hidden, so a background open is a window of its own placed behind
  the foreground one (never activated), and an `activate` open with no
  user window at all is a new window in front. This changes what the user sees — do it on their
  ask, not as a side effect.
  LINUX: Phi quits when its last window closes, so there is no session
  to restore first; with only an Incognito window open, a background open
  makes a normal Phi window that does not take the keyboard but is not
  placed behind the user's windows.
- `activateSpace(space)` — surface a Space in the user's focused window,
  opening its window there when it has none: the programmatic switcher
  click, so only on the user's ask. With no user window open at all there
  is nothing to switch and it fails `no_focused_window` — reach the Space
  with `openSpaceTab` (or `enterContext({kind:'user'})`) instead, which
  open a window regardless.
- `userFocus()` — where the user is right now: `{spaceId, spaceName,
  isAgentSpace, isIncognito, windowId?, tab?}`, `tab` being the selected tab
  `{tabId, targetId, url, title}` of the active Space's window. Use it to
  resolve asks like "my current space" / "this page" before acting; `tab` is
  absent when the Space has no open window or is Incognito (deliberately
  not exposed).

Management changes are visible to the user instantly (sidebar, Space
switcher). For bulk edits the user didn't spell out — reorganizing their
bookmarks, rewriting their rule table — confirm first; for additive
single-item asks ("pin this", "bookmark that") just do it.

This whole surface (and the `{space}` tab-layout path) sits behind a user
permission: Settings ▸ Developer ▸ "Allow agents to operate your Spaces"
(off by default on Windows; on Linux too, and the row shows only after
"Developer mode" (Settings, Advanced) and "Allow agents to control Phi (CDP)"
(Developer) are on). When it's off, these helpers fail with `user_space_operations_disabled` —
don't retry or work around it; tell the user to flip the toggle if they want
the operation, and continue inside the agent Space otherwise. Agent-Space
work is never affected. On Linux the refused helpers are the Space ones
(`listSpaces`, `listSpaceTabs`, `userFocus`, `openSpaceTab`,
`activateSpace`, `createSpace`, `updateSpace`, `deleteSpace`),
`createProfile` and `renameProfile`, the URL rule ones, the pinned tab ones
(`listPinnedTabs`, `addPinnedTab`, `updatePinnedTab`, `removePinnedTab`)
and the bookmark ones, and the `{space}` path of tab groups, split view
and downloads.

Two more refusals are final for the same reason: `pref_not_agent_settable`
(the toggle itself, developer mode, the analytics consent and the test-rig
switch can only be changed by the user) and `test_rig_only` (verbs that exist for Phi's own test
harness — deleting a profile, capturing a window to a file, feedback account
overrides — and, on Windows, every destructive user-Space operation:
deleting a Space or a URL rule, removing a bookmark FOLDER, closing a tab
group, a tab or a window in the user's own Space). LINUX: among the
user-Space operations, `test_rig_only` answers deleting a Space and
removing a bookmark folder; deleting a URL rule works, as on Mac. On Windows a verb sent
while the user has a menu or dialog open is held until it closes rather
than lost; a verb that waits longer than three minutes fails `timeout`.

### Capabilities and principals (Windows)

On Windows every connection to Phi acts as a *principal* with a set of
capabilities, and each verb is checked against them BEFORE it runs:

- Admission (the "Allow agents to control Phi (CDP)" switch) grants the
  agent-Space capability: its own agent Spaces, `listSpaces`, `userFocus`,
  `listProfiles`, and credentials (with their own prompts). The toggle above
  adds reading and operating the user's Spaces, and shadow windows; developer
  mode adds app settings
  (`settings.set`, theme, layout, menus, feedback); nothing an agent can
  do adds the host or destructive capabilities — those are Phi's test rig.
- A verb the principal lacks the capability for fails
  `user_space_operations_disabled` (the toggle), `test_rig_only` (host or
  destructive), or `capability_required` (app settings without developer
  mode, or a connection Phi never consented). All three are final for the
  round — tell the user which switch it is, and carry on in the agent
  Space.
- Scope decides which capability applies: the same verb aimed at a task
  window (`{taskId}`, or the windowId of an agent/shadow window) needs
  only the agent-Space capability, aimed at a user window (a `spaceId`, a
  user windowId, or no scope at all) needs the user-Space one. The
  `agentSpace.shadow.*` verbs are the exception: they need the toggle wherever
  they are aimed, except `agentSpace.shadow.close`, which never does.
- **The capability header.** Every admitted connection that presents no
  capability is issued the session's one agent capability, echoed on the
  upgrade response as `X-Phi-Agent-Capability`; `cdp.mjs` remembers it for
  the process and presents it on every later connection, so the
  browser-target WebSocket and the `/phi-agent` channel act as ONE
  principal. The
  record lives in Phi's memory until Phi quits. Because Windows has no
  identity for a pipe client, that principal is shared by every local
  agent connected to the same Phi, not just this process.
- **Driving the user's windows arms the mask.** Every mutating verb whose
  scope is a user window (`openSpaceTab`, `activateSpace`, tab layout,
  navigation, closing tabs, …) is reported to the browser as agent-driven
  under the principal's capability, exactly as CDP input is: the tab shows
  the operating mask, and a tab the user has taken back REFUSES the verb
  (it answers `ok:false`) the same way it refuses a CDP command.

## Working in a user Space

`enterContext({kind:'user', space, profile, create, activate})` binds the round to a
USER Space so every page helper (observe, click, fillInput, goto, openTab,
switchTab, closeTab, …) drives its window instead of an agent window.
LINUX: the user context is served while "Allow agents to operate your
Spaces" is on. Checked on Linux: binding to an open Space's selected tab
and reading it, and opening a Space that has no window without showing it
(the Phi window keeps its Space). CDP sees only the tabs of the Spaces a
verb named in this launch (SKILL.md, "On Linux"); the other page helpers
in a user Space are not checked on Linux yet.

**The agent Space stays the default.** Bind to a user Space ONLY when the
user explicitly asks for work in their own Space ("go to my space 1 and …",
"open X in my space") — never as a convenience, and switch back to
`enterContext` for the next ordinary task. Everything you do there
happens in the user's REAL, visible window: tabs open, navigate, and close
before their eyes. Driving is still non-intrusive: binding and
`attachTab`/`switchTab` never change which tab is selected on screen and
never raise or focus the window — the agent drives its tab silently, even
as a background tab, so the user's own browsing is not yanked around.
(`openTab` surfaces its NEW tab in the strip; that is the one deliberate
on-screen change.)

Semantics and differences from a task Space:

- Resolution: `space` is a Space name or spaceId. An unknown name is
  created as a new Space when `create` is true (default); a Space with no
  open window is opened by opening a New Tab in it (its seed tab), BEHIND
  the user's windows so their focus stays put — and with no user window
  open at all it still opens; `{activate: true}` surfaces the Space in
  front instead (opening or switching to it). It attaches to the Space's
  currently selected tab and returns `{spaceId, name, windowId, created,
  tabs}`.
- Window pinning: with the Space open in several windows the binding
  defaults to the key window; `{window}` (a windowId — see the References
  bullet above for where ids come from) binds that exact window instead,
  and `openTab`, tab layout, and downloads then stay on it. `window` also
  stands alone: `enterContext({kind:'user', window})` with no `space`
  derives the Space from the window. The pinned window must already be
  open: `create`/`activate` fallbacks don't apply (`activate` alongside
  `window` is refused — activation targets the focused window), and a
  mismatch fails `window_not_open`.
- No ownership model: there is no handoff/takeover and no "user is
  controlling" stop — the user is inherently in control of their own
  window. Expect their clicks and yours to interleave; act in small steps,
  re-observe often, and stop when the page state says the user intervened.
- No task lifecycle: no keep-alive, no `complete()` (just stop driving),
  no overlay pill — `setStatus`/`narrate`/`markError`
  are quiet no-ops; report progress in chat instead.
- No viewport emulation: the window is visible and sized for real, so
  layout is exactly what the user sees. `setViewport` and `diffUrls` refuse
  in this mode (the first would visibly reshape the user's tab, the second
  churns a temporary tab through their strip) — use an agent Space for
  both.
- Background-tab driving: navigation, `observe`, `js`, and input all work
  in a tab that is not the one selected on screen — but its renderer does
  not paint (user windows have no agent-mode visibility forcing), so
  `screenshot()`/`annotatedScreenshot()` of a non-selected tab TIME OUT.
  Screenshot only the tab the user has selected, or do visual checks in an
  agent Space.
- `openTab(url)` in this mode routes through `openSpaceTab` into the bound
  Space's window and returns once the document is ready (no blank-tab
  reuse). Neither `openTab` nor `goto` runs the automatic cookie-consent
  pass here — consent in the user's own window is the user's choice;
  an explicit `acceptCookies()` call still works.
- Tab layout and downloads helpers (`listTabGroups`, `createSplitView`,
  `listDownloads`, …) target the bound Space's window automatically, same
  as they target the task window in agent mode; `{space}` still overrides.
- Same gate as the rest of this surface: everything fails with
  `user_space_operations_disabled` until the user enables agent Space
  operations.

Credentials, downloads, exports and the observation stack all work
unchanged — they are tab-scoped, not Space-scoped.

## Tab groups and split view

Arrange tabs inside a window: group related tabs, or show two pages side by
side. By default these operate on the current agent Space's window — they
take the CDP `targetId`s from `listTabs()`/`enterContext`, map them to
Phi's internal tab ids automatically, follow control ownership like every
other action (hard stop while the user is controlling), and need the usual
`enterContext` first.

Every helper also takes a `{space}` option (Space name or id) to target a
USER Space's open window instead — app-level like the rest of browser
management: no agent Space and no control ownership involved. Enumerate that
Space's tabs first with `listSpaceTabs(space)` → `[{tabId, targetId, url,
title, active, kind}]` — the window's FULL inventory: `kind` is `normal`,
`pinned` (an open pinned tab), or `bookmark` (a tab opened from a bookmark
or a bookmark-bound split), so pinned/bookmark tabs the sidebar projects
outside the normal list are still listed. The integer `tabId`s work
directly as tab references (a user tab may have no CDP target —
`targetId: null` — its `tabId` still works). Needs the Space to have an
open window (`space_not_open` otherwise; `window_not_ready` means the
window exists but its state is still attaching — transient, retry).
Arranging the user's visible window is an on-screen change they'll see
immediately — do it only when asked.

- Groups: `createTabGroup([targets], {title, color, space})` → `{token}`;
  `updateTabGroup(token, {title, color, collapsed, space})`;
  `addTabsToGroup(token, targets, {space})`;
  `removeTabsFromGroup(targets, {space})`;
  `ungroupTabGroup(token, {space})` dissolves the group but KEEPS its tabs;
  `closeTabGroup(token, {space})` closes the group AND its tabs. Colors:
  grey, blue, red, yellow, green, pink, purple, cyan, orange.
- Split view: `createSplitView(target1, target2, {layout, space})` →
  `{splitId}` — `'vertical'` (side by side, default) or `'horizontal'`
  (stacked); `updateSplitView(splitId, {ratio, layout, space})` (`ratio` 0–1
  is the first pane's share); `swapSplitView(splitId, {space})`;
  `removeSplitView(splitId, {space})` ends the split, keeping both tabs.
- `listTabGroups({space})` / `listSplitViews({space})` return members as
  `{tabId, targetId}` pairs (`targetId` null for a tab that has no live CDP
  target). Membership state flows back from the browser asynchronously —
  re-list to confirm after a mutation rather than assuming.
- A split's panes and a group's members must be tabs of the targeted window;
  resolving a target from another window fails.

LINUX: with `{space}`, pass the integer `tabId`s `listSpaceTabs` gives (a
user's tab may have no `targetId` for you). A split has two panes:
`createSplitView` with more tabs fails `wider_split_not_supported`.
`closeTabGroup` closes the group and its tabs in the user's window too
(Windows refuses it there). A change to a tab the user took back with
Take control fails `invalid_payload` (`create_failed` for a new group or
split) and changes nothing on that tab.

## Downloads

Observe and control the browser's downloads. Unlike `savePdf`/`scrapeMedia`
(which fetch content the agent chose), these cover REAL downloads — a file
that started because a page or a click triggered it — so the agent can tell
the user where a file went, whether it finished, or pause/cancel a large one.

Downloads are **per-profile**, not per-tab: `listDownloads()` returns every
download of the target window's profile, newest first. The default target is
the current agent Space's window (a file the agent just triggered appears
here, since the agent Space shares the user's profile). `{space}` targets a
USER Space's open window instead — app-level, and gated by the same "operate
your Spaces" setting as the rest of browser management.

- `listDownloads({space})` → rows of `{guid, url, filename, mimeType, state,
  paused, done, canResume, totalBytes, receivedBytes, percentComplete,
  currentSpeed, startTime, endTime, targetPath, currentPath, dangerous,
  insecure}`. `state` is `in_progress | complete | cancelled | interrupted`;
  times are ms-epoch (`endTime` 0 until finished); `percentComplete` is -1
  when the total size is unknown; `targetPath` is where the file lands.
- `getDownload(guid, {space})` → one row (throws if the guid is unknown in
  that profile).
- `pauseDownload(guid)`, `resumeDownload(guid)` (see `canResume`),
  `cancelDownload(guid)` — control an in-progress download.
- `removeDownload(guid)` drops the record from the list; it does NOT delete
  the file on disk.

Controls are asynchronous inside the browser — after a pause/resume/cancel,
re-read `getDownload(guid)` to confirm the new state rather than assuming it.
To watch a download finish, poll `getDownload` until `done` (or `state` is no
longer `in_progress`). The agent can observe and control downloads but cannot
open a downloaded file or show it in File Explorer — those stay user actions.
