// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The routing table the client pushes: which rules, in which
// order, in which form (Mac SpaceManager.swift:7915-7970).

#include "client/url_routing_table.h"

#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "base/json/json_reader.h"
#include "base/values.h"
#include "client/url_rule_store.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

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

base::DictValue Parse(const std::string& json) {
  std::optional<base::Value> value =
      base::JSONReader::Read(json, base::JSON_PARSE_RFC);
  EXPECT_TRUE(value && value->is_dict()) << json;
  return value && value->is_dict() ? std::move(*value).TakeDict()
                                   : base::DictValue();
}

// The hosts of the pushed rules, in the pushed order.
std::vector<std::string> Hosts(const base::DictValue& table) {
  std::vector<std::string> hosts;
  if (const base::ListValue* rules = table.FindList("rules")) {
    for (const base::Value& rule : *rules) {
      const std::string* host = rule.GetDict().FindString("host");
      hosts.push_back(host ? *host : "<none>");
    }
  }
  return hosts;
}

TEST(UrlRoutingTableTest, ARuleIsPushedInTheFrameworksForm) {
  UrlRule rule = Rule("r1", "s2", "localhost", 3);
  rule.path_prefix = "/docs";
  const base::DictValue table = Parse(SpaceRoutingTableJson(
      {rule, Rule("r2", "s2", "*.localhost")}, {"default-space", "s2"}, 0));
  const base::ListValue* rules = table.FindList("rules");
  ASSERT_NE(nullptr, rules);
  ASSERT_EQ(2u, rules->size());
  const base::DictValue& first = (*rules)[1].GetDict();  // Order: below.
  EXPECT_EQ("s2", *first.FindString("spaceId"));
  EXPECT_EQ("localhost", *first.FindString("host"));
  EXPECT_EQ("/docs", *first.FindString("pathPrefix"));
  EXPECT_EQ(false, first.FindBool("ask"));
  EXPECT_EQ(3, first.FindInt("sortOrder"));
  // No path prefix: the key is left out (Mac :7951-7953).
  EXPECT_EQ(nullptr, (*rules)[0].GetDict().FindString("pathPrefix"));
  // No Space's Browser is listed: every hit comes back to the client.
  const base::DictValue* windows = table.FindDict("spaceWindows");
  ASSERT_NE(nullptr, windows);
  EXPECT_TRUE(windows->empty());
}

TEST(UrlRoutingTableTest, OnlyRulesOfLiveUserSpacesArePushed) {
  const std::vector<UrlRule> rules = {
      Rule("r0", "s2", "kept.localhost"),
      Rule("r2", "gone", "dead.localhost"),  // Mac :7930-7940.
      Rule("r3", "__phi_kiosk__", "kiosk.localhost"),
      Rule("r4", "space.incognito", "incog.localhost"),  // Mac :7896-7903.
      Rule("r5", "s2", "app:com.example.mail"),          // Mac :7937-7940.
      // An Incognito Space's own id is a runtime one, never a live target
      // (Mac :7922-7925).
      Rule("r6", "space.incognito.1", "stale.localhost"),
  };
  EXPECT_EQ((std::vector<std::string>{"kept.localhost", "incog.localhost"}),
            Hosts(Parse(SpaceRoutingTableJson(rules, {"s2"}, 0))));
}

// An "ask every time" rule goes with its flag (Mac :7943: the chooser
// answers its hits), whatever its target is, as a silent one would.
TEST(UrlRoutingTableTest, AnAskRuleIsPushedWithItsFlag) {
  UrlRule ask = Rule("r1", "s2", "ask.localhost");
  ask.ask = true;
  UrlRule incognito = Rule("r2", "space.incognito", "incog-ask.localhost");
  incognito.ask = true;
  UrlRule dead = Rule("r3", "gone", "dead-ask.localhost");
  dead.ask = true;
  const base::DictValue table =
      Parse(SpaceRoutingTableJson({ask, incognito, dead}, {"s2"}, 0));
  EXPECT_EQ((std::vector<std::string>{"ask.localhost", "incog-ask.localhost"}),
            Hosts(table));
  for (const base::Value& rule : *table.FindList("rules")) {
    EXPECT_EQ(true, rule.GetDict().FindBool("ask"));
  }
}

TEST(UrlRoutingTableTest, NoRulesIsAnEmptyTable) {
  const base::DictValue table = Parse(SpaceRoutingTableJson({}, {"s2"}, 0));
  ASSERT_NE(nullptr, table.FindList("rules"));
  EXPECT_TRUE(table.FindList("rules")->empty());
  ASSERT_NE(nullptr, table.FindDict("spaceWindows"));
}

// The framework keeps the first of two equally specific rules, so the
// pushed order decides: the Mac's (target Space id as the tie-break key,
// then sort order, then the sync id or else the id; :7867-7885).
TEST(UrlRoutingTableTest, RulesArePushedInTheMacsOrder) {
  UrlRule synced = Rule("Z-local", "a", "a2.localhost", 1);
  synced.sync_id = "b-sync";  // Ordered by "b-sync", not by "Z-local".
  const std::vector<UrlRule> rules = {
      Rule("r9", "b", "b0.localhost", 0),
      Rule("c-id", "a", "a1c.localhost", 1),
      synced,
      Rule("r1", "a", "a0.localhost", 0),
  };
  EXPECT_EQ((std::vector<std::string>{"a0.localhost", "a2.localhost",
                                      "a1c.localhost", "b0.localhost"}),
            Hosts(Parse(SpaceRoutingTableJson(rules, {"a", "b"}, 0))));
}

// An internationalised label goes in its ASCII form, the wildcard kept
// (the core's RuleHostForRouting; GURL::host() is ASCII).
TEST(UrlRoutingTableTest, AnInternationalisedHostIsPushedInItsAsciiForm) {
  EXPECT_EQ(std::vector<std::string>{"*.xn--bcher-kva.de"},
            Hosts(Parse(SpaceRoutingTableJson({Rule("r", "s2",
                                                    "*.b\xc3\xbc"
                                                    "cher.de")},
                                              {"s2"}, 0))));
}

// The generic Incognito target's alias (Mac currentSpaceWindowMap,
// SpaceManager.swift:8305-8325, and :7955-7969): the one window listed, so
// the framework opens such a hit straight in the shown Incognito Space; with
// none shown the id stays out and the hit comes back to the client.
TEST(UrlRoutingTableTest, TheIncognitoTargetIsAliasedToTheShownWindow) {
  const std::vector<UrlRule> rules = {
      Rule("r", "space.incognito", "incog.localhost")};
  const base::DictValue shown =
      Parse(SpaceRoutingTableJson(rules, {"s2"}, 300));
  const base::DictValue* windows = shown.FindDict("spaceWindows");
  ASSERT_NE(nullptr, windows);
  EXPECT_EQ(1u, windows->size());
  EXPECT_EQ(300, windows->FindDouble("space.incognito"));
  const base::DictValue none = Parse(SpaceRoutingTableJson(rules, {"s2"}, 0));
  ASSERT_NE(nullptr, none.FindDict("spaceWindows"));
  EXPECT_TRUE(none.FindDict("spaceWindows")->empty());
}

}  // namespace
}  // namespace phi_client
