// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_PEEK_H_
#define CLIENT_PEEK_H_

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"

namespace phi_client {

// The Peek card's width setting (Mac PeekPanelSize, PhiPreferences.swift:
// 75-91; default Large).
enum class PeekSize {
  kLarge,
  kMedium,
  kSmall,
};

// The stored and sent names of the sizes (Mac PeekPanelSize's raw values):
// "large", "medium", "small". Any other text reads as Large (Mac
// loadPeekPanelSize, PhiPreferences.swift:283-288).
PeekSize PeekSizeFromName(std::string_view name);
const char* PeekSizeName(PeekSize size);

// A rectangle of a shell's client area, in DIPs.
struct PeekRect {
  int32_t x = 0;
  int32_t y = 0;
  int32_t width = 0;
  int32_t height = 0;
  friend bool operator==(const PeekRect&, const PeekRect&) = default;
};

// Where a Peek goes over a content area: the card (the Peek Browser's page)
// and the control strip to its right (drawn by the backdrop page).
struct PeekLayout {
  PeekRect card;
  PeekRect strip;
  friend bool operator==(const PeekLayout&, const PeekLayout&) = default;
};

// The card's corner radius (Mac PeekPanelController.swift:312).
inline constexpr int32_t kPeekCornerRadius = 12;

// The height of the framework's corner island, the window buttons of the
// right side over the content area's top right (kIslandCell,
// chrome/browser/phinomenon/linux_shell/corner_island_state.h; shell header
// rule 36).
inline constexpr int32_t kCornerIslandHeight = 36;

// Mac's layoutOnAnchor and paneInsetX (PeekPanelController.swift:1171-1219)
// for the content area `content` (Mac's page card) and `size`. With
// `corner_island` the strip starts below it, so that it never covers the
// strip's buttons; the card does not change (Mac has no such island).
PeekLayout LayoutPeek(const PeekRect& content,
                      PeekSize size,
                      bool corner_island = false);

// The backdrop page under a Peek card (a page panel, shell header rule 58).
inline constexpr char kPeekPagePath[] = "peek.html";

// What the Peek controller needs of the shell host and the framework
// (LinuxShellController's adapter; a test's fake). UI thread.
class PeekPort {
 public:
  virtual ~PeekPort() = default;
  // The shell host's panel calls (phi_linux_shell_api.h rules 57, 59):
  // ShowPanelAt with `rect` and `corner_radius`, HidePanel.
  virtual bool ShowPanelAt(phi_framework::ShellId shell,
                           int64_t peek,
                           const PeekRect& rect,
                           int32_t corner_radius,
                           bool focus) = 0;
  virtual void HidePanel(phi_framework::ShellId shell, int64_t peek) = 0;
  // FocusPresentedInstance (rule 25).
  virtual void FocusPresentedInstance(phi_framework::ShellId shell) = 0;
  // FocusPanel (rules 57, 59): the shown Peek `peek`'s page gets the
  // keyboard (nothing while the shell is not the active window).
  virtual void FocusPanel(phi_framework::ShellId shell, int64_t peek) = 0;
  // The page panel calls (rule 58). ShowPagePanel shows `panel` over the
  // whole content area (kPagePanelOverContent) for `tab` of `window`.
  virtual int32_t CreatePagePanel(phi_framework::ShellId shell,
                                  const char* page_path) = 0;
  virtual bool ShowPagePanel(phi_framework::ShellId shell,
                             int32_t panel,
                             int64_t window,
                             int32_t tab,
                             bool focus) = 0;
  virtual void HidePagePanel(phi_framework::ShellId shell, int32_t panel) = 0;
  virtual bool PostToPagePanel(phi_framework::ShellId shell,
                               int32_t panel,
                               const std::string& json) = 0;
  // Closes a Browser (PhiFramework::CloseBrowserWindow).
  virtual void CloseBrowser(int64_t window) = 0;
  // Moves the one tab of the Peek Browser `peek`, page and all, into
  // `opener_window`, where it is the active tab, at the new-tab position.
  // False, and nothing moved, when the move is refused.
  virtual bool MoveIntoOpener(int64_t peek, int64_t opener_window) = 0;
  // Opens the address of the one tab of the Peek Browser `peek` as a new
  // tab of `window`, the active one, at the new-tab position (the user's new
  // tab, Mac createTab). False, and nothing opened, when it holds no tab.
  virtual bool OpenAddressAsTab(int64_t peek, int64_t window) = 0;
  // What MoveIntoOpenerAsSplit did.
  enum class SplitMove {
    // Nothing moved: no split is made with this opener (its tab is gone, or
    // it is a pane of a split and has no address); Open as Tab instead.
    kUnfit,
    // Nothing moved: the Peek Browser has no tab, or the move was refused.
    kRefused,
    // The page moved into the opener's Browser: a pane of a new split, or,
    // when none was made, a plain tab that is the active one.
    kMoved,
  };
  // Open as Split View's tab work (Mac openPeekAsSplitWithOpener,
  // BrowserState.swift:4666-4701): moves the one tab of `peek`, page and
  // all, into `opener_window` and makes it the right pane of a side-by-side
  // split, beside `opener_tab` itself or, when that is a pane of a split
  // already, beside a new tab on its address.
  virtual SplitMove MoveIntoOpenerAsSplit(int64_t peek,
                                          int64_t opener_window,
                                          int32_t opener_tab) = 0;
  // The id of the theme of the Space `shell` shows ("" when none is pinned).
  virtual std::string ThemeOf(phi_framework::ShellId shell) = 0;
  // Runs `task` from a later task, outside every callback (shell header
  // rule 7): what the shared ABI forbids inside a callback.
  virtual void Post(std::function<void()> task) = 0;
  // The Peek `shell` shows (Peek::Shown) is another one than when this was
  // last called for `shell`: one came up, went, or took another's place.
  // Called after the change, also inside a framework callback; it may call
  // the module back.
  virtual void ShownChanged(phi_framework::ShellId shell) = 0;
};

// Peek: a Browser
// the framework builds for a link (shared ABI WindowKind::kPeek) shown as a
// card over its opener tab's Phi window, on a backdrop page that takes the
// presses beside it. One Peek per opener tab (Mac BrowserState.swift:
// 4390-4400); in a Phi window at most one is shown, the focused tab's own,
// else its split partner's (Mac visiblePeek, :4882-4904).
class Peek {
 public:
  // `port` outlives the module.
  explicit Peek(PeekPort& port);
  Peek(const Peek&) = delete;
  Peek& operator=(const Peek&) = delete;

  // The card's width setting; Large until it is set. A change places every
  // shown card again at once (Mac PeekPanelController.swift:461-469); a
  // hidden Peek takes it when it is shown.
  void SetSize(PeekSize size);
  // The Peek switch (Mac peekViewEnabled); on until it is set. Off, every
  // live Peek is opened as a tab (Mac adoptAllPeeksIntoTabs, BrowserState.
  // swift:4760-4773), and so is one that arrives later (Mac openLinkAsPeek,
  // :4225-4235). Not to be called inside a framework callback.
  void SetEnabled(bool enabled);
  bool enabled() const { return enabled_; }
  PeekSize size() const { return size_; }

  // The framework announced the Peek Browser `peek` (OnBrowserWindowCreated,
  // kPeek) for `opener_tab` of `opener_window`, held by `shell` (0: the
  // opener's Phi window is unknown). Inside that callback: nothing is
  // closed or shown here, both come from a later task (shared ABI rule 2,
  // shell header rule 59). A Peek of an unknown or off-the-record opener is
  // closed; a second Peek of the same opener tab replaces the first; a Peek
  // opened from a Peek belongs to that Peek's opener (Mac BrowserState.swift:
  // 4226-4229).
  void OnCreated(int64_t peek,
                 phi_framework::ShellId shell,
                 int64_t opener_window,
                 int32_t opener_tab,
                 bool off_the_record);
  // A Peek Browser whose opener is a Reader panel of `shell` whose origin
  // Browser is `window` (Mac openLinkAsPeek, BrowserState.swift:4229-4235:
  // an opener that is no strip tab opens the link as a new foreground tab).
  // Not kept as a Peek and never shown as a card: from a later task its
  // address opens as a new tab of `window` (PeekPort::OpenAddressAsTab), the
  // Peek Browser closes and the keyboard goes to the presented instance; one
  // with no address only closes. Called inside OnBrowserWindowCreated.
  void OpenAsNewTab(int64_t peek, phi_framework::ShellId shell, int64_t window);
  // Whether `window` is a Peek Browser the module keeps.
  bool IsPeek(int64_t window) const;
  // Where `peek` stands: the Phi window and the opener's Browser and tab.
  struct Opener {
    phi_framework::ShellId shell = 0;
    int64_t window = 0;
    int32_t tab = 0;
  };
  std::optional<Opener> OpenerOf(int64_t peek) const;

  // What `shell`'s Phi window shows now: its presented instance `window`
  // (0: none), the focused tab and the tabs on screen with it (the panes of
  // its split, else the focused tab alone). The framework has hidden the
  // Peeks and the backdrop whose opener tab left the screen (rules 58, 59);
  // the visible Peek is shown again, the backdrop first.
  void OnFocus(phi_framework::ShellId shell,
               int64_t window,
               int32_t focused_tab,
               const std::vector<int32_t>& on_screen);
  // `shell`'s content area (rule 14) changed: the card is placed again.
  void OnContentRect(phi_framework::ShellId shell, const PeekRect& rect);
  // Whether `shell`'s Phi window has the corner island now (false until
  // told). A change places a shown card's strip again at once; a hidden Peek
  // takes it when it is shown.
  void OnCornerIsland(phi_framework::ShellId shell, bool corner_island);
  // The tabs `window` holds now: a Peek whose opener tab is gone closes (Mac
  // installPeekOpenerWatchIfNeeded, BrowserState.swift:4044-4062).
  void OnWindowTabs(int64_t window, const std::vector<int32_t>& tabs);
  // A Browser is closing (OnBrowserWindowClosing): a Peek is forgotten (its
  // backdrop hidden); an opener's Peeks are closed from a later task (the
  // shared ABI's rule 4 forbids closing another Browser inside it).
  void OnBrowserClosing(int64_t window);
  // `shell` is gone: its backdrop with it.
  void OnShellGone(phi_framework::ShellId shell);

  // The backdrop page said it is ready (OnPagePanelReady).
  void OnPagePanelReady(phi_framework::ShellId shell, int32_t panel);
  // A message of a page panel (OnPagePanelMessage). True when `panel` is a
  // backdrop of the module (the message is then taken, read or not).
  bool OnPagePanelMessage(phi_framework::ShellId shell,
                          int32_t panel,
                          const char* json);

  // Closes `peek` (a key pressed in it: Escape, Close Tab; Mac
  // PeekPanelController.swift:1318-1348): its Browser closes, the backdrop
  // hides and the keyboard goes back to the opener's page.
  void Close(int64_t peek);
  // Open as Tab (the strip's button): `peek`'s page moves, live, into its
  // opener's Browser at the new-tab position and gets the keyboard; the
  // emptied Peek Browser is closed from a later task. A refused move leaves
  // the Peek as it was.
  void OpenAsTab(int64_t peek);
  // Open as Split View (the strip's button; Mac openPeekAsSplitWithOpener,
  // BrowserState.swift:4666-4701): `peek`'s page moves, live, beside its
  // opener as a split (PeekPort::MoveIntoOpenerAsSplit), the keyboard goes
  // to the presented instance and the emptied Peek Browser is closed from a
  // later task. An opener no split can be made with: Open as Tab. A refused
  // move leaves the Peek as it was.
  void OpenAsSplit(int64_t peek);
  // The Peek `shell` shows now, the page in front of the user there (Mac
  // pageCommandTarget, BrowserState.swift:4864-4870); 0 for none. A hidden
  // Peek never counts.
  int64_t Shown(phi_framework::ShellId shell) const;
  // Gives the Peek `shell` shows the keyboard (PeekPort::FocusPanel); false,
  // and nothing done, when it shows none.
  bool FocusShown(phi_framework::ShellId shell);
  // Back or Forward in `shell`'s Phi window (Mac BrowserState.swift:
  // 4628-4639): when a Peek is shown there it closes and the answer is true:
  // the caller skips the navigation.
  bool CloseForBackForward(phi_framework::ShellId shell);

 private:
  struct Record {
    phi_framework::ShellId shell = 0;
    int64_t opener_window = 0;
    int32_t opener_tab = 0;
    // The last ShowPanelAt answered true and nothing since hid it.
    bool shown = false;
  };
  struct Screen {
    int64_t window = 0;
    int32_t focused = 0;
    std::vector<int32_t> on_screen;
    std::optional<PeekRect> content;
    bool corner_island = false;
    // The backdrop page panel (0: none) and whether creating it was tried
    // (once per shell); the Browser and tab it is shown for (tab 0: hidden).
    int32_t backdrop = 0;
    bool backdrop_tried = false;
    int64_t backdrop_window = 0;
    int32_t backdrop_tab = 0;
    // Where the shown card was placed last, and the layout message the page
    // was told last (in its own coordinates).
    std::optional<PeekLayout> placed;
    std::optional<std::string> told;
  };

  // Tells the port (ShownChanged) of each shell whose shown Peek is another
  // than when it was last told, when it goes out of scope: every entry point
  // holds one, so the port hears of a change once, after it.
  class TellShownOnExit {
   public:
    explicit TellShownOnExit(Peek* peek) : peek_(peek) {}
    TellShownOnExit(const TellShownOnExit&) = delete;
    TellShownOnExit& operator=(const TellShownOnExit&) = delete;
    ~TellShownOnExit() { peek_->TellShown(); }

   private:
    Peek* peek_;
  };
  void TellShown();

  Screen* ScreenOf(phi_framework::ShellId shell);
  // Whether `record`'s opener tab is on screen in its Phi window.
  bool OnScreen(const Record& record) const;
  // The Peek `shell` is to show: the focused tab's, else its split
  // partner's; 0 for none.
  int64_t Visible(phi_framework::ShellId shell) const;
  void HideBackdrop(phi_framework::ShellId shell);
  // Shows, places or hides what `shell` shows.
  void Follow(phi_framework::ShellId shell);
  // Tells `shell`'s backdrop page the layout, unless it knows it already.
  void Tell(phi_framework::ShellId shell);
  // What follows a move of `peek`'s page into its opener's Browser (Open as
  // Tab, Open as Split View); `record` is the Peek's, already forgotten.
  void Adopted(int64_t peek, const Record& record);
  // Closes `peek` from a later task, unless it is gone by then.
  void CloseLater(int64_t peek);

  PeekPort& port_;
  PeekSize size_ = PeekSize::kLarge;
  bool enabled_ = true;
  std::map<int64_t, Record> peeks_;
  std::map<phi_framework::ShellId, Screen> screens_;
  // Peeks that are to close from a later task and are no longer kept.
  std::set<int64_t> doomed_;
  // Peeks that are to open as a new tab from a later task (OpenAsNewTab).
  std::set<int64_t> new_tabs_;
  // The Peek each shell's port was last told it shows (absent: none).
  std::map<phi_framework::ShellId, int64_t> told_shown_;
};

}  // namespace phi_client

#endif  // CLIENT_PEEK_H_
