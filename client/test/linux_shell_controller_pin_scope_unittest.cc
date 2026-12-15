// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The settings window's change of the pinned tab scope
// through the controller (LinuxShellController::ChangePinScopeForSettings):
// the preferred owner it hands the store, the profile list written first,
// and every Phi window's pinned area worked out again. A fake store and a
// fake tab backend.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/i18n.h"
#include "client/linux_shell_controller.h"
#include "client/pin_scope_texts.h"
#include "client/pin_store.h"
#include "client/pinned_tabs.h"
#include "client/tab_state.h"
#include "client/test/fake_overlay_port.h"
#include "client/test/fake_shell_host.h"
#include "client/test/fake_space_host.h"
#include "client/test/fake_tab_backend.h"
#include "client/test/framework_driver.h"
#include "client/test/json_member.h"
#include "client/test/overlay_message.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using phi_framework::ShellId;

PinRecord Rec(const char* guid, const char* url) {
  PinRecord r;
  r.guid = guid;
  r.url = url;
  r.title = "Saved";
  return r;
}

class PinScopeTest : public testing::Test {
 protected:
  PinScopeTest() : controller_(&host_, &NoResource, 10, 10) {
    source_.spaces = {StyledSpace("default-space"), StyledSpace("s2"),
                      StyledSpace("s3", "Work")};
    controller_.SetSpaces(&source_, &instances_);
    controller_.SetTabBackend(&tabs_);
    controller_.SetOverlayPort(&port_);
  }
  void TearDown() override { host_.RunTasks(); }

  // The first window, showing default-space with Browser 100.
  ShellId Start() {
    if (tabs_.windows.count(100) == 0) {
      tabs_.windows[100] = ThreeTabs();
    }
    controller_.OnProfileLoaded();
    const ShellId shell = host_.shows.empty() ? 0 : host_.shows[0];
    controller_.OnOverlayReady(shell);
    framework_.ChromiumBrowser(100);
    host_.RunTasks();
    return shell;
  }
  // Switches `shell` to `space`, answering the Browser request as `window`.
  void Visit(ShellId shell,
             const char* space,
             int64_t window,
             const char* profile = "Default") {
    const size_t before = instances_.requested_profiles.size();
    controller_.OnShellPageMessage(
        shell,
        (std::string("{\"v\":1,\"type\":\"space_select\",\"space_id\":\"") +
         space + "\"}")
            .c_str());
    host_.RunTasks();
    ASSERT_EQ(instances_.requested_profiles.size(), before + 1);
    if (tabs_.windows.count(window) == 0) {
      tabs_.windows[window] = ThreeTabs();
    }
    framework_.RequestedBrowser(window, before + 1, profile);
    host_.RunTasks();
  }
  // A second Phi window (Ctrl+N) with `window` as its Browser.
  ShellId SecondWindow(int64_t window) {
    if (tabs_.windows.count(window) == 0) {
      tabs_.windows[window] = ThreeTabs();
    }
    const ShellId shell = framework_.ChromiumBrowser(window);
    controller_.OnShellPageReady(shell);
    host_.RunTasks();
    return shell;
  }
  std::string LastPage(ShellId shell, const std::string& needle) {
    for (size_t i = host_.posts.size(); i-- > 0;) {
      if (host_.posts[i].shell == shell &&
          host_.posts[i].json.find(needle) != std::string::npos) {
        return host_.posts[i].json;
      }
    }
    return "";
  }
  // The store calls whose text starts with `prefix`, in order.
  std::vector<std::string> Calls(const std::string& prefix) const {
    std::vector<std::string> out;
    for (const std::string& call : source_.pins.calls) {
      if (call.rfind(prefix, 0) == 0) {
        out.push_back(call);
      }
    }
    return out;
  }

  FakeShellHost host_;
  FakeSpaceSource source_;
  FakeInstanceHost instances_;
  FakeTabBackend tabs_;
  FakeOverlayPort port_;
  LinuxShellController controller_;
  FrameworkDriver framework_{&controller_, &host_};
};

// The sentences of the Delete Space and Change Profile confirmations by the
// stored scope, Mac's letter for letter (SyncedDeletionConfirmation.swift:
// 54-71; SpacesSettingsView.swift:857-872, AppController+Menu.swift:
// 2838-2854).
TEST(PinScopeBodiesTest, EachScopeHasMacsSentences) {
  constexpr char kBookmarks[] =
      "Bookmarks belonging to this Space will also be removed. This action "
      "cannot be undone.";
  constexpr char kBoth[] =
      "Bookmarks and pinned tabs belonging to this Space will also be "
      "removed. This action cannot be undone.";
  const std::string reopened =
      "This Space's window will be reopened with the new profile and its open "
      "tabs will be reloaded there. Site logins won't carry over. ";

  const auto space = pin_scope_texts::BodiesFor(PinnedTabScope::kSpace);
  EXPECT_EQ(std::string(i18n::T(space.delete_space)), kBoth);
  EXPECT_EQ(std::string(i18n::T(space.change_profile)),
            reopened + "Bookmarks and pinned tabs stay with the Space.");
  const auto profile = pin_scope_texts::BodiesFor(PinnedTabScope::kProfile);
  EXPECT_EQ(std::string(i18n::T(profile.delete_space)), kBookmarks);
  EXPECT_EQ(std::string(i18n::T(profile.change_profile)),
            reopened +
                "Bookmarks stay with the Space; pinned tabs will be the new "
                "profile's.");
  const auto app = pin_scope_texts::BodiesFor(PinnedTabScope::kApp);
  EXPECT_EQ(std::string(i18n::T(app.delete_space)), kBookmarks);
  EXPECT_EQ(std::string(i18n::T(app.change_profile)),
            reopened +
                "Bookmarks stay with the Space; pinned tabs remain shared "
                "across the app.");
}

TEST_F(PinScopeTest, TheScopeIsTheStores) {
  EXPECT_EQ(controller_.PinScopeForSettings(), PinnedTabScope::kProfile);
  source_.pins.scope = PinnedTabScope::kApp;
  EXPECT_EQ(controller_.PinScopeForSettings(), PinnedTabScope::kApp);
}

// Mac PhiChromiumCoordinator.swift:1145: the active Space wins over the row
// selected in the pane; its profile is the preferred profile (:1146-1148).
TEST_F(PinScopeTest, ThePreferredOwnerIsTheSpaceOfTheWindowUsedLast) {
  const ShellId shell = Start();
  Visit(shell, "s3", 300, "Work");
  EXPECT_EQ(controller_.ChangePinScopeForSettings(PinnedTabScope::kSpace, "s2"),
            PinScopeChange::kChanged);
  EXPECT_EQ(Calls("scope "), std::vector<std::string>{"scope 0 Work s3"});
}

TEST_F(PinScopeTest, OfTwoWindowsTheOneUsedLastDecides) {
  const ShellId first = Start();
  const ShellId second = SecondWindow(200);
  Visit(second, "s3", 300, "Work");
  controller_.OnShellActivated(first);
  controller_.ChangePinScopeForSettings(PinnedTabScope::kApp, "s2");
  EXPECT_EQ(Calls("scope "),
            std::vector<std::string>{"scope 2 Default default-space"});
}

// No Phi window open any more: the Space selected in the pane (Mac :1145
// hintedSpaceId).
TEST_F(PinScopeTest, WithoutAWindowTheSelectedSpaceIsTheOwner) {
  const ShellId shell = Start();
  controller_.OnShellClosed(shell);
  host_.RunTasks();
  controller_.ChangePinScopeForSettings(PinnedTabScope::kSpace, "s3");
  EXPECT_EQ(Calls("scope "), std::vector<std::string>{"scope 0 Work s3"});
}

// Neither is a stored Space: no preferred owner (the core allows none).
TEST_F(PinScopeTest, WithoutAStoredSpaceThereIsNoPreferredOwner) {
  controller_.OnShellClosed(Start());
  host_.RunTasks();
  controller_.ChangePinScopeForSettings(PinnedTabScope::kApp, "nope");
  EXPECT_EQ(Calls("scope "), std::vector<std::string>{"scope 2  "});
}

// Mac writes every profile it lists into the store (ProfileManager.swift:
// 144-155), so that a change to Profile gives each its set: before the
// change.
TEST_F(PinScopeTest, TheProfileListIsWrittenIntoTheStoreBeforeTheChange) {
  controller_.SetProfiles({{"Default", "Person 1", true}, {"Lone", "Lone"}});
  source_.pins.calls.clear();
  controller_.ChangePinScopeForSettings(PinnedTabScope::kSpace, "s2");
  ASSERT_EQ(source_.pins.calls.size(), 2u);
  EXPECT_EQ(source_.pins.calls[0], "names Default=Person 1 Lone=Lone");
  EXPECT_EQ(source_.pins.calls[1].rfind("scope 0 ", 0), 0u);
}

// After a change every Phi window is told its pinned area again (the records
// have new guids); the answer is the store's.
TEST_F(PinScopeTest, AChangeRefreshesEveryWindowsPinnedArea) {
  source_.pins.records = {Rec("OLD", "https://a/")};
  const ShellId first = Start();
  const ShellId second = SecondWindow(200);
  ASSERT_NE(LastPage(first, "\"guid\":\"OLD\""), "");
  source_.pins.records = {Rec("NEW", "https://a/")};
  EXPECT_EQ(controller_.ChangePinScopeForSettings(PinnedTabScope::kSpace, ""),
            PinScopeChange::kChanged);
  EXPECT_NE(LastPage(first, "\"pinned\"").find("\"guid\":\"NEW\""),
            std::string::npos);
  EXPECT_NE(LastPage(second, "\"pinned\"").find("\"guid\":\"NEW\""),
            std::string::npos);
}

// Nothing was written: no window is told anything, and the answer says why.
TEST_F(PinScopeTest, NoChangeRefreshesNothing) {
  const ShellId shell = Start();
  for (const PinScopeChange result :
       {PinScopeChange::kUnchanged, PinScopeChange::kFailed,
        PinScopeChange::kUnavailable, PinScopeChange::kBlocked}) {
    source_.pins.change_result = result;
    const size_t posts = host_.posts.size();
    EXPECT_EQ(controller_.ChangePinScopeForSettings(PinnedTabScope::kApp, ""),
              result);
    host_.RunTasks();
    EXPECT_EQ(host_.posts.size(), posts) << LastPage(shell, "\"pinned\"");
  }
}

// ---- Open pinned tabs through the change -----------------------------------

// Marks the tab `id` of the Browser `window` with `tag` (what the framework's
// snapshot will carry).
void Retag(FakeTabBackend& tabs, int64_t window, int32_t id, const char* tag) {
  for (TabItem& t : tabs.windows[window].items) {
    if (t.id == id) {
      t.tag = tag;
    }
  }
}

std::string TagOf(FakeTabBackend& tabs, int64_t window, int32_t id) {
  for (const TabItem& t : tabs.windows[window].items) {
    if (t.id == id) {
      return t.tag;
    }
  }
  return "<none>";
}

class OpenPinsTest : public PinScopeTest {
 protected:
  // The migration the fake store makes on a change: every owner's set
  // becomes `next` (each a copy of the pin `lineage` names).
  void MigrateTo(const std::vector<PinRecord>& next,
                 const std::map<std::string, std::string>& lineage) {
    source_.pins.on_change = [this, next, lineage] {
      source_.pins.records = next;
      for (const auto& [guid, of] : lineage) {
        source_.pins.lineage[guid] = of;
      }
    };
  }
  int ExactCalls(const std::string& call) const {
    return static_cast<int>(
        std::count(tabs_.calls.begin(), tabs_.calls.end(), call));
  }
  void PageMessage(ShellId shell, const std::string& json) {
    controller_.OnShellPageMessage(shell, json.c_str());
    host_.RunTasks();
  }
  std::string LastOpen(ShellId shell, const char* kind) {
    for (size_t i = port_.posts.size(); i-- > 0;) {
      const std::string& json = port_.posts[i].json;
      if (port_.posts[i].shell == shell &&
          json.find("\"type\":\"open\"") != std::string::npos &&
          json.find(std::string("\"kind\":\"") + kind + "\"") !=
              std::string::npos) {
        return json;
      }
    }
    return "";
  }
  static std::string IdOf(const std::string& open) {
    return std::to_string(OverlayId(open));
  }
  void Choose(ShellId shell, const char* item) {
    const std::string open = LastOpen(shell, "menu");
    ASSERT_FALSE(open.empty());
    controller_.OnOverlayMessage(
        shell, ("{\"v\":1,\"type\":\"choose\",\"id\":" + IdOf(open) +
                ",\"item\":\"" + item + "\"}")
                   .c_str());
    host_.RunTasks();
  }
};

// Mac BrowserState+PinnedTabScope.swift:157-179: the open tab of the
// instance that is shown is pointed at its record's copy; its page is not
// touched, its cell stays open and it does not join the normal list.
TEST_F(OpenPinsTest, TheShownInstancesOpenTabFollowsItsRecord) {
  source_.pins.records = {Rec("OLD", "https://a/")};
  tabs_.windows[100] = ThreeTabs();
  Retag(tabs_, 100, 2, "OLD");
  const ShellId shell = Start();
  ASSERT_NE(LastPage(shell, "\"pinned\"").find("\"tab\":2"), std::string::npos);
  MigrateTo({Rec("NEW", "https://a/")}, {{"NEW", "OLD"}});
  tabs_.calls.clear();
  ASSERT_EQ(controller_.ChangePinScopeForSettings(PinnedTabScope::kSpace, ""),
            PinScopeChange::kChanged);
  host_.RunTasks();
  EXPECT_EQ(TagOf(tabs_, 100, 2), "NEW");
  EXPECT_EQ(ExactCalls("tag 100 2 NEW"), 1);
  EXPECT_EQ(ExactCalls("tag 100 2 "), 0);  // Never cleared.
  const std::string pinned = LastPage(shell, "\"pinned\"");
  EXPECT_NE(pinned.find("\"guid\":\"NEW\""), std::string::npos);
  EXPECT_NE(pinned.find("\"tab\":2"), std::string::npos) << pinned;
  EXPECT_EQ(LastPage(shell, "\"tabs\"").find("\"id\":2,"), std::string::npos);
  for (const char* verb : {"inplace", "open", "close", "toend", "background"}) {
    EXPECT_EQ(tabs_.CountCalls(verb), 0) << verb;
  }
}

// Every Space instance of every Phi window, also the ones not shown (Mac:
// each BrowserState has its own subscription, BrowserState.swift:1046-1064),
// each to the copy its own (profile, Space) sees.
TEST_F(OpenPinsTest, EveryInstanceOfEveryWindowIsRebound) {
  source_.pins.records = {Rec("OLD", "https://a/")};
  tabs_.windows[100] = ThreeTabs();
  Retag(tabs_, 100, 2, "OLD");
  tabs_.windows[300] = ThreeTabs();
  Retag(tabs_, 300, 3, "OLD");
  tabs_.windows[200] = ThreeTabs();
  Retag(tabs_, 200, 1, "OLD");
  const ShellId first = Start();
  Visit(first, "s2", 300);  // default-space's Browser 100 is hidden now.
  const ShellId second = SecondWindow(200);  // Shows s2.
  source_.pins.on_change = [this] {
    source_.pins.records.clear();
    source_.pins.by_owner["Default|default-space"] = {Rec("NA", "https://a/")};
    source_.pins.by_owner["Default|s2"] = {Rec("NB", "https://a/")};
    source_.pins.lineage = {{"NA", "OLD"}, {"NB", "OLD"}};
  };
  ASSERT_EQ(controller_.ChangePinScopeForSettings(PinnedTabScope::kSpace, ""),
            PinScopeChange::kChanged);
  host_.RunTasks();
  EXPECT_EQ(TagOf(tabs_, 100, 2), "NA");
  EXPECT_EQ(TagOf(tabs_, 300, 3), "NB");
  EXPECT_EQ(TagOf(tabs_, 200, 1), "NB");
  EXPECT_NE(LastPage(first, "\"pinned\"").find("\"tab\":3"), std::string::npos);
  EXPECT_NE(LastPage(second, "\"pinned\"").find("\"tab\":1"),
            std::string::npos);
  // The hidden instance, once shown again.
  PageMessage(first,
              "{\"v\":1,\"type\":\"space_select\",\"space_id\":"
              "\"default-space\"}");
  EXPECT_NE(LastPage(first, "\"pinned\"").find("\"guid\":\"NA\""),
            std::string::npos);
  EXPECT_NE(LastPage(first, "\"pinned\"").find("\"tab\":2"), std::string::npos);
}

// Two variants of one pin open side by side each follow their own copy,
// never both one record (Mac :22-26, :65-67).
TEST_F(OpenPinsTest, TwoOpenVariantsOfOnePinKeepTheirOwnRecords) {
  source_.pins.records = {Rec("G1", "https://a/"), Rec("G2", "https://b/")};
  source_.pins.lineage = {{"G1", "L"}, {"G2", "L"}};
  tabs_.windows[100] = ThreeTabs();
  Retag(tabs_, 100, 2, "G1");
  Retag(tabs_, 100, 3, "G2");
  Start();
  MigrateTo({Rec("N1", "https://b/"), Rec("N2", "https://a/")},
            {{"N1", "L"}, {"N2", "L"}});
  controller_.ChangePinScopeForSettings(PinnedTabScope::kSpace, "");
  host_.RunTasks();
  EXPECT_EQ(TagOf(tabs_, 100, 2), "N2");
  EXPECT_EQ(TagOf(tabs_, 100, 3), "N1");
}

// A tab whose record finds no copy is handled as an orphan is
// (PinnedActions::ClearOrphans): its mark goes and it is a normal tab again.
// The core would resolve its old guid to the one copy of its lineage
// (ResolveActivePin's last pass): that greedy answer is not taken for a mark
// the change left unpaired (Mac leaves it unbound, BrowserState.swift:
// 1112-1117).
TEST_F(OpenPinsTest, AnUnpairedTabIsAnOrphan) {
  source_.pins.records = {Rec("G1", "https://a/"), Rec("G2", "https://b/")};
  source_.pins.lineage = {{"G1", "L"}, {"G2", "L"}};
  tabs_.windows[100] = ThreeTabs();
  Retag(tabs_, 100, 2, "G1");
  const ShellId shell = Start();
  MigrateTo({Rec("N", "https://c/")}, {{"N", "L"}});
  source_.pins.resolves = {{"G1", "N"}, {"G2", "N"}};
  tabs_.calls.clear();
  controller_.ChangePinScopeForSettings(PinnedTabScope::kSpace, "");
  host_.RunTasks();
  EXPECT_EQ(tabs_.CountCalls("tag 100 2 N"), 0);
  EXPECT_EQ(TagOf(tabs_, 100, 2), "");
  EXPECT_NE(LastPage(shell, "\"tabs\"").find("\"id\":2,"), std::string::npos);
}

// X -> Y -> X: the guid from before the first change resolves to nothing
// after the second (as measured), so each change rebinds at once.
TEST_F(OpenPinsTest, ATabStaysBoundThroughTwoChanges) {
  source_.pins.records = {Rec("OLD", "https://a/")};
  tabs_.windows[100] = ThreeTabs();
  Retag(tabs_, 100, 2, "OLD");
  const ShellId shell = Start();
  MigrateTo({Rec("N1", "https://a/")}, {{"N1", "OLD"}});
  controller_.ChangePinScopeForSettings(PinnedTabScope::kSpace, "");
  host_.RunTasks();
  MigrateTo({Rec("N2", "https://a/")}, {{"N2", "OLD"}});
  controller_.ChangePinScopeForSettings(PinnedTabScope::kProfile, "");
  host_.RunTasks();
  EXPECT_EQ(TagOf(tabs_, 100, 2), "N2");
  EXPECT_NE(LastPage(shell, "\"pinned\"").find("\"tab\":2"), std::string::npos);
}

// A mark the session or a reopened window brought back from before a change
// is resolved once before it counts as an orphan (a Linux choice; the
// core's ResolveActivePin, Mac PTS:306-356): the tab is the cell's again.
TEST_F(OpenPinsTest, ARestoredOldMarkIsResolvedBeforeItIsAnOrphan) {
  source_.pins.records = {Rec("REC", "https://a/")};
  source_.pins.resolves = {{"STALE", "REC"}};
  tabs_.windows[100] = ThreeTabs();
  Retag(tabs_, 100, 2, "STALE");
  Retag(tabs_, 100, 3, "GONE");  // Resolves to nothing: an orphan.
  const ShellId shell = Start();
  host_.RunTasks();
  EXPECT_EQ(TagOf(tabs_, 100, 2), "REC");
  EXPECT_EQ(TagOf(tabs_, 100, 3), "");
  EXPECT_NE(LastPage(shell, "\"pinned\"").find("\"tab\":2"), std::string::npos);
  const std::string tabs = LastPage(shell, "\"tabs\"");
  EXPECT_EQ(tabs.find("\"id\":2,"), std::string::npos);
  EXPECT_NE(tabs.find("\"id\":3,"), std::string::npos);
}

// A cell's menu that is open across a change acts on the record's copy (Mac
// updatePinnedTab(resolving:), PTS:361-404).
TEST_F(OpenPinsTest, ACellsMenuOpenAcrossAChangeActsOnTheCopy) {
  source_.pins.records = {Rec("OLD", "https://a/")};
  tabs_.windows[100] = ThreeTabs();
  Retag(tabs_, 100, 2, "OLD");
  const ShellId shell = Start();
  PageMessage(shell,
              "{\"v\":1,\"type\":\"pin_menu\",\"guid\":\"OLD\","
              "\"x\":9,\"y\":8}");
  ASSERT_FALSE(LastOpen(shell, "menu").empty());
  MigrateTo({Rec("NEW", "https://a/")}, {{"NEW", "OLD"}});
  source_.pins.resolves = {{"OLD", "NEW"}};
  controller_.ChangePinScopeForSettings(PinnedTabScope::kSpace, "");
  host_.RunTasks();
  source_.pins.calls.clear();
  Choose(shell, "unpin");
  EXPECT_EQ(source_.pins.calls, std::vector<std::string>{"remove NEW"});
  EXPECT_TRUE(source_.pins.records.empty());
}

// The icon picker of a cell is closed by the change (its cell leaves the
// grid, PinnedBookmarksUi::KeepViews): nothing is written to the old record.
TEST_F(OpenPinsTest, TheIconPickerClosesAtAChange) {
  source_.pins.records = {Rec("OLD", "https://a/")};
  const ShellId shell = Start();
  PageMessage(shell,
              "{\"v\":1,\"type\":\"pin_menu\",\"guid\":\"OLD\","
              "\"x\":9,\"y\":8}");
  Choose(shell, "pin_change_icon");
  PageMessage(shell,
              "{\"v\":1,\"type\":\"pin_icon_picker\",\"guid\":"
              "\"OLD\",\"x\":8,\"y\":70,\"width\":36,\"height\":36,"
              "\"view_width\":1000,\"view_height\":700}");
  const std::string open = LastOpen(shell, "icon_picker");
  ASSERT_FALSE(open.empty());
  MigrateTo({Rec("NEW", "https://a/")}, {{"NEW", "OLD"}});
  controller_.ChangePinScopeForSettings(PinnedTabScope::kSpace, "");
  host_.RunTasks();
  EXPECT_EQ(Member(LastPage(shell, "pin_icon_picker_state"), "open"), "false")
      << LastPage(shell, "pin_icon_picker_state");
  source_.pins.calls.clear();
  controller_.OnOverlayMessage(
      shell, ("{\"v\":1,\"type\":\"choose\",\"id\":" + IdOf(open) +
              ",\"item\":\"phi:phi-icon-mail\"}")
                 .c_str());
  host_.RunTasks();
  EXPECT_EQ(source_.pins.calls, std::vector<std::string>{});
}

// A live pinned split of three (tabs 2, 4 and 5; Mac rebindPinIdentifiers,
// BrowserState+PinnedTabScope.swift:89-100): each pane is re-marked with the
// copy the store's map of the change names, never with the copy of the
// same pin in another unit of the same pages, and none is left an orphan.
TEST_F(OpenPinsTest, ALiveSplitOfThreeFollowsTheMapsCopies) {
  const auto unit = [](const std::vector<std::string>& guids) {
    std::vector<PinRecord> records;
    for (const std::string& guid : guids) {
      PinRecord record = Rec(guid.c_str(), "https://same/");
      record.unit = guids;
      record.layout = "horizontal";
      records.push_back(record);
    }
    return records;
  };
  source_.pins.records = unit({"A", "B", "C"});
  TabsSnapshot snapshot = ThreeTabs();
  for (int32_t id = 4; id <= 5; ++id) {
    TabItem tab;
    tab.id = id;
    tab.url = "https://same/";
    snapshot.items.push_back(tab);
  }
  TabSplit split;
  split.id = "s1";
  const std::vector<std::pair<int32_t, const char*>> panes{
      {2, "A"}, {4, "B"}, {5, "C"}};
  for (const auto& [id, guid] : panes) {
    for (TabItem& tab : snapshot.items) {
      if (tab.id == id) {
        tab.split_id = "s1";
        tab.tag = guid;
        tab.url = "https://same/";
      }
    }
    split.tabs.push_back(id);
  }
  snapshot.splits = {split};
  tabs_.windows[100] = snapshot;
  const ShellId shell = Start();
  // After the change the owner lists another unit of the same pins first
  // (its copies carry the same lineages), then the unit's own copies.
  std::vector<PinRecord> next = unit({"X", "Y", "Z"});
  for (const PinRecord& record : unit({"NA", "NB", "NC"})) {
    next.push_back(record);
  }
  MigrateTo(next, {{"A", "A"},
                   {"B", "B"},
                   {"C", "C"},
                   {"X", "A"},
                   {"Y", "B"},
                   {"Z", "C"},
                   {"NA", "A"},
                   {"NB", "B"},
                   {"NC", "C"}});
  source_.pins.keeps_id_changes = true;
  source_.pins.id_changes["Default|default-space"] = {
      {"A", "NA"}, {"B", "NB"}, {"C", "NC"}};
  tabs_.calls.clear();
  ASSERT_EQ(controller_.ChangePinScopeForSettings(PinnedTabScope::kProfile, ""),
            PinScopeChange::kChanged);
  host_.RunTasks();
  EXPECT_EQ(TagOf(tabs_, 100, 2), "NA");
  EXPECT_EQ(TagOf(tabs_, 100, 4), "NB");
  EXPECT_EQ(TagOf(tabs_, 100, 5), "NC");
  for (const char* verb : {"inplace", "open", "close", "unkeep"}) {
    EXPECT_EQ(tabs_.CountCalls(verb), 0) << verb;
  }
  const std::string pinned = LastPage(shell, "\"pinned\"");
  for (const char* tab : {"\"tab\":2", "\"tab\":4", "\"tab\":5"}) {
    EXPECT_NE(pinned.find(tab), std::string::npos) << tab << pinned;
  }
}

// A change the store held back or did not write re-marks nothing, also with
// a map kept from an earlier change.
TEST_F(OpenPinsTest, AChangeNotWrittenReMarksNothing) {
  source_.pins.records = {Rec("OLD", "https://a/")};
  tabs_.windows[100] = ThreeTabs();
  Retag(tabs_, 100, 2, "OLD");
  Start();
  source_.pins.keeps_id_changes = true;
  source_.pins.id_changes["Default|default-space"] = {{"OLD", "NEW"}};
  for (const PinScopeChange result :
       {PinScopeChange::kBlocked, PinScopeChange::kFailed}) {
    source_.pins.change_result = result;
    tabs_.calls.clear();
    EXPECT_EQ(controller_.ChangePinScopeForSettings(PinnedTabScope::kApp, ""),
              result);
    host_.RunTasks();
    EXPECT_EQ(tabs_.CountCalls("tag"), 0);
    EXPECT_EQ(TagOf(tabs_, 100, 2), "OLD");
  }
}

// A partly open pinned split of three (B closed, tabs 2 and 4 open): the
// open panes are re-marked with their copies by the map, the closed pane
// stays closed (no tab is opened) and its record is the unit's copy.
TEST_F(OpenPinsTest, APartlyOpenSplitOfThreeKeepsItsClosedPaneClosed) {
  const auto unit = [](const std::vector<std::string>& guids) {
    std::vector<PinRecord> records;
    for (const std::string& guid : guids) {
      PinRecord record = Rec(guid.c_str(), "https://same/");
      record.unit = guids;
      record.layout = "vertical";
      records.push_back(record);
    }
    return records;
  };
  source_.pins.records = unit({"A", "B", "C"});
  TabsSnapshot snapshot = ThreeTabs();
  TabItem fourth;
  fourth.id = 4;
  fourth.url = "https://same/";
  snapshot.items.push_back(fourth);
  TabSplit split;
  split.id = "s1";
  for (const auto& [id, guid] :
       std::vector<std::pair<int32_t, const char*>>{{2, "A"}, {4, "C"}}) {
    for (TabItem& tab : snapshot.items) {
      if (tab.id == id) {
        tab.split_id = "s1";
        tab.tag = guid;
        tab.url = "https://same/";
      }
    }
    split.tabs.push_back(id);
  }
  snapshot.splits = {split};
  tabs_.windows[100] = snapshot;
  const ShellId shell = Start();
  std::vector<PinRecord> next = unit({"X", "Y", "Z"});
  for (const PinRecord& record : unit({"NA", "NB", "NC"})) {
    next.push_back(record);
  }
  MigrateTo(next, {{"X", "A"},
                   {"Y", "B"},
                   {"Z", "C"},
                   {"NA", "A"},
                   {"NB", "B"},
                   {"NC", "C"}});
  source_.pins.keeps_id_changes = true;
  source_.pins.id_changes["Default|default-space"] = {
      {"A", "NA"}, {"B", "NB"}, {"C", "NC"}};
  tabs_.calls.clear();
  ASSERT_EQ(controller_.ChangePinScopeForSettings(PinnedTabScope::kProfile, ""),
            PinScopeChange::kChanged);
  host_.RunTasks();
  EXPECT_EQ(TagOf(tabs_, 100, 2), "NA");
  EXPECT_EQ(TagOf(tabs_, 100, 4), "NC");
  for (const char* verb : {"inplace", "open", "close", "unkeep"}) {
    EXPECT_EQ(tabs_.CountCalls(verb), 0) << verb;
  }
  const std::string pinned = LastPage(shell, "\"pinned\"");
  EXPECT_NE(pinned.find("\"guid\":\"NB\""), std::string::npos) << pinned;
}

}  // namespace
}  // namespace phi_client
