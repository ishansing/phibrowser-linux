// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The Peek controller through its own interface: the
// card's geometry (Mac PeekPanelController.swift:1171-1219), the registry,
// showing, following and closing against a recording port that stands for
// the shell host (phi_linux_shell_api.h rules 57-59) and the framework.

#include "client/peek.h"

#include <algorithm>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/test/json_member.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

PeekRect R(int32_t x, int32_t y, int32_t width, int32_t height) {
  return {x, y, width, height};
}

// Worked by hand from Mac's numbers: side inset max(24, width * 0.04) for
// Large; the strip (48) is taken out of the right margin, and with a margin
// under 72 (strip and 24 of shadow) the card narrows instead.
TEST(PeekLayoutTest, LargeOnAWideAreaKeepsTheProportionalMargin) {
  const PeekLayout layout = LayoutPeek(R(0, 40, 2000, 700), PeekSize::kLarge);
  EXPECT_EQ(layout.card, R(80, 40, 1840, 700));
  EXPECT_EQ(layout.strip, R(1920, 40, 48, 700));
}

TEST(PeekLayoutTest, TheStripNarrowsTheCardWhenTheMarginIsTooSmall) {
  // Inset 40: the card would end at 1160, its strip and shadow need 72.
  const PeekLayout layout = LayoutPeek(R(200, 40, 1000, 700), PeekSize::kLarge);
  EXPECT_EQ(layout.card, R(240, 40, 888, 700));
  EXPECT_EQ(layout.strip, R(1128, 40, 48, 700));
}

TEST(PeekLayoutTest, MediumAndSmallTakeTheirFraction) {
  EXPECT_EQ(LayoutPeek(R(0, 0, 1000, 600), PeekSize::kMedium).card,
            R(100, 0, 800, 600));
  EXPECT_EQ(LayoutPeek(R(0, 0, 1000, 600), PeekSize::kMedium).strip,
            R(900, 0, 48, 600));
  EXPECT_EQ(LayoutPeek(R(0, 0, 1000, 600), PeekSize::kSmall).card,
            R(160, 0, 680, 600));
  EXPECT_EQ(LayoutPeek(R(0, 0, 1000, 600), PeekSize::kSmall).strip,
            R(840, 0, 48, 600));
}

TEST(PeekLayoutTest, SmallDoesNotGoBelow480WhileTheAreaHoldsIt) {
  // 16% of 600 would be 96 a side; (600 - 480) / 2 = 60 keeps 480, then
  // the strip narrows it to 468.
  const PeekLayout layout = LayoutPeek(R(0, 0, 600, 500), PeekSize::kSmall);
  EXPECT_EQ(layout.card, R(60, 0, 468, 500));
  EXPECT_EQ(layout.strip, R(528, 0, 48, 500));
}

TEST(PeekLayoutTest, ANarrowAreaKeepsTheMinimumInsetOf24) {
  for (PeekSize size : {PeekSize::kLarge, PeekSize::kMedium}) {
    const PeekLayout layout = LayoutPeek(R(0, 0, 500, 400), size);
    EXPECT_EQ(layout.card, R(24, 0, 404, 400));
    EXPECT_EQ(layout.strip, R(428, 0, 48, 400));
  }
}

TEST(PeekLayoutTest, EdgesAreWholeDips) {
  // 4% of 2013 is 80.52: the edges round to 81 and 1932.
  EXPECT_EQ(LayoutPeek(R(0, 0, 2013, 300), PeekSize::kLarge).card,
            R(81, 0, 1851, 300));
  // 4% of 1013 is 40.52: 41, then narrowed by the strip.
  EXPECT_EQ(LayoutPeek(R(0, 0, 1013, 300), PeekSize::kLarge).card,
            R(41, 0, 900, 300));
}

TEST(PeekLayoutTest, AnAreaTooNarrowForTheStripLeavesNoCard) {
  const PeekLayout layout = LayoutPeek(R(0, 0, 50, 300), PeekSize::kLarge);
  EXPECT_EQ(layout.card.width, 0);
}

// With the corner island (36 high) the strip starts below it, so the page's
// first button, 6 into the strip, stands 42 below the content area's top; the
// card is the same as without (a Linux choice).
TEST(PeekLayoutTest, TheStripStartsBelowTheCornerIslandAndTheCardDoesNot) {
  const PeekLayout layout = LayoutPeek(R(200, 40, 1000, 700), PeekSize::kLarge,
                                       /*corner_island=*/true);
  EXPECT_EQ(layout.card, R(240, 40, 888, 700));
  EXPECT_EQ(layout.strip, R(1128, 76, 48, 664));
}

// An area shorter than the island leaves a strip of no height, not a
// negative one.
TEST(PeekLayoutTest, AnAreaShorterThanTheIslandLeavesAStripOfNoHeight) {
  EXPECT_EQ(LayoutPeek(R(0, 0, 1000, 20), PeekSize::kLarge,
                       /*corner_island=*/true)
                .strip,
            R(928, 36, 48, 0));
}

// The stored names; anything else is Large (Mac loadPeekPanelSize,
// PhiPreferences.swift:283-288).
TEST(PeekSizeTest, TheNamesAndAnUnknownOneReadingAsLarge) {
  EXPECT_EQ(PeekSizeFromName("large"), PeekSize::kLarge);
  EXPECT_EQ(PeekSizeFromName("medium"), PeekSize::kMedium);
  EXPECT_EQ(PeekSizeFromName("small"), PeekSize::kSmall);
  EXPECT_EQ(PeekSizeFromName(""), PeekSize::kLarge);
  EXPECT_EQ(PeekSizeFromName("Small"), PeekSize::kLarge);
  EXPECT_STREQ(PeekSizeName(PeekSize::kMedium), "medium");
  EXPECT_STREQ(PeekSizeName(PeekSize::kSmall), "small");
  EXPECT_STREQ(PeekSizeName(PeekSize::kLarge), "large");
}

// Records every call, in order, as one line; answers as configured.
class FakePeekPort : public PeekPort {
 public:
  bool ShowPanelAt(phi_framework::ShellId shell,
                   int64_t peek,
                   const PeekRect& rect,
                   int32_t corner_radius,
                   bool focus) override {
    log.push_back(
        "showat:" + std::to_string(shell) + ":" + std::to_string(peek) + ":" +
        std::to_string(rect.x) + "," + std::to_string(rect.y) + "," +
        std::to_string(rect.width) + "," + std::to_string(rect.height) + ":" +
        std::to_string(corner_radius) + (focus ? ":focus" : ":nofocus"));
    if (on_show_at) {
      // Runs inside the call, before it returns (a re-entrant framework).
      std::function<void()> hook = std::exchange(on_show_at, nullptr);
      hook();
    }
    return show_at_result;
  }
  void HidePanel(phi_framework::ShellId shell, int64_t peek) override {
    log.push_back("hide:" + std::to_string(shell) + ":" + std::to_string(peek));
  }
  void FocusPresentedInstance(phi_framework::ShellId shell) override {
    log.push_back("instance:" + std::to_string(shell));
  }
  void FocusPanel(phi_framework::ShellId shell, int64_t peek) override {
    log.push_back("focus:" + std::to_string(shell) + ":" +
                  std::to_string(peek));
    if (on_focus) {
      // Runs inside the call, before it returns (a re-entrant framework).
      std::function<void()> hook = std::exchange(on_focus, nullptr);
      hook();
    }
  }
  int32_t CreatePagePanel(phi_framework::ShellId shell,
                          const char* page_path) override {
    log.push_back("create:" + std::to_string(shell) + ":" + page_path);
    return next_panel == 0 ? 0 : next_panel++;
  }
  bool ShowPagePanel(phi_framework::ShellId shell,
                     int32_t panel,
                     int64_t window,
                     int32_t tab,
                     bool focus) override {
    log.push_back("showpage:" + std::to_string(shell) + ":" +
                  std::to_string(panel) + ":" + std::to_string(window) + ":" +
                  std::to_string(tab) + (focus ? ":focus" : ":nofocus"));
    return true;
  }
  void HidePagePanel(phi_framework::ShellId shell, int32_t panel) override {
    log.push_back("hidepage:" + std::to_string(shell) + ":" +
                  std::to_string(panel));
  }
  bool PostToPagePanel(phi_framework::ShellId shell,
                       int32_t panel,
                       const std::string& json) override {
    if (!page_ready) {
      return false;
    }
    log.push_back("post:" + std::to_string(shell) + ":" +
                  std::to_string(panel) + ":" + json);
    return true;
  }
  void CloseBrowser(int64_t window) override {
    log.push_back("close:" + std::to_string(window));
  }
  bool MoveIntoOpener(int64_t peek, int64_t opener_window) override {
    log.push_back("move:" + std::to_string(peek) + ":" +
                  std::to_string(opener_window));
    if (on_move) {
      // Runs inside the call, before it returns (a re-entrant framework).
      std::function<void()> hook = std::exchange(on_move, nullptr);
      hook();
    }
    return move_result;
  }
  bool OpenAddressAsTab(int64_t peek, int64_t window) override {
    log.push_back("newtab:" + std::to_string(peek) + ":" +
                  std::to_string(window));
    if (on_open) {
      // Runs inside the call, before it returns (a re-entrant framework).
      std::function<void()> hook = std::exchange(on_open, nullptr);
      hook();
    }
    return open_result;
  }
  SplitMove MoveIntoOpenerAsSplit(int64_t peek,
                                  int64_t opener_window,
                                  int32_t opener_tab) override {
    log.push_back("split:" + std::to_string(peek) + ":" +
                  std::to_string(opener_window) + ":" +
                  std::to_string(opener_tab));
    if (on_split) {
      // Runs inside the call, before it returns (a re-entrant framework).
      std::function<void()> hook = std::exchange(on_split, nullptr);
      hook();
    }
    return split_result;
  }
  std::string ThemeOf(phi_framework::ShellId /*shell*/) override {
    return theme;
  }
  void ShownChanged(phi_framework::ShellId shell) override {
    // Kept apart from `log`: the tests of the calls read that whole.
    notices.push_back(shell);
    if (on_notice) {
      // Runs inside the call, before it returns (a re-entrant controller).
      std::function<void()> hook = std::exchange(on_notice, nullptr);
      hook();
    }
  }
  void Post(std::function<void()> task) override {
    tasks.push_back(std::move(task));
  }
  void RunTasks() {
    while (!tasks.empty()) {
      std::function<void()> task = std::move(tasks.front());
      tasks.erase(tasks.begin());
      task();
    }
  }
  // The calls since the last Take, each layout message written one way.
  std::vector<std::string> Take() { return Rewritten(std::exchange(log, {})); }

  std::vector<std::string> log;
  // The shells ShownChanged was told of, in order.
  std::vector<phi_framework::ShellId> notices;
  // Runs once inside the next ShownChanged.
  std::function<void()> on_notice;
  std::vector<std::function<void()>> tasks;
  bool show_at_result = true;
  // Runs once inside the next ShowPanelAt.
  std::function<void()> on_show_at;
  // Runs once inside the next FocusPanel.
  std::function<void()> on_focus;
  bool page_ready = true;
  int32_t next_panel = 7;
  bool move_result = true;
  bool open_result = true;
  // Runs once inside the next OpenAddressAsTab.
  std::function<void()> on_open;
  // Runs once inside the next MoveIntoOpener.
  std::function<void()> on_move;
  SplitMove split_result = SplitMove::kMoved;
  // Runs once inside the next MoveIntoOpenerAsSplit.
  std::function<void()> on_split;
  std::string theme = "mist";
};

constexpr phi_framework::ShellId kShell = 1;
constexpr int64_t kOpener = 100;
constexpr int64_t kPeekA = 900;
constexpr int64_t kPeekB = 901;

// The layout message for a content area of {200, 40, 1000, 700} (the
// second geometry test above), in the backdrop's own coordinates.
constexpr char kPosted[] =
    "post:1:7:{\"v\":1,\"type\":\"peek_layout\",\"card\":{\"x\":40,\"y\":0,"
    "\"width\":888,\"height\":700},\"strip\":{\"x\":928,\"y\":0,\"width\":48,"
    "\"height\":700},\"size\":\"large\",\"theme\":\"mist\"}";

class PeekTest : public testing::Test {
 protected:
  PeekTest() : peek_(port_) {}
  // Shell 1 presents Browser 100 with tab 1 focused (tabs 1-3), its content
  // area at {200, 40, 1000, 700}.
  void Screen(int32_t focused = 1,
              const std::vector<int32_t>& on_screen = {1}) {
    peek_.OnFocus(kShell, kOpener, focused, on_screen);
    peek_.OnContentRect(kShell, R(200, 40, 1000, 700));
  }
  // A Peek of tab `tab` announced and its later task run; the calls taken.
  std::vector<std::string> Open(int64_t peek, int32_t tab = 1) {
    peek_.OnCreated(peek, kShell, kOpener, tab, false);
    EXPECT_TRUE(port_.log.empty()) << "nothing inside OnBrowserWindowCreated";
    port_.RunTasks();
    return port_.Take();
  }

  FakePeekPort port_;
  Peek peek_;
};

// From a later task, the backdrop over the
// whole content area for the opener tab, then the card with the keyboard,
// then the backdrop is told the rectangles.
TEST_F(PeekTest, AnnouncedPeekIsShownFromALaterTaskBackdropFirst) {
  Screen();
  EXPECT_EQ(Open(kPeekA),
            Rewritten(std::vector<std::string>{
                "create:1:peek.html", "showpage:1:7:100:1:nofocus",
                "showat:1:900:240,40,888,700:12:focus", kPosted}));
  EXPECT_TRUE(peek_.IsPeek(kPeekA));
  ASSERT_TRUE(peek_.OpenerOf(kPeekA).has_value());
  const Peek::Opener opener = peek_.OpenerOf(kPeekA).value_or(Peek::Opener());
  EXPECT_EQ(opener.shell, kShell);
  EXPECT_EQ(opener.window, kOpener);
  EXPECT_EQ(opener.tab, 1);
}

// Nothing is shown while the opener tab is off screen; it is shown
// when the tab is focused again.
TEST_F(PeekTest, APeekOfATabNotOnScreenWaitsForIt) {
  Screen(/*focused=*/2, {2});
  EXPECT_TRUE(Open(kPeekA, /*tab=*/1).empty());
  peek_.OnFocus(kShell, kOpener, 1, {1});
  EXPECT_EQ(port_.Take(),
            Rewritten(std::vector<std::string>{
                "create:1:peek.html", "showpage:1:7:100:1:nofocus",
                "showat:1:900:240,40,888,700:12:focus", kPosted}));
}

// The framework hid both when the tab went off screen; coming back
// shows them again in the same order, the page created once.
TEST_F(PeekTest, ComingBackOnScreenShowsTheBackdropThenTheCardAgain) {
  Screen();
  Open(kPeekA);
  peek_.OnFocus(kShell, kOpener, 2, {2});
  EXPECT_TRUE(port_.Take().empty()) << "the framework hid them";
  peek_.OnFocus(kShell, kOpener, 1, {1});
  EXPECT_EQ(port_.Take(),
            (std::vector<std::string>{"showpage:1:7:100:1:nofocus",
                                      "showat:1:900:240,40,888,700:12:focus"}));
  // Another Space presented in the window, then this one again.
  peek_.OnFocus(kShell, 200, 5, {5});
  EXPECT_TRUE(port_.Take().empty());
  peek_.OnFocus(kShell, kOpener, 1, {1});
  EXPECT_EQ(port_.Take(),
            (std::vector<std::string>{"showpage:1:7:100:1:nofocus",
                                      "showat:1:900:240,40,888,700:12:focus"}));
}

// A new content rectangle places the card again (no keyboard) and
// tells the page; the same one changes nothing.
TEST_F(PeekTest, ANewContentRectanglePlacesTheCardAgain) {
  Screen();
  Open(kPeekA);
  peek_.OnContentRect(kShell, R(200, 40, 1000, 700));
  EXPECT_TRUE(port_.Take().empty());
  peek_.OnContentRect(kShell, R(0, 40, 2000, 700));
  EXPECT_EQ(port_.Take(),
            Rewritten(std::vector<std::string>{
                "showat:1:900:80,40,1840,700:12:nofocus",
                "post:1:7:{\"v\":1,\"type\":\"peek_layout\",\"card\":{\"x\":80,"
                "\"y\":0,\"width\":1840,\"height\":700},\"strip\":{\"x\":1920,"
                "\"y\":0,\"width\":48,\"height\":700},\"size\":\"large\","
                "\"theme\":\"mist\"}"}));
}

// The layout message of {200, 40, 1000, 700} with the corner island: the
// strip 36 lower, the card as in kPosted.
constexpr char kPostedBelowIsland[] =
    "post:1:7:{\"v\":1,\"type\":\"peek_layout\",\"card\":{\"x\":40,\"y\":0,"
    "\"width\":888,\"height\":700},\"strip\":{\"x\":928,\"y\":36,\"width\":48,"
    "\"height\":664},\"size\":\"large\",\"theme\":\"mist\"}";

// A shown Peek follows the window's corner island as it follows the content
// area: the card stays where it was (no keyboard), the page is told the
// strip's new place; the same fact again changes nothing.
TEST_F(PeekTest, AShownPeekFollowsTheCornerIsland) {
  Screen();
  Open(kPeekA);
  peek_.OnCornerIsland(kShell, true);
  EXPECT_EQ(port_.Take(),
            Rewritten(std::vector<std::string>{
                "showat:1:900:240,40,888,700:12:nofocus", kPostedBelowIsland}));
  peek_.OnCornerIsland(kShell, true);
  EXPECT_TRUE(port_.Take().empty());
  // Fullscreen: no island, the strip back at the top.
  peek_.OnCornerIsland(kShell, false);
  EXPECT_EQ(port_.Take(),
            Rewritten(std::vector<std::string>{
                "showat:1:900:240,40,888,700:12:nofocus", kPosted}));
}

// A window with the island before its first Peek: shown below it at once.
TEST_F(PeekTest, APeekShownInAWindowWithTheCornerIslandStartsBelowIt) {
  peek_.OnCornerIsland(kShell, true);
  Screen();
  const std::vector<std::string> log = Open(kPeekA);
  ASSERT_FALSE(log.empty());
  EXPECT_EQ(log.back(), Rewritten(kPostedBelowIsland));
}

// A Peek that is not on screen is not shown by the island changing; it takes
// the new place when its tab is shown again.
TEST_F(PeekTest, TheCornerIslandShowsNoHiddenPeek) {
  Screen(/*focused=*/2, {2});
  Open(kPeekA, /*tab=*/1);
  peek_.OnCornerIsland(kShell, true);
  EXPECT_TRUE(port_.Take().empty());
  peek_.OnFocus(kShell, kOpener, 1, {1});
  const std::vector<std::string> log = port_.Take();
  ASSERT_FALSE(log.empty());
  EXPECT_EQ(log.back(), Rewritten(kPostedBelowIsland));
}

// The page is told again when it says it is ready (PostToPagePanel is
// false before, rule 58).
TEST_F(PeekTest, ThePageIsToldTheLayoutWhenItIsReady) {
  port_.page_ready = false;
  Screen();
  Open(kPeekA);
  port_.page_ready = true;
  peek_.OnPagePanelReady(kShell, 7);
  EXPECT_EQ(port_.Take(), Rewritten(std::vector<std::string>{kPosted}));
  peek_.OnPagePanelReady(kShell, 8);
  EXPECT_TRUE(port_.Take().empty()) << "not our page";
}

TEST_F(PeekTest, TheSizeSettingNarrowsTheCardAndIsTold) {
  peek_.SetSize(PeekSize::kSmall);
  peek_.OnFocus(kShell, kOpener, 1, {1});
  peek_.OnContentRect(kShell, R(0, 0, 1000, 600));
  EXPECT_EQ(
      Open(kPeekA),
      Rewritten(std::vector<std::string>{
          "create:1:peek.html", "showpage:1:7:100:1:nofocus",
          "showat:1:900:160,0,680,600:12:focus",
          "post:1:7:{\"v\":1,\"type\":\"peek_layout\",\"card\":{\"x\":160,"
          "\"y\":0,\"width\":680,\"height\":600},\"strip\":{\"x\":840,"
          "\"y\":0,\"width\":48,\"height\":600},\"size\":\"small\",\"theme\":"
          "\"mist\"}"}));
}

// A card the framework did not show leaves no backdrop catching presses.
TEST_F(PeekTest, ACardNotShownTakesItsBackdropAwayAgain) {
  port_.show_at_result = false;
  Screen();
  EXPECT_EQ(Open(kPeekA),
            (std::vector<std::string>{
                "create:1:peek.html", "showpage:1:7:100:1:nofocus",
                "showat:1:900:240,40,888,700:12:focus", "hidepage:1:7"}));
}

// Without a backdrop (CreatePagePanel answered 0) the card is still shown,
// and the page is not asked for again.
TEST_F(PeekTest, NoBackdropStillShowsTheCard) {
  port_.next_panel = 0;
  Screen();
  EXPECT_EQ(Open(kPeekA),
            (std::vector<std::string>{"create:1:peek.html",
                                      "showat:1:900:240,40,888,700:12:focus"}));
  peek_.OnFocus(kShell, kOpener, 2, {2});
  peek_.OnFocus(kShell, kOpener, 1, {1});
  EXPECT_EQ(port_.Take(),
            (std::vector<std::string>{"showat:1:900:240,40,888,700:12:focus"}));
}

// A second Peek of the same opener tab replaces the first: the
// first is hidden and closed from a later task, never inside the
// announcement (shared ABI rule 2).
TEST_F(PeekTest, ASecondPeekOfTheSameTabReplacesTheFirst) {
  Screen();
  Open(kPeekA);
  peek_.OnCreated(kPeekB, kShell, kOpener, 1, false);
  for (const std::string& call : port_.log) {
    EXPECT_NE(call, "close:900") << "closed inside the announcement";
  }
  port_.RunTasks();
  const std::vector<std::string> calls = port_.Take();
  EXPECT_EQ(calls, (std::vector<std::string>{
                       "hide:1:900", "close:900", "showpage:1:7:100:1:nofocus",
                       "showat:1:901:240,40,888,700:12:focus"}));
  EXPECT_FALSE(peek_.IsPeek(kPeekA));
  EXPECT_TRUE(peek_.IsPeek(kPeekB));
}

// As Mac openLinkAsPeek: a Peek opened from inside a Peek belongs
// to that Peek's opener and replaces it.
TEST_F(PeekTest, APeekOpenedFromAPeekReplacesIt) {
  Screen();
  Open(kPeekA);
  peek_.OnCreated(kPeekB, 0, kPeekA, 50, false);
  port_.RunTasks();
  EXPECT_EQ(port_.Take(),
            (std::vector<std::string>{"hide:1:900", "close:900",
                                      "showpage:1:7:100:1:nofocus",
                                      "showat:1:901:240,40,888,700:12:focus"}));
  ASSERT_TRUE(peek_.OpenerOf(kPeekB).has_value());
  EXPECT_EQ(peek_.OpenerOf(kPeekB).value_or(Peek::Opener()).tab, 1);
}

// Peeks of different tabs live side by side.
TEST_F(PeekTest, PeeksOfDifferentTabsAreKeptBoth) {
  Screen();
  Open(kPeekA, 1);
  EXPECT_TRUE(Open(kPeekB, 2).empty()) << "tab 2 is not on screen";
  EXPECT_TRUE(peek_.IsPeek(kPeekA));
  EXPECT_TRUE(peek_.IsPeek(kPeekB));
  // Tab 2 focused: its Peek shows, tab 1's was hidden by the framework.
  peek_.OnFocus(kShell, kOpener, 2, {2});
  EXPECT_EQ(port_.Take(),
            (std::vector<std::string>{"showpage:1:7:100:2:nofocus",
                                      "showat:1:901:240,40,888,700:12:focus"}));
}

// An unknown opener's Peek and an off-the-record one are closed
// from a later task and never shown.
TEST_F(PeekTest, APeekWithoutAKnownOpenerIsClosed) {
  Screen();
  peek_.OnCreated(kPeekA, 0, 555, 1, false);
  peek_.OnCreated(kPeekB, kShell, kOpener, 1, /*off_the_record=*/true);
  EXPECT_TRUE(port_.log.empty());
  port_.RunTasks();
  EXPECT_EQ(port_.Take(), (std::vector<std::string>{"close:900", "close:901"}));
  EXPECT_FALSE(peek_.IsPeek(kPeekA));
  EXPECT_FALSE(peek_.IsPeek(kPeekB));
}

// A Peek gone before its close task runs is not closed again.
TEST_F(PeekTest, ACloseTaskForAPeekAlreadyGoneDoesNothing) {
  peek_.OnCreated(kPeekA, 0, 555, 1, false);
  peek_.OnBrowserClosing(kPeekA);
  port_.RunTasks();
  EXPECT_TRUE(port_.Take().empty());
}

// Mac visiblePeek: in a split the focused pane's own Peek, else its
// partner's (the Peek covers the whole split); one shown at a time.
TEST_F(PeekTest, InASplitThePartnersPeekShowsAndTheFocusedPanesWins) {
  Screen(/*focused=*/2, {1, 2});
  EXPECT_EQ(Open(kPeekA, 1),
            Rewritten(std::vector<std::string>{
                "create:1:peek.html", "showpage:1:7:100:1:nofocus",
                "showat:1:900:240,40,888,700:12:focus", kPosted}));
  // A Peek of the focused pane: it wins, tab 1's is hidden by the client
  // (its tab stays on screen, so the framework does not).
  peek_.OnCreated(kPeekB, kShell, kOpener, 2, false);
  port_.RunTasks();
  EXPECT_EQ(port_.Take(), (std::vector<std::string>{
                              "hide:1:900", "showpage:1:7:100:2:nofocus",
                              "showat:1:901:240,40,888,700:12:focus"}));
}

// Closing a shown Peek hides it and the backdrop, closes its
// Browser and gives the keyboard back to the opener's page.
TEST_F(PeekTest, ClosingAShownPeekGivesTheKeyboardBack) {
  Screen();
  Open(kPeekA);
  peek_.Close(kPeekA);
  EXPECT_EQ(port_.Take(),
            (std::vector<std::string>{"hide:1:900", "hidepage:1:7", "close:900",
                                      "instance:1"}));
  EXPECT_FALSE(peek_.IsPeek(kPeekA));
  peek_.OnFocus(kShell, kOpener, 1, {1});
  EXPECT_TRUE(port_.Take().empty()) << "never shown again";
}

// A Peek that is not shown closes without touching the keyboard.
TEST_F(PeekTest, ClosingAHiddenPeekOnlyClosesIt) {
  Screen(/*focused=*/2, {2});
  Open(kPeekA, 1);
  peek_.Close(kPeekA);
  EXPECT_EQ(port_.Take(), (std::vector<std::string>{"close:900"}));
}

// Mac closePeekForBackForwardNavigation: Back and Forward close the shown
// Peek and are consumed; without one they go on.
TEST_F(PeekTest, BackOrForwardClosesTheShownPeek) {
  Screen();
  EXPECT_FALSE(peek_.CloseForBackForward(kShell));
  Open(kPeekA);
  EXPECT_TRUE(peek_.CloseForBackForward(kShell));
  EXPECT_EQ(port_.Take(),
            (std::vector<std::string>{"hide:1:900", "hidepage:1:7", "close:900",
                                      "instance:1"}));
  EXPECT_FALSE(peek_.CloseForBackForward(kShell));
}

TEST_F(PeekTest, BackOrForwardLeavesAPeekThatIsNotShown) {
  Screen(/*focused=*/2, {2});
  Open(kPeekA, 1);
  EXPECT_FALSE(peek_.CloseForBackForward(kShell));
  EXPECT_TRUE(port_.Take().empty());
}

// The backdrop's press beside the card and its close button close
// the Peek; Open as Tab and Open as Split are taken and do nothing yet.
TEST_F(PeekTest, TheBackdropsMessagesCloseThePeek) {
  Screen();
  Open(kPeekA);
  EXPECT_TRUE(
      peek_.OnPagePanelMessage(kShell, 7, R"({"v":1,"type":"peek_outside"})"));
  EXPECT_EQ(port_.Take(),
            (std::vector<std::string>{"hide:1:900", "hidepage:1:7", "close:900",
                                      "instance:1"}));
  Open(kPeekB);
  EXPECT_TRUE(
      peek_.OnPagePanelMessage(kShell, 7, R"({"v":1,"type":"peek_close"})"));
  EXPECT_EQ(port_.Take(),
            (std::vector<std::string>{"hide:1:901", "hidepage:1:7", "close:901",
                                      "instance:1"}));
}

TEST_F(PeekTest, OtherMessagesChangeNothing) {
  Screen();
  Open(kPeekA);
  EXPECT_TRUE(peek_.OnPagePanelMessage(kShell, 7, R"({"v":2,"type":"x"})"));
  port_.RunTasks();
  EXPECT_TRUE(port_.Take().empty());
  EXPECT_TRUE(peek_.IsPeek(kPeekA));
  EXPECT_FALSE(
      peek_.OnPagePanelMessage(kShell, 8, R"({"v":1,"type":"peek_close"})"))
      << "another page panel";
  EXPECT_FALSE(
      peek_.OnPagePanelMessage(kShell, 8, R"({"v":1,"type":"peek_open_tab"})"))
      << "another page panel";
  EXPECT_TRUE(peek_.IsPeek(kPeekA));
  EXPECT_TRUE(port_.Take().empty());
}

// A right or middle press on a chip gave the backdrop page the keyboard: it
// asks for the card to have it back (Mac PeekPanelController.swift:
// 1125-1138, the chips are plain NSButtons, which leave the first responder
// where it was). The shown Peek gets it; nothing closes.
TEST_F(PeekTest, TheBackdropsFocusCardGivesTheShownPeekTheKeyboard) {
  Screen();
  Open(kPeekA);
  EXPECT_TRUE(peek_.OnPagePanelMessage(kShell, 7,
                                       R"({"v":1,"type":"peek_focus_card"})"));
  port_.RunTasks();
  EXPECT_EQ(port_.Take(), (std::vector<std::string>{"focus:1:900"}));
  EXPECT_TRUE(peek_.IsPeek(kPeekA));
}

// The framework closes the Peek inside FocusPanel (a re-entrant call): the
// module asks nothing more of it.
TEST_F(PeekTest, FocusCardSurvivesThePeekClosingInsideTheCall) {
  Screen();
  Open(kPeekA);
  port_.on_focus = [this] { peek_.OnBrowserClosing(kPeekA); };
  EXPECT_TRUE(peek_.OnPagePanelMessage(kShell, 7,
                                       R"({"v":1,"type":"peek_focus_card"})"));
  port_.RunTasks();
  EXPECT_EQ(port_.Take(),
            (std::vector<std::string>{"focus:1:900", "hidepage:1:7"}));
  EXPECT_FALSE(peek_.IsPeek(kPeekA));
}

// No Peek shown (its tab left the screen): nothing; another page panel's
// message is not the module's.
TEST_F(PeekTest, FocusCardWithoutAShownPeekDoesNothing) {
  Screen();
  Open(kPeekA);
  peek_.OnFocus(kShell, kOpener, 2, {2});
  port_.Take();
  EXPECT_TRUE(peek_.OnPagePanelMessage(kShell, 7,
                                       R"({"v":1,"type":"peek_focus_card"})"));
  EXPECT_FALSE(peek_.OnPagePanelMessage(kShell, 8,
                                        R"({"v":1,"type":"peek_focus_card"})"));
  port_.RunTasks();
  EXPECT_TRUE(port_.Take().empty());
  EXPECT_TRUE(peek_.IsPeek(kPeekA));
}

// What a Space switch back asks after it gave the page the keyboard (Mac
// PeekPanelController.swift:492-500, :588-594: the card comes back with
// focusContent true): true and the keyboard in the shown Peek; false and
// nothing when none is shown.
TEST_F(PeekTest, FocusShownGivesTheShownPeekTheKeyboard) {
  Screen();
  EXPECT_FALSE(peek_.FocusShown(kShell));
  Open(kPeekA);
  EXPECT_TRUE(peek_.FocusShown(kShell));
  EXPECT_EQ(port_.Take(), (std::vector<std::string>{"focus:1:900"}));
  EXPECT_FALSE(peek_.FocusShown(2));
  EXPECT_TRUE(port_.Take().empty());
}

// A Peek asked for from a Reader page (Mac BrowserState.swift:4229-4235:
// its opener is no strip tab, so the link opens as a new foreground tab;
// :5173-5175, createTab): nothing inside the announcement, no card; from a
// later task its address opens as a new tab of the Reader's origin Browser
// (the port's open), the Peek Browser closes and the keyboard goes to the
// presented instance. It is no Peek of the origin tab: that tab's own Peek
// stays shown.
TEST_F(PeekTest, APeekFromAReaderOpensAsANewTab) {
  Screen();
  Open(kPeekA);
  peek_.OpenAsNewTab(kPeekB, kShell, kOpener);
  EXPECT_TRUE(port_.log.empty()) << "nothing inside OnBrowserWindowCreated";
  EXPECT_FALSE(peek_.IsPeek(kPeekB));
  ASSERT_EQ(port_.tasks.size(), 1u);
  std::function<void()> task = std::move(port_.tasks.front());
  port_.tasks.clear();
  task();
  EXPECT_EQ(port_.Take(), (std::vector<std::string>{
                              "newtab:901:100", "close:901", "instance:1"}));
  port_.RunTasks();
  EXPECT_TRUE(port_.Take().empty());
  EXPECT_TRUE(peek_.IsPeek(kPeekA));
  EXPECT_TRUE(peek_.FocusShown(kShell)) << "the origin tab's Peek is shown";
}

// No address to open (the Peek Browser holds no tab): it is closed (Mac's
// createTab has no refusal; no card is shown instead).
TEST_F(PeekTest, ANewTabFromAReaderWithoutAnAddressClosesThePeek) {
  Screen();
  port_.open_result = false;
  peek_.OpenAsNewTab(kPeekB, kShell, kOpener);
  port_.RunTasks();
  EXPECT_EQ(port_.Take(),
            (std::vector<std::string>{"newtab:901:100", "close:901"}));
}

// The Peek Browser closes inside the open (a re-entrant framework): it is
// not closed again.
TEST_F(PeekTest, ANewTabFromAReaderClosingInsideTheOpenIsNotClosedAgain) {
  Screen();
  peek_.OpenAsNewTab(kPeekB, kShell, kOpener);
  port_.on_open = [this] { peek_.OnBrowserClosing(kPeekB); };
  port_.RunTasks();
  EXPECT_EQ(port_.Take(),
            (std::vector<std::string>{"newtab:901:100", "instance:1"}));
}

// The Peek Browser closed by itself before the later task: nothing moves.
TEST_F(PeekTest, ANewTabFromAReaderGoneBeforeItsTaskOpensNothing) {
  Screen();
  peek_.OpenAsNewTab(kPeekB, kShell, kOpener);
  peek_.OnBrowserClosing(kPeekB);
  port_.RunTasks();
  EXPECT_TRUE(port_.Take().empty());
}

// Open as Tab (Mac PeekPanelController.swift:649-652 -> BrowserState.swift:
// 4642-4658 expandPeekIntoTab): the Peek is forgotten, its page moves live
// into the opener's Browser at the new-tab position (the port's move), the
// backdrop goes, the keyboard goes to the presented instance (the moved tab
// is its active tab, Mac :4559-4562), and the emptied Peek Browser is closed
// by the client from a later task (shell header rule 57).
TEST_F(PeekTest, OpenAsTabMovesThePageIntoItsOpener) {
  Screen();
  Open(kPeekA);
  EXPECT_TRUE(
      peek_.OnPagePanelMessage(kShell, 7, R"({"v":1,"type":"peek_open_tab"})"));
  EXPECT_EQ(port_.Take(), (std::vector<std::string>{
                              "move:900:100", "hidepage:1:7", "instance:1"}));
  EXPECT_FALSE(peek_.IsPeek(kPeekA));
  port_.RunTasks();
  EXPECT_EQ(port_.Take(), (std::vector<std::string>{"close:900"}));
  // Its closing then only cleans up.
  peek_.OnBrowserClosing(kPeekA);
  port_.RunTasks();
  EXPECT_TRUE(port_.Take().empty());
}

// Mac forgets the Peek before adopting its tab (BrowserState.swift:
// 4648-4657): what the move calls back (the opener's tab list, the
// presented instance's focus) does not close the moving page.
TEST_F(PeekTest, OpenAsTabForgetsThePeekBeforeTheMove) {
  Screen();
  Open(kPeekA);
  bool was_peek = true;
  port_.on_move = [this, &was_peek] {
    was_peek = peek_.IsPeek(kPeekA);
    peek_.OnWindowTabs(kOpener, {1, 2, 3, 4});
    peek_.OnFocus(kShell, kOpener, 4, {4});
  };
  peek_.OnPagePanelMessage(kShell, 7, R"({"v":1,"type":"peek_open_tab"})");
  port_.RunTasks();
  EXPECT_FALSE(was_peek);
  const std::vector<std::string> log = port_.Take();
  EXPECT_EQ(std::count(log.begin(), log.end(), std::string("close:900")), 1)
      << "closed once, from the later task";
  ASSERT_FALSE(log.empty());
  EXPECT_EQ(log.back(), "close:900");
  for (const std::string& call : log) {
    EXPECT_NE(call, "hide:1:900") << "the framework hides it (rule 59)";
  }
}

// A refused move (Mac's adoption cannot fail): the Peek stays shown as it
// was, nothing is closed; it can still be closed as before.
TEST_F(PeekTest, ARefusedOpenAsTabLeavesThePeekShown) {
  Screen();
  Open(kPeekA);
  port_.move_result = false;
  EXPECT_TRUE(
      peek_.OnPagePanelMessage(kShell, 7, R"({"v":1,"type":"peek_open_tab"})"));
  port_.RunTasks();
  EXPECT_EQ(port_.Take(), (std::vector<std::string>{"move:900:100"}));
  EXPECT_TRUE(peek_.IsPeek(kPeekA));
  peek_.Close(kPeekA);
  EXPECT_EQ(port_.Take(),
            (std::vector<std::string>{"hide:1:900", "hidepage:1:7", "close:900",
                                      "instance:1"}));
}

// Only the shown Peek of that shell is opened as a tab.
TEST_F(PeekTest, OpenAsTabWithoutAShownPeekDoesNothing) {
  Screen();
  Open(kPeekA);
  // Another tab shown: the framework hid the card and the backdrop.
  peek_.OnFocus(kShell, kOpener, 2, {2});
  port_.Take();
  EXPECT_TRUE(
      peek_.OnPagePanelMessage(kShell, 7, R"({"v":1,"type":"peek_open_tab"})"));
  port_.RunTasks();
  EXPECT_TRUE(port_.Take().empty());
  EXPECT_TRUE(peek_.IsPeek(kPeekA));
}

// Open as Split View (Mac PeekPanelController.swift:655-658 ->
// BrowserState.swift:4666-4701 openPeekAsSplitWithOpener): the Peek is
// forgotten, the port moves its page beside the opener as a split, the
// backdrop goes, the keyboard goes to the presented instance (its active
// tab: the split's focused pane), and the emptied Peek Browser is closed from
// a later task.
TEST_F(PeekTest, OpenAsSplitMovesThePageBesideItsOpener) {
  Screen();
  Open(kPeekA);
  EXPECT_TRUE(peek_.OnPagePanelMessage(kShell, 7,
                                       R"({"v":1,"type":"peek_open_split"})"));
  EXPECT_EQ(port_.Take(),
            (std::vector<std::string>{"split:900:100:1", "hidepage:1:7",
                                      "instance:1"}));
  EXPECT_FALSE(peek_.IsPeek(kPeekA));
  port_.RunTasks();
  EXPECT_EQ(port_.Take(), (std::vector<std::string>{"close:900"}));
  peek_.OnBrowserClosing(kPeekA);
  port_.RunTasks();
  EXPECT_TRUE(port_.Take().empty());
}

// As Open as Tab, Mac forgets the Peek before adopting its tab
// (BrowserState.swift:4690-4698): what the move calls back does not close
// the moving page.
TEST_F(PeekTest, OpenAsSplitForgetsThePeekBeforeTheMove) {
  Screen();
  Open(kPeekA);
  bool was_peek = true;
  port_.on_split = [this, &was_peek] {
    was_peek = peek_.IsPeek(kPeekA);
    peek_.OnWindowTabs(kOpener, {1, 2, 3, 4});
    peek_.OnFocus(kShell, kOpener, 1, {1, 4});
  };
  peek_.OnPagePanelMessage(kShell, 7, R"({"v":1,"type":"peek_open_split"})");
  port_.RunTasks();
  EXPECT_FALSE(was_peek);
  const std::vector<std::string> log = port_.Take();
  EXPECT_EQ(std::count(log.begin(), log.end(), std::string("close:900")), 1);
  ASSERT_FALSE(log.empty());
  EXPECT_EQ(log.back(), "close:900");
  for (const std::string& call : log) {
    EXPECT_NE(call, "hide:1:900") << "the framework hides it (rule 59)";
  }
}

// No split can be formed with this opener (its tab gone, Mac :4669-4672; a
// pane of a split with no address, :4678-4687): Open as Tab instead.
TEST_F(PeekTest, OpenAsSplitWithAnUnfitOpenerOpensAsTab) {
  Screen();
  Open(kPeekA);
  port_.split_result = PeekPort::SplitMove::kUnfit;
  peek_.OnPagePanelMessage(kShell, 7, R"({"v":1,"type":"peek_open_split"})");
  EXPECT_EQ(port_.Take(),
            (std::vector<std::string>{"split:900:100:1", "move:900:100",
                                      "hidepage:1:7", "instance:1"}));
  EXPECT_FALSE(peek_.IsPeek(kPeekA));
  port_.RunTasks();
  EXPECT_EQ(port_.Take(), (std::vector<std::string>{"close:900"}));
}

// A refused move (no tab, the move refused): the Peek stays shown as it was.
TEST_F(PeekTest, ARefusedOpenAsSplitLeavesThePeekShown) {
  Screen();
  Open(kPeekA);
  port_.split_result = PeekPort::SplitMove::kRefused;
  peek_.OnPagePanelMessage(kShell, 7, R"({"v":1,"type":"peek_open_split"})");
  port_.RunTasks();
  EXPECT_EQ(port_.Take(), (std::vector<std::string>{"split:900:100:1"}));
  EXPECT_TRUE(peek_.IsPeek(kPeekA));
  peek_.Close(kPeekA);
  EXPECT_EQ(port_.Take(),
            (std::vector<std::string>{"hide:1:900", "hidepage:1:7", "close:900",
                                      "instance:1"}));
}

// Only the shown Peek of that shell is opened as a split.
TEST_F(PeekTest, OpenAsSplitWithoutAShownPeekDoesNothing) {
  Screen();
  Open(kPeekA);
  peek_.OnFocus(kShell, kOpener, 2, {2});
  port_.Take();
  peek_.OnPagePanelMessage(kShell, 7, R"({"v":1,"type":"peek_open_split"})");
  port_.RunTasks();
  EXPECT_TRUE(port_.Take().empty());
  EXPECT_TRUE(peek_.IsPeek(kPeekA));
}

// The strip is drawn in the theme of the opener's Space (Mac updateColors,
// PeekPanelController.swift:258-275), read when the backdrop is told.
TEST_F(PeekTest, TheLayoutCarriesTheOpenersTheme) {
  port_.theme = "";
  Screen();
  const std::vector<std::string> log = Open(kPeekA);
  ASSERT_FALSE(log.empty());
  EXPECT_EQ(Member(log.back().substr(log.back().find('{')), "theme"), R"("")")
      << log.back();
  port_.theme = "iris";
  peek_.OnPagePanelReady(kShell, 7);
  const std::vector<std::string> again = port_.Take();
  ASSERT_EQ(again.size(), 1u);
  EXPECT_EQ(Member(again[0].substr(again[0].find('{')), "theme"), R"("iris")")
      << again[0];
}

// The opener tab closed or moved out of its Browser (Mac
// installPeekOpenerWatchIfNeeded): the Peek closes; a snapshot that still
// holds it changes nothing.
TEST_F(PeekTest, TheOpenerTabGoneClosesItsPeek) {
  Screen();
  Open(kPeekA);
  peek_.OnWindowTabs(kOpener, {1, 2, 3});
  peek_.OnWindowTabs(200, {});
  EXPECT_TRUE(port_.Take().empty());
  peek_.OnWindowTabs(kOpener, {2, 3});
  EXPECT_EQ(port_.Take(),
            (std::vector<std::string>{"hide:1:900", "hidepage:1:7", "close:900",
                                      "instance:1"}));
}

// The Peek Browser closing by itself only cleans up: its backdrop
// goes, nothing is closed, the keyboard is not moved.
TEST_F(PeekTest, ThePeekClosingByItselfOnlyCleansUp) {
  Screen();
  Open(kPeekA);
  peek_.OnBrowserClosing(kPeekA);
  EXPECT_EQ(port_.Take(), (std::vector<std::string>{"hidepage:1:7"}));
  EXPECT_FALSE(peek_.IsPeek(kPeekA));
  peek_.OnFocus(kShell, kOpener, 1, {1});
  port_.RunTasks();
  EXPECT_TRUE(port_.Take().empty());
}

// The opener's Browser closing: its Peek is closed from a later
// task (shared ABI rule 4), unless the framework closed it first (rule 59).
TEST_F(PeekTest, TheOpenerWindowClosingClosesItsPeekLater) {
  Screen();
  Open(kPeekA);
  peek_.OnBrowserClosing(kOpener);
  for (const std::string& call : port_.log) {
    EXPECT_NE(call, "close:900") << "closed inside OnBrowserWindowClosing";
  }
  port_.RunTasks();
  const std::vector<std::string> calls = port_.Take();
  EXPECT_EQ(calls.back(), "close:900");
  EXPECT_FALSE(peek_.IsPeek(kPeekA));

  Open(kPeekB);
  peek_.OnBrowserClosing(kOpener);
  peek_.OnBrowserClosing(kPeekB);  // The framework's own close came first.
  port_.RunTasks();
  for (const std::string& call : port_.Take()) {
    EXPECT_NE(call, "close:901");
  }
}

// Two Phi windows, each with its Peek and its own backdrop.
TEST_F(PeekTest, TwoWindowsEachShowTheirOwnPeek) {
  Screen();
  peek_.OnFocus(2, 300, 9, {9});
  peek_.OnContentRect(2, R(0, 0, 2000, 800));
  Open(kPeekA);
  peek_.OnCreated(kPeekB, 2, 300, 9, false);
  port_.RunTasks();
  EXPECT_EQ(port_.Take(),
            Rewritten(std::vector<std::string>{
                "create:2:peek.html", "showpage:2:8:300:9:nofocus",
                "showat:2:901:80,0,1840,800:12:focus",
                "post:2:8:{\"v\":1,\"type\":\"peek_layout\",\"card\":{\"x\":80,"
                "\"y\":0,\"width\":1840,\"height\":800},\"strip\":{\"x\":1920,"
                "\"y\":0,\"width\":48,\"height\":800},\"size\":\"large\","
                "\"theme\":\"mist\"}"}));
  EXPECT_TRUE(peek_.CloseForBackForward(2));
  EXPECT_EQ(port_.Take(),
            (std::vector<std::string>{"hide:2:901", "hidepage:2:8", "close:901",
                                      "instance:2"}));
  EXPECT_TRUE(peek_.IsPeek(kPeekA));
}

// The host may call back inside a call (shell header rules 5-7): the
// opener tab closing while its card is being shown closes the Peek, and the
// module goes on safely.
TEST_F(PeekTest, APeekClosedInsideItsOwnShowIsNotShownAfter) {
  Screen();
  port_.on_show_at = [this] { peek_.OnWindowTabs(kOpener, {2, 3}); };
  const std::vector<std::string> calls = Open(kPeekA);
  EXPECT_FALSE(peek_.IsPeek(kPeekA));
  // Its backdrop does not stay over the page, and is told nothing.
  ASSERT_FALSE(calls.empty());
  EXPECT_EQ(calls.back(), "hidepage:1:7");
  for (const std::string& call : calls) {
    EXPECT_NE(call.rfind("post:", 0), 0u) << call;
  }
  EXPECT_FALSE(peek_.CloseForBackForward(kShell));
  peek_.OnFocus(kShell, kOpener, 1, {1});
  for (const std::string& call : port_.Take()) {
    EXPECT_EQ(call.find("showat:1:900"), std::string::npos) << call;
  }
}

// Mac closePeekForBackForwardNavigation asks visiblePeek: the Peek of the
// focused tab closes on Back also when the framework did not show its card.
TEST_F(PeekTest, BackOrForwardClosesTheVisiblePeekAlsoWhenNotShown) {
  port_.show_at_result = false;
  Screen();
  Open(kPeekA);
  EXPECT_TRUE(peek_.CloseForBackForward(kShell));
  EXPECT_EQ(port_.Take(), (std::vector<std::string>{"close:900"}));
}

// Mac resizes an open panel in place when Settings changes the size
// (PeekPanelController.swift:461-469): every shown card is placed again, no
// keyboard taken, and its backdrop told the layout with the new size.
TEST_F(PeekTest, ASizeChangePlacesEveryShownCardAgain) {
  Screen();
  peek_.OnFocus(2, 300, 9, {9});
  peek_.OnContentRect(2, R(0, 0, 2000, 800));
  Open(kPeekA);
  peek_.OnCreated(kPeekB, 2, 300, 9, false);
  port_.RunTasks();
  port_.Take();
  peek_.SetSize(PeekSize::kMedium);
  EXPECT_EQ(
      port_.Take(),
      Rewritten(std::vector<std::string>{
          "showat:1:900:300,40,800,700:12:nofocus",
          "post:1:7:{\"v\":1,\"type\":\"peek_layout\",\"card\":{\"x\":100,"
          "\"y\":0,\"width\":800,\"height\":700},\"strip\":{\"x\":900,"
          "\"y\":0,\"width\":48,\"height\":700},\"size\":\"medium\","
          "\"theme\":\"mist\"}",
          "showat:2:901:200,0,1600,800:12:nofocus",
          "post:2:8:{\"v\":1,\"type\":\"peek_layout\",\"card\":{\"x\":200,"
          "\"y\":0,\"width\":1600,\"height\":800},\"strip\":{\"x\":1800,"
          "\"y\":0,\"width\":48,\"height\":800},\"size\":\"medium\","
          "\"theme\":\"mist\"}"}));
  peek_.SetSize(PeekSize::kMedium);
  EXPECT_TRUE(port_.Take().empty()) << "no change";
}

// A narrow area gives Large and Medium the same rectangle (the 24 DIP
// inset); the page is still told the size.
TEST_F(PeekTest, ASizeChangeWithTheSameRectangleIsStillTold) {
  peek_.OnFocus(kShell, kOpener, 1, {1});
  peek_.OnContentRect(kShell, R(0, 0, 500, 400));
  Open(kPeekA);
  peek_.SetSize(PeekSize::kMedium);
  const std::vector<std::string> log = port_.Take();
  ASSERT_EQ(log.size(), 1u);
  EXPECT_NE(log[0].find("\"size\":\"medium\""), std::string::npos) << log[0];
}

// With no card shown nothing is placed; a hidden Peek takes the new size
// when it is shown.
TEST_F(PeekTest, ASizeChangeWithNoCardShownPlacesNothing) {
  Screen(/*focused=*/2, {2});
  Open(kPeekA, /*tab=*/1);
  peek_.SetSize(PeekSize::kMedium);
  EXPECT_TRUE(port_.Take().empty());
  peek_.OnFocus(kShell, kOpener, 1, {1});
  const std::vector<std::string> log = port_.Take();
  EXPECT_EQ(std::count(log.begin(), log.end(),
                       std::string("showat:1:900:300,40,800,700:12:focus")),
            1);
}

// Turning Peek off turns every live Peek, shown or hidden, in every Phi
// window, into a tab by Open as Tab (Mac adoptAllPeeksIntoTabs,
// BrowserState.swift:4760-4773). Only a shown one had a backdrop.
TEST_F(PeekTest, TurningPeekOffOpensEveryPeekAsATab) {
  Screen();
  peek_.OnFocus(2, 300, 9, {9});
  peek_.OnContentRect(2, R(0, 0, 2000, 800));
  Open(kPeekA);
  peek_.OnCreated(kPeekB, 2, 300, 9, false);
  peek_.OnCreated(902, kShell, kOpener, 2, false);  // Of a background tab.
  port_.RunTasks();
  port_.Take();
  peek_.SetEnabled(false);
  EXPECT_EQ(port_.Take(),
            (std::vector<std::string>{
                "move:900:100", "hidepage:1:7", "instance:1", "move:901:300",
                "hidepage:2:8", "instance:2", "move:902:100", "instance:1"}));
  port_.RunTasks();
  EXPECT_EQ(port_.Take(),
            (std::vector<std::string>{"close:900", "close:901", "close:902"}));
  EXPECT_FALSE(peek_.IsPeek(kPeekA));
  EXPECT_FALSE(peek_.IsPeek(902));
  peek_.SetEnabled(true);
  port_.RunTasks();
  EXPECT_TRUE(port_.Take().empty());
}

// A Peek the framework made before it heard of the switch becomes a tab the
// same way (Mac openLinkAsPeek, BrowserState.swift:4225-4235: off, the link
// opens as a plain new tab): from a later task, never shown.
TEST_F(PeekTest, APeekMadeWhilePeekIsOffBecomesATab) {
  Screen();
  peek_.SetEnabled(false);
  EXPECT_EQ(Open(kPeekA), (std::vector<std::string>{
                              "move:900:100", "instance:1", "close:900"}));
  EXPECT_FALSE(peek_.IsPeek(kPeekA));
}

// What happens before that task (a focus change, a new content area) shows
// no card while the switch is off.
TEST_F(PeekTest, NoCardComesUpWhilePeekIsOff) {
  Screen();
  peek_.SetEnabled(false);
  peek_.OnCreated(kPeekA, kShell, kOpener, 1, false);
  peek_.OnFocus(kShell, kOpener, 1, {1});
  peek_.OnContentRect(kShell, R(0, 40, 2000, 700));
  EXPECT_TRUE(port_.Take().empty());
}

// Two such requests of one tab both become tabs: neither replaces the other.
TEST_F(PeekTest, EveryPeekMadeWhilePeekIsOffIsKept) {
  Screen();
  peek_.SetEnabled(false);
  peek_.OnCreated(kPeekA, kShell, kOpener, 1, false);
  peek_.OnCreated(kPeekB, kShell, kOpener, 1, false);
  port_.RunTasks();
  const std::vector<std::string> log = port_.Take();
  for (const char* call : {"move:900:100", "move:901:100"}) {
    EXPECT_EQ(std::count(log.begin(), log.end(), std::string(call)), 1) << call;
  }
}

// The page commands' target (Mac pageCommandTarget, BrowserState.swift:
// 4864-4870): the Peek the window shows now; none while it is hidden, the
// replacement once it is shown, none once it is closed.
TEST_F(PeekTest, ShownAnswersThePeekOnScreen) {
  Screen();
  EXPECT_EQ(peek_.Shown(kShell), 0);
  Open(kPeekA);
  EXPECT_EQ(peek_.Shown(kShell), kPeekA);
  EXPECT_EQ(peek_.Shown(kShell + 1), 0);
  peek_.OnFocus(kShell, kOpener, 2, {2});
  EXPECT_EQ(peek_.Shown(kShell), 0) << "hidden with its tab";
  peek_.OnFocus(kShell, kOpener, 1, {1});
  EXPECT_EQ(peek_.Shown(kShell), kPeekA);
  peek_.OnCreated(kPeekB, kShell, kOpener, 1, false);
  port_.RunTasks();
  EXPECT_EQ(peek_.Shown(kShell), kPeekB);
  peek_.Close(kPeekB);
  EXPECT_EQ(peek_.Shown(kShell), 0);
}

// The Peek a shell shows is told each time it changes (shown,
// hidden, replaced, closed, moved out), once, after the change; a change
// that leaves it as it was tells nothing.
TEST_F(PeekTest, TheShownPeekChangingIsTold) {
  Screen();
  Open(kPeekA);
  EXPECT_EQ(port_.notices, (std::vector<phi_framework::ShellId>{kShell}));
  EXPECT_EQ(peek_.Shown(kShell), kPeekA);
  port_.notices.clear();
  peek_.OnContentRect(kShell, R(0, 40, 2000, 700));
  peek_.OnCornerIsland(kShell, true);
  EXPECT_TRUE(port_.notices.empty()) << "placed again, the same Peek";
  // Hidden with its tab, shown again.
  peek_.OnFocus(kShell, kOpener, 2, {2});
  EXPECT_EQ(port_.notices, (std::vector<phi_framework::ShellId>{kShell}));
  peek_.OnFocus(kShell, kOpener, 1, {1});
  EXPECT_EQ(port_.notices,
            (std::vector<phi_framework::ShellId>{kShell, kShell}));
  // Replaced: once for the first going, once for the second shown.
  port_.notices.clear();
  peek_.OnCreated(kPeekB, kShell, kOpener, 1, false);
  EXPECT_EQ(peek_.Shown(kShell), 0);
  EXPECT_EQ(port_.notices, (std::vector<phi_framework::ShellId>{kShell}));
  port_.RunTasks();
  EXPECT_EQ(peek_.Shown(kShell), kPeekB);
  EXPECT_EQ(port_.notices,
            (std::vector<phi_framework::ShellId>{kShell, kShell}));
  // Closed.
  port_.notices.clear();
  peek_.Close(kPeekB);
  EXPECT_EQ(port_.notices, (std::vector<phi_framework::ShellId>{kShell}));
  EXPECT_EQ(peek_.Shown(kShell), 0);
}

// A Peek gone by itself (its Browser closing), opened as a tab, or
// whose opener closes is told too; a Peek never shown tells nothing.
TEST_F(PeekTest, AShownPeekLeavingAnyWayIsTold) {
  Screen();
  Open(kPeekA);
  port_.notices.clear();
  peek_.OnBrowserClosing(kPeekA);
  EXPECT_EQ(port_.notices, (std::vector<phi_framework::ShellId>{kShell}));

  port_.RunTasks();
  port_.Take();
  Open(kPeekB);
  port_.notices.clear();
  peek_.OpenAsTab(kPeekB);
  EXPECT_EQ(port_.notices, (std::vector<phi_framework::ShellId>{kShell}));

  port_.RunTasks();
  port_.Take();
  Open(kPeekA);
  port_.notices.clear();
  peek_.OnBrowserClosing(kOpener);
  EXPECT_EQ(port_.notices, (std::vector<phi_framework::ShellId>{kShell}));

  port_.RunTasks();
  port_.Take();
  port_.notices.clear();
  Screen(/*focused=*/2, {2});
  Open(kPeekB, /*tab=*/1);
  peek_.OnBrowserClosing(kPeekB);
  EXPECT_TRUE(port_.notices.empty()) << "never shown";
}

// Open as Split leaves the window with no shown Peek: told.
TEST_F(PeekTest, OpenAsSplitIsTold) {
  Screen();
  Open(kPeekA);
  port_.notices.clear();
  EXPECT_TRUE(peek_.OnPagePanelMessage(kShell, 7,
                                       R"({"v":1,"type":"peek_open_split"})"));
  EXPECT_EQ(port_.notices, (std::vector<phi_framework::ShellId>{kShell}));
}

// The notice may call back; the module asks again after it
// and tells of a change made inside it.
TEST_F(PeekTest, ANoticeThatCallsBackIsFollowed) {
  Screen();
  port_.on_notice = [this] { peek_.Close(kPeekA); };
  Open(kPeekA);
  EXPECT_EQ(peek_.Shown(kShell), 0);
  EXPECT_EQ(port_.notices,
            (std::vector<phi_framework::ShellId>{kShell, kShell}));
}

}  // namespace
}  // namespace phi_client
