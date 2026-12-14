// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// An Incognito Space is closed. The tab area's menu row
// and the last tab's close ask first (Mac SpaceManager.swift:8793-8816), the
// windows that show it go to the default Space, its Browsers close without
// unload and the record leaves every strip (:8824-8835, :7128-7129); with no
// Browser of it left anywhere it goes by itself (:8842-8848). Driven through
// the controller's public interface with the fake framework.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_framework_api.h"
#include "client/tab_state.h"
#include "client/test/framework_driver.h"
#include "client/test/incognito_space_fixture.h"
#include "client/test/json_equal.h"
#include "client/test/overlay_message.h"
#include "client/test/state_message.h"
#include "gtest/gtest.h"

namespace phi_client::incognito_space_test {
namespace {

class IncognitoCloseTest : public IncognitoSpaceTest {
 protected:
  IncognitoCloseTest() {
    // PhiPreferences.json's suppressCloseIncognitoSpaceWarning.
    controller_.SetCloseIncognitoWarning([this] { return suppressed_; },
                                         [this] {
                                           suppressed_ = true;
                                           ++stores_;
                                         });
  }
  // The last dialog opened in `shell`'s overlay, "" for none.
  std::string LastDialog(ShellId shell) {
    for (size_t i = port_.posts.size(); i-- > 0;) {
      const std::string& json = port_.posts[i].json;
      if (port_.posts[i].shell == shell &&
          json.find("\"type\":\"open\"") != std::string::npos &&
          json.find("\"kind\":\"dialog\"") != std::string::npos) {
        return json;
      }
    }
    return "";
  }
  int DialogsIn(ShellId shell) {
    int count = 0;
    for (const auto& post : port_.posts) {
      count += post.shell == shell &&
               post.json.find("\"kind\":\"dialog\"") != std::string::npos;
    }
    return count;
  }
  static std::string IdOf(const std::string& open) {
    return std::to_string(OverlayId(open));
  }
  // Presses `button` of the last dialog in `shell`, with the checkbox in
  // the state `checked` (none sent when unset).
  void Answer(ShellId shell,
              const char* button,
              std::optional<bool> checked = std::nullopt) {
    const std::string open = LastDialog(shell);
    ASSERT_FALSE(open.empty());
    std::string json = "{\"v\":1,\"type\":\"button\",\"id\":" + IdOf(open) +
                       ",\"button\":\"" + button + "\"";
    if (checked) {
      json += *checked ? ",\"checked\":true" : ",\"checked\":false";
    }
    json += "}";
    controller_.OnOverlayMessage(shell, json.c_str());
    host_.RunTasks();
  }
  void Escape(ShellId shell) {
    const std::string open = LastDialog(shell);
    ASSERT_FALSE(open.empty());
    controller_.OnOverlayMessage(
        shell, ("{\"v\":1,\"type\":\"dismiss\",\"id\":" + IdOf(open) +
                ",\"reason\":\"escape\"}")
                   .c_str());
    host_.RunTasks();
  }
  // Starts and makes "Incognito" in the first window, its Browser 200 with
  // `tabs` tabs presented.
  void StartInIncognito(int tabs = 1) {
    Start();
    NewIncognitoSpace(first_, 100);
    ArrivesWith(200, tabs);
  }
  void ArrivesWith(int64_t window, int tabs) {
    TabsSnapshot snapshot = ThreeTabs();
    snapshot.items.resize(static_cast<size_t>(tabs));
    if (!snapshot.items.empty()) {
      snapshot.items[0].active = true;
    }
    tabs_.windows[window] = snapshot;
    framework_.RequestedBrowser(window, instances_.next_token - 1);
    host_.RunTasks();
  }
  // A second Phi window (Chromium's Ctrl+N Browser `window`), page ready.
  ShellId SecondWindow(int64_t window) {
    const ShellId shell = framework_.ChromiumBrowser(window);
    host_.RunTasks();
    controller_.OnShellPageReady(shell);
    controller_.OnOverlayReady(shell);
    host_.RunTasks();
    return shell;
  }
  // The tab area's Close Incognito Space in `shell`.
  void CloseRow(ShellId shell) {
    OpenAreaMenu(shell);
    ChooseIn(shell, "close_incognito_space");
  }
  bool Listed(ShellId shell, const char* space) {
    return !SpaceItem(shell, space).empty();
  }

  void CtrlW(ShellId shell, int64_t window) { Key(shell, window, 0x57, kCtrl); }
  void CloseButton(ShellId shell, int32_t tab) {
    Page(shell,
         "{\"v\":1,\"type\":\"tab_close\",\"id\":" + std::to_string(tab) + "}");
  }
  void TabMenuClose(ShellId shell, int32_t tab) {
    Page(shell, "{\"v\":1,\"type\":\"tab_menu\",\"id\":" + std::to_string(tab) +
                    ",\"x\":30,\"y\":40}");
    ChooseIn(shell, "close");
  }
  // Whether a tab of `window` was closed or Chromium's close tab ran on it.
  bool AnyTabClosedIn(int64_t window) {
    const std::string close = "close " + std::to_string(window);
    for (const std::string& call : tabs_.calls) {
      if (call.rfind(close, 0) == 0) {
        return true;
      }
    }
    for (const std::string& call : commands_.calls) {
      if (call == "exec " + std::to_string(window) + " 34015") {
        return true;
      }
    }
    return false;
  }

  // Change Icon from the tab area's menu, the page's answer for `space`,
  // and the icon `icon` pressed in the overlay's picker.
  void ChangeIcon(ShellId shell, const char* space, const char* icon) {
    OpenAreaMenu(shell);
    ChooseIn(shell, "change_icon");
    Page(shell,
         std::string("{\"v\":1,\"type\":\"icon_picker\",\"space_id\":\"") +
             space +
             "\",\"x\":10,\"y\":40,\"width\":24,\"height\":24,"
             "\"view_width\":1000,\"view_height\":700}");
    for (size_t i = port_.posts.size(); i-- > 0;) {
      const std::string& json = port_.posts[i].json;
      if (json.find("\"kind\":\"icon_picker\"") != std::string::npos &&
          json.find("\"type\":\"open\"") != std::string::npos) {
        controller_.OnOverlayMessage(
            shell, ("{\"v\":1,\"type\":\"choose\",\"id\":" + IdOf(json) +
                    ",\"item\":\"" + icon + "\"}")
                       .c_str());
        host_.RunTasks();
        return;
      }
    }
    ADD_FAILURE() << "no icon picker opened";
  }

  bool suppressed_ = false;
  int stores_ = 0;
};

// Mac AppController+Menu.swift:2325-2338: with an Incognito Space
// current, the tab area's menu ends with a separator and "Close Incognito
// Space".
TEST_F(IncognitoCloseTest, TheAreaMenuEndsWithTheCloseRow) {
  StartInIncognito();
  OpenAreaMenu(first_);
  const std::string menu = LastMenu(first_);
  ASSERT_TRUE(HasItem(menu, "close_incognito_space"));
  // The Close row sits alone between two separators, before Bottom Buttons.
  const std::vector<std::string> rows = OverlayRows(menu);
  const auto close =
      std::find(rows.begin(), rows.end(),
                CanonicalJson(R"({"id":"close_incognito_space",)"
                              R"("label":"Close Incognito Space"})"));
  ASSERT_TRUE(close != rows.begin() && rows.end() - close > 2) << menu;
  EXPECT_EQ(*(close - 1), R"({"separator":true})") << menu;
  EXPECT_EQ(*(close + 1), R"({"separator":true})") << menu;
  EXPECT_NE((close + 2)->find("\"id\":\"bottom_buttons\""), std::string::npos)
      << menu;
}

// Not with a normal Space current (Mac: appended only while one is the
// active Space).
TEST_F(IncognitoCloseTest, ANormalSpacesAreaMenuHasNoCloseRow) {
  StartInIncognito();
  Key(first_, 200, kVk1, kCtrl);
  OpenAreaMenu(first_);
  EXPECT_FALSE(HasItem(LastMenu(first_), "close_incognito_space"));
}

// The "..." menu's Spaces submenu has none (Mac rebuildSpacesMenu,
// AppController+Menu.swift:2504-2670; Windows has one, Mac wins).
TEST_F(IncognitoCloseTest, TheAppMenuHasNoCloseRow) {
  StartInIncognito();
  OpenAppMenu(first_);
  const std::string menu = LastMenu(first_);
  ASSERT_TRUE(HasItem(menu, "app_spaces"));
  EXPECT_FALSE(HasItem(menu, "close_incognito_space"));
}

// Mac SpaceManager.swift:8793-8816: the row asks first, Mac's
// words, Close the default; nothing closes yet.
TEST_F(IncognitoCloseTest, TheRowAsksFirst) {
  StartInIncognito();
  CloseRow(first_);
  const std::string dialog = LastDialog(first_);
  EXPECT_TRUE(OverlayHas(
      dialog,
      R"({"title":"This will also close this Incognito Space, are you sure?",)"
      R"("body":""})"))
      << dialog;
  EXPECT_TRUE(JsonEq(R"([{"id":"cancel","label":"Cancel"},)"
                     R"({"id":"close","label":"Close","default":true}])",
                     OverlayMember(dialog, "buttons")));
  EXPECT_NE(dialog.find("\"checkbox\":{\"label\":\"Do not ask again\"}"),
            std::string::npos)
      << dialog;
  EXPECT_TRUE(host_.forced_closes.empty());
  EXPECT_EQ(CurrentOf(first_), kFirst);
}

// "Cancel" changes nothing and stores nothing, the box on or not (Mac
// :8805, the suppression is stored only after the first button); Escape is
// Cancel.
TEST_F(IncognitoCloseTest, CancelAndEscapeChangeAndStoreNothing) {
  StartInIncognito();
  CloseRow(first_);
  Answer(first_, "cancel", true);
  CloseRow(first_);
  Escape(first_);
  EXPECT_TRUE(host_.forced_closes.empty());
  EXPECT_EQ(CurrentOf(first_), kFirst);
  EXPECT_TRUE(Listed(first_, kFirst));
  EXPECT_EQ(stores_, 0);
  EXPECT_FALSE(suppressed_);
}

// Mac :8824-8835, :7128-7129: the window goes to the default
// Space, the Space's Browser closes without unload, the record leaves the
// strip; the box off stores nothing.
TEST_F(IncognitoCloseTest, CloseGoesToTheDefaultSpaceClosesAndDrops) {
  StartInIncognito();
  Key(first_, 200, kVk1 + 1, kCtrl);  // Beta: the Space before is s2.
  ArrivesWith(300, 1);
  Key(first_, 300, kVk1 + 3, kCtrl);  // Back to Incognito.
  CloseRow(first_);
  Answer(first_, "close", false);
  EXPECT_EQ(CurrentOf(first_), "default-space") << "not the Space before";
  EXPECT_EQ(PresentedIn(first_), 100);
  EXPECT_EQ(host_.forced_closes, (std::vector<int64_t>{200}));
  EXPECT_FALSE(Listed(first_, kFirst));
  EXPECT_EQ(stores_, 0);
}

// With the box on, "Close" stores the key and the next close does not ask
// (Mac :8796, :8806-8811).
TEST_F(IncognitoCloseTest, DoNotAskAgainIsStoredAndHonoured) {
  StartInIncognito();
  CloseRow(first_);
  Answer(first_, "close", true);
  EXPECT_EQ(stores_, 1);
  NewIncognitoSpace(first_, 100);
  ArrivesWith(201, 1);
  const int dialogs = DialogsIn(first_);
  CloseRow(first_);
  EXPECT_EQ(DialogsIn(first_), dialogs) << "no question";
  EXPECT_EQ(host_.forced_closes, (std::vector<int64_t>{200, 201}));
  EXPECT_EQ(CurrentOf(first_), "default-space");
}

// Every window that shows it leaves; one that shows another Space keeps it.
TEST_F(IncognitoCloseTest, EveryWindowShowingItLeavesAndOthersStay) {
  StartInIncognito();
  const ShellId second = SecondWindow(300);
  Key(second, 300, kVk1 + 3, kCtrl);  // Incognito in the second window too.
  ArrivesWith(400, 1);
  const ShellId third = SecondWindow(500);
  Key(third, 500, kVk1 + 1, kCtrl);  // Beta.
  ArrivesWith(600, 1);
  CloseRow(first_);
  Answer(first_, "close");
  EXPECT_EQ(CurrentOf(first_), "default-space");
  EXPECT_EQ(CurrentOf(second), "default-space");
  EXPECT_EQ(PresentedIn(second), 300);
  EXPECT_EQ(CurrentOf(third), "s2");
  EXPECT_EQ(host_.forced_closes, (std::vector<int64_t>{200, 400}));
  EXPECT_FALSE(Listed(first_, kFirst));
  EXPECT_FALSE(Listed(second, kFirst));
  EXPECT_FALSE(Listed(third, kFirst));
}

// A window that cannot leave (the default Space's Browser cannot be had)
// stops the close: nothing is closed and the Space stays (Mac succeeded,
// :8829-8833, :7090-7101).
TEST_F(IncognitoCloseTest, AWindowThatCannotLeaveStopsTheClose) {
  StartInIncognito();
  controller_.OnBrowserWindowClosing(100);  // Its default Browser is gone.
  host_.RunTasks();
  instances_.next_token_fails = true;
  CloseRow(first_);
  Answer(first_, "close");
  EXPECT_TRUE(host_.forced_closes.empty());
  EXPECT_EQ(CurrentOf(first_), kFirst);
  EXPECT_TRUE(Listed(first_, kFirst));
  EXPECT_EQ(PresentedIn(first_), 200);
}

// A window on its way to it (its Browser asked for, not come) leaves too;
// the request is void and the Browser that comes later is closed, not shown
// (01a's report: it stayed hidden with no owner).
TEST_F(IncognitoCloseTest, ARequestOnItsWayIsVoidAndItsBrowserClosed) {
  StartInIncognito();
  const ShellId second = SecondWindow(300);
  Key(second, 300, kVk1 + 3, kCtrl);  // Asked for, not come.
  const uint64_t token = instances_.next_token - 1;
  CloseRow(first_);
  Answer(first_, "close");
  EXPECT_EQ(CurrentOf(second), "default-space");
  EXPECT_EQ(PresentedIn(second), 300);
  tabs_.windows[700] = ThreeTabs();
  framework_.RequestedBrowser(700, token);
  host_.RunTasks();
  EXPECT_EQ(host_.forced_closes, (std::vector<int64_t>{200, 700}));
  EXPECT_NE(PresentedIn(second), 700);
  EXPECT_FALSE(Listed(second, kFirst));
}

// No window's Space before names it afterwards: a later delete of the Space
// a window went to sends it to a stored Space (guard: 01a keeps only normal
// Spaces as the Space before).
TEST_F(IncognitoCloseTest, NoSpaceBeforeNamesTheClosedSpace) {
  StartInIncognito();
  CloseRow(first_);
  Answer(first_, "close");
  Key(first_, 100, kVk1 + 1, kCtrl);  // Beta.
  ArrivesWith(300, 1);
  OpenAreaMenu(first_);
  ChooseIn(first_, "delete_space");
  Answer(first_, "delete");
  EXPECT_EQ(CurrentOf(first_), "default-space");
}

// Another Incognito Space is untouched and keeps its number: closing the
// first of three leaves "Incognito 2" and "Incognito 3"; the next one made
// takes the free number 1 (Mac :353-362, :8728-8729).
TEST_F(IncognitoCloseTest, TheOtherIncognitoSpacesKeepTheirNumbers) {
  StartInIncognito();
  NewIncognitoSpace(first_, 200);
  ArrivesWith(201, 1);
  NewIncognitoSpace(first_, 201);
  ArrivesWith(202, 1);
  Key(first_, 202, kVk1 + 3, kCtrl);  // Incognito 1.
  CloseRow(first_);
  Answer(first_, "close");
  EXPECT_EQ(host_.forced_closes, (std::vector<int64_t>{200}));
  const std::string spaces = LastSpaces(first_);
  EXPECT_EQ(spaces.find("\"Incognito 1\""), std::string::npos);
  EXPECT_NE(spaces.find("\"name\":\"Incognito 2\""), std::string::npos);
  EXPECT_NE(spaces.find("\"name\":\"Incognito 3\""), std::string::npos);
  NewIncognitoSpace(first_, 100);
  EXPECT_NE(LastSpaces(first_).find("\"name\":\"Incognito 1\""),
            std::string::npos);
}

// Mac CommandDispatcher.swift:215-232: Ctrl+W on its last tab
// asks instead of closing the tab; Cancel closes nothing.
TEST_F(IncognitoCloseTest, CtrlWOnTheLastTabAsksInstead) {
  StartInIncognito(1);
  const int dialogs = DialogsIn(first_);
  CtrlW(first_, 200);
  EXPECT_EQ(DialogsIn(first_), dialogs + 1);
  EXPECT_FALSE(AnyTabClosedIn(200));
  Answer(first_, "cancel");
  EXPECT_FALSE(AnyTabClosedIn(200));
  EXPECT_TRUE(host_.forced_closes.empty());
  EXPECT_EQ(CurrentOf(first_), kFirst);
}

// ... and "Close" closes the Space: the window stays, on the default Space.
TEST_F(IncognitoCloseTest, CtrlWThenCloseClosesTheSpace) {
  StartInIncognito(1);
  CtrlW(first_, 200);
  Answer(first_, "close");
  EXPECT_EQ(host_.forced_closes, (std::vector<int64_t>{200}));
  EXPECT_EQ(CurrentOf(first_), "default-space");
  EXPECT_TRUE(host_.close_requests.empty()) << "the Phi window stays";
}

// The row's close button (Mac Tab.swift:775-791).
TEST_F(IncognitoCloseTest, TheCloseButtonOnTheLastTabAsksInstead) {
  StartInIncognito(1);
  const int dialogs = DialogsIn(first_);
  CloseButton(first_, 1);
  EXPECT_EQ(DialogsIn(first_), dialogs + 1);
  EXPECT_FALSE(AnyTabClosedIn(200));
}

// The double click takes the close button's path, so
// it asks too (Mac Tab.swift:753-762 calls close(), :775-791).
TEST_F(IncognitoCloseTest, TheDoubleClickOnTheLastTabAsksInstead) {
  StartInIncognito(1);
  controller_.SetDoubleClickClosesTabs(true);
  const int dialogs = DialogsIn(first_);
  Page(first_, R"({"v":1,"type":"tab_double_click","id":1,"ctrl":false,)"
               R"("shift":false,"alt":false,"meta":false})");
  EXPECT_EQ(DialogsIn(first_), dialogs + 1);
  EXPECT_FALSE(AnyTabClosedIn(200));
}

// The tab menu's Close, a batch that would leave it empty (Mac
// BrowserState.swift:6509-6514).
TEST_F(IncognitoCloseTest, TheTabMenusCloseOnTheLastTabAsksInstead) {
  StartInIncognito(1);
  const int dialogs = DialogsIn(first_);
  TabMenuClose(first_, 1);
  EXPECT_EQ(DialogsIn(first_), dialogs + 1);
  EXPECT_FALSE(AnyTabClosedIn(200));
}

// Close and Close Split name every pane at once, so a split
// that holds the last tabs asks once and closes nothing before the answer.
TEST_F(IncognitoCloseTest, ASplitHoldingTheLastTabsAsksOnce) {
  for (const char* item : {"close_split", "close"}) {
    SCOPED_TRACE(item);
    if (std::string(item) == "close_split") {
      StartInIncognito(2);
      TabsSnapshot snapshot = tabs_.windows[200];
      snapshot.items[0].split_id = "s1";
      snapshot.items[1].split_id = "s1";
      TabSplit split;
      split.id = "s1";
      split.tabs = {snapshot.items[0].id, snapshot.items[1].id};
      snapshot.splits = {split};
      tabs_.windows[200] = snapshot;
      ViewOf view(200, snapshot);
      controller_.OnWindowChanged(view.view,
                                  phi_framework::WindowChangeReason::kSplits);
      host_.RunTasks();
    }
    const int dialogs = DialogsIn(first_);
    Page(first_, R"({"v":1,"type":"tab_menu","id":1,"x":30,"y":40})");
    ChooseIn(first_, item);
    EXPECT_EQ(DialogsIn(first_), dialogs + 1);
    EXPECT_FALSE(AnyTabClosedIn(200));
    Escape(first_);
  }
}

// While another tab remains nothing asks and the tab closes as before.
TEST_F(IncognitoCloseTest, WithAnotherTabNothingAsks) {
  StartInIncognito(2);
  const int dialogs = DialogsIn(first_);
  CtrlW(first_, 200);
  CloseButton(first_, 2);
  TabMenuClose(first_, 1);
  EXPECT_EQ(DialogsIn(first_), dialogs);
  EXPECT_EQ(commands_.calls.back(), "exec 200 34015");
  EXPECT_NE(std::find(tabs_.calls.begin(), tabs_.calls.end(), "close 200 2"),
            tabs_.calls.end());
  EXPECT_NE(std::find(tabs_.calls.begin(), tabs_.calls.end(), "close 200 1"),
            tabs_.calls.end());
}

// A normal Space's last tab is not asked about (the question is the
// Incognito Space's only).
TEST_F(IncognitoCloseTest, ANormalSpacesLastTabIsNotAsked) {
  Start();
  tabs_.windows[100].items.resize(1);
  ViewOf view(100, tabs_.windows[100]);
  controller_.OnWindowChanged(view.view,
                              phi_framework::WindowChangeReason::kTabs);
  host_.RunTasks();
  const int dialogs = DialogsIn(first_);
  CloseButton(first_, 1);
  EXPECT_EQ(DialogsIn(first_), dialogs);
  EXPECT_TRUE(AnyTabClosedIn(100));
}

// Mac SpaceManager.swift:8842-8848: a page closes the presented
// Browser's last tab: the Phi window does not close (as it would on a
// normal Space) but goes to
// the default Space, and the record goes without a question (a Linux
// choice; Mac closes the whole slot here,
// unregisterHostedSession :11284-11288).
TEST_F(IncognitoCloseTest, APageClosingThePresentedBrowserLeavesTheWindowOpen) {
  StartInIncognito();
  const int dialogs = DialogsIn(first_);
  controller_.OnBrowserWindowClosing(200);
  host_.RunTasks();
  EXPECT_TRUE(host_.close_requests.empty()) << "the Phi window stays";
  EXPECT_EQ(CurrentOf(first_), "default-space");
  EXPECT_EQ(PresentedIn(first_), 100);
  EXPECT_FALSE(Listed(first_, kFirst));
  EXPECT_EQ(DialogsIn(first_), dialogs) << "no question";
}

// Quitting (Ctrl+Q) closes every Browser: an Incognito Space's closing first
// must not switch the window (that would ask for a Browser and save the
// default Space as the last active one, which the restart then shows); the
// window closes as before.
TEST_F(IncognitoCloseTest, WhileQuittingItsClosingSwitchesNothing) {
  StartInIncognito();
  Key(first_, 200, 0x51, kCtrl);  // Ctrl+Q asks ...
  Key(first_, 200, 0x51, kCtrl);  // ... Ctrl+Q again quits.
  const size_t requests = instances_.requested_profiles.size();
  controller_.OnBrowserWindowClosing(200);
  host_.RunTasks();
  EXPECT_EQ(instances_.requested_profiles.size(), requests);
  EXPECT_NE(source_.last_active, "default-space")
      << "the default Space saved as the last active one";
}

// A quit taken back (a page said stay) ends with the user's next key: then
// a page's close goes to the default Space again.
TEST_F(IncognitoCloseTest, AQuitTakenBackEndsWithTheNextKey) {
  StartInIncognito(2);
  Key(first_, 200, 0x51, kCtrl);  // Ctrl+Q asks ...
  Key(first_, 200, 0x51, kCtrl);  // ... Ctrl+Q again, refused by a page.
  Key(first_, 200, 0x57, kCtrl);  // Ctrl+W: a tab of two.
  controller_.OnBrowserWindowClosing(200);
  host_.RunTasks();
  EXPECT_EQ(CurrentOf(first_), "default-space");
}

// The quit confirmation answered Cancel is no quit: a
// page's close afterwards goes to the default Space as with no chord.
TEST_F(IncognitoCloseTest, ACancelledQuitConfirmationIsNoQuit) {
  StartInIncognito(2);
  controller_.OnOverlayReady(first_);
  Key(first_, 200, 0x51, kCtrl);  // Ctrl+Q asks.
  Answer(first_, "cancel");
  EXPECT_EQ(host_.quit_requests, 0);
  controller_.OnBrowserWindowClosing(200);
  host_.RunTasks();
  EXPECT_EQ(CurrentOf(first_), "default-space");
}

// ... or with a press in the sidebar (a tab row): the mouse alone.
TEST_F(IncognitoCloseTest, AQuitTakenBackEndsWithTheNextPress) {
  StartInIncognito(2);
  Key(first_, 200, 0x51, kCtrl);  // Ctrl+Q asks ...
  Key(first_, 200, 0x51, kCtrl);  // ... Ctrl+Q again, refused by a page.
  Page(first_, "{\"v\":1,\"type\":\"tab_select\",\"id\":2}");
  controller_.OnBrowserWindowClosing(200);
  host_.RunTasks();
  EXPECT_EQ(CurrentOf(first_), "default-space");
  EXPECT_TRUE(host_.close_requests.empty());
}

// A modifier pressed by itself (the quit chord's Ctrl coming back from the
// page late) is not the user acting again: the quit goes on.
TEST_F(IncognitoCloseTest, ABareModifierDoesNotEndTheQuit) {
  StartInIncognito();
  Key(first_, 200, 0x51, kCtrl);  // Ctrl+Q asks ...
  Key(first_, 200, 0x51, kCtrl);  // ... Ctrl+Q again quits.
  bool handled = false;
  controller_.OnPageKey(200, 0x11, /*ctrl=*/true, /*shift=*/false,
                        /*alt=*/false, &handled);  // Ctrl by itself.
  host_.RunTasks();
  controller_.OnBrowserWindowClosing(200);
  host_.RunTasks();
  EXPECT_NE(CurrentOf(first_), "default-space")
      << "the quit's close switched the window";
}

// The same for one from the shell page (OnShellKey, shell interface rule
// 22).
TEST_F(IncognitoCloseTest, ABareModifierFromTheShellPageDoesNotEndTheQuit) {
  StartInIncognito();
  Key(first_, 200, 0x51, kCtrl);  // Ctrl+Q asks ...
  Key(first_, 200, 0x51, kCtrl);  // ... Ctrl+Q again quits.
  bool handled = false;
  controller_.OnShellKey(first_, 200, 0x11, kCtrl, &handled);  // Ctrl alone.
  host_.RunTasks();
  controller_.OnBrowserWindowClosing(200);
  host_.RunTasks();
  EXPECT_NE(CurrentOf(first_), "default-space")
      << "the quit's close switched the window";
}

// The default Space's Browser cannot be had: the window cannot leave and
// closes as before, which is also Mac's outcome.
TEST_F(IncognitoCloseTest, AWindowThatCannotLeaveClosesAsBefore) {
  StartInIncognito();
  controller_.OnBrowserWindowClosing(100);
  host_.RunTasks();
  instances_.next_token_fails = true;
  controller_.OnBrowserWindowClosing(200);
  host_.RunTasks();
  EXPECT_EQ(host_.close_requests, (std::vector<ShellId>{first_}));
}

// A Browser that is not presented closes: nothing switches; the record goes
// when it was the Space's last Browser anywhere ...
TEST_F(IncognitoCloseTest, ABackgroundBrowserClosingSwitchesNothing) {
  StartInIncognito();
  Key(first_, 200, kVk1, kCtrl);  // Back to the default Space.
  controller_.OnBrowserWindowClosing(200);
  host_.RunTasks();
  EXPECT_EQ(CurrentOf(first_), "default-space");
  EXPECT_EQ(PresentedIn(first_), 100);
  EXPECT_FALSE(Listed(first_, kFirst));
}

// ... and stays while another window holds one, or is on its way to one.
TEST_F(IncognitoCloseTest, ItStaysWhileAnotherWindowHoldsOrAwaitsIt) {
  StartInIncognito();
  const ShellId second = SecondWindow(300);
  Key(second, 300, kVk1 + 3, kCtrl);
  ArrivesWith(400, 1);
  const ShellId third = SecondWindow(500);
  Key(third, 500, kVk1 + 3, kCtrl);  // Asked for, not come.
  controller_.OnBrowserWindowClosing(200);
  host_.RunTasks();
  EXPECT_EQ(CurrentOf(first_), "default-space");
  EXPECT_TRUE(Listed(first_, kFirst));
  EXPECT_EQ(CurrentOf(second), kFirst);
  EXPECT_EQ(PresentedIn(second), 400);
  controller_.OnBrowserWindowClosing(400);
  host_.RunTasks();
  EXPECT_TRUE(Listed(first_, kFirst)) << "the third window awaits it";
  EXPECT_EQ(CurrentOf(second), "default-space");
}

// The user closes the Phi window that alone showed it: nothing is switched
// there, and it goes from the other windows' strips.
TEST_F(IncognitoCloseTest, ClosingTheOnlyWindowThatHeldItDropsIt) {
  StartInIncognito();
  const ShellId second = SecondWindow(300);
  ASSERT_TRUE(Listed(second, kFirst));
  const size_t requests = instances_.requested_profiles.size();
  controller_.OnShellCloseRequested(first_);
  controller_.OnBrowserWindowClosing(200);
  controller_.OnBrowserWindowClosing(100);
  controller_.OnShellClosed(first_);
  host_.RunTasks();
  EXPECT_FALSE(Listed(second, kFirst));
  EXPECT_EQ(instances_.requested_profiles.size(), requests)
      << "no Browser asked for in the closing window";
}

// 01a's leftover (its report): the window closed inside its Incognito
// Space's request; the Browser that comes later has no owner and is closed.
TEST_F(IncognitoCloseTest, ABrowserForAnUndoneSpaceIsClosed) {
  Start();
  const ShellId second = SecondWindow(300);
  uint64_t token = 0;
  instances_.on_incognito_request = [&](uint64_t asked) {
    token = asked;
    controller_.OnShellClosed(first_);
  };
  NewIncognitoSpace(first_, 100);
  instances_.on_incognito_request = nullptr;
  ASSERT_NE(token, 0u);
  tabs_.windows[700] = ThreeTabs();
  framework_.RequestedBrowser(700, token);
  host_.RunTasks();
  EXPECT_EQ(host_.forced_closes, (std::vector<int64_t>{700}));
  EXPECT_NE(PresentedIn(second), 700);
}

// Mac SpaceManager.swift:6660-6662: Change Icon works for it; the
// choice lands on the runtime record, every strip shows it, the store is not
// called (GuardedSource fails the test otherwise) ...
TEST_F(IncognitoCloseTest, AChosenIconLandsOnTheRuntimeRecord) {
  StartInIncognito();
  const ShellId second = SecondWindow(300);
  OpenAreaMenu(first_);
  EXPECT_EQ(RowEnabled(LastMenu(first_), "change_icon"),
            std::optional<bool>(true));
  ChangeIcon(first_, kFirst, "phi:phi-icon-sun");
  for (const ShellId shell : {first_, second}) {
    const std::string item = SpaceItem(shell, kFirst);
    ASSERT_NE(item, "");
    EXPECT_TRUE(HasMembers(item, R"({"icon":"phi:phi-icon-sun"})"));
  }
  EXPECT_TRUE(source_.updates.empty());
}

// ... and it is gone with the Space: the next one has the ninja (:164).
TEST_F(IncognitoCloseTest, ANewOneAfterTheCloseHasTheNinja) {
  StartInIncognito();
  ChangeIcon(first_, kFirst, "phi:phi-icon-sun");
  CloseRow(first_);
  Answer(first_, "close");
  NewIncognitoSpace(first_, 100);
  const std::string spaces = LastSpaces(first_);
  EXPECT_NE(spaces.find("\"icon\":\"emoji:1F977\""), std::string::npos);
  EXPECT_EQ(spaces.find("phi:phi-icon-sun"), std::string::npos);
}

// The dialog is its Phi window's (as Delete's): a switch the page
// causes (window.focus() of another Space's page) leaves it open, and after
// coming back "Close" closes the Space it asked about.
TEST_F(IncognitoCloseTest, TheDialogOutlivesASwitchAndActsOnItsSpace) {
  StartInIncognito();
  CloseRow(first_);
  bool handled = false;
  controller_.OnHostedWindowShow(100, /*activate=*/true, &handled);
  host_.RunTasks();
  ASSERT_EQ(CurrentOf(first_), "default-space");
  Key(first_, 100, kVk1 + 3, kCtrl);  // Taken by the open dialog.
  EXPECT_EQ(CurrentOf(first_), "default-space") << "the dialog is modal";
  controller_.OnHostedWindowShow(200, /*activate=*/true, &handled);
  host_.RunTasks();
  ASSERT_EQ(CurrentOf(first_), kFirst);
  Answer(first_, "close");
  EXPECT_EQ(host_.forced_closes, (std::vector<int64_t>{200}));
  EXPECT_FALSE(Listed(first_, kFirst));
}

// A page that closed its Browser while the dialog was open took the Space
// with it: "Close" then finds nothing to close.
TEST_F(IncognitoCloseTest, CloseAfterTheSpaceWentByItselfDoesNothing) {
  StartInIncognito();
  CloseRow(first_);
  controller_.OnBrowserWindowClosing(200);
  host_.RunTasks();
  ASSERT_FALSE(Listed(first_, kFirst));
  Answer(first_, "close");
  EXPECT_TRUE(host_.forced_closes.empty());
  EXPECT_EQ(CurrentOf(first_), "default-space");
}

// 01a's sign-out and store swap still drop everything with a dialog open;
// the dialog's late answer closes nothing.
TEST_F(IncognitoCloseTest, SignOutWithTheDialogOpenDropsEverything) {
  StartInIncognito();
  CloseRow(first_);
  controller_.CloseAllWindows();
  host_.RunTasks();
  controller_.OpenPhiWindow();
  const ShellId again = host_.shows.back();
  controller_.OnShellPageReady(again);
  host_.RunTasks();
  EXPECT_EQ(LastSpaces(again).find("space.incognito"), std::string::npos);
  EXPECT_TRUE(host_.forced_closes.empty());
}

TEST_F(IncognitoCloseTest, AStoreSwapWithTheDialogOpenDropsEverything) {
  StartInIncognito();
  CloseRow(first_);
  controller_.CloseAllWindows();
  GuardedSource other;
  other.spaces = {StyledSpace("default-space")};
  controller_.SetSpaces(&other, &instances_);
  host_.RunTasks();
  controller_.OpenPhiWindow();
  const ShellId again = host_.shows.back();
  controller_.OnShellPageReady(again);
  host_.RunTasks();
  EXPECT_EQ(LastSpaces(again).find("space.incognito"), std::string::npos);
}

// The window a page's "Open Link in New Window"
// made shows the same Incognito Space with a Browser of its own (the
// controller tests of 03); the close from that window asks there once and
// takes the Space from both windows, each to the default Space (Mac
// SM:8824-8835, :7128-7129).
TEST_F(IncognitoCloseTest, TheCloseFromALinkWindowTakesItFromBoth) {
  StartInIncognito();
  controller_.OnShellActivated(first_);
  tabs_.windows[300] = ThreeTabs();
  const ShellId link = framework_.IncognitoSpaceBrowser(300);
  host_.RunTasks();
  controller_.OnShellPageReady(link);
  controller_.OnOverlayReady(link);
  host_.RunTasks();
  ASSERT_EQ(CurrentOf(link), kFirst);
  CloseRow(link);
  EXPECT_EQ(DialogsIn(link), 1);
  EXPECT_EQ(DialogsIn(first_), 0);
  Answer(link, "close");
  EXPECT_EQ(CurrentOf(first_), "default-space");
  EXPECT_EQ(CurrentOf(link), "default-space");
  std::vector<int64_t> closed = host_.forced_closes;
  std::sort(closed.begin(), closed.end());
  EXPECT_EQ(closed, (std::vector<int64_t>{200, 300}));
  EXPECT_FALSE(Listed(first_, kFirst));
  EXPECT_FALSE(Listed(link, kFirst));
}

// 02's reaping holds with a link window: closing it leaves the Space in the
// first window; the first one's Browser going too takes it (Mac SM:8842-8848).
TEST_F(IncognitoCloseTest, ALinkWindowClosedLeavesItTheLastHolderReapsIt) {
  StartInIncognito();
  controller_.OnShellActivated(first_);
  tabs_.windows[300] = ThreeTabs();
  const ShellId link = framework_.IncognitoSpaceBrowser(300);
  host_.RunTasks();
  controller_.OnShellPageReady(link);
  host_.RunTasks();
  ASSERT_EQ(CurrentOf(link), kFirst);
  controller_.OnShellCloseRequested(link);
  controller_.OnBrowserWindowClosing(300);
  controller_.OnShellClosed(link);
  host_.RunTasks();
  EXPECT_TRUE(Listed(first_, kFirst));
  EXPECT_EQ(CurrentOf(first_), kFirst);
  controller_.OnBrowserWindowClosing(200);  // A page's window.close().
  host_.RunTasks();
  EXPECT_EQ(CurrentOf(first_), "default-space");
  EXPECT_FALSE(Listed(first_, kFirst));
}

}  // namespace
}  // namespace phi_client::incognito_space_test
