// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/peek.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"

#include "client/shell_json.h"

namespace phi_client {

namespace {

// Mac PeekPanelController.swift:304-322.
constexpr double kMinPaneInset = 24;
constexpr double kMinReducedPaneWidth = 480;
constexpr int32_t kControlGutterWidth = 48;
constexpr int32_t kShadowMargin = 24;

double WidthFraction(PeekSize size) {
  // Mac PhiPreferences.swift:84-90.
  switch (size) {
    case PeekSize::kLarge:
      return 0.92;
    case PeekSize::kMedium:
      return 0.8;
    case PeekSize::kSmall:
      return 0.68;
  }
  return 0.92;
}

// Mac paneInsetX (PeekPanelController.swift:1213-1218).
double PaneInsetX(double card_width, PeekSize size) {
  const double proportional = card_width * (1 - WidthFraction(size)) / 2;
  if (size == PeekSize::kLarge) {
    return std::max(kMinPaneInset, proportional);
  }
  const double widest_for_minimum_panel =
      (card_width - kMinReducedPaneWidth) / 2;
  return std::max(kMinPaneInset,
                  std::min(proportional, widest_for_minimum_panel));
}

// NSIntegralRectWithOptions(.alignAllEdgesNearest) for one edge; a half
// goes up (Linux's choice: Mac's rounding of an exact half is not read).
int32_t Nearest(double edge) {
  return static_cast<int32_t>(std::floor(edge + 0.5));
}

}  // namespace

PeekSize PeekSizeFromName(std::string_view name) {
  for (PeekSize size : {PeekSize::kMedium, PeekSize::kSmall}) {
    if (name == PeekSizeName(size)) {
      return size;
    }
  }
  return PeekSize::kLarge;
}

const char* PeekSizeName(PeekSize size) {
  switch (size) {
    case PeekSize::kLarge:
      break;
    case PeekSize::kMedium:
      return "medium";
    case PeekSize::kSmall:
      return "small";
  }
  return "large";
}

PeekLayout LayoutPeek(const PeekRect& content,
                      PeekSize size,
                      bool corner_island) {
  // Mac layoutOnAnchor (PeekPanelController.swift:1171-1199): the card is
  // the page card less the side inset, its full height (paneVerticalInset
  // 0), on whole DIPs.
  const double inset = PaneInsetX(content.width, size);
  const int32_t left = Nearest(content.x + inset);
  const int32_t right = Nearest(content.x + content.width - inset);
  // The overlay spans the card, the gutter and the shadow margin, cut at the
  // page card's right edge; the card is the overlay less the margin on both
  // sides and the gutter (:425-427, :1194-1196, :1224-1228), so a margin too
  // narrow for the gutter narrows the card. The gutter stands right of the
  // card (:1058-1062).
  const int32_t overlay_right = std::min(
      right + kControlGutterWidth + kShadowMargin, content.x + content.width);
  const int32_t card_width =
      std::max(0, overlay_right - left - kControlGutterWidth - kShadowMargin);
  PeekLayout layout;
  layout.card = {left, content.y, card_width, content.height};
  const int32_t clearance = corner_island ? kCornerIslandHeight : 0;
  layout.strip = {left + card_width, content.y + clearance, kControlGutterWidth,
                  std::max(0, content.height - clearance)};
  return layout;
}

Peek::Peek(PeekPort& port) : port_(port) {}

void Peek::SetSize(PeekSize size) {
  const TellShownOnExit tell(this);
  if (size == size_) {
    return;
  }
  size_ = size;
  // Listed first: placing calls out, which may change `screens_`.
  std::vector<phi_framework::ShellId> shown;
  for (const auto& [shell, screen] : screens_) {
    if (Shown(shell) != 0) {
      shown.push_back(shell);
    }
  }
  for (phi_framework::ShellId shell : shown) {
    Follow(shell);
    // Two sizes can give one rectangle; the page is told the size anyway.
    Tell(shell);
  }
}

void Peek::SetEnabled(bool enabled) {
  const TellShownOnExit tell(this);
  enabled_ = enabled;
  if (enabled) {
    return;
  }
  std::vector<int64_t> live;
  live.reserve(peeks_.size());
  for (const auto& [id, record] : peeks_) {
    live.push_back(id);
  }
  for (int64_t id : live) {
    OpenAsTab(id);
  }
}

void Peek::OnCreated(int64_t peek,
                     phi_framework::ShellId shell,
                     int64_t opener_window,
                     int32_t opener_tab,
                     bool off_the_record) {
  const TellShownOnExit tell(this);
  // A link of a Peek's page peeks from that Peek's opener and replaces it
  // (Mac openLinkAsPeek, BrowserState.swift:4226-4229).
  if (const auto outer = peeks_.find(opener_window); outer != peeks_.end()) {
    shell = outer->second.shell;
    opener_tab = outer->second.opener_tab;
    opener_window = outer->second.opener_window;
  }
  if (shell == 0 || opener_tab == 0 || off_the_record) {
    // No Phi window holds the opener, or it keeps no Peek (Mac BrowserState.
    // swift:4230: none in an incognito window; the framework offers none
    // there).
    CloseLater(peek);
    return;
  }
  if (!enabled_) {
    // The framework made it before it heard of the switch: a tab instead
    // (Mac openLinkAsPeek, :4230-4235), from a later task, when its page is
    // in it and a move is allowed.
    peeks_[peek] = {shell, opener_window, opener_tab, false};
    port_.Post([this, peek] { OpenAsTab(peek); });
    return;
  }
  // One Peek per opener tab (Mac presentPeek, BrowserState.swift:4395-4403):
  // the earlier one goes, from a later task (shared ABI rule 2).
  for (auto it = peeks_.begin(); it != peeks_.end(); ++it) {
    if (it->second.opener_window == opener_window &&
        it->second.opener_tab == opener_tab) {
      const int64_t previous = it->first;
      const bool shown = it->second.shown;
      peeks_.erase(it);
      if (shown) {
        port_.Post([this, shell, previous] {
          const TellShownOnExit tell(this);
          if (doomed_.count(previous) != 0) {
            port_.HidePanel(shell, previous);
          }
        });
      }
      CloseLater(previous);
      break;
    }
  }
  peeks_[peek] = {shell, opener_window, opener_tab, false};
  // Shown from a later task: inside the announcement ShowPanelAt is false
  // (shell header rule 59).
  port_.Post([this, shell] {
    const TellShownOnExit tell(this);
    Follow(shell);
  });
}

void Peek::OpenAsNewTab(int64_t peek,
                        phi_framework::ShellId shell,
                        int64_t window) {
  // From a later task: inside the announcement the Peek Browser may not be
  // moved out of (shared ABI rule 2, shell header rule 59).
  new_tabs_.insert(peek);
  port_.Post([this, peek, shell, window] {
    if (new_tabs_.count(peek) == 0) {
      return;  // It closed meanwhile.
    }
    // Mac opens the address again in a new tab (createTab); the Peek's own
    // page, never shown, is not moved: moved, it stayed hidden in its new
    // place on the real binary.
    const bool opened = port_.OpenAddressAsTab(peek, window);
    // The call may re-enter: a Peek Browser that closed inside it is not
    // closed again.
    if (new_tabs_.erase(peek) != 0) {
      port_.CloseBrowser(peek);
    }
    if (opened) {
      // The new tab is the active one and has the keyboard (Mac createTab,
      // focusAfterCreate, BrowserState.swift:6828).
      port_.FocusPresentedInstance(shell);
    }
  });
}

bool Peek::FocusShown(phi_framework::ShellId shell) {
  const int64_t shown = Shown(shell);
  if (shown == 0) {
    return false;
  }
  port_.FocusPanel(shell, shown);
  return true;
}

bool Peek::IsPeek(int64_t window) const {
  return peeks_.count(window) != 0;
}

std::optional<Peek::Opener> Peek::OpenerOf(int64_t peek) const {
  const auto it = peeks_.find(peek);
  if (it == peeks_.end()) {
    return std::nullopt;
  }
  return Opener{it->second.shell, it->second.opener_window,
                it->second.opener_tab};
}

void Peek::OnFocus(phi_framework::ShellId shell,
                   int64_t window,
                   int32_t focused_tab,
                   const std::vector<int32_t>& on_screen) {
  const TellShownOnExit tell(this);
  Screen& screen = screens_[shell];
  screen.window = window;
  screen.focused = focused_tab;
  screen.on_screen = on_screen;
  // What left the screen the framework has hidden (rules 58, 59).
  for (auto& [id, record] : peeks_) {
    if (record.shell == shell && record.shown && !OnScreen(record)) {
      record.shown = false;
    }
  }
  if (screen.backdrop_tab != 0 &&
      (screen.backdrop_window != window ||
       std::find(on_screen.begin(), on_screen.end(), screen.backdrop_tab) ==
           on_screen.end())) {
    screen.backdrop_tab = 0;
  }
  Follow(shell);
}

void Peek::OnContentRect(phi_framework::ShellId shell, const PeekRect& rect) {
  const TellShownOnExit tell(this);
  screens_[shell].content = rect;
  Follow(shell);
}

void Peek::OnCornerIsland(phi_framework::ShellId shell, bool corner_island) {
  const TellShownOnExit tell(this);
  Screen& screen = screens_[shell];
  if (screen.corner_island == corner_island) {
    return;
  }
  screen.corner_island = corner_island;
  // A hidden Peek is not brought up by this; it is laid out when shown.
  if (Shown(shell) != 0) {
    Follow(shell);
  }
}

void Peek::OnWindowTabs(int64_t window, const std::vector<int32_t>& tabs) {
  const TellShownOnExit tell(this);
  std::vector<int64_t> gone;
  for (const auto& [id, record] : peeks_) {
    if (record.opener_window == window &&
        std::find(tabs.begin(), tabs.end(), record.opener_tab) == tabs.end()) {
      gone.push_back(id);
    }
  }
  for (int64_t id : gone) {
    Close(id);
  }
}

void Peek::OnBrowserClosing(int64_t window) {
  const TellShownOnExit tell(this);
  doomed_.erase(window);
  new_tabs_.erase(window);
  if (const auto it = peeks_.find(window); it != peeks_.end()) {
    // Closed by itself: only what was shown for it goes.
    const phi_framework::ShellId shell = it->second.shell;
    const bool shown = it->second.shown;
    peeks_.erase(it);
    if (shown) {
      HideBackdrop(shell);
    }
    return;
  }
  // The opener's Browser: its Peeks close with it (rule 59); closed here
  // from a later task too, the shared ABI's rule 4 forbids it inside.
  std::vector<int64_t> orphans;
  for (const auto& [id, record] : peeks_) {
    if (record.opener_window == window) {
      orphans.push_back(id);
    }
  }
  for (int64_t id : orphans) {
    const phi_framework::ShellId shell = peeks_[id].shell;
    peeks_.erase(id);
    if (Screen* screen = ScreenOf(shell);
        screen && screen->backdrop_window == window) {
      // The framework hid the page panel with its Browser (rule 58).
      screen->backdrop_tab = 0;
    }
    CloseLater(id);
  }
}

void Peek::OnShellGone(phi_framework::ShellId shell) {
  const TellShownOnExit tell(this);
  // The framework destroyed its page panels (rule 58).
  screens_.erase(shell);
}

void Peek::OnPagePanelReady(phi_framework::ShellId shell, int32_t panel) {
  Screen* screen = ScreenOf(shell);
  if (screen && screen->backdrop != 0 && screen->backdrop == panel) {
    screen->told.reset();
    Tell(shell);
  }
}

bool Peek::OnPagePanelMessage(phi_framework::ShellId shell,
                              int32_t panel,
                              const char* json) {
  const TellShownOnExit tell(this);
  Screen* screen = ScreenOf(shell);
  if (!screen || screen->backdrop == 0 || screen->backdrop != panel) {
    return false;
  }
  PeekPageMessage message;
  if (!json || !ParsePeekPageMessage(json, &message)) {
    return true;
  }
  const int64_t shown = Shown(shell);
  switch (message.type) {
    case PeekPageMessage::Type::kOutside:
    case PeekPageMessage::Type::kClose:
      if (shown != 0) {
        Close(shown);
      }
      return true;
    case PeekPageMessage::Type::kOpenAsTab:
      if (shown != 0) {
        OpenAsTab(shown);
      }
      return true;
    case PeekPageMessage::Type::kOpenAsSplit:
      if (shown != 0) {
        OpenAsSplit(shown);
      }
      return true;
    case PeekPageMessage::Type::kFocusCard:
      // A press that does not act took the keyboard from the card (Mac's
      // chips are NSButtons that leave the first responder where it was,
      // PeekPanelController.swift:1125-1138).
      FocusShown(shell);
      return true;
  }
  return true;
}

void Peek::Close(int64_t peek) {
  const TellShownOnExit tell(this);
  const auto it = peeks_.find(peek);
  if (it == peeks_.end()) {
    return;
  }
  const phi_framework::ShellId shell = it->second.shell;
  const bool shown = it->second.shown;
  peeks_.erase(it);
  // Mac closePeek (BrowserState.swift:4591-4606): the panel, then the page.
  if (shown) {
    port_.HidePanel(shell, peek);
    HideBackdrop(shell);
  }
  port_.CloseBrowser(peek);
  if (shown) {
    // The keyboard goes back to the opener's page.
    port_.FocusPresentedInstance(shell);
  }
  // A split partner's Peek may now be the one to show.
  Follow(shell);
}

void Peek::OpenAsTab(int64_t peek) {
  const TellShownOnExit tell(this);
  const auto it = peeks_.find(peek);
  if (it == peeks_.end()) {
    return;
  }
  // Mac expandPeekIntoTab (BrowserState.swift:4642-4658): the Peek is
  // forgotten first, so that nothing the move calls back closes its page,
  // then its tab joins the opener's strip at the new-tab position, active
  // (adoptPeekTabIntoStrip, :4502-4563).
  const Record record = it->second;
  peeks_.erase(it);
  if (!port_.MoveIntoOpener(peek, record.opener_window)) {
    // Refused (Mac's adoption cannot fail): the Peek stays as it was.
    peeks_[peek] = record;
    return;
  }
  // The keyboard goes to the moved tab (Mac :4559-4562).
  Adopted(peek, record);
}

void Peek::Adopted(int64_t peek, const Record& record) {
  // The framework hid the card when its page left it (shell header rule
  // 59); the backdrop goes with it, the keyboard goes to the active tab of
  // the presented instance, and the emptied Peek Browser is the client's to
  // close (rule 57), from a later task.
  if (record.shown) {
    HideBackdrop(record.shell);
  }
  port_.FocusPresentedInstance(record.shell);
  CloseLater(peek);
}

void Peek::OpenAsSplit(int64_t peek) {
  const TellShownOnExit tell(this);
  const auto it = peeks_.find(peek);
  if (it == peeks_.end()) {
    return;
  }
  // Mac openPeekAsSplitWithOpener (BrowserState.swift:4666-4701) forgets the
  // Peek before its tab joins the strip, as Open as Tab does.
  const Record record = it->second;
  peeks_.erase(it);
  switch (port_.MoveIntoOpenerAsSplit(peek, record.opener_window,
                                      record.opener_tab)) {
    case PeekPort::SplitMove::kUnfit:
      // Mac :4669-4672, :4685-4687: Open as Tab instead.
      peeks_[peek] = record;
      OpenAsTab(peek);
      return;
    case PeekPort::SplitMove::kRefused:
      peeks_[peek] = record;
      return;
    case PeekPort::SplitMove::kMoved:
      break;
  }
  // The keyboard goes to the split's focused pane, or the plain Peek tab.
  Adopted(peek, record);
}

bool Peek::CloseForBackForward(phi_framework::ShellId shell) {
  const TellShownOnExit tell(this);
  // Mac asks visiblePeek (BrowserState.swift:4634-4639): the Peek of what
  // the window shows, whether or not its card came up.
  const int64_t visible = Visible(shell);
  if (visible == 0) {
    return false;
  }
  Close(visible);
  return true;
}

void Peek::TellShown() {
  // Listed first: the port may call back and change what is listed.
  std::set<phi_framework::ShellId> shells;
  for (const auto& [shell, screen] : screens_) {
    shells.insert(shell);
  }
  for (const auto& [shell, peek] : told_shown_) {
    shells.insert(shell);
  }
  for (const auto& [id, record] : peeks_) {
    shells.insert(record.shell);
  }
  for (const phi_framework::ShellId shell : shells) {
    const int64_t now = Shown(shell);
    const auto told = told_shown_.find(shell);
    if (now == (told == told_shown_.end() ? 0 : told->second)) {
      continue;
    }
    // Kept before the call: it may call back, and what it changes is told
    // by the entry point it calls.
    if (now == 0) {
      told_shown_.erase(shell);
    } else {
      told_shown_[shell] = now;
    }
    port_.ShownChanged(shell);
  }
}

Peek::Screen* Peek::ScreenOf(phi_framework::ShellId shell) {
  const auto it = screens_.find(shell);
  return it == screens_.end() ? nullptr : &it->second;
}

bool Peek::OnScreen(const Record& record) const {
  const auto it = screens_.find(record.shell);
  if (it == screens_.end() || it->second.window != record.opener_window) {
    return false;
  }
  const std::vector<int32_t>& tabs = it->second.on_screen;
  return std::find(tabs.begin(), tabs.end(), record.opener_tab) != tabs.end();
}

int64_t Peek::Visible(phi_framework::ShellId shell) const {
  // Mac visiblePeek (BrowserState.swift:4882-4904): the focused tab's own,
  // else a split partner's.
  const auto screen = screens_.find(shell);
  if (screen == screens_.end() || screen->second.window == 0) {
    return 0;
  }
  int64_t partner = 0;
  for (const auto& [id, record] : peeks_) {
    if (record.shell != shell || !OnScreen(record)) {
      continue;
    }
    if (record.opener_tab == screen->second.focused) {
      return id;
    }
    if (partner == 0) {
      partner = id;
    }
  }
  return partner;
}

int64_t Peek::Shown(phi_framework::ShellId shell) const {
  for (const auto& [id, record] : peeks_) {
    if (record.shell == shell && record.shown) {
      return id;
    }
  }
  return 0;
}

void Peek::HideBackdrop(phi_framework::ShellId shell) {
  Screen* screen = ScreenOf(shell);
  if (screen && screen->backdrop != 0 && screen->backdrop_tab != 0) {
    screen->backdrop_tab = 0;
    port_.HidePagePanel(shell, screen->backdrop);
  }
}

void Peek::Follow(phi_framework::ShellId shell) {
  Screen* screen = ScreenOf(shell);
  if (!screen) {
    return;
  }
  const int64_t visible = Visible(shell);
  // Another Peek shown in the window (a split's other pane) goes: its tab is
  // still on screen, so the framework keeps it.
  for (auto& [id, record] : peeks_) {
    if (record.shell == shell && record.shown && id != visible) {
      record.shown = false;
      port_.HidePanel(shell, id);
    }
  }
  if (visible == 0) {
    HideBackdrop(shell);
    return;
  }
  if (!screen->content) {
    return;  // Nowhere to place it yet.
  }
  const Record target = peeks_.at(visible);
  const PeekLayout layout =
      LayoutPeek(*screen->content, size_, screen->corner_island);
  if (target.shown) {
    // Shown already: placed again when the content area moved (the framework
    // does not move a panel shown with ShowPanelAt, rule 59) or the corner
    // island came or went.
    if (screen->placed != layout) {
      screen->placed = layout;
      port_.ShowPanelAt(shell, visible, layout.card, kPeekCornerRadius,
                        /*focus=*/false);
      Tell(shell);
    }
    return;
  }
  if (!enabled_) {
    return;  // No card comes up while Peek is off: this one becomes a tab.
  }
  // The backdrop first, then the card on it (rule 58: what is shown later
  // stacks above). Every host call may call back (shell header rules 5-7):
  // what it may have changed is looked up again after it.
  if (!screen->backdrop_tried) {
    screen->backdrop_tried = true;
    const int32_t backdrop = port_.CreatePagePanel(shell, kPeekPagePath);
    screen = ScreenOf(shell);
    if (!screen) {
      return;
    }
    screen->backdrop = backdrop;
  }
  if (screen->backdrop != 0 &&
      port_.ShowPagePanel(shell, screen->backdrop, target.opener_window,
                          target.opener_tab, /*focus=*/false)) {
    if (Screen* shown = ScreenOf(shell)) {
      shown->backdrop_tab = target.opener_tab;
      shown->backdrop_window = target.opener_window;
    }
  }
  if (!IsPeek(visible) || !ScreenOf(shell)) {
    HideBackdrop(shell);
    return;
  }
  const bool shown = port_.ShowPanelAt(shell, visible, layout.card,
                                       kPeekCornerRadius, /*focus=*/true);
  const auto record = peeks_.find(visible);
  screen = ScreenOf(shell);
  if (record == peeks_.end() || !screen || !shown) {
    // Closed meanwhile, or no card: no backdrop taking the presses over the
    // page either.
    HideBackdrop(shell);
    return;
  }
  record->second.shown = true;
  screen->placed = layout;
  Tell(shell);
}

void Peek::Tell(phi_framework::ShellId shell) {
  Screen* screen = ScreenOf(shell);
  if (!screen || screen->backdrop == 0 || !screen->content || !screen->placed) {
    return;
  }
  // In the backdrop's own coordinates: it covers the content area.
  PeekLayout local = *screen->placed;
  for (PeekRect* rect : {&local.card, &local.strip}) {
    rect->x -= screen->content->x;
    rect->y -= screen->content->y;
  }
  // The strip is drawn in the theme of the Space shown (Mac updateColors,
  // PeekPanelController.swift:258-275, read whenever the panel is revealed).
  std::string message =
      MakePeekLayoutMessage(local, size_, port_.ThemeOf(shell));
  if (screen->told == message) {
    return;
  }
  if (port_.PostToPagePanel(shell, screen->backdrop, message)) {
    screen->told = std::move(message);
  }
}

void Peek::CloseLater(int64_t peek) {
  doomed_.insert(peek);
  port_.Post([this, peek] {
    if (doomed_.erase(peek) != 0) {
      port_.CloseBrowser(peek);
    }
  });
}

}  // namespace phi_client
