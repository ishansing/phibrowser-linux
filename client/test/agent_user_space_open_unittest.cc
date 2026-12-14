// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/agent_user_space_open.h"

#include <cstdint>
#include <functional>
#include <list>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "client/agent_spaces_ui.h"
#include "client/agent_user_space.h"
#include "client/agent_verbs.h"
#include "client/test/fake_access.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

constexpr char kOpenTab[] = "agentSpace.spaces.openTab";
constexpr char kActivate[] = "agentSpace.spaces.activate";

// The Phi windows: Spaces of each kind, their Browsers, and the opens and
// switches asked for. An open is answered when the test says so.
class FakeWindows : public UserSpaceWindows {
 public:
  SpaceKind KindOfSpace(const std::string& space_id) const override {
    const auto it = kinds.find(space_id);
    return it == kinds.end() ? SpaceKind::kUnknown : it->second;
  }
  int64_t UserSpaceBrowser(const std::string& space_id,
                           std::optional<int64_t> window) const override {
    const auto it = browsers.find(space_id);
    if (it == browsers.end()) {
      return 0;
    }
    if (window) {
      for (const int64_t browser : it->second) {
        if (browser == *window) {
          return browser;
        }
      }
      return 0;
    }
    return it->second.empty() ? 0 : it->second.front();
  }
  void OpenUserSpaceBrowser(const std::string& space_id,
                            bool activate,
                            Opened done) override {
    opens.emplace_back(space_id, activate);
    pending.push_back(std::move(done));
  }
  bool HasUserWindow() const override { return has_user_window; }
  void ActivateUserSpace(const std::string& space_id) override {
    activated.push_back(space_id);
    if (on_activate) {
      on_activate();
    }
  }

  // Answers the oldest open.
  void Answer(int64_t browser, bool fresh) {
    if (pending.empty()) {
      ADD_FAILURE() << "no open to answer";
      return;
    }
    Opened done = std::move(pending.front());
    pending.erase(pending.begin());
    done(browser, fresh);
  }

  std::map<std::string, SpaceKind> kinds;
  std::map<std::string, std::vector<int64_t>> browsers;
  std::vector<std::pair<std::string, bool>> opens;
  std::vector<Opened> pending;
  bool has_user_window = true;
  std::vector<std::string> activated;
  std::function<void()> on_activate;
};

// The framework and the switch: every call in order, as text, with the drive
// context each tab call was made under.
class FakeTabs : public UserSpaceTabs {
 public:
  std::optional<AgentErrorCode> UserSpaceRefusal() override {
    calls.push_back("refusal?");
    if (switch_on) {
      return std::nullopt;
    }
    return AgentErrorCode::kUserSpaceOperationsDisabled;
  }
  void SetAgentDriveContext(const std::string& tag) override {
    context = tag;
    calls.push_back("context " + tag);
  }
  void OpenTabBypassingRouting(int64_t browser,
                               const std::string& url) override {
    calls.push_back("open " + std::to_string(browser) + " " + url + " under [" +
                    context + "]");
  }
  int32_t ActiveTab(int64_t browser) override {
    calls.push_back("active? " + std::to_string(browser));
    return active_tab;
  }
  bool ActivateTab(int64_t browser, int32_t tab) override {
    calls.push_back("activate " + std::to_string(browser) + " " +
                    std::to_string(tab) + " under [" + context + "]");
    return activate_succeeds;
  }

  bool switch_on = true;
  int32_t active_tab = 7;
  bool activate_succeeds = true;
  std::string context;
  std::vector<std::string> calls;
};

struct Answer {
  bool came = false;
  int count = 0;
  AgentVerbResult result;
};

class AgentUserSpaceOpenTest : public testing::Test {
 protected:
  AgentUserSpaceOpenTest() {
    windows_.kinds = {{"work", UserSpaceWindows::SpaceKind::kUser},
                      {"home", UserSpaceWindows::SpaceKind::kUser},
                      {"agent-1", UserSpaceWindows::SpaceKind::kAgent},
                      {"incognito-1", UserSpaceWindows::SpaceKind::kIncognito}};
    windows_.browsers = {{"work", {11, 12}}};
    open_.set_tabs(&tabs_);
    principal_.capability_id = "cap";
    principal_.connection = 4;
  }

  Answer& Run(const std::string& type, const std::string& payload) {
    answers_.emplace_back();
    Answer* answer = &answers_.back();
    open_.Run(principal_, type, payload,
              [answer](const AgentVerbResult& result) {
                answer->came = true;
                ++answer->count;
                answer->result = result;
              });
    return *answer;
  }

  FakeWindows windows_;
  FakeTabs tabs_;
  AgentUserSpaceOpen open_{windows_};
  AgentPrincipal principal_;
  std::list<Answer> answers_;
};

// Mac registers the verbs behind the gate (ExtensionMessageRouter.swift:
// 65-80; MM:40-48): the switch first, before the payload is read.
TEST_F(AgentUserSpaceOpenTest, TheSwitchOffRefusesBeforeThePayload) {
  tabs_.switch_on = false;
  for (const char* type : {kOpenTab, kActivate}) {
    for (const char* payload : {"not json", R"({"spaceId":"work","url":"x"})",
                                R"({"spaceId":"work"})"}) {
      const Answer& answer = Run(type, payload);
      ASSERT_TRUE(answer.came) << type << " " << payload;
      EXPECT_FALSE(answer.result.ok);
      EXPECT_EQ(AgentErrorCode::kUserSpaceOperationsDisabled,
                answer.result.code)
          << type << " " << payload;
    }
  }
  EXPECT_TRUE(windows_.opens.empty());
  EXPECT_TRUE(windows_.activated.empty());
  for (const std::string& call : tabs_.calls) {
    EXPECT_EQ("refusal?", call);
  }
}

// Handles exactly the two verbs (the rest of agentSpace.spaces.* is handled
// elsewhere).
TEST_F(AgentUserSpaceOpenTest, HandlesTheTwoVerbs) {
  EXPECT_TRUE(AgentUserSpaceOpen::Handles(kOpenTab));
  EXPECT_TRUE(AgentUserSpaceOpen::Handles(kActivate));
  EXPECT_FALSE(AgentUserSpaceOpen::Handles("agentSpace.spaces.list"));
  EXPECT_FALSE(AgentUserSpaceOpen::Handles("agentSpace.openTab"));
}

// Mac :366-367: spaceId and a non-empty url, both strings, in an object.
TEST_F(AgentUserSpaceOpenTest, OpenTabNeedsASpaceAndAUrl) {
  for (const char* payload :
       {"not json", "[]", R"({"url":"http://a/"})", R"({"spaceId":"work"})",
        R"({"spaceId":"work","url":""})", R"({"spaceId":7,"url":"http://a/"})",
        R"({"spaceId":"work","url":5})"}) {
    const Answer& answer = Run(kOpenTab, payload);
    ASSERT_TRUE(answer.came) << payload;
    EXPECT_FALSE(answer.result.ok) << payload;
    EXPECT_EQ(AgentErrorCode::kInvalidPayload, answer.result.code) << payload;
  }
  EXPECT_TRUE(windows_.opens.empty());
  EXPECT_EQ(std::vector<std::string>(7, "refusal?"), tabs_.calls);
}

// Mac :368: the tab opens selected in
// the Space's Browser, without URL routing (Mac createNewTab bypasses it,
// :419-423), under the connection's drive context, cleared after:
// the framework reports the new tab as driven inside the open (FA:1796-1806).
TEST_F(AgentUserSpaceOpenTest, OpenTabOpensASelectedTabUnderTheDriveContext) {
  const Answer& answer =
      Run(kOpenTab, R"({"spaceId":"work","url":"http://127.0.0.1/a"})");
  ASSERT_TRUE(answer.came);
  EXPECT_TRUE(answer.result.ok);
  EXPECT_EQ(R"({"windowId":11})", answer.result.fields_json);
  const std::string tag = AgentDriveTag(principal_);
  EXPECT_EQ((std::vector<std::string>{
                "refusal?", "context " + tag,
                "open 11 http://127.0.0.1/a under [" + tag + "]", "context "}),
            tabs_.calls);
  EXPECT_TRUE(windows_.opens.empty());
}

// The same with activate stated true; a value that is no bool counts as
// absent (Mac `as? Bool ?? true`).
TEST_F(AgentUserSpaceOpenTest, OpenTabTakesActivateTrueAndIgnoresANonBool) {
  for (const char* payload :
       {R"({"spaceId":"work","url":"http://a/","activate":true})",
        R"({"spaceId":"work","url":"http://a/","activate":"no"})"}) {
    tabs_.calls.clear();
    const Answer& answer = Run(kOpenTab, payload);
    EXPECT_TRUE(answer.result.ok) << payload;
    for (const std::string& call : tabs_.calls) {
      EXPECT_EQ(std::string::npos, call.find("active")) << payload;
    }
  }
}

// activate:false (Mac createNewTab focusAfterCreate:false): the framework
// opens only foreground tabs, so the tab the user had is selected again
// right after, outside the drive context: it is the user's own tab, not one
// the agent drives (Windows phi_verbs_spaces.cc:463-470 does it inside).
TEST_F(AgentUserSpaceOpenTest, OpenTabWithActivateFalseKeepsTheUsersTab) {
  const Answer& answer =
      Run(kOpenTab, R"({"spaceId":"work","url":"http://a/","activate":false})");
  EXPECT_TRUE(answer.result.ok);
  EXPECT_EQ(R"({"windowId":11})", answer.result.fields_json);
  const std::string tag = AgentDriveTag(principal_);
  EXPECT_EQ(
      (std::vector<std::string>{"refusal?", "active? 11", "context " + tag,
                                "open 11 http://a/ under [" + tag + "]",
                                "context ", "activate 11 7 under []"}),
      tabs_.calls);
}

// A Browser with no active tab (an emptied strip) has nothing to give back.
TEST_F(AgentUserSpaceOpenTest, OpenTabWithActivateFalseAndNoActiveTab) {
  tabs_.active_tab = -1;
  const Answer& answer =
      Run(kOpenTab, R"({"spaceId":"work","url":"http://a/","activate":false})");
  EXPECT_TRUE(answer.result.ok);
  for (const std::string& call : tabs_.calls) {
    EXPECT_NE(0u, call.rfind("activate ", 0)) << call;
  }
}

// The selection cannot be given back (the framework refused it, a tab gone
// meanwhile): the tab is open and the answer says so, as Windows answers
// whatever ActivateTabById returned (phi_verbs_spaces.cc:467-473).
TEST_F(AgentUserSpaceOpenTest, OpenTabAnswersEvenWhenTheSelectionStays) {
  tabs_.activate_succeeds = false;
  const Answer& answer =
      Run(kOpenTab, R"({"spaceId":"work","url":"http://a/","activate":false})");
  EXPECT_TRUE(answer.result.ok);
  EXPECT_EQ(R"({"windowId":11})", answer.result.fields_json);
  EXPECT_EQ("", tabs_.context);
}

// Mac :361-362, :377, spaceWindow :895-898: a windowId names one Browser of
// the Space; another, or one when the Space has none, is window_not_open and
// no Browser is opened for it.
TEST_F(AgentUserSpaceOpenTest, OpenTabWithAWindowIdUsesThatBrowserOnly) {
  const Answer& second =
      Run(kOpenTab, R"({"spaceId":"work","url":"http://a/","windowId":12})");
  EXPECT_TRUE(second.result.ok);
  EXPECT_EQ(R"({"windowId":12})", second.result.fields_json);
  for (const char* payload :
       {R"({"spaceId":"work","url":"http://a/","windowId":99})",
        R"({"spaceId":"home","url":"http://a/","windowId":11})",
        R"({"spaceId":"agent-1","url":"http://a/","windowId":11})",
        R"({"spaceId":"nowhere","url":"http://a/","windowId":11})"}) {
    const Answer& answer = Run(kOpenTab, payload);
    ASSERT_TRUE(answer.came) << payload;
    EXPECT_EQ(AgentErrorCode::kWindowNotOpen, answer.result.code) << payload;
  }
  EXPECT_TRUE(windows_.opens.empty());
}

// Mac :378-382: no Browser, and the Space is unknown, an agent Space or an
// Incognito Space: unknown_space (not in the closed table, so
// invalid_payload with the reason). An agent Space's Browser is never used
// (spaceWindow refuses it, :891).
TEST_F(AgentUserSpaceOpenTest, OpenTabRefusesSpacesThatAreNotTheUsers) {
  windows_.browsers["agent-1"] = {50};
  windows_.browsers["incognito-1"] = {51};
  for (const char* space : {"nowhere", "agent-1", "incognito-1"}) {
    const Answer& answer = Run(kOpenTab, std::string(R"({"spaceId":")") +
                                             space + R"(","url":"http://a/"})");
    ASSERT_TRUE(answer.came) << space;
    EXPECT_EQ(AgentErrorCode::kInvalidPayload, answer.result.code) << space;
    EXPECT_EQ("unknown_space", answer.result.reason) << space;
  }
  EXPECT_TRUE(windows_.opens.empty());
  EXPECT_EQ(std::vector<std::string>(3, "refusal?"), tabs_.calls);
}

// Mac :383-399: a user Space with no Browser gets one first; the answer
// waits for it, then the tab opens there under the drive context and the
// answer carries windowOpened.
TEST_F(AgentUserSpaceOpenTest, OpenTabInASpaceWithNoBrowserOpensOneFirst) {
  const Answer& answer =
      Run(kOpenTab, R"({"spaceId":"home","url":"http://a/"})");
  EXPECT_FALSE(answer.came);
  ASSERT_EQ(1u, windows_.opens.size());
  EXPECT_EQ("home", windows_.opens[0].first);
  EXPECT_TRUE(windows_.opens[0].second);  // Mac's default.
  EXPECT_EQ(std::vector<std::string>{"refusal?"}, tabs_.calls);
  windows_.Answer(30, /*fresh=*/true);
  ASSERT_TRUE(answer.came);
  EXPECT_EQ(1, answer.count);
  EXPECT_TRUE(answer.result.ok);
  EXPECT_EQ(R"({"windowId":30,"windowOpened":true})",
            answer.result.fields_json);
  const std::string tag = AgentDriveTag(principal_);
  EXPECT_EQ((std::vector<std::string>{"refusal?", "context " + tag,
                                      "open 30 http://a/ under [" + tag + "]",
                                      "context "}),
            tabs_.calls);
}

// A parked window rebuilt for it holds the user's tabs: windowOpened false
// (Mac SpaceManager.swift:6133).
TEST_F(AgentUserSpaceOpenTest, OpenTabSaysWhenTheBrowserWasNotMadeFresh) {
  const Answer& answer =
      Run(kOpenTab, R"({"spaceId":"home","url":"http://a/"})");
  windows_.Answer(30, /*fresh=*/false);
  EXPECT_EQ(R"({"windowId":30,"windowOpened":false})",
            answer.result.fields_json);
}

// activate:false asks for the Browser unshown, and keeps the selection in
// it (its seed tab).
TEST_F(AgentUserSpaceOpenTest, OpenTabWithActivateFalseAsksForAnUnshownOne) {
  const Answer& answer =
      Run(kOpenTab, R"({"spaceId":"home","url":"http://a/","activate":false})");
  ASSERT_EQ(1u, windows_.opens.size());
  EXPECT_FALSE(windows_.opens[0].second);
  windows_.Answer(30, /*fresh=*/true);
  EXPECT_TRUE(answer.result.ok);
  EXPECT_EQ("activate 30 7 under []", tabs_.calls.back());
}

// Mac :390 (and :355-360): a New Tab asked of a windowless Space is the
// seed tab of the window that opens; no second one, so nothing is driven.
TEST_F(AgentUserSpaceOpenTest, OpenTabForANewTabUsesTheSeedTab) {
  for (const char* url : {"chrome://newtab/", "phi://newtab"}) {
    tabs_.calls.clear();
    const Answer& answer = Run(
        kOpenTab, std::string(R"({"spaceId":"home","url":")") + url + R"("})");
    windows_.Answer(30, /*fresh=*/true);
    EXPECT_EQ(R"({"windowId":30,"windowOpened":true})",
              answer.result.fields_json);
    EXPECT_EQ(std::vector<std::string>{"refusal?"}, tabs_.calls) << url;
  }
}

// Mac :384-388: no Browser came: create_failed, nothing opened, no context.
TEST_F(AgentUserSpaceOpenTest, OpenTabFailsWhenNoBrowserCame) {
  const Answer& answer =
      Run(kOpenTab, R"({"spaceId":"home","url":"http://a/"})");
  windows_.Answer(0, false);
  ASSERT_TRUE(answer.came);
  EXPECT_EQ(AgentErrorCode::kCreateFailed, answer.result.code);
  EXPECT_EQ(std::vector<std::string>{"refusal?"}, tabs_.calls);
}

// The framework side went while the Browser was coming: refused as with the
// switch off, not answered as opened.
TEST_F(AgentUserSpaceOpenTest, OpenTabRefusesWhenTheFrameworkSideWent) {
  const Answer& answer =
      Run(kOpenTab, R"({"spaceId":"home","url":"http://a/"})");
  open_.set_tabs(nullptr);
  windows_.Answer(4, true);
  ASSERT_TRUE(answer.came);
  EXPECT_EQ(AgentErrorCode::kUserSpaceOperationsDisabled, answer.result.code);
}

// A number of the connection, never empty, one per connection.
TEST_F(AgentUserSpaceOpenTest, TheDriveTagIsTheConnections) {
  AgentPrincipal other = principal_;
  other.connection = 5;
  EXPECT_FALSE(AgentDriveTag(principal_).empty());
  EXPECT_NE(AgentDriveTag(principal_), AgentDriveTag(other));
  EXPECT_EQ(AgentDriveTag(principal_), AgentDriveTag(principal_));
}

// Mac :437-452: spaceId a string; unknown -> unknown_space, an
// agent Space -> agent_space, an Incognito Space -> unknown_space too; both
// outside the closed table.
TEST_F(AgentUserSpaceOpenTest, ActivateRefusesWhatIsNotAUserSpace) {
  for (const char* payload : {"not json", R"({})", R"({"spaceId":3})"}) {
    const Answer& answer = Run(kActivate, payload);
    EXPECT_EQ(AgentErrorCode::kInvalidPayload, answer.result.code) << payload;
    EXPECT_EQ("", answer.result.reason) << payload;
  }
  const std::pair<const char*, const char*> refused[] = {
      {"nowhere", "unknown_space"},
      {"agent-1", "agent_space"},
      {"incognito-1", "unknown_space"}};
  for (const auto& [space, reason] : refused) {
    const Answer& answer =
        Run(kActivate, std::string(R"({"spaceId":")") + space + "\"}");
    EXPECT_EQ(AgentErrorCode::kInvalidPayload, answer.result.code) << space;
    EXPECT_EQ(reason, answer.result.reason) << space;
  }
  EXPECT_TRUE(windows_.activated.empty());
}

// Mac :446-448: no user window at all: nothing to switch.
TEST_F(AgentUserSpaceOpenTest, ActivateWithNoUserWindowSaysSo) {
  windows_.has_user_window = false;
  const Answer& answer = Run(kActivate, R"({"spaceId":"home"})");
  EXPECT_EQ(AgentErrorCode::kInvalidPayload, answer.result.code);
  EXPECT_EQ("no_focused_window", answer.result.reason);
  EXPECT_TRUE(windows_.activated.empty());
}

// Mac :449-450: the window used last switches to the Space; ok. Windows sets
// the drive context around it (kVerbMutates, phi_verb_registry.cc:1559-1560;
// phi_control_dispatcher.cc:1042-1050), and so does this.
TEST_F(AgentUserSpaceOpenTest, ActivateSwitchesUnderTheDriveContext) {
  std::string context_during;
  windows_.on_activate = [this, &context_during] {
    context_during = tabs_.context;
  };
  const Answer& answer = Run(kActivate, R"({"spaceId":"home"})");
  EXPECT_TRUE(answer.result.ok);
  EXPECT_EQ("{}", answer.result.fields_json);
  EXPECT_EQ(std::vector<std::string>{"home"}, windows_.activated);
  EXPECT_EQ(AgentDriveTag(principal_), context_during);
  EXPECT_EQ("", tabs_.context);
}

// No framework side (none given yet): refused as with the switch off.
TEST_F(AgentUserSpaceOpenTest, WithoutTheFrameworkSideEverythingIsRefused) {
  open_.set_tabs(nullptr);
  EXPECT_EQ(
      AgentErrorCode::kUserSpaceOperationsDisabled,
      Run(kOpenTab, R"({"spaceId":"work","url":"http://a/"})").result.code);
  EXPECT_EQ(AgentErrorCode::kUserSpaceOperationsDisabled,
            Run(kActivate, R"({"spaceId":"home"})").result.code);
}

// The registry rows: answered on the UI thread, callable by every admitted
// connection (the switch is the gate).
TEST(AgentUserSpaceOpenRowsTest, TheTwoVerbsAreUiRows) {
  AgentPrincipal admitted;
  admitted.capabilities = kAgentSpaceCapability;
  for (const char* type : {kOpenTab, kActivate}) {
    const AgentVerbSpec* spec = FindAgentVerb(type, R"({"spaceId":"s"})");
    ASSERT_NE(nullptr, spec) << type;
    EXPECT_EQ(nullptr, spec->handler) << type;
    EXPECT_TRUE(MayCallAgentVerb(*spec, admitted)) << type;
  }
}

// The framework side reads the switch at each request and
// does nothing without a framework.
TEST(AgentUserSpaceOpenRowsTest, TheFrameworksSideReadsTheSwitch) {
  FrameworkAgentBrowsers browsers;
  UserSpaceTabs& tabs = browsers;
  EXPECT_EQ(AgentErrorCode::kUserSpaceOperationsDisabled,
            tabs.UserSpaceRefusal());
  FakePreferences preferences;
  browsers.set_preferences(&preferences);
  EXPECT_EQ(AgentErrorCode::kUserSpaceOperationsDisabled,
            tabs.UserSpaceRefusal());
  preferences.SetSetting(kAgentUserSpaceOperationsEnabled, true);
  EXPECT_EQ(std::nullopt, tabs.UserSpaceRefusal());
  EXPECT_EQ(-1, tabs.ActiveTab(11));
  EXPECT_FALSE(tabs.ActivateTab(11, 7));
}

}  // namespace
}  // namespace phi_client
