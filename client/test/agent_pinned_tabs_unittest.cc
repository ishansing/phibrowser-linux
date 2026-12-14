// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.
//
// agentSpace.pinnedTabs.list / add / update / remove
// (phibrowser-mac f616b194 Sources/States/
// AgentSpace/AgentSpaceRouter+Management.swift, "MM" below, :1206-1344).

#include "client/agent_pinned_tabs.h"

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "client/agent_user_space.h"
#include "client/agent_verbs.h"
#include "client/pin_store.h"
#include "client/pinned_tabs.h"
#include "client/profile_list.h"
#include "client/space_model.h"
#include "client/test/fake_access.h"
#include "client/test/fake_pin_store.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

constexpr AgentErrorCode kInvalid = AgentErrorCode::kInvalidPayload;

SpaceInfo Space(const std::string& id, const std::string& profile) {
  SpaceInfo space;
  space.id = id;
  space.profile_id = profile;
  return space;
}

ProfileInfo Profile(const std::string& id, const std::string& name) {
  ProfileInfo profile;
  profile.id = id;
  profile.name = name;
  return profile;
}

PinRecord Rec(const std::string& guid,
              const std::string& url,
              const std::string& title = "Saved") {
  PinRecord record;
  record.guid = guid;
  record.url = url;
  record.title = title;
  return record;
}

// The shell side over a FakePinStore: two profiles, Spaces of both and an
// agent Space; records every write it was told of.
class FakePinHost : public AgentPinnedTabHost {
 public:
  std::vector<SpaceInfo> PinSpaces() override { return spaces; }
  std::string PinActiveSpaceId() override { return active; }
  std::string PinDefaultSpaceId() override { return "default-space"; }
  std::vector<ProfileInfo> PinProfiles() override { return profiles; }
  PinStore* AgentPinStore() override { return has_store ? &store : nullptr; }
  void AgentPinWritten(const std::string& guid,
                       const std::optional<std::string>& new_url) override {
    written.push_back(guid + (new_url ? " " + *new_url : ""));
  }

  FakePinStore store;
  bool has_store = true;
  std::vector<SpaceInfo> spaces = {
      Space("default-space", "Default"), Space("s2", "Default"),
      Space("w1", "Profile 1"), Space("w2", "Profile 1"),
      Space("agentspace-7", "Default")};
  std::string active = "s2";
  std::vector<ProfileInfo> profiles = {Profile("Default", "Person"),
                                       Profile("Profile 1", "Work")};
  std::vector<std::string> written;
};

class AgentPinnedTabsTest : public testing::Test {
 protected:
  AgentPinnedTabsTest() {
    preferences_.SetSetting(kAgentUserSpaceOperationsEnabled, true);
    // One record, so that a list has a row that names its owner.
    host_.store.records = {Rec("R", "http://127.0.0.1/r")};
  }
  AgentVerbResult Run(const std::string& verb, const std::string& payload) {
    return RunAgentPinnedTabVerb(&preferences_, &host_,
                                 "agentSpace.pinnedTabs." + verb, payload);
  }
  static void ExpectFails(const AgentVerbResult& result,
                          AgentErrorCode code,
                          const std::string& reason = "") {
    EXPECT_FALSE(result.ok);
    EXPECT_EQ(code, result.code) << AgentErrorCodeName(result.code);
    EXPECT_EQ(reason, result.reason);
  }
  static bool Has(const AgentVerbResult& result, const std::string& text) {
    return result.fields_json.find(text) != std::string::npos;
  }
  // The calls of the store that write.
  std::vector<std::string> Writes() const {
    std::vector<std::string> out;
    for (const std::string& call : host_.store.calls) {
      if (call.rfind("active ", 0) != 0) {
        out.push_back(call);
      }
    }
    return out;
  }

  FakePreferences preferences_;
  FakePinHost host_;
};

// The switch first, before the payload is read; no preferences at
// all count as off.
TEST_F(AgentPinnedTabsTest, WithTheSwitchOffEveryVerbIsRefusedFirst) {
  preferences_.SetSetting(kAgentUserSpaceOperationsEnabled, false);
  for (const char* verb : {"list", "add", "update", "remove"}) {
    ExpectFails(Run(verb, "not json"),
                AgentErrorCode::kUserSpaceOperationsDisabled);
    ExpectFails(Run(verb, R"({"guid":"A","url":"http://127.0.0.1/"})"),
                AgentErrorCode::kUserSpaceOperationsDisabled);
    ExpectFails(RunAgentPinnedTabVerb(
                    nullptr, &host_,
                    std::string("agentSpace.pinnedTabs.") + verb, "{}"),
                AgentErrorCode::kUserSpaceOperationsDisabled);
  }
  EXPECT_TRUE(host_.store.calls.empty());
  EXPECT_TRUE(host_.written.empty());
}

// MM:1257-1266: every record of the collection with its place, the profile
// and the Space it was read for.
TEST_F(AgentPinnedTabsTest, ListGivesTheRecordsWithTheirOwner) {
  host_.store.records = {Rec("A", "http://127.0.0.1/a", "Alpha"),
                         Rec("B", "http://127.0.0.1/b", "Beta")};
  const AgentVerbResult result = Run("list", "{}");
  ASSERT_TRUE(result.ok) << result.reason;
  EXPECT_EQ(R"({"pinnedTabs":[)"
            R"({"guid":"A","index":0,"profileId":"Default","spaceId":"s2",)"
            R"("title":"Alpha","url":"http://127.0.0.1/a"},)"
            R"({"guid":"B","index":1,"profileId":"Default","spaceId":"s2",)"
            R"("title":"Beta","url":"http://127.0.0.1/b"}]})",
            result.fields_json);
}

// MM:1212-1219: a profile by its id or by its name, of any profile.
TEST_F(AgentPinnedTabsTest, AProfileIsFoundByIdOrByName) {
  host_.store.by_owner["Profile 1|w1"] = {Rec("W", "http://127.0.0.1/w")};
  for (const char* payload :
       {R"({"profileId":"Profile 1"})", R"({"profileId":"Work"})"}) {
    const AgentVerbResult result = Run("list", payload);
    ASSERT_TRUE(result.ok) << payload;
    EXPECT_TRUE(Has(result, R"("guid":"W")")) << result.fields_json;
    EXPECT_TRUE(Has(result, R"("profileId":"Profile 1","spaceId":"w1")"))
        << result.fields_json;
  }
  ExpectFails(Run("list", R"({"profileId":"Nobody"})"), kInvalid,
              "unknown_profile");
  ExpectFails(Run("add", R"({"url":"http://127.0.0.1/","profileId":"No"})"),
              kInvalid, "unknown_profile");
}

// MM:1220-1227: without a profile, the active Space's; without an active
// Space (or an Incognito one), the first profile.
TEST_F(AgentPinnedTabsTest, WithoutAProfileTheActiveSpacesOneIsUsed) {
  host_.active = "w2";
  EXPECT_TRUE(Has(Run("list", "{}"), R"("profileId":"Profile 1")"));
  host_.active = "";
  host_.profiles = {Profile("Profile 1", "Work"), Profile("Default", "P")};
  EXPECT_TRUE(Has(Run("list", "{}"), R"("profileId":"Profile 1")"));
  host_.profiles.clear();
  EXPECT_TRUE(Has(Run("list", "{}"), R"("profileId":"Default")"));
}

// MM:1230-1242: a Space of another profile is no error: the profile's
// current Space takes its place, else its first, else the default Space.
TEST_F(AgentPinnedTabsTest, AForeignSpaceIsReplacedByTheProfilesOwn) {
  EXPECT_TRUE(Has(Run("list", R"({"spaceId":"default-space"})"),
                  R"("spaceId":"default-space")"));
  EXPECT_TRUE(Has(Run("list", R"({"spaceId":"w1"})"), R"("spaceId":"s2")"));
  EXPECT_TRUE(Has(Run("list", R"({"profileId":"Work","spaceId":"s2"})"),
                  R"("spaceId":"w1")"));
  host_.active = "w2";
  EXPECT_TRUE(Has(Run("list", R"({"profileId":"Work","spaceId":"nope"})"),
                  R"("spaceId":"w2")"));
  host_.profiles.push_back(Profile("Profile 2", "Empty"));
  EXPECT_TRUE(Has(Run("list", R"({"profileId":"Empty"})"),
                  R"("spaceId":"default-space")"));
}

// An agent Space's id is refused; the fallbacks
// pass over agent Spaces, which keep no records (Linux's choice).
TEST_F(AgentPinnedTabsTest, AnAgentSpaceIsRefused) {
  ExpectFails(Run("list", R"({"spaceId":"agentspace-7"})"), kInvalid,
              "agent_space");
  ExpectFails(
      Run("add", R"({"url":"http://127.0.0.1/","spaceId":"agentspace-7"})"),
      kInvalid, "agent_space");
  EXPECT_TRUE(Writes().empty());
  host_.active = "agentspace-7";
  EXPECT_TRUE(Has(Run("list", "{}"), R"("spaceId":"default-space")"));
}

// MM:1251-1253 and the others: no store, no_account.
TEST_F(AgentPinnedTabsTest, WithoutAStoreEveryVerbAnswersNoAccount) {
  host_.has_store = false;
  ExpectFails(Run("list", "{}"), kInvalid, "no_account");
  ExpectFails(Run("add", R"({"url":"http://127.0.0.1/"})"), kInvalid,
              "no_account");
  ExpectFails(Run("update", R"({"guid":"A","title":"T"})"), kInvalid,
              "no_account");
  ExpectFails(Run("remove", R"({"guid":"A"})"), kInvalid, "no_account");
  host_.has_store = true;
  host_.store.usable = false;
  ExpectFails(Run("list", "{}"), kInvalid, "no_account");
}

// MM:1273-1294: the record goes last (`index` is ignored),
// the address trimmed; the answer names it and its owner, and the shell is
// told once the write landed.
TEST_F(AgentPinnedTabsTest, AddAppendsARecordAndIgnoresTheIndex) {
  host_.store.records = {Rec("A", "http://127.0.0.1/a")};
  const AgentVerbResult result = Run(
      "add", R"({"url":"  http://127.0.0.1/n \n","title":"New","index":0})");
  ASSERT_TRUE(result.ok) << result.reason;
  EXPECT_EQ(R"({"guid":"G1","profileId":"Default","spaceId":"s2"})",
            result.fields_json);
  EXPECT_EQ(Writes(),
            (std::vector<std::string>{"create Default s2 http://127.0.0.1/n"}));
  ASSERT_EQ(2u, host_.store.records.size());
  EXPECT_EQ("G1", host_.store.records[1].guid);
  EXPECT_EQ("New", host_.store.records[1].title);
  EXPECT_EQ(host_.written, (std::vector<std::string>{"G1"}));
  // Without a title Mac stores "" (MM:1287).
  ASSERT_TRUE(Run("add", R"({"url":"http://127.0.0.1/m"})").ok);
  EXPECT_EQ("", host_.store.records[2].title);
}

// MM:1274-1277: an object with a string url that is not empty is needed,
// before anything else is looked at.
TEST_F(AgentPinnedTabsTest, AddRefusesABadPayloadFirst) {
  host_.has_store = false;
  for (const char* payload : {"[1]", "{}", R"({"url":5})", R"({"url":"  "})"}) {
    ExpectFails(Run("add", payload), kInvalid);
  }
}

// A phi:// address is kept in the framework's chrome:// form, as the pinned
// tab editor keeps it (client/edited_url.h; Linux's choice).
TEST_F(AgentPinnedTabsTest, APhiAddressIsStoredInTheFrameworksForm) {
  ASSERT_TRUE(Run("add", R"({"url":"phi://settings"})").ok);
  EXPECT_EQ("chrome://settings", host_.store.records.back().url);
}

// A store that refuses: the agent hears it (Linux writes before it answers),
// and the shell is told of nothing.
TEST_F(AgentPinnedTabsTest, AWriteTheStoreRefusedFails) {
  host_.store.records = {Rec("A", "http://127.0.0.1/a")};
  host_.store.succeed = false;
  ExpectFails(Run("add", R"({"url":"http://127.0.0.1/n"})"), kInvalid,
              "write_failed");
  ExpectFails(Run("update", R"({"guid":"A","title":"T"})"), kInvalid,
              "write_failed");
  ExpectFails(Run("remove", R"({"guid":"A"})"), kInvalid, "write_failed");
  EXPECT_TRUE(host_.written.empty());
}

// MM:1300-1325: the title alone, the address alone, or both; what is left
// out keeps its value. A changed address is handed to the shell (the open
// tabs follow it, Mac BrowserState.swift:983-991); the same one is not.
TEST_F(AgentPinnedTabsTest, UpdateChangesWhatItNames) {
  host_.store.records = {Rec("A", "http://127.0.0.1/a", "Alpha")};
  ASSERT_TRUE(Run("update", R"({"guid":"A","title":"Renamed"})").ok);
  EXPECT_EQ("http://127.0.0.1/a", host_.store.records[0].url);
  EXPECT_EQ("Renamed", host_.store.records[0].title);
  ASSERT_TRUE(Run("update", R"({"guid":"A","url":" http://127.0.0.1/b "})").ok);
  EXPECT_EQ("http://127.0.0.1/b", host_.store.records[0].url);
  EXPECT_EQ("Renamed", host_.store.records[0].title);
  ASSERT_TRUE(
      Run("update", R"({"guid":"A","url":"http://127.0.0.1/b","title":"X"})")
          .ok);
  EXPECT_EQ(host_.written,
            (std::vector<std::string>{"A", "A http://127.0.0.1/b", "A"}));
}

// MM:1297-1305: a guid is needed and a url that is there must not be
// empty; nothing named at all is Mac's no-op that answers ok
// (LocalStore+PinnedTabScope.swift:417).
TEST_F(AgentPinnedTabsTest, UpdateChecksItsPayload) {
  host_.store.records = {Rec("A", "http://127.0.0.1/a")};
  ExpectFails(Run("update", R"({"title":"T"})"), kInvalid);
  ExpectFails(Run("update", R"({"guid":"A","url":" "})"), kInvalid);
  ExpectFails(Run("update", "nope"), kInvalid);
  EXPECT_TRUE(Run("update", R"({"guid":"A"})").ok);
  EXPECT_TRUE(Writes().empty());
  EXPECT_TRUE(host_.written.empty());
}

// MM:1311-1315, :1335-1339: a record that is not there, or not of the
// current scope (a backup a change of scope left), is unknown_pinned_tab
// for update and remove.
TEST_F(AgentPinnedTabsTest, OnlyRecordsOfTheCurrentScopeAreChanged) {
  host_.store.records = {Rec("A", "http://127.0.0.1/a"),
                         Rec("OLD", "http://127.0.0.1/o")};
  host_.store.out_of_scope = {"OLD"};
  for (const char* guid : {"OLD", "NONE"}) {
    const std::string at = std::string(R"({"guid":")") + guid + "\"";
    ExpectFails(Run("update", at + R"(,"title":"T"})"), kInvalid,
                "unknown_pinned_tab");
    ExpectFails(Run("remove", at + "}"), kInvalid, "unknown_pinned_tab");
  }
  EXPECT_TRUE(Writes().empty());
}

// MM:1328-1344 and LocalStore+PinnedTabScope.swift:502-514: a hard delete
// of the record in its own collection; answered after the store's call
// returned, and the shell is told.
TEST_F(AgentPinnedTabsTest, RemoveDeletesTheRecordOfItsOwner) {
  host_.store.records = {Rec("A", "http://127.0.0.1/a"),
                         Rec("B", "http://127.0.0.1/b")};
  host_.store.active_owners["A"] = {"Default", "default-space"};
  ASSERT_TRUE(Run("remove", R"({"guid":"A"})").ok);
  EXPECT_EQ(Writes(), (std::vector<std::string>{"remove A"}));
  ASSERT_EQ(1u, host_.store.records.size());
  EXPECT_EQ("B", host_.store.records[0].guid);
  EXPECT_EQ(host_.written, (std::vector<std::string>{"A"}));
  ExpectFails(Run("remove", "{}"), kInvalid);
}

}  // namespace
}  // namespace phi_client
