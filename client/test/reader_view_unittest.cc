// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Reader View's open, refusal, arrival and close (and the hazards of its
// 30-second limit), driven through the module's interface with a fake port and
// a fake clock.

#include "client/reader_view.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/overlay_content.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using phi_framework::ShellId;

constexpr ShellId kShell = 5;
constexpr int64_t kWindow = 100;
constexpr int32_t kTab = 7;
constexpr int64_t kPanel = 900;
constexpr int32_t kReaderTab = 70;
constexpr char kReaderUrl[] =
    "chrome-extension://ickhcgejficcoofnjnnobadfdnfbilnm/reader.html#tab=7";

struct Shown {
  ShellId shell = 0;
  std::string text;
  int timeout_ms = -1;
  uint32_t id = 0;
};

class FakePort : public ReaderViewPort {
 public:
  int64_t NowMs() override { return now; }
  bool Broadcast(const std::string& type,
                 const std::string& payload_json) override {
    log.push_back("broadcast " + type + " " + payload_json);
    return broadcast_result;
  }
  uint32_t ShowNotice(ShellId shell, const NoticeSpec& notice) override {
    notices.push_back({shell, notice.text, notice.timeout_ms, ++next_id});
    log.push_back("notice " + notice.text);
    return next_id;
  }
  void CloseNotice(ShellId shell, uint32_t id) override {
    log.push_back("close-notice " + std::to_string(shell) + ":" +
                  std::to_string(id));
  }
  bool ShowPanel(ShellId shell, int64_t panel, bool focus) override {
    log.push_back("show " + std::to_string(shell) + ":" +
                  std::to_string(panel) + (focus ? ":focus" : ":nofocus"));
    return show_result;
  }
  void HidePanel(ShellId shell, int64_t panel) override {
    log.push_back("hide " + std::to_string(shell) + ":" +
                  std::to_string(panel));
  }
  void FocusPresentedInstance(ShellId shell) override {
    log.push_back("focus-page " + std::to_string(shell));
  }
  void CloseBrowser(int64_t window_id) override {
    log.push_back("close-browser " + std::to_string(window_id));
  }
  bool AdoptTab(int64_t panel,
                int32_t tab,
                int64_t origin_window,
                int32_t origin_tab) override {
    log.push_back("adopt " + std::to_string(panel) + ":" + std::to_string(tab) +
                  " " + std::to_string(origin_window) + ":" +
                  std::to_string(origin_tab));
    return adopt_result;
  }
  bool JoinTab(int64_t panel,
               int32_t tab,
               int64_t origin_window,
               int32_t origin_tab,
               const std::vector<int32_t>& earlier,
               bool background) override {
    std::string line =
        "join " + std::to_string(panel) + ":" + std::to_string(tab) + " " +
        std::to_string(origin_window) + ":" + std::to_string(origin_tab) +
        (background ? " background" : " active") + " after";
    for (const int32_t id : earlier) {
      line += " " + std::to_string(id);
    }
    log.push_back(line);
    return join_result;
  }
  void OpenLinkAsSplit(int64_t window,
                       int32_t partner,
                       const std::string& url) override {
    log.push_back("split " + std::to_string(window) + ":" +
                  std::to_string(partner) + " " + url);
  }
  bool HasFocus(int64_t window, int32_t tab) override {
    asked_focus.push_back(std::to_string(window) + ":" + std::to_string(tab));
    return focus;
  }

  int64_t now = 1000;
  bool broadcast_result = true;
  bool show_result = true;
  bool focus = true;
  bool adopt_result = true;
  bool join_result = true;
  std::vector<std::string> asked_focus;
  std::vector<std::string> log;
  std::vector<Shown> notices;
  uint32_t next_id = 0;
};

class ReaderViewTest : public testing::Test {
 protected:
  static ReaderTarget Target(int32_t tab = kTab) {
    ReaderTarget target;
    target.shell = kShell;
    target.window = kWindow;
    target.tab = tab;
    return target;
  }
  void Toggle(int32_t tab = kTab) { reader_.Toggle(Target(tab)); }
  size_t Count(const std::string& prefix) const {
    size_t n = 0;
    for (const std::string& line : port_.log) {
      n += line.rfind(prefix, 0) == 0 ? 1 : 0;
    }
    return n;
  }
  bool Logged(const std::string& line) const {
    for (const std::string& entry : port_.log) {
      if (entry == line) {
        return true;
      }
    }
    return false;
  }
  // A snapshot of panel `panel`: the reader page (tab kReaderTab) of
  // `origin`, or (0) without it: no tab left.
  void Changed(int64_t panel, int32_t origin) {
    std::vector<ReaderView::PanelTab> tabs;
    if (origin != 0) {
      tabs.push_back({kReaderTab, origin, kReaderUrl});
    }
    reader_.OnPanelChanged(panel, tabs);
  }
  // A snapshot of panel kPanel holding tab `tab` showing `url`, no reader
  // page.
  void Shows(int32_t tab, const std::string& url) {
    reader_.OnPanelChanged(kPanel, {{tab, 0, url}});
  }
  // The extension's reader page arrives in panel `panel` for `tab`: the
  // announcement, then the panel's first snapshot holding it.
  void Arrive(int64_t panel = kPanel, int32_t tab = kTab, bool focus = true) {
    port_.focus = focus;
    reader_.OnPanelCreated(panel, kShell, kWindow, tab);
    Changed(panel, tab);
  }
  // A request, then its panel shown: the reader is open.
  void Opened() {
    Toggle();
    Arrive();
    port_.log.clear();
  }
  std::string Refuse(const std::string& error) {
    return R"({"tabId":7,"active":false,"error":")" + error + "\"}";
  }

  FakePort port_;
  ReaderView reader_{port_};
};

// No reader, no request: the request goes out as Mac sends it
// (ReaderExtensionBridge.swift:329-332) and the preparing notice covers the
// wait for 30 s (the notice's own timeout).
TEST_F(ReaderViewTest, ToggleAsksTheExtensionAndShowsThePreparingNotice) {
  Toggle();
  EXPECT_TRUE(Logged(R"(broadcast reader.open {"tabId":7})"));
  ASSERT_EQ(port_.notices.size(), 1u);
  EXPECT_EQ(port_.notices[0].shell, kShell);
  EXPECT_EQ(port_.notices[0].text, "Preparing Reader View\xE2\x80\xA6");
  EXPECT_EQ(port_.notices[0].timeout_ms, 30000);
}

// A target without a tab: nothing.
TEST_F(ReaderViewTest, ATargetWithoutATabDoesNothing) {
  Toggle(0);
  EXPECT_TRUE(port_.log.empty());
}

// The extension stays silent. A press within the 30 s is
// swallowed (Mac BrowserState+Reader.swift:112-114); from 30 s on the
// request goes out again.
TEST_F(ReaderViewTest, SilenceSwallowsRepeatsForThirtySecondsThenAsksAgain) {
  Toggle();
  port_.now += 29999;
  Toggle();
  EXPECT_EQ(Count("broadcast"), 1u);
  EXPECT_EQ(port_.notices.size(), 1u);
  port_.now += 1;
  Toggle();
  EXPECT_EQ(Count("broadcast"), 2u);
  EXPECT_EQ(port_.notices.size(), 2u);
}

// Another tab's request does not swallow this tab's press.
TEST_F(ReaderViewTest, EachTabHasItsOwnRequest) {
  Toggle(7);
  Toggle(8);
  EXPECT_EQ(Count("broadcast"), 2u);
  EXPECT_TRUE(Logged(R"(broadcast reader.open {"tabId":8})"));
}

// Windows phi_reader.cc:417-423: a broadcast nobody
// received records no request and says so at once.
TEST_F(ReaderViewTest,
       ABroadcastNobodyReceivedSaysUnavailableAndKeepsNoRequest) {
  port_.broadcast_result = false;
  Toggle();
  ASSERT_EQ(port_.notices.size(), 1u);
  EXPECT_EQ(port_.notices[0].text, "Reader View is unavailable on this page");
  EXPECT_EQ(port_.notices[0].timeout_ms, kReaderRefusalNoticeMs);
  port_.broadcast_result = true;
  Toggle();
  EXPECT_EQ(Count("broadcast"), 2u);
}

// A refusal stays until dismissed, so a stale one
// would stand beside the next Reader notice; the module closes its own
// earlier refusal of that Phi window before it shows another one there.
TEST_F(ReaderViewTest, TheNextToggleClosesTheEarlierRefusalFirst) {
  Toggle();
  reader_.OnState(Refuse("no_article_detected"));
  const uint32_t refusal = port_.notices.back().id;
  port_.log.clear();
  Toggle();
  const std::vector<std::string> expected = {
      "close-notice 5:" + std::to_string(refusal),
      R"(broadcast reader.open {"tabId":7})",
      "notice Preparing Reader View\xE2\x80\xA6"};
  EXPECT_EQ(port_.log, expected);
}

TEST_F(ReaderViewTest, ANewRefusalClosesTheEarlierOne) {
  port_.broadcast_result = false;
  Toggle();
  const uint32_t first = port_.notices.back().id;
  Toggle(8);
  EXPECT_TRUE(Logged("close-notice 5:" + std::to_string(first)));
  EXPECT_EQ(port_.notices.size(), 2u);
  // Closed once only: the second toggle's refusal is the one kept.
  port_.broadcast_result = true;
  port_.log.clear();
  Toggle(9);
  EXPECT_EQ(Count("close-notice 5:" + std::to_string(first)), 0u);
  EXPECT_EQ(Count("close-notice"), 1u);
}

TEST_F(ReaderViewTest, ARefusalOfAnotherPhiWindowIsLeft) {
  port_.broadcast_result = false;
  Toggle();
  port_.broadcast_result = true;
  port_.log.clear();
  ReaderTarget other = Target(8);
  other.shell = 6;
  other.window = 200;
  reader_.Toggle(other);
  EXPECT_EQ(Count("close-notice"), 0u);
}

// A difference from Mac: off the record the
// extension is not asked (it hands the page to the normal profile's reader,
// as measured); "unavailable" is said at once, and every press
// says it again: no request is kept.
TEST_F(ReaderViewTest, OffTheRecordNothingIsAskedAndUnavailableIsSaid) {
  ReaderTarget target = Target();
  target.incognito = true;
  reader_.Toggle(target);
  reader_.Toggle(target);
  EXPECT_EQ(Count("broadcast"), 0u);
  ASSERT_EQ(port_.notices.size(), 2u);
  EXPECT_EQ(port_.notices[0].text, "Reader View is unavailable on this page");
  EXPECT_EQ(port_.notices[0].timeout_ms, kReaderRefusalNoticeMs);
}

// ReaderExtensionBridge.swift:113-146: a refusal drops the request
// and the preparing notice; the two words of "no article" have their text.
TEST_F(ReaderViewTest, ANoArticleRefusalSaysSoAndDropsTheRequest) {
  for (const char* error : {"no_article_detected", "below_coverage_floor"}) {
    port_ = FakePort();
    Toggle();
    reader_.OnState(Refuse(error));
    EXPECT_TRUE(Logged("close-notice 5:1")) << error;
    ASSERT_EQ(port_.notices.size(), 2u) << error;
    EXPECT_EQ(port_.notices[1].text, "No article found on this page");
    EXPECT_EQ(port_.notices[1].timeout_ms, kReaderRefusalNoticeMs);
    Toggle();
    EXPECT_EQ(Count("broadcast"), 2u) << error;
    reader_.OnState(Refuse("x"));  // Leaves no request behind.
  }
}

TEST_F(ReaderViewTest, AnyOtherRefusalSaysUnavailable) {
  Toggle();
  reader_.OnState(Refuse("extraction_failed"));
  ASSERT_EQ(port_.notices.size(), 2u);
  EXPECT_EQ(port_.notices[1].text, "Reader View is unavailable on this page");
}

// RB:120-127: a report without an error only moves the tick; the request
// stays.
TEST_F(ReaderViewTest, AReportWithoutAnErrorOnlyMovesTheTick) {
  Toggle();
  reader_.OnState(R"({"tabId":7,"active":true})");
  EXPECT_TRUE(reader_.ReaderActive(7));
  EXPECT_FALSE(reader_.ReaderActive(8));
  reader_.OnState(R"({"tabId":7,"active":false,"error":null})");
  EXPECT_FALSE(reader_.ReaderActive(7));
  EXPECT_EQ(Count("close-notice"), 0u);
  EXPECT_EQ(port_.notices.size(), 1u);
  Toggle();
  EXPECT_EQ(Count("broadcast"), 1u);
}

// Mac decodes the payload or drops it (RB:118).
TEST_F(ReaderViewTest, AReportThatDoesNotDecodeIsDropped) {
  Toggle();
  for (const char* payload :
       {"", "[]", R"({"tabId":"7","active":false,"error":"x"})",
        R"({"tabId":7.5,"active":false,"error":"x"})",
        R"({"tabId":7,"error":"x"})",
        R"({"tabId":7,"active":false,"error":3})"}) {
    reader_.OnState(payload);
  }
  EXPECT_EQ(Count("close-notice"), 0u);
  EXPECT_EQ(port_.notices.size(), 1u);
  EXPECT_FALSE(reader_.ReaderActive(7));
}

// A refusal for a tab with no request still says so, in the Phi window
// the tab's last request was in; for a tab never asked about, nowhere.
TEST_F(ReaderViewTest, ARefusalOfATabNeverAskedAboutShowsNothing) {
  reader_.OnState(Refuse("no_article_detected"));
  EXPECT_TRUE(port_.notices.empty());
}

// BS:5060-5091: the panel of a waiting request is shown over its
// origin, with the keyboard when the origin has the focus
// (BS:4899-4905); the notice and the request go.
TEST_F(ReaderViewTest, ThePanelOfAWaitingRequestIsShownWithTheKeyboard) {
  Toggle();
  reader_.OnPanelCreated(kPanel, kShell, kWindow, kTab);
  EXPECT_TRUE(reader_.IsPanel(kPanel));
  EXPECT_EQ(Count("show"), 0u);  // Not inside the announcement.
  Changed(kPanel, kTab);
  EXPECT_TRUE(Logged("close-notice 5:1"));
  EXPECT_TRUE(Logged("show 5:900:focus"));
  EXPECT_EQ(port_.asked_focus, (std::vector<std::string>{"100:7"}));
  // The request is gone: the next toggle closes the reader.
  port_.log.clear();
  Toggle();
  EXPECT_EQ(Count("broadcast"), 0u);
  EXPECT_TRUE(Logged("close-browser 900"));
}

TEST_F(ReaderViewTest, ThePanelOverAnUnfocusedOriginLeavesTheKeyboard) {
  Toggle();
  Arrive(kPanel, kTab, /*focus=*/false);
  EXPECT_TRUE(Logged("show 5:900:nofocus"));
}

// Only the first snapshot with the reader page is the arrival.
TEST_F(ReaderViewTest, LaterSnapshotsOfAShownPanelChangeNothing) {
  Toggle();
  Arrive();
  port_.log.clear();
  Changed(kPanel, kTab);
  EXPECT_TRUE(port_.log.empty());
}

// A snapshot of the panel before the reader page is in it waits for it.
TEST_F(ReaderViewTest, ASnapshotWithoutTheReaderPageBeforeTheArrivalWaits) {
  Toggle();
  reader_.OnPanelCreated(kPanel, kShell, kWindow, kTab);
  Changed(kPanel, 0);
  EXPECT_EQ(Count("close-browser"), 0u);
  EXPECT_EQ(Count("show"), 0u);
  Changed(kPanel, kTab);
  EXPECT_TRUE(Logged("show 5:900:focus"));
}

// Mac's `< 30` (BS:5078): at 29999 ms the panel is shown, at
// 30000 ms it is closed.
TEST_F(ReaderViewTest, APanelAt29999MsIsShown) {
  Toggle();
  port_.now += 29999;
  Arrive();
  EXPECT_TRUE(Logged("show 5:900:focus"));
  EXPECT_EQ(Count("close-browser"), 0u);
}

TEST_F(ReaderViewTest, APanelAt30000MsIsClosed) {
  Toggle();
  port_.now += 30000;
  Arrive();
  EXPECT_EQ(Count("show"), 0u);
  EXPECT_TRUE(Logged("close-browser 900"));
}

// A slow extraction: the panel comes after the limit, is closed,
// and nothing more is said (the notice ran out by itself).
TEST_F(ReaderViewTest, ALatePanelIsClosedSilently) {
  Toggle();
  port_.now += 45000;
  Arrive();
  EXPECT_TRUE(Logged("close-browser 900"));
  EXPECT_EQ(port_.notices.size(), 1u);
  EXPECT_FALSE(reader_.IsPanel(kPanel) && Count("show") > 0);
}

// BS:5079-5087: a panel nobody asked for (a restored reader page) is closed.
TEST_F(ReaderViewTest, APanelNobodyAskedForIsClosed) {
  Arrive();
  EXPECT_EQ(Count("show"), 0u);
  EXPECT_TRUE(Logged("close-browser 900"));
}

// A panel whose origin's Phi window is unknown cannot be shown: closed.
TEST_F(ReaderViewTest, APanelWithoutAPhiWindowIsClosed) {
  Toggle();
  reader_.OnPanelCreated(kPanel, 0, kWindow, kTab);
  Changed(kPanel, kTab);
  EXPECT_TRUE(Logged("close-browser 900"));
  EXPECT_EQ(Count("show"), 0u);
}

// BS:6231: the origin tab closes while its request waits: the
// request and the notice go at once; the panel that still comes is closed.
TEST_F(ReaderViewTest, TheOriginTabClosingDropsItsRequest) {
  Toggle();
  reader_.OnWindowTabs(kWindow, {3, 8});
  EXPECT_TRUE(Logged("close-notice 5:1"));
  Arrive();
  EXPECT_TRUE(Logged("close-browser 900"));
  EXPECT_EQ(Count("show"), 0u);
}

// The origin navigating keeps its request (Mac does not clear
// it): a snapshot that still holds the tab changes nothing.
TEST_F(ReaderViewTest, TheOriginStillThereKeepsItsRequest) {
  Toggle();
  reader_.OnWindowTabs(kWindow, {3, 7});
  reader_.OnWindowTabs(kWindow + 1, {});  // Another window's list.
  EXPECT_EQ(Count("close-notice"), 0u);
  Arrive();
  EXPECT_TRUE(Logged("show 5:900:focus"));
}

// BS:5228: the origin's window closes: its requests and notices
// go; nothing of them acts later.
TEST_F(ReaderViewTest, TheOriginWindowClosingDropsItsRequests) {
  Toggle(7);
  Toggle(8);
  reader_.OnBrowserClosing(kWindow);
  EXPECT_EQ(Count("close-notice"), 2u);
  Arrive();
  EXPECT_TRUE(Logged("close-browser 900"));
  EXPECT_EQ(Count("show"), 0u);
}

// A request read after its limit is replaced, never added to: the
// new one's time counts.
TEST_F(ReaderViewTest, AnExpiredRequestIsReplacedByTheNextPress) {
  Toggle();
  port_.now += 30000;
  Toggle();
  port_.now += 20000;  // 50 s after the first, 20 s after the second.
  Arrive();
  EXPECT_TRUE(Logged("show 5:900:focus"));
  // Both notices were closed: the first when it was replaced.
  EXPECT_TRUE(Logged("close-notice 5:1"));
  EXPECT_TRUE(Logged("close-notice 5:2"));
}

// BS:5108-5117: one reader per origin. A request is used up by
// the panel it brings and a toggle on an open reader closes it, so another
// panel for the same origin has no request: it is closed and the shown
// reader stays (Mac's replacement of the older one has no way in here).
TEST_F(ReaderViewTest, AnotherPanelForAnOriginWithAReaderIsClosed) {
  Opened();
  reader_.OnPanelCreated(901, kShell, kWindow, kTab);
  Changed(901, kTab);
  EXPECT_EQ(port_.log, (std::vector<std::string>{"close-browser 901"}));
  port_.log.clear();
  Toggle();
  EXPECT_TRUE(Logged("close-browser 900"));
}

// The toggle with the reader open closes it (BR:103-106 ->
// BS:5181-5188): hidden (the keyboard goes back to the page if it was in
// the panel, rule 57) and its Browser closed; nothing is asked.
TEST_F(ReaderViewTest, ToggleWithTheReaderOpenClosesIt) {
  Opened();
  Toggle();
  EXPECT_EQ(port_.log,
            (std::vector<std::string>{"hide 5:900", "close-browser 900"}));
  // Then a toggle asks again.
  port_.log.clear();
  Toggle();
  EXPECT_TRUE(Logged(R"(broadcast reader.open {"tabId":7})"));
}

// RP:394-398: Ctrl+Alt+R in the reader page closes it; the
// keyboard goes back to the origin's page (RP:212-228).
TEST_F(ReaderViewTest, TheKeyInThePanelClosesItAndFocusesThePage) {
  Opened();
  reader_.CloseFromPanel(kPanel);
  EXPECT_EQ(port_.log, (std::vector<std::string>{
                           "hide 5:900", "close-browser 900", "focus-page 5"}));
  port_.log.clear();
  reader_.CloseFromPanel(kPanel);  // Closed already: nothing.
  reader_.CloseFromPanel(12345);
  EXPECT_TRUE(port_.log.empty());
}

// The reader page closed itself (its close control, its Esc): the
// panel Browser is left with another tab (shell header rule 57) and the
// client closes it; the keyboard goes back to the page (the user
// was in the reader page; as measured, it was
// nowhere after the close otherwise).
TEST_F(ReaderViewTest, TheReaderPageLeavingClosesThePanelBrowser) {
  Opened();
  Changed(kPanel, 0);
  EXPECT_EQ(port_.log,
            (std::vector<std::string>{"close-browser 900", "focus-page 5"}));
  port_.log.clear();
  Changed(kPanel, 0);  // Once.
  EXPECT_TRUE(port_.log.empty());
  Toggle();
  EXPECT_TRUE(Logged(R"(broadcast reader.open {"tabId":7})"));
}

// The panel Browser gone: forgotten.
TEST_F(ReaderViewTest, AClosedPanelIsForgotten) {
  Opened();
  reader_.OnBrowserClosing(kPanel);
  EXPECT_FALSE(reader_.IsPanel(kPanel));
  Toggle();
  EXPECT_TRUE(Logged(R"(broadcast reader.open {"tabId":7})"));
  EXPECT_EQ(Count("close-browser"), 0u);
}

// A panel the shell refused to show stays its origin's reader (the
// framework shows nothing by itself; the client shows it again): the toggle
// closes it.
TEST_F(ReaderViewTest, APanelTheShellRefusedStaysTheReader) {
  port_.show_result = false;
  Toggle();
  Arrive();
  EXPECT_EQ(Count("close-browser"), 0u);
  port_.log.clear();
  Toggle();
  EXPECT_TRUE(Logged("close-browser 900"));
  EXPECT_EQ(Count("broadcast"), 0u);
}

// --- The reader follows its origin tab ------------------------------------

// Both refusal notices go by themselves after
// 3 s, Mac's OverlayToastCenter.defaultDuration (OverlayToastCenter.swift:
// 25; BrowserState.swift:4940-4942 showReaderToast's default).
TEST_F(ReaderViewTest, RefusalNoticesGoAfterThreeSeconds) {
  port_.broadcast_result = false;
  Toggle();
  port_.broadcast_result = true;
  Toggle(8);
  reader_.OnState(
      R"({"tabId":8,"active":false,"error":"no_article_detected"})");
  ASSERT_EQ(port_.notices.size(), 3u);
  EXPECT_EQ(port_.notices[0].timeout_ms, 3000);
  EXPECT_EQ(port_.notices[2].text, "No article found on this page");
  EXPECT_EQ(port_.notices[2].timeout_ms, 3000);
}

// Mac SpaceSessionController.swift:810-838: another tab focused
// shows nothing (the framework hid the panel, shell header rule 57); the
// origin focused again shows its panel, with the keyboard
// (BrowserState.swift:4899-4905).
TEST_F(ReaderViewTest, ThePanelIsShownAgainWhenItsTabIsFocusedAgain) {
  reader_.OnFocus(kShell, kWindow, kTab, {kTab});
  Opened();
  reader_.OnFocus(kShell, kWindow, 8, {8});
  EXPECT_TRUE(port_.log.empty());
  reader_.OnFocus(kShell, kWindow, kTab, {kTab});
  EXPECT_EQ(port_.log, (std::vector<std::string>{"show 5:900:focus"}));
}

// The same focus reported again (every snapshot of the presented instance)
// shows nothing again: the keyboard is not taken back from wherever the
// user put it.
TEST_F(ReaderViewTest, TheSameFocusShowsNothingAgain) {
  reader_.OnFocus(kShell, kWindow, kTab, {kTab});
  Opened();
  reader_.OnFocus(kShell, kWindow, kTab, {kTab});
  EXPECT_TRUE(port_.log.empty());
}

// Over a Space switch (Mac :1197-1205, reshowOverlayPanelsAfterPresent):
// another instance presented, then the origin's again.
TEST_F(ReaderViewTest, ThePanelIsShownAgainWhenItsInstanceIsPresentedAgain) {
  reader_.OnFocus(kShell, kWindow, kTab, {kTab});
  Opened();
  reader_.OnFocus(kShell, 200, 31, {31});
  reader_.OnFocus(kShell, 0, 0, {});
  EXPECT_TRUE(port_.log.empty());
  reader_.OnFocus(kShell, kWindow, kTab, {kTab});
  EXPECT_EQ(port_.log, (std::vector<std::string>{"show 5:900:focus"}));
}

// A panel whose first ShowPanel was refused (the origin was
// not on screen when the page arrived) is shown when its tab comes back.
TEST_F(ReaderViewTest, ARefusedPanelIsShownWhenItsTabComesBack) {
  reader_.OnFocus(kShell, kWindow, 8, {8});
  port_.show_result = false;
  Toggle();
  Arrive(kPanel, kTab, /*focus=*/false);
  port_.show_result = true;
  port_.log.clear();
  reader_.OnFocus(kShell, kWindow, kTab, {kTab});
  EXPECT_EQ(port_.log, (std::vector<std::string>{"show 5:900:focus"}));
}

// A refused show while the origin is on screen is tried again at the next
// report, until it is shown; then no more.
TEST_F(ReaderViewTest, ARefusedShowIsTriedAgainWhileTheTabIsOnScreen) {
  reader_.OnFocus(kShell, kWindow, kTab, {kTab});
  port_.show_result = false;
  Opened();
  reader_.OnFocus(kShell, kWindow, kTab, {kTab});
  EXPECT_EQ(Count("show"), 1u);
  port_.show_result = true;
  reader_.OnFocus(kShell, kWindow, kTab, {kTab});
  reader_.OnFocus(kShell, kWindow, kTab, {kTab});
  EXPECT_EQ(Count("show"), 2u);
}

// Mac BrowserState.swift:4891-4894: in a split every pane's reader
// is shown; only the focused pane's takes the keyboard.
TEST_F(ReaderViewTest, InASplitEveryPanesReaderIsShown) {
  reader_.OnFocus(kShell, kWindow, kTab, {kTab, 8});
  Opened();
  Toggle(8);
  Arrive(901, 8, /*focus=*/false);
  reader_.OnFocus(kShell, kWindow, 3, {3});
  port_.log.clear();
  reader_.OnFocus(kShell, kWindow, 8, {kTab, 8});
  EXPECT_EQ(port_.log, (std::vector<std::string>{"show 5:900:nofocus",
                                                 "show 5:901:focus"}));
}

// Another Phi window's focus shows nothing of this one's.
TEST_F(ReaderViewTest, AnotherPhiWindowsFocusShowsNothing) {
  Opened();
  reader_.OnFocus(6, 300, kTab, {kTab});
  EXPECT_TRUE(port_.log.empty());
}

// Mac BrowserState.swift:4771-4792, :6225-6231: the origin left
// its Browser's tab list (closed, moved to another Space or Phi window):
// its reader closes; it does not follow.
TEST_F(ReaderViewTest, TheOriginLeavingItsBrowserClosesTheReader) {
  Opened();
  reader_.OnWindowTabs(kWindow, {8, 9});
  EXPECT_EQ(port_.log,
            (std::vector<std::string>{"hide 5:900", "close-browser 900"}));
  EXPECT_EQ(reader_.ReaderOf(kTab), 0);
  port_.log.clear();
  reader_.OnWindowTabs(kWindow, {8, 9});
  EXPECT_TRUE(port_.log.empty());
}

// Another Browser's list says nothing about this origin.
TEST_F(ReaderViewTest, AnotherBrowsersTabsLeaveTheReader) {
  Opened();
  reader_.OnWindowTabs(200, {8});
  EXPECT_TRUE(port_.log.empty());
  EXPECT_EQ(reader_.ReaderOf(kTab), kPanel);
}

// Mac teardownReaderOverlayForWindowClose (BrowserState.swift:5223-5231):
// the origin's Browser closing drops the records; the framework closes the
// panel Browser (shell header rule 57).
TEST_F(ReaderViewTest, TheOriginBrowserClosingForgetsItsReaders) {
  Opened();
  reader_.OnBrowserClosing(kWindow);
  EXPECT_TRUE(port_.log.empty());
  EXPECT_EQ(reader_.ReaderOf(kTab), 0);
  EXPECT_FALSE(reader_.IsPanel(kPanel));
}

// Mac BrowserState.swift:5060-5091 (a reader page without a
// request for its origin is closed): the panel's first reader page is of
// another origin.
TEST_F(ReaderViewTest, APanelWithAnotherOriginsReaderIsClosed) {
  Toggle();
  reader_.OnPanelCreated(kPanel, kShell, kWindow, kTab);
  Changed(kPanel, 8);
  EXPECT_TRUE(Logged("close-browser 900"));
  EXPECT_FALSE(reader_.IsPanel(kPanel));
}

// What the keys and the menu ask of an arrived panel.
TEST_F(ReaderViewTest, AnArrivedPanelNamesItsOrigin) {
  Toggle();
  reader_.OnPanelCreated(kPanel, kShell, kWindow, kTab);
  EXPECT_FALSE(reader_.OriginOf(kPanel).has_value());
  EXPECT_EQ(reader_.ReaderOf(kTab), 0);
  Changed(kPanel, kTab);
  const std::optional<ReaderView::Origin> origin = reader_.OriginOf(kPanel);
  ASSERT_TRUE(origin.has_value());
  const ReaderView::Origin named = origin.value_or(ReaderView::Origin{});
  EXPECT_EQ(named.shell, kShell);
  EXPECT_EQ(named.window, kWindow);
  EXPECT_EQ(named.tab, kTab);
  EXPECT_EQ(reader_.ReaderOf(kTab), kPanel);
  EXPECT_FALSE(reader_.OriginOf(12345).has_value());
}

// Rule 57's refill: the reader page went (its own close) and Chromium put a
// new tab page of another id into the panel Browser: that is no link the
// user followed; the panel Browser is closed as before.
TEST_F(ReaderViewTest, ANewTabPageAfterTheReaderPageWentIsNoLink) {
  Opened();
  Shows(71, "chrome://newtab/");
  EXPECT_EQ(port_.log,
            (std::vector<std::string>{"close-browser 900", "focus-page 5"}));
}

// Mac BrowserState.swift:5147-5177 (installReaderOverlayNavigation
// Watch -> expandReaderOverlayIntoTab -> adoptPeekTabIntoStrip(activate:
// true)): the reader page's tab left the reader page for a link: it becomes
// a normal tab of the origin's Browser, the reader record goes (the menu's
// tick with it), the emptied panel Browser is closed and the keyboard goes
// to the page now in front.
TEST_F(ReaderViewTest, ALinkInTheReaderPageBecomesANormalTab) {
  Opened();
  reader_.OnState(R"({"tabId":7,"active":true})");
  ASSERT_TRUE(reader_.ReaderActive(kTab));
  Shows(kReaderTab, "http://127.0.0.1:8000/next.html");
  EXPECT_EQ(port_.log,
            (std::vector<std::string>{"adopt 900:70 100:7", "close-browser 900",
                                      "focus-page 5"}));
  EXPECT_EQ(reader_.ReaderOf(kTab), 0);
  EXPECT_FALSE(reader_.IsPanel(kPanel));
  EXPECT_FALSE(reader_.ReaderActive(kTab));
  // Once; and the origin's next toggle asks again.
  port_.log.clear();
  Shows(kReaderTab, "http://127.0.0.1:8000/next.html");
  EXPECT_TRUE(port_.log.empty());
  Toggle();
  EXPECT_TRUE(Logged(R"(broadcast reader.open {"tabId":7})"));
}

// Mac's filter (BS:5151-5154): an empty address and about:blank are no
// destination yet; the reader stays until a real one.
TEST_F(ReaderViewTest, AnEmptyOrBlankAddressInThePanelWaits) {
  Opened();
  Shows(kReaderTab, "");
  Shows(kReaderTab, "about:blank");
  EXPECT_TRUE(port_.log.empty());
  EXPECT_EQ(reader_.ReaderOf(kTab), kPanel);
  Shows(kReaderTab, "http://127.0.0.1:8000/next.html");
  EXPECT_TRUE(Logged("adopt 900:70 100:7"));
}

// The move refused (an agent's drive, the origin Browser gone): the page
// cannot be kept; the reader closes as if its page had gone.
TEST_F(ReaderViewTest, ARefusedAdoptionClosesTheReader) {
  Opened();
  port_.adopt_result = false;
  Shows(kReaderTab, "http://127.0.0.1:8000/next.html");
  EXPECT_EQ(port_.log,
            (std::vector<std::string>{"adopt 900:70 100:7", "hide 5:900",
                                      "close-browser 900", "focus-page 5"}));
  EXPECT_EQ(reader_.ReaderOf(kTab), 0);
}

// Before the arrival a panel's other tab is not adopted: there is no
// reader yet (the arrival waits, as before).
TEST_F(ReaderViewTest, APanelTabBeforeTheArrivalIsNotAdopted) {
  Toggle();
  reader_.OnPanelCreated(kPanel, kShell, kWindow, kTab);
  port_.log.clear();
  Shows(kReaderTab, "http://127.0.0.1:8000/next.html");
  EXPECT_EQ(Count("adopt"), 0u);
  EXPECT_EQ(Count("close-browser"), 0u);
}

// "Open Link in Split View" in the reader page (Mac
// BrowserState.swift:4657-4706 openOverlaySurfaceAsSplit, the reader
// branch :4677-4682): the reader record goes (the menu's tick with it), the
// reader page's tab joins the origin's strip (adoptPeekTabIntoStrip,
// :4691), a new tab on the link pairs with it on the right
// (openNewTabAsSplit, :4692-4694), the emptied panel Browser is closed and
// the keyboard goes to the page in front: the link's pane.
TEST_F(ReaderViewTest, ALinkOpenedAsSplitPairsTheReaderPageWithIt) {
  Opened();
  reader_.OnState(R"({"tabId":7,"active":true})");
  EXPECT_TRUE(
      reader_.OpenLinkAsSplit(kPanel, kReaderTab, "http://127.0.0.1:8/l"));
  EXPECT_EQ(port_.log,
            (std::vector<std::string>{"adopt 900:70 100:7",
                                      "split 100:70 http://127.0.0.1:8/l",
                                      "close-browser 900", "focus-page 5"}));
  EXPECT_EQ(reader_.ReaderOf(kTab), 0);
  EXPECT_FALSE(reader_.IsPanel(kPanel));
  EXPECT_FALSE(reader_.ReaderActive(kTab));
  // The tab's later snapshot is no second adoption; the origin's next
  // toggle asks again.
  port_.log.clear();
  Shows(kReaderTab, "http://127.0.0.1:8000/next.html");
  EXPECT_TRUE(port_.log.empty());
  Toggle();
  EXPECT_TRUE(Logged(R"(broadcast reader.open {"tabId":7})"));
}

// Mac :4683-4685: a surface that is no presented reader answers false and
// nothing happens: another Browser, another tab of the panel, a panel whose
// reader page has not arrived.
TEST_F(ReaderViewTest, ALinkAsSplitFromAnUnknownSurfaceDoesNothing) {
  Opened();
  EXPECT_FALSE(reader_.OpenLinkAsSplit(kPanel + 1, kReaderTab, "http://a/"));
  EXPECT_FALSE(reader_.OpenLinkAsSplit(kPanel, kReaderTab + 1, "http://a/"));
  EXPECT_TRUE(port_.log.empty());
  EXPECT_EQ(reader_.ReaderOf(kTab), kPanel);

  Toggle(8);
  reader_.OnPanelCreated(kPanel + 2, kShell, kWindow, 8);
  port_.log.clear();
  EXPECT_FALSE(reader_.OpenLinkAsSplit(kPanel + 2, kReaderTab, "http://a/"));
  EXPECT_TRUE(port_.log.empty());
}

// The move refused (as ARefusedAdoptionClosesTheReader, a Linux choice: Mac's
// adoption cannot fail): no link tab is opened; the reader closes as if its
// page had gone.
TEST_F(ReaderViewTest, ARefusedAdoptionOpensNoSplit) {
  Opened();
  port_.adopt_result = false;
  EXPECT_TRUE(reader_.OpenLinkAsSplit(kPanel, kReaderTab, "http://a/"));
  EXPECT_EQ(port_.log,
            (std::vector<std::string>{"adopt 900:70 100:7", "hide 5:900",
                                      "close-browser 900", "focus-page 5"}));
  EXPECT_EQ(reader_.ReaderOf(kTab), 0);
}

// Mac BrowserState.swift:5210-5219
// (closeReaderOverlayForBackForwardNavigation): Back or Forward on the
// focused tab with an open reader closes it, the keyboard goes to the
// origin's page, and the caller skips the navigation.
TEST_F(ReaderViewTest, BackOnTheFocusedTabWithAReaderClosesIt) {
  Opened();
  EXPECT_TRUE(reader_.CloseForBackForward(kTab));
  EXPECT_EQ(port_.log, (std::vector<std::string>{
                           "hide 5:900", "close-browser 900", "focus-page 5"}));
  EXPECT_EQ(reader_.ReaderOf(kTab), 0);
  // The second press navigates.
  port_.log.clear();
  EXPECT_FALSE(reader_.CloseForBackForward(kTab));
  EXPECT_TRUE(port_.log.empty());
}

// As today: a focused tab without a reader, another tab's (hidden) reader,
// and a request still waiting (Mac's guard reads the reader record only).
TEST_F(ReaderViewTest, BackWithoutAnOpenReaderOnTheFocusedTabIsNotTaken) {
  EXPECT_FALSE(reader_.CloseForBackForward(kTab));
  Opened();
  EXPECT_FALSE(reader_.CloseForBackForward(8));
  EXPECT_EQ(reader_.ReaderOf(kTab), kPanel);
  Toggle(8);  // A request for tab 8, waiting.
  port_.log.clear();
  EXPECT_FALSE(reader_.CloseForBackForward(8));
  EXPECT_TRUE(port_.log.empty());
  Toggle(8);  // Still swallowed: the request stayed.
  EXPECT_EQ(Count("broadcast"), 0u);
  EXPECT_FALSE(reader_.CloseForBackForward(0));
  EXPECT_TRUE(port_.log.empty());
}

// Mac BrowserState.swift:5197-5208
// (closeReaderOverlayForAddressBarNavigation): the address bar navigates the
// origin: its reader closes first; the keyboard is left where the address
// panel puts it.
TEST_F(ReaderViewTest, AnAddressBarNavigationClosesTheOriginsReader) {
  Opened();
  reader_.CloseForAddressBarNavigation(kTab);
  EXPECT_EQ(port_.log,
            (std::vector<std::string>{"hide 5:900", "close-browser 900"}));
  EXPECT_EQ(reader_.ReaderOf(kTab), 0);
}

// Mac's guard (`reader(forOrigin:) != nil`): a waiting request and another
// tab's reader are not touched.
TEST_F(ReaderViewTest, AnAddressBarNavigationLeavesOtherTabsAndRequests) {
  Opened();
  reader_.CloseForAddressBarNavigation(8);
  EXPECT_TRUE(port_.log.empty());
  EXPECT_EQ(reader_.ReaderOf(kTab), kPanel);
  Toggle(8);
  port_.log.clear();
  reader_.CloseForAddressBarNavigation(8);
  Toggle(8);  // Still swallowed: the request stayed.
  EXPECT_TRUE(port_.log.empty());
}

// The page's own menu row "Open in reading mode" enters,
// never toggles (Mac BrowserState+Reader.swift:68-90 handleOpenReaderView).
// The plain case is the toggle's open: the request and the preparing notice.
TEST_F(ReaderViewTest, ThePagesMenuRowAsksTheExtension) {
  reader_.Enter(Target());
  EXPECT_TRUE(Logged(R"(broadcast reader.open {"tabId":7})"));
  ASSERT_EQ(port_.notices.size(), 1u);
  EXPECT_EQ(port_.notices[0].text, "Preparing Reader View\xE2\x80\xA6");
  EXPECT_EQ(port_.notices[0].timeout_ms, 30000);
}

// BR:83, readerOverlayState.reader(forOrigin:) != nil: an open
// reader stays open; nothing is asked.
TEST_F(ReaderViewTest, ThePagesMenuRowLeavesAnOpenReaderOpen) {
  Opened();
  reader_.Enter(Target());
  EXPECT_TRUE(port_.log.empty());
  EXPECT_EQ(reader_.ReaderOf(kTab), kPanel);
}

// BR:82, tab.extensionReaderActive: the extension reports Reader
// active for the tab: nothing.
TEST_F(ReaderViewTest, ThePagesMenuRowDoesNothingWhileReaderIsActive) {
  reader_.OnState(R"({"tabId":7,"active":true})");
  reader_.Enter(Target());
  EXPECT_TRUE(port_.log.empty());
}

// BR:84, hasPendingReaderOverlayRequest, BS:4965-4968: a request
// younger than 30 s swallows the row; from 30 s on it asks again.
TEST_F(ReaderViewTest, ThePagesMenuRowWaitsForAPendingRequest) {
  Toggle();
  port_.now += 29999;
  reader_.Enter(Target());
  EXPECT_EQ(Count("broadcast"), 1u);
  EXPECT_EQ(port_.notices.size(), 1u);
  port_.now += 1;
  reader_.Enter(Target());
  EXPECT_EQ(Count("broadcast"), 2u);
}

// As the toggle: off the record nothing is asked and the
// refusal says so at once.
TEST_F(ReaderViewTest, ThePagesMenuRowOffTheRecordSaysUnavailable) {
  ReaderTarget target = Target();
  target.incognito = true;
  reader_.Enter(target);
  EXPECT_EQ(Count("broadcast"), 0u);
  ASSERT_EQ(port_.notices.size(), 1u);
  EXPECT_EQ(port_.notices[0].text, "Reader View is unavailable on this page");
}

// A target without a tab: nothing.
TEST_F(ReaderViewTest, ThePagesMenuRowWithoutATabDoesNothing) {
  reader_.Enter(Target(0));
  EXPECT_TRUE(port_.log.empty());
}

// A tab Chromium opens while the reader has the keyboard lands
// in the panel Browser (as measured: Ctrl+click and a middle
// click on a link of the reader page). As on Mac, where the reader page is
// a tab of the origin's own Browser and such a tab is a new tab of the
// window (BrowserState.swift:3596-3788 handleNewTabFromChromium), it joins
// the origin's Browser at once. A background one stays in the background:
// the origin is made the active tab again and its reader is shown with the
// keyboard (the move made the new tab the active one and the framework hid
// the panel, shell header rule 57). Nothing is closed.
class ReaderJoinTest : public ReaderViewTest {
 protected:
  static constexpr char kLink[] = "http://127.0.0.1:8000/next.html";
  // A snapshot of panel `panel` with the reader page of `origin` (tab
  // `reader`), active unless one of `others` is, and `others`.
  void PanelHolds(std::vector<ReaderView::PanelTab> others,
                  int64_t panel = kPanel,
                  int32_t reader = kReaderTab,
                  int32_t origin = kTab) {
    bool other_active = false;
    for (const ReaderView::PanelTab& tab : others) {
      other_active = other_active || tab.active;
    }
    std::vector<ReaderView::PanelTab> tabs = {
        {reader, origin, kReaderUrl, !other_active}};
    tabs.insert(tabs.end(), others.begin(), others.end());
    reader_.OnPanelChanged(panel, tabs);
  }
};

TEST_F(ReaderJoinTest, ABackgroundTabJoinsTheOriginAndTheReaderStays) {
  reader_.OnFocus(kShell, kWindow, kTab, {kTab});
  Opened();
  PanelHolds({{71, 0, kLink, false}});
  EXPECT_EQ(port_.log,
            (std::vector<std::string>{"join 900:71 100:7 background after",
                                      "show 5:900:focus"}));
  EXPECT_EQ(reader_.ReaderOf(kTab), kPanel);
  // The joined tab is gone from the panel's next snapshot: nothing more.
  port_.log.clear();
  PanelHolds({});
  EXPECT_TRUE(port_.log.empty());
}

// With the origin not focused (the other pane of a split has the keyboard)
// the reader is shown again without it.
TEST_F(ReaderJoinTest, ABackgroundTabOfAnUnfocusedOriginLeavesTheKeyboard) {
  Opened();
  port_.focus = false;
  PanelHolds({{71, 0, kLink, false}});
  EXPECT_EQ(port_.log,
            (std::vector<std::string>{"join 900:71 100:7 background after",
                                      "show 5:900:nofocus"}));
}

// An active one (Ctrl+H, any other command that opens
// a foreground tab) is the window's active tab after the move: the reader
// hides with its origin as at any tab switch and is shown again when the
// origin is focused again.
TEST_F(ReaderJoinTest, AnActiveTabJoinsAsTheActiveTabAndTheReaderWaits) {
  reader_.OnFocus(kShell, kWindow, kTab, {kTab});
  Opened();
  PanelHolds({{71, 0, "chrome://history/", true}});
  EXPECT_EQ(port_.log,
            (std::vector<std::string>{"join 900:71 100:7 active after"}));
  EXPECT_EQ(reader_.ReaderOf(kTab), kPanel);
  reader_.OnFocus(kShell, kWindow, 71, {71});
  port_.log.clear();
  reader_.OnFocus(kShell, kWindow, kTab, {kTab});
  EXPECT_EQ(port_.log, (std::vector<std::string>{"show 5:900:focus"}));
}

// Chromium places a second background link of the same opener after the
// first (TabStripModel's opener order); the join is told the background
// tabs this reader joined before, the port places after those that still
// follow the origin.
TEST_F(ReaderJoinTest, ASecondBackgroundTabIsToldTheFirst) {
  Opened();
  PanelHolds({{71, 0, kLink, false}});
  PanelHolds({{72, 0, kLink, false}});
  EXPECT_TRUE(Logged("join 900:72 100:7 background after 71"));
  // An active one is placed right after the origin, as Chromium places a
  // foreground link.
  PanelHolds({{73, 0, kLink, true}});
  EXPECT_TRUE(Logged("join 900:73 100:7 active after"));
}

// The panel never keeps a second tab, also when the reader
// page's tab follows a link in the same snapshot: the other tab joins
// first, then the reader page's tab is adopted.
TEST_F(ReaderJoinTest, AnotherTabJoinsBeforeTheReaderPageIsAdopted) {
  Opened();
  reader_.OnPanelChanged(kPanel,
                         {{kReaderTab, 0, kLink, true}, {71, 0, kLink, false}});
  ASSERT_GE(port_.log.size(), 2u);
  EXPECT_EQ(port_.log[0], "join 900:71 100:7 background after");
  EXPECT_EQ(port_.log[1], "adopt 900:70 100:7");
}

// A refused move (the framework's agent gate, the tab gone) leaves the tab
// where it is; the reader is not touched, and the next snapshot tries
// again.
TEST_F(ReaderJoinTest, ARefusedJoinTouchesNothingElse) {
  Opened();
  port_.join_result = false;
  PanelHolds({{71, 0, kLink, false}});
  EXPECT_EQ(port_.log,
            (std::vector<std::string>{"join 900:71 100:7 background after"}));
  EXPECT_EQ(reader_.ReaderOf(kTab), kPanel);
}

// The other pane's reader in a split is not touched by a tab joining from
// this pane's panel.
TEST_F(ReaderJoinTest, TheOtherPanesReaderIsUntouched) {
  reader_.OnFocus(kShell, kWindow, kTab, {kTab, 8});
  Opened();
  Toggle(8);
  Arrive(901, 8, /*focus=*/false);
  port_.log.clear();
  PanelHolds({{71, 0, kLink, false}});
  for (const std::string& line : port_.log) {
    EXPECT_EQ(line.find("901"), std::string::npos) << line;
  }
  EXPECT_EQ(reader_.ReaderOf(8), 901);
}

// Before the arrival nothing joins (no reader yet), and once the reader
// page has gone the panel's leftover (the new tab page Chromium refills it
// with) is no tab of the user's: the panel closes as before.
TEST_F(ReaderJoinTest, NothingJoinsWithoutTheReaderPage) {
  Toggle();
  reader_.OnPanelCreated(kPanel, kShell, kWindow, kTab);
  port_.log.clear();
  reader_.OnPanelChanged(kPanel, {{71, 0, kLink, true}});
  EXPECT_EQ(Count("join"), 0u);
}

}  // namespace
}  // namespace phi_client
