// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The agent's reads of the user's Spaces over a fake of the windows: the switch
// first, the exclusions, each field and each error as Mac answers them
// (AgentSpaceRouter+Management.swift:55-87, :300-342, :454-484, :881-911).

#include "client/agent_user_space_verbs.h"

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "client/agent_user_space.h"
#include "client/agent_verbs.h"
#include "client/space_model.h"
#include "client/test/fake_access.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

SpaceInfo Space(const char* id, const char* name) {
  SpaceInfo space;
  space.id = id;
  space.name = name;
  space.color = "#112233";
  space.icon = "phi:phi-icon-star";
  space.profile_id = "Default";
  return space;
}

AgentUserTab Tab(int32_t id,
                 const char* url,
                 bool active = false,
                 AgentTabKind kind = AgentTabKind::kNormal) {
  AgentUserTab tab;
  tab.id = id;
  tab.url = url;
  tab.title = std::string("T") + std::to_string(id);
  tab.active = active;
  tab.kind = kind;
  return tab;
}

class FakeUserSpaces : public AgentUserSpaces {
 public:
  std::vector<SpaceInfo> Spaces() const override { return spaces; }
  std::string DefaultSpaceId() const override { return default_space; }
  std::string ActiveSpaceId() const override { return active; }
  std::vector<AgentUserSpaceWindow> Windows() const override { return windows; }
  std::optional<std::vector<AgentUserTab>> Tabs(int64_t window) override {
    ++tab_reads;
    const auto it = tabs.find(window);
    if (it == tabs.end()) {
      return std::nullopt;
    }
    return it->second;
  }

  std::vector<SpaceInfo> spaces;
  std::string default_space;
  std::string active;
  std::vector<AgentUserSpaceWindow> windows;
  std::map<int64_t, std::vector<AgentUserTab>> tabs;
  int tab_reads = 0;
};

class AgentUserSpaceVerbsTest : public testing::Test {
 protected:
  AgentUserSpaceVerbsTest() {
    preferences_.SetSetting(kAgentUserSpaceOperationsEnabled, true);
    SpaceInfo themed = Space("s2", "Work");
    themed.theme = "mint";
    themed.profile_id = "Profile 1";
    SpaceInfo agent = Space("agentspace-1", "R1");
    spaces_.spaces = {Space("default-space", "Home"), themed,
                      Space("s3", "Idle"),
                      Space("space.incognito.1", "Incognito"), agent};
    spaces_.default_space = "default-space";
    spaces_.active = "s2";
    // s2 shows in two windows, the one used last first; the Incognito
    // Space has a Browser too.
    spaces_.windows = {{101, "s2"},
                       {100, "default-space"},
                       {102, "s2"},
                       {103, "space.incognito.1"}};
    spaces_.tabs[101] = {
        Tab(7, "http://127.0.0.1/pin", false, AgentTabKind::kPinned),
        Tab(8, "http://127.0.0.1/a", true),
        Tab(9, "http://127.0.0.1/mark", false, AgentTabKind::kBookmark)};
    spaces_.tabs[102] = {Tab(20, "http://127.0.0.1/other", true)};
    spaces_.tabs[100] = {Tab(1, "http://127.0.0.1/home", true)};
    spaces_.tabs[103] = {Tab(30, "http://127.0.0.1/secret", true)};
  }

  AgentVerbResult Run(const char* verb, const char* payload = "{}") {
    return RunAgentUserSpaceReadVerb(std::string("agentSpace.spaces.") + verb,
                                     payload, &preferences_, &spaces_);
  }

  FakePreferences preferences_;
  FakeUserSpaces spaces_;
};

TEST_F(AgentUserSpaceVerbsTest, TheThreeVerbsAreTheReads) {
  EXPECT_TRUE(IsAgentUserSpaceReadVerb("agentSpace.spaces.list"));
  EXPECT_TRUE(IsAgentUserSpaceReadVerb("agentSpace.spaces.focus"));
  EXPECT_TRUE(IsAgentUserSpaceReadVerb("agentSpace.spaces.listTabs"));
  EXPECT_FALSE(IsAgentUserSpaceReadVerb("agentSpace.spaces.openTab"));
  EXPECT_FALSE(IsAgentUserSpaceReadVerb("agentSpace.list"));
}

// Mac registerUserSpaceManaged, ExtensionMessageRouter.swift:65-80:
// the switch is asked before anything, a broken payload included, and
// nothing of the windows is read.
TEST_F(AgentUserSpaceVerbsTest, TheSwitchOffRefusesBeforeThePayload) {
  preferences_.SetSetting(kAgentUserSpaceOperationsEnabled, false);
  for (const char* verb : {"list", "focus", "listTabs"}) {
    for (const char* payload : {"{}", "not json", R"({"spaceId":"s2"})"}) {
      const AgentVerbResult result = Run(verb, payload);
      EXPECT_FALSE(result.ok) << verb << " " << payload;
      EXPECT_EQ(result.code, AgentErrorCode::kUserSpaceOperationsDisabled)
          << verb << " " << payload;
    }
    EXPECT_EQ(
        RunAgentUserSpaceReadVerb(std::string("agentSpace.spaces.") + verb,
                                  "{}", nullptr, nullptr)
            .code,
        AgentErrorCode::kUserSpaceOperationsDisabled);
  }
  EXPECT_EQ(spaces_.tab_reads, 0);
}

// The switch is read at each request.
TEST_F(AgentUserSpaceVerbsTest, TheSwitchIsReadAtEachRequest) {
  EXPECT_TRUE(Run("list").ok);
  preferences_.SetSetting(kAgentUserSpaceOperationsEnabled, false);
  EXPECT_FALSE(Run("list").ok);
  preferences_.SetSetting(kAgentUserSpaceOperationsEnabled, true);
  EXPECT_TRUE(Run("list").ok);
}

// Mac :59-87: one row per user Space with Mac's fields, the
// Incognito and agent Spaces left out whole; windowIds the Space's
// Browsers.
TEST_F(AgentUserSpaceVerbsTest, TheListHasTheUsersSpacesWithMacsFields) {
  const AgentVerbResult result = Run("list");
  ASSERT_TRUE(result.ok);
  EXPECT_EQ(result.fields_json,
            R"({"spaces":[)"
            R"({"colorHex":"#112233","iconName":"phi:phi-icon-star",)"
            R"("isActive":false,"isDefault":true,"name":"Home",)"
            R"("profileId":"Default","sortOrder":0,"spaceId":"default-space",)"
            R"("themeId":"pure","windowIds":[100]},)"
            R"({"colorHex":"#112233","iconName":"phi:phi-icon-star",)"
            R"("isActive":true,"isDefault":false,"name":"Work",)"
            R"("profileId":"Profile 1","sortOrder":1,"spaceId":"s2",)"
            R"("themeId":"mint","windowIds":[101,102]},)"
            R"({"colorHex":"#112233","iconName":"phi:phi-icon-star",)"
            R"("isActive":false,"isDefault":false,"name":"Idle",)"
            R"("profileId":"Default","sortOrder":2,"spaceId":"s3",)"
            R"("themeId":"pure","windowIds":[]}]})");
  EXPECT_EQ(spaces_.tab_reads, 0);
}

// Mac :462-482: the Space in front, its window and the active
// tab.
TEST_F(AgentUserSpaceVerbsTest, FocusNamesTheSpaceInFrontAndItsActiveTab) {
  const AgentVerbResult result = Run("focus");
  ASSERT_TRUE(result.ok);
  EXPECT_EQ(result.fields_json,
            R"({"isAgentSpace":false,"isIncognito":false,"spaceId":"s2",)"
            R"("spaceName":"Work","tab":{"tabId":8,)"
            R"("title":"T8","url":"http://127.0.0.1/a"},"windowId":101})");
}

// Mac :475: the tab is the active one of the normal tabs only.
TEST_F(AgentUserSpaceVerbsTest, FocusGivesNoTabWhenThePinnedTabIsActive) {
  spaces_.tabs[101][0].active = true;
  spaces_.tabs[101][1].active = false;
  const AgentVerbResult result = Run("focus");
  ASSERT_TRUE(result.ok);
  EXPECT_EQ(result.fields_json,
            R"({"isAgentSpace":false,"isIncognito":false,"spaceId":"s2",)"
            R"("spaceName":"Work","windowId":101})");
}

// Mac :473-474 with spaceWindow :891: an agent Space in front is flagged and
// none of its windows or tabs is given.
TEST_F(AgentUserSpaceVerbsTest, FocusFlagsAnAgentSpaceAndGivesNoTab) {
  spaces_.active = "agentspace-1";
  spaces_.windows.push_back({300, "agentspace-1"});
  spaces_.tabs[300] = {Tab(41, "http://127.0.0.1/agent", true)};
  const AgentVerbResult result = Run("focus");
  ASSERT_TRUE(result.ok);
  EXPECT_EQ(result.fields_json,
            R"({"isAgentSpace":true,"isIncognito":false,)"
            R"("spaceId":"agentspace-1","spaceName":"R1"})");
  EXPECT_EQ(spaces_.tab_reads, 0);
}

// Mac :471-476: an Incognito Space in front gives its id, name and flag
// only.
TEST_F(AgentUserSpaceVerbsTest, FocusFlagsAnIncognitoSpaceAndGivesNoTab) {
  spaces_.active = "space.incognito.1";
  const AgentVerbResult result = Run("focus");
  ASSERT_TRUE(result.ok);
  EXPECT_EQ(result.fields_json,
            R"({"isAgentSpace":false,"isIncognito":true,)"
            R"("spaceId":"space.incognito.1","spaceName":"Incognito"})");
  EXPECT_EQ(spaces_.tab_reads, 0);
}

// Mac :470 (no window of the Space: no windowId, no tab) and :465-467
// (no active Space: no_active_space, not in the closed table).
TEST_F(AgentUserSpaceVerbsTest, FocusWithoutAWindowOrWithoutASpace) {
  spaces_.active = "s3";
  AgentVerbResult result = Run("focus");
  ASSERT_TRUE(result.ok);
  EXPECT_EQ(result.fields_json,
            R"({"isAgentSpace":false,"isIncognito":false,"spaceId":"s3",)"
            R"("spaceName":"Idle"})");
  spaces_.active = "";
  result = Run("focus");
  EXPECT_FALSE(result.ok);
  EXPECT_EQ(result.code, AgentErrorCode::kInvalidPayload);
  EXPECT_EQ(result.reason, "no_active_space");
}

// Mac :470-475: a window whose tabs cannot be read yet still names its
// window; there is no tab.
TEST_F(AgentUserSpaceVerbsTest, FocusOnAWindowNotReadyGivesTheWindowOnly) {
  spaces_.tabs.erase(101);
  const AgentVerbResult result = Run("focus");
  ASSERT_TRUE(result.ok);
  EXPECT_EQ(result.fields_json,
            R"({"isAgentSpace":false,"isIncognito":false,"spaceId":"s2",)"
            R"("spaceName":"Work","windowId":101})");
}

// Mac :314-339: the tabs of the Space's window used last, with
// their kinds, the window and the Space echoed.
TEST_F(AgentUserSpaceVerbsTest, ListTabsGivesTheTabsWithTheirKinds) {
  const AgentVerbResult result = Run("listTabs", R"({"spaceId":"s2"})");
  ASSERT_TRUE(result.ok);
  EXPECT_EQ(result.fields_json,
            R"({"spaceId":"s2","tabs":[)"
            R"({"active":false,"kind":"pinned","tabId":7,"title":"T7",)"
            R"("url":"http://127.0.0.1/pin"},)"
            R"({"active":true,"kind":"normal","tabId":8,"title":"T8",)"
            R"("url":"http://127.0.0.1/a"},)"
            R"({"active":false,"kind":"bookmark","tabId":9,"title":"T9",)"
            R"("url":"http://127.0.0.1/mark"}],"windowId":101})");
}

// Mac :320-328 and spaceWindow :894-897, windowSpace :907-913: a windowId
// picks that window; alone it gives the Space; one that does not show the
// Space (or is no user Space's) is window_not_open.
TEST_F(AgentUserSpaceVerbsTest, ListTabsOfOneWindow) {
  AgentVerbResult result =
      Run("listTabs", R"({"spaceId":"s2","windowId":102})");
  ASSERT_TRUE(result.ok);
  EXPECT_EQ(result.fields_json,
            R"({"spaceId":"s2","tabs":[{"active":true,"kind":"normal",)"
            R"("tabId":20,"title":"T20","url":"http://127.0.0.1/other"}],)"
            R"("windowId":102})");
  result = Run("listTabs", R"({"windowId":102})");
  ASSERT_TRUE(result.ok);
  EXPECT_NE(result.fields_json.find(R"("spaceId":"s2")"), std::string::npos);
  for (const char* payload :
       {R"({"spaceId":"s2","windowId":100})", R"({"windowId":999})",
        R"({"windowId":103})", R"({"spaceId":"s3","windowId":100})"}) {
    result = Run("listTabs", payload);
    EXPECT_FALSE(result.ok) << payload;
    EXPECT_EQ(result.code, AgentErrorCode::kWindowNotOpen) << payload;
  }
}

// Mac :316-319: neither field (or not an object) is a bad payload.
TEST_F(AgentUserSpaceVerbsTest, ListTabsNeedsASpaceOrAWindow) {
  for (const char* payload :
       {"{}", "not json", "[]", R"({"spaceId":3})", R"({"windowId":"101"})"}) {
    const AgentVerbResult result = Run("listTabs", payload);
    EXPECT_FALSE(result.ok) << payload;
    EXPECT_EQ(result.code, AgentErrorCode::kInvalidPayload) << payload;
  }
}

// Mac :327-329 with spaceWindow :891-893: a Space with no window open, an
// Incognito Space (its Browser is no normal window), an agent Space and an
// unknown one are all space_not_open.
TEST_F(AgentUserSpaceVerbsTest, ListTabsOfASpaceWithNoUserWindow) {
  spaces_.windows.push_back({300, "agentspace-1"});
  spaces_.tabs[300] = {Tab(41, "http://127.0.0.1/agent", true)};
  for (const char* space : {"s3", "space.incognito.1", "agentspace-1", "x"}) {
    const AgentVerbResult result = Run(
        "listTabs", (std::string(R"({"spaceId":")") + space + "\"}").c_str());
    EXPECT_FALSE(result.ok) << space;
    EXPECT_EQ(result.code, AgentErrorCode::kSpaceNotOpen) << space;
  }
  EXPECT_EQ(spaces_.tab_reads, 0);
}

// Mac :330-332: the window is there and its tabs are not: window_not_ready
// (not in the closed table), never an empty list.
TEST_F(AgentUserSpaceVerbsTest, ListTabsOfAWindowNotReady) {
  spaces_.tabs.erase(101);
  const AgentVerbResult result = Run("listTabs", R"({"spaceId":"s2"})");
  EXPECT_FALSE(result.ok);
  EXPECT_EQ(result.code, AgentErrorCode::kInvalidPayload);
  EXPECT_EQ(result.reason, "window_not_ready");
}

}  // namespace
}  // namespace phi_client
