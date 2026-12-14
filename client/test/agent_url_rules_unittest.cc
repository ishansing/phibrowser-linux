// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.
//
// agentSpace.urlRules.list / add / update / delete (phibrowser-mac f616b194
// Sources/States/AgentSpace/AgentSpaceRouter+Management.swift, "MM" below,
// :683-864).

#include "client/agent_url_rules.h"

#include <optional>
#include <set>
#include <string>
#include <vector>

#include "client/agent_user_space.h"
#include "client/agent_verbs.h"
#include "client/test/fake_access.h"
#include "client/test/fake_url_rule_store.h"
#include "client/url_routing_table.h"
#include "client/url_rule_editing.h"
#include "client/url_rule_store.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

constexpr AgentErrorCode kInvalid = AgentErrorCode::kInvalidPayload;

// The shell side over a FakeUrlRuleStore: records every write it was handed
// and counts the routing pushes (one per write that landed).
class FakeRuleHost : public AgentUrlRuleHost {
 public:
  std::vector<UrlRule> AgentUrlRules() override { return store.Rules(); }
  bool IsStoredSpace(const std::string& space_id) override {
    return spaces.count(space_id) > 0;
  }
  bool WriteAgentUrlRules(const std::vector<UrlRuleEdit>& upserts,
                          const std::vector<std::string>& deleted) override {
    last_upserts = upserts;
    last_deleted = deleted;
    if (!store.ApplyEdits(upserts, deleted)) {
      return false;
    }
    ++pushes;
    return true;
  }

  FakeUrlRuleStore store;
  std::set<std::string> spaces = {"default-space", "s2"};
  std::vector<UrlRuleEdit> last_upserts;
  std::vector<std::string> last_deleted;
  int pushes = 0;
};

UrlRule Rule(const std::string& id,
             const std::string& space,
             const std::string& host,
             int sort_order = 0) {
  UrlRule rule;
  rule.id = id;
  rule.space_id = space;
  rule.host = host;
  rule.sort_order = sort_order;
  return rule;
}

class AgentUrlRulesTest : public testing::Test {
 protected:
  AgentUrlRulesTest() {
    preferences_.SetSetting(kAgentUserSpaceOperationsEnabled, true);
  }
  AgentVerbResult Run(const std::string& verb, const std::string& payload) {
    return RunAgentUrlRuleVerb(&preferences_, &host_,
                               "agentSpace.urlRules." + verb, payload);
  }
  static void ExpectFails(const AgentVerbResult& result,
                          AgentErrorCode code,
                          const std::string& reason = "") {
    EXPECT_FALSE(result.ok);
    EXPECT_EQ(code, result.code) << AgentErrorCodeName(result.code);
    EXPECT_EQ(reason, result.reason);
  }

  FakePreferences preferences_;
  FakeRuleHost host_;
};

// Mac (registerUserSpaceManaged, ExtensionMessageRouter.swift:65-80,
// :451-465): with the switch off every verb is refused before its payload is
// read, and nothing is read or written.
TEST_F(AgentUrlRulesTest, WithTheSwitchOffEveryVerbIsRefusedFirst) {
  host_.store.rules = {Rule("r1", "s2", "localhost")};
  preferences_.SetSetting(kAgentUserSpaceOperationsEnabled, false);
  for (const char* verb : {"list", "add", "update", "delete"}) {
    for (const char* payload :
         {"not json", "{}", R"({"id":"r1","spaceId":"s2","host":"a.test"})"}) {
      SCOPED_TRACE(std::string(verb) + " " + payload);
      ExpectFails(Run(verb, payload),
                  AgentErrorCode::kUserSpaceOperationsDisabled);
    }
  }
  ExpectFails(
      RunAgentUrlRuleVerb(nullptr, &host_, "agentSpace.urlRules.list", "{}"),
      AgentErrorCode::kUserSpaceOperationsDisabled);
  EXPECT_EQ(0, host_.store.writes);
  EXPECT_EQ(0, host_.pushes);
}

// MM:697-711: every rule with its six fields, the path null for any path.
TEST_F(AgentUrlRulesTest, ListGivesEveryRuleWithItsFields) {
  UrlRule with_path = Rule("r2", "space.incognito", "*.b.test", 1);
  with_path.path_prefix = "/docs";
  with_path.ask = true;
  host_.store.rules = {Rule("r1", "s2", "a.test"), with_path};
  const AgentVerbResult result = Run("list", "{}");
  ASSERT_TRUE(result.ok);
  EXPECT_EQ(R"({"rules":[)"
            R"({"ask":false,"host":"a.test","id":"r1","pathPrefix":null,)"
            R"("sortOrder":0,"spaceId":"s2"},)"
            R"({"ask":true,"host":"*.b.test","id":"r2","pathPrefix":"/docs",)"
            R"("sortOrder":1,"spaceId":"space.incognito"}]})",
            result.fields_json);
  EXPECT_EQ(0, host_.store.writes);
}

TEST_F(AgentUrlRulesTest, ListWithoutAStoreIsEmpty) {
  const AgentVerbResult result = RunAgentUrlRuleVerb(
      &preferences_, nullptr, "agentSpace.urlRules.list", "{}");
  ASSERT_TRUE(result.ok);
  EXPECT_EQ(R"({"rules":[]})", result.fields_json);
}

// MM:717-757: a new rule (no id: the store makes one) at the end of the
// Space's rules; the host trimmed and lowercased, `ask` false when absent;
// the answer follows the write, which pushed the routing table again.
TEST_F(AgentUrlRulesTest, AddWritesANewRuleAndPushes) {
  host_.store.rules = {Rule("r1", "s2", "a.test")};
  const AgentVerbResult result =
      Run("add", R"({"spaceId":"s2","host":"  LocalHost ","pathPrefix":"/a"})");
  ASSERT_TRUE(result.ok) << AgentErrorCodeName(result.code);
  EXPECT_EQ("{}", result.fields_json);
  ASSERT_EQ(1u, host_.last_upserts.size());
  const UrlRuleEdit& edit = host_.last_upserts[0];
  EXPECT_EQ("", edit.id);
  EXPECT_EQ("s2", edit.space_id);
  EXPECT_EQ("localhost", edit.host);
  EXPECT_EQ(std::optional<std::string>("/a"), edit.path_prefix);
  EXPECT_FALSE(edit.ask);
  EXPECT_EQ(std::nullopt, edit.sort_order);
  EXPECT_TRUE(host_.last_deleted.empty());
  EXPECT_EQ(1, host_.pushes);
  EXPECT_EQ(2u, host_.store.rules.size());

  ASSERT_TRUE(Run("add", R"({"spaceId":"s2","host":"b.test","ask":true})").ok);
  EXPECT_TRUE(host_.last_upserts[0].ask);
  EXPECT_EQ(std::nullopt, host_.last_upserts[0].path_prefix);
}

// MM:683-692: a rule may target a stored Space or the generic Incognito
// target, never an agent Space, one Incognito Space or the Kiosk target.
TEST_F(AgentUrlRulesTest, AddTargetsAStoredSpaceOrTheIncognitoTarget) {
  ASSERT_TRUE(
      Run("add", R"({"spaceId":"space.incognito","host":"a.test"})").ok);
  EXPECT_EQ(kIncognitoRuleTarget, host_.last_upserts[0].space_id);
  // Mac's own filter (MM:689-690), whatever the shell calls stored.
  host_.spaces.insert({"agentspace-1", "space.incognito.2"});
  for (const char* space :
       {"agentspace-1", "space.incognito.2", "__phi_kiosk__", "gone", ""}) {
    SCOPED_TRACE(space);
    ExpectFails(Run("add", std::string(R"({"spaceId":")") + space +
                               R"(","host":"a.test"})"),
                kInvalid, "unknown_space");
  }
  EXPECT_EQ(1, host_.store.writes);
}

// MM:719-728: an object with a string spaceId and a host that is not empty
// once trimmed, checked before the target (MM:730).
TEST_F(AgentUrlRulesTest, AddRefusesABadPayloadFirst) {
  for (const char* payload : {
           "not json",
           "[]",
           R"({"host":"a.test"})",
           R"({"spaceId":7,"host":"a.test"})",
           R"({"spaceId":"s2"})",
           R"({"spaceId":"s2","host":5})",
           R"({"spaceId":"s2","host":""})",
           R"({"spaceId":"s2","host":"  \n"})",
           R"({"spaceId":"gone","host":" "})",
       }) {
    SCOPED_TRACE(payload);
    ExpectFails(Run("add", payload), kInvalid);
  }
  EXPECT_EQ(0, host_.store.writes);
}

// MM:739-755: a write the store refused answers write_failed
// (invalid_payload with the reason) and pushes nothing.
TEST_F(AgentUrlRulesTest, AWriteTheStoreRefusedFails) {
  host_.store.rules = {Rule("r1", "s2", "a.test")};
  host_.store.refuses = true;
  ExpectFails(Run("add", R"({"spaceId":"s2","host":"b.test"})"), kInvalid,
              "write_failed");
  ExpectFails(Run("update", R"({"id":"r1","host":"c.test"})"), kInvalid,
              "write_failed");
  ExpectFails(Run("delete", R"({"id":"r1"})"), kInvalid, "write_failed");
  EXPECT_EQ(0, host_.pushes);
  ExpectFails(
      RunAgentUrlRuleVerb(&preferences_, nullptr, "agentSpace.urlRules.add",
                          R"({"spaceId":"space.incognito","host":"x"})"),
      kInvalid, "write_failed");
}

// MM:764-826: one rule by id; what the payload leaves out keeps its value,
// the id stays (R-M3-4a-13), and the rule keeps its place in its Space.
TEST_F(AgentUrlRulesTest, UpdateChangesOnlyWhatItNamesUnderTheSameId) {
  UrlRule rule = Rule("r1", "s2", "a.test");
  rule.path_prefix = "/p";
  rule.ask = true;
  host_.store.rules = {rule};
  const AgentVerbResult result =
      Run("update", R"({"id":"r1","host":"B.Test"})");
  ASSERT_TRUE(result.ok) << AgentErrorCodeName(result.code);
  EXPECT_EQ("{}", result.fields_json);
  ASSERT_EQ(1u, host_.last_upserts.size());
  const UrlRuleEdit& edit = host_.last_upserts[0];
  EXPECT_EQ("r1", edit.id);
  EXPECT_EQ("s2", edit.space_id);
  EXPECT_EQ("b.test", edit.host);
  EXPECT_EQ(std::optional<std::string>("/p"), edit.path_prefix);
  EXPECT_TRUE(edit.ask);
  EXPECT_EQ(std::nullopt, edit.sort_order);
  EXPECT_EQ(1, host_.pushes);
  ASSERT_EQ(1u, host_.store.rules.size());
  EXPECT_EQ("r1", host_.store.rules[0].id);

  ASSERT_TRUE(Run("update", R"({"id":"r1","ask":false})").ok);
  EXPECT_EQ("b.test", host_.last_upserts[0].host);
  EXPECT_FALSE(host_.last_upserts[0].ask);
  EXPECT_EQ(std::optional<std::string>("/p"),
            host_.last_upserts[0].path_prefix);
}

// MM:786-793: pathPrefix null (or not a string) clears it; absent keeps it.
TEST_F(AgentUrlRulesTest, UpdateClearsThePathWithANull) {
  UrlRule rule = Rule("r1", "s2", "a.test");
  rule.path_prefix = "/p";
  host_.store.rules = {rule};
  ASSERT_TRUE(Run("update", R"({"id":"r1","pathPrefix":null})").ok);
  EXPECT_EQ(std::nullopt, host_.last_upserts[0].path_prefix);
  EXPECT_EQ("a.test", host_.last_upserts[0].host);
  ASSERT_TRUE(Run("update", R"({"id":"r1","pathPrefix":"/q"})").ok);
  EXPECT_EQ(std::optional<std::string>("/q"),
            host_.last_upserts[0].path_prefix);
  // `as? String` of a number is nil: cleared as well.
  ASSERT_TRUE(Run("update", R"({"id":"r1","pathPrefix":7})").ok);
  EXPECT_EQ(std::nullopt, host_.last_upserts[0].path_prefix);
}

// Swift's `as? Bool` on a JSON number takes 0 and 1 (NSNumber), nothing
// else (MM:738, :794).
TEST_F(AgentUrlRulesTest, AskTakesABoolOrZeroOrOne) {
  host_.store.rules = {Rule("r1", "s2", "a.test")};
  ASSERT_TRUE(Run("update", R"({"id":"r1","ask":1})").ok);
  EXPECT_TRUE(host_.last_upserts[0].ask);
  ASSERT_TRUE(Run("update", R"({"id":"r1","ask":0})").ok);
  EXPECT_FALSE(host_.last_upserts[0].ask);
  ASSERT_TRUE(Run("add", R"({"spaceId":"s2","host":"b.test","ask":1})").ok);
  EXPECT_TRUE(host_.last_upserts[0].ask);
  ASSERT_TRUE(Run("add", R"({"spaceId":"s2","host":"c.test","ask":"yes"})").ok);
  EXPECT_FALSE(host_.last_upserts[0].ask);
}

// MM:795-801, :641-672: a new spaceId moves the rule to the end of that
// Space's rules; the target is checked only when it changes.
TEST_F(AgentUrlRulesTest, UpdateMovesTheRuleToTheEndOfAnotherSpace) {
  host_.store.rules = {Rule("r1", "s2", "a.test", 0),
                       Rule("r2", "default-space", "b.test", 0),
                       Rule("r3", "default-space", "c.test", 1)};
  ASSERT_TRUE(Run("update", R"({"id":"r1","spaceId":"default-space"})").ok);
  ASSERT_EQ(1u, host_.last_upserts.size());
  EXPECT_EQ("r1", host_.last_upserts[0].id);
  EXPECT_EQ("default-space", host_.last_upserts[0].space_id);
  EXPECT_EQ(std::optional<int>(2), host_.last_upserts[0].sort_order);

  for (const char* space : {"agentspace-1", "space.incognito.2", "gone"}) {
    SCOPED_TRACE(space);
    ExpectFails(
        Run("update", std::string(R"({"id":"r2","spaceId":")") + space + "\"}"),
        kInvalid, "unknown_space");
  }
  // A Kiosk rule (written on a Mac) stays where it is when its target is
  // not changed.
  host_.store.rules.push_back(Rule("k1", kKioskRuleTarget, "k.test"));
  ASSERT_TRUE(Run("update", R"({"id":"k1","host":"kk.test"})").ok);
  EXPECT_EQ(kKioskRuleTarget, host_.last_upserts[0].space_id);
  EXPECT_EQ(std::nullopt, host_.last_upserts[0].sort_order);
}

// MM:766-785: a string id of a rule the store has, a host not empty.
TEST_F(AgentUrlRulesTest, UpdateRefusesAnUnknownRuleOrABadPayload) {
  host_.store.rules = {Rule("r1", "s2", "a.test")};
  for (const char* payload :
       {"not json", "{}", R"({"id":1})", R"({"id":"r1","host":"  "})"}) {
    SCOPED_TRACE(payload);
    ExpectFails(Run("update", payload), kInvalid);
  }
  ExpectFails(Run("update", R"({"id":"nope","host":"  "})"), kInvalid,
              "unknown_rule");
  EXPECT_EQ(0, host_.store.writes);
}

// MM:828-864: one rule by id, deleted in one write (the store's soft delete);
// the answer follows the write.
TEST_F(AgentUrlRulesTest, DeleteRemovesTheRuleAndPushes) {
  host_.store.rules = {Rule("r1", "s2", "a.test"), Rule("r2", "s2", "b.test")};
  const AgentVerbResult result = Run("delete", R"({"id":"r1"})");
  ASSERT_TRUE(result.ok) << AgentErrorCodeName(result.code);
  EXPECT_EQ("{}", result.fields_json);
  EXPECT_TRUE(host_.last_upserts.empty());
  EXPECT_EQ(std::vector<std::string>{"r1"}, host_.last_deleted);
  EXPECT_EQ(1, host_.pushes);
  ASSERT_EQ(1u, host_.store.rules.size());
  EXPECT_EQ("r2", host_.store.rules[0].id);
}

TEST_F(AgentUrlRulesTest, DeleteRefusesAnUnknownRuleOrABadPayload) {
  host_.store.rules = {Rule("r1", "s2", "a.test")};
  for (const char* payload : {"not json", "{}", R"({"id":null})"}) {
    SCOPED_TRACE(payload);
    ExpectFails(Run("delete", payload), kInvalid);
  }
  ExpectFails(Run("delete", R"({"id":"nope"})"), kInvalid, "unknown_rule");
  EXPECT_EQ(0, host_.store.writes);
}

}  // namespace
}  // namespace phi_client
