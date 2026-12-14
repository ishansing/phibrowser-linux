// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The URL rules editor's encoding, decoding and edit set.
// Every expectation is Mac's: phibrowser-mac SpaceURLRulesEditor.swift
// ("ED") and its tests, Tests/PhiBrowserTests/URLRouterTests.swift:559-718
// ("RT") and Tests/PhiBrowserTests/Sync/Phi/URLRuleKindTests.swift
// :2628-2990 ("KT").

#include "client/url_rule_editing.h"

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "client/url_rule_store.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

struct EncodeCase {
  const char* source;
  UrlRuleKind kind;
  const char* value;
  const char* host;
  std::optional<std::string> path;
};

// Mac: every line is a case of RT or a line of ED:566-624.
const EncodeCase kEncodeCases[] = {
    {"RT testEncodeDomainSuffixAddsWildcard", UrlRuleKind::kDomainSuffix,
     "example.com", "*.example.com", std::nullopt},
    {"RT testEncodeDomainSuffixKeepsExistingWildcard",
     UrlRuleKind::kDomainSuffix, "*.example.com", "*.example.com",
     std::nullopt},
    {"RT testEncodeDomainSuffixStripsSchemeAndPath", UrlRuleKind::kDomainSuffix,
     "https://example.com/foo", "*.example.com", std::nullopt},
    {"RT testEncodeDomainSuffixRejectsBareWildcard", UrlRuleKind::kDomainSuffix,
     "*.", "", std::nullopt},
    {"ED:603 empty stays empty", UrlRuleKind::kDomainSuffix, "https://", "",
     std::nullopt},
    {"RT testEncodeDomainIsExactHost", UrlRuleKind::kDomain, "www.example.com",
     "www.example.com", std::nullopt},
    {"RT testEncodeDomainStripsWildcardPrefix", UrlRuleKind::kDomain,
     "*.example.com", "example.com", std::nullopt},
    {"RT testEncodeDomainStripsSchemeAndPath", UrlRuleKind::kDomain,
     "https://example.com/foo", "example.com", std::nullopt},
    {"RT testEncodeStripsPort (exact)", UrlRuleKind::kDomain, "localhost:3000",
     "localhost", std::nullopt},
    {"RT testEncodeStripsPort (suffix)", UrlRuleKind::kDomainSuffix,
     "https://example.com:8080/x", "*.example.com", std::nullopt},
    {"RT testEncodeLeavesBareIPv6Alone", UrlRuleKind::kDomain, "[::1]", "[::1]",
     std::nullopt},
    {"ED:619-624 a bracketed IPv6 with a port", UrlRuleKind::kDomain,
     "[::1]:8080", "[::1]", std::nullopt},
    {"ED:622 an empty port is not cut", UrlRuleKind::kDomain,
     "localhost:", "localhost:", std::nullopt},
    {"ED:622 a port with a letter is not cut", UrlRuleKind::kDomain,
     "localhost:80a", "localhost:80a", std::nullopt},
    {"RT testEncodeDomainContainsWrapsNeedle", UrlRuleKind::kDomainContains,
     "git", "*git*", std::nullopt},
    {"RT testEncodeDomainContainsStripsTypedStars",
     UrlRuleKind::kDomainContains, "*git*", "*git*", std::nullopt},
    {"RT testEncodeDomainContainsRejectsEmptyNeedle",
     UrlRuleKind::kDomainContains, "**", "", std::nullopt},
    {"ED:607-609 contains cuts the path and the port",
     UrlRuleKind::kDomainContains, "http://git:80/x", "*git*", std::nullopt},
    {"RT testEncodeURLSplitsHostAndPath", UrlRuleKind::kUrl,
     "https://github.com/anthropics", "github.com", "/anthropics"},
    {"RT testEncodeURLWithoutPathHasNilPath", UrlRuleKind::kUrl, "github.com",
     "github.com", std::nullopt},
    {"RT testEncodeURLStripsSchemeAndPort", UrlRuleKind::kUrl,
     "https://example.com:8080/foo/bar", "example.com", "/foo/bar"},
    {"RT testEncodeURLStripsWildcardPrefixOnHost", UrlRuleKind::kUrl,
     "*.example.com/foo", "example.com", "/foo"},
    {"ED:588-590 the path is kept raw from the first slash", UrlRuleKind::kUrl,
     "a.b/c?d#e", "a.b", "/c?d#e"},
    {"ED:594 a lone slash is a path", UrlRuleKind::kUrl, "a.b/", "a.b", "/"},
    {"ED:578-598 only up to the first ://, then cut at the first /",
     UrlRuleKind::kDomain, "x://y://z.com", "y:", std::nullopt},
    {"ED:567-576 Linux writes no App rule", UrlRuleKind::kApp, "com.example",
     "", std::nullopt},
};

TEST(UrlRuleEditingTest, EncodesEveryMacCase) {
  for (const EncodeCase& c : kEncodeCases) {
    const EncodedRuleValue got = EncodeRuleValue(c.kind, c.value);
    EXPECT_EQ(c.host, got.host) << c.source;
    EXPECT_EQ(c.path, got.path_prefix) << c.source;
  }
}

struct DecodeCase {
  const char* source;
  const char* host;
  std::optional<std::string> path;
  UrlRuleKind kind;
  const char* value;
};

const DecodeCase kDecodeCases[] = {
    {"RT testDecodeWildcardHostAsDomainSuffix", "*.example.com", std::nullopt,
     UrlRuleKind::kDomainSuffix, "example.com"},
    {"RT testDecodeContainsHostAsDomainContains", "*git*", std::nullopt,
     UrlRuleKind::kDomainContains, "git"},
    {"RT testDecodeContainsWithLeadingDotNeedle", "*.git.*", std::nullopt,
     UrlRuleKind::kDomainContains, ".git."},
    {"RT testDecodePathPrefixAsURL", "example.com", "/foo", UrlRuleKind::kUrl,
     "example.com/foo"},
    {"RT testURLRuleRoundTripsThroughDraftAndMatches", "github.com",
     "/anthropics", UrlRuleKind::kUrl, "github.com/anthropics"},
    {"ED:633-637 an empty path is no URL rule", "a.com", "",
     UrlRuleKind::kDomain, "a.com"},
    {"ED:640 two characters are not contains", "**", std::nullopt,
     UrlRuleKind::kDomain, "**"},
    {"ED:646 else exact", "www.example.com", std::nullopt, UrlRuleKind::kDomain,
     "www.example.com"},
    {"ED:633-635 App host, bundle id lowercased", "APP:Com.Example",
     std::nullopt, UrlRuleKind::kApp, "com.example"},
    {"Space.swift:113 app: alone names no app", "app:", std::nullopt,
     UrlRuleKind::kDomain, "app:"},
    {"ED:633 an App host with a path is a URL rule", "app:x", "/p",
     UrlRuleKind::kUrl, "app:x/p"},
};

TEST(UrlRuleEditingTest, DecodesEveryMacCase) {
  for (const DecodeCase& c : kDecodeCases) {
    const DecodedRuleValue got = DecodeRuleValue(c.host, c.path);
    EXPECT_EQ(c.kind, got.kind) << c.source;
    EXPECT_EQ(c.value, got.value) << c.source;
  }
}

TEST(UrlRuleEditingTest, KindNamesRoundTrip) {
  for (const UrlRuleKind kind :
       {UrlRuleKind::kDomainSuffix, UrlRuleKind::kDomain,
        UrlRuleKind::kDomainContains, UrlRuleKind::kUrl, UrlRuleKind::kApp}) {
    EXPECT_EQ(kind, UrlRuleKindOf(UrlRuleKindName(kind)));
  }
  EXPECT_EQ(std::nullopt, UrlRuleKindOf("Domain"));
  EXPECT_EQ(std::nullopt, UrlRuleKindOf(""));
}

UrlRule Stored(const std::string& id,
               const std::string& space,
               const std::string& host,
               std::optional<std::string> path = std::nullopt,
               bool ask = false) {
  UrlRule rule;
  rule.id = id;
  rule.space_id = space;
  rule.host = host;
  rule.path_prefix = std::move(path);
  rule.ask = ask;
  return rule;
}

// The editor's row for a stored rule as it was loaded (Mac Row(from:),
// ED:679-690): nothing touched.
UrlRuleRow Loaded(const UrlRule& rule) {
  const DecodedRuleValue decoded = DecodeRuleValue(rule.host, rule.path_prefix);
  UrlRuleRow row;
  row.store_id = rule.id;
  row.kind = decoded.kind;
  row.value = decoded.value;
  row.space_id = rule.space_id;
  row.ask = rule.ask;
  return row;
}

// A row added in the editor (Mac Row(defaultSpaceId:), ED:668-677).
UrlRuleRow Added(const std::string& space, const std::string& value) {
  UrlRuleRow row;
  row.kind = UrlRuleKind::kDomainSuffix;
  row.space_id = space;
  row.value = value;
  return row;
}

const std::vector<UrlRule> kStored = {
    Stored("I0", "work", "*.zero.example"),
    Stored("I1", "work", "one.example"),
    Stored("I2", "home", "*two*"),
};

std::vector<UrlRuleRow> LoadedRows(const std::vector<UrlRule>& stored) {
  std::vector<UrlRuleRow> rows;
  rows.reserve(stored.size());
  for (const UrlRule& rule : stored) {
    rows.push_back(Loaded(rule));
  }
  return rows;
}

TEST(UrlRuleEditSetTest, NothingTouchedIsNothingToDo) {
  // Mac ED:327-328: no write at all.
  EXPECT_TRUE(ComputeUrlRuleEditSet(LoadedRows(kStored), {}, kStored).empty());
  EXPECT_TRUE(ComputeUrlRuleEditSet({}, {}, {}).empty());
}

TEST(UrlRuleEditSetTest, ANewRowIsWrittenWhole) {
  // Mac ED:408-419: a new row bypasses the touch filter, encoded.
  std::vector<UrlRuleRow> rows = LoadedRows(kStored);
  UrlRuleRow added = Added("home", "https://Added.example:8080/x");
  added.ask = true;
  rows.push_back(added);
  const UrlRuleEditSet edits = ComputeUrlRuleEditSet(rows, {}, kStored);
  ASSERT_EQ(1u, edits.upserts.size());
  EXPECT_EQ("", edits.upserts[0].id);
  EXPECT_EQ("home", edits.upserts[0].space_id);
  EXPECT_EQ("*.Added.example", edits.upserts[0].host);
  EXPECT_EQ(std::nullopt, edits.upserts[0].path_prefix);
  EXPECT_TRUE(edits.upserts[0].ask);
  EXPECT_TRUE(edits.deleted_ids.empty());
}

TEST(UrlRuleEditSetTest, AUrlRowCarriesItsPath) {
  UrlRuleRow added = Added("home", "https://github.com/anthropics");
  added.kind = UrlRuleKind::kUrl;
  const UrlRuleEditSet edits = ComputeUrlRuleEditSet({added}, {}, {});
  ASSERT_EQ(1u, edits.upserts.size());
  EXPECT_EQ("github.com", edits.upserts[0].host);
  EXPECT_EQ("/anthropics", edits.upserts[0].path_prefix);
}

TEST(UrlRuleEditSetTest, ClearingARuleDeletesItAndBlankNewRowsAreIgnored) {
  // Mac KT:2694-2737 (CASE U-15c): the cleared row's id is deleted, untouched
  // or not; neither empty row is written; "*." encodes to nothing too.
  std::vector<UrlRuleRow> rows = LoadedRows(kStored);
  rows[0].value = "  ";
  rows[1].kind = UrlRuleKind::kDomainSuffix;
  rows[1].value = "*.";
  rows.push_back(Added("work", ""));
  const UrlRuleEditSet edits = ComputeUrlRuleEditSet(rows, {}, kStored);
  EXPECT_TRUE(edits.upserts.empty());
  EXPECT_EQ((std::vector<std::string>{"I0", "I1"}), edits.deleted_ids);
}

TEST(UrlRuleEditSetTest, DeletingARowInTheEditorDeletesExactlyThatRow) {
  // Mac KT:2739-2774 (CASE U-22).
  std::vector<UrlRuleRow> rows = LoadedRows(kStored);
  rows.erase(rows.begin() + 1);
  const UrlRuleEditSet edits = ComputeUrlRuleEditSet(rows, {"I1"}, kStored);
  EXPECT_TRUE(edits.upserts.empty());
  EXPECT_EQ((std::vector<std::string>{"I1"}), edits.deleted_ids);
}

TEST(UrlRuleEditSetTest, ATouchedRowThatDiffersIsWritten) {
  // Mac KT:2662-2692 (CASE U-15b): only the touched row, under its id; the
  // others are left alone.
  std::vector<UrlRuleRow> rows = LoadedRows(kStored);
  rows[0].value = "zero-changed.example";
  rows[0].value_touched = true;
  const UrlRuleEditSet edits = ComputeUrlRuleEditSet(rows, {}, kStored);
  ASSERT_EQ(1u, edits.upserts.size());
  EXPECT_EQ("I0", edits.upserts[0].id);
  EXPECT_EQ("*.zero-changed.example", edits.upserts[0].host);
  EXPECT_EQ("work", edits.upserts[0].space_id);
  EXPECT_TRUE(edits.deleted_ids.empty());
}

TEST(UrlRuleEditSetTest, ATouchedRowThatEqualsTheStoreIsNotWritten) {
  // Mac ED:442-466: compared with the stored value in its stored form; a
  // change and back, or a case change the store folds, writes nothing.
  std::vector<UrlRuleRow> rows = LoadedRows(kStored);
  rows[0].value = "ZERO.example";
  rows[0].value_touched = true;
  rows[1].kind = UrlRuleKind::kDomain;
  rows[1].kind_touched = true;
  rows[2].space_id = "home";
  rows[2].target_touched = true;
  rows[2].ask_touched = true;
  EXPECT_TRUE(ComputeUrlRuleEditSet(rows, {}, kStored).empty());
}

TEST(UrlRuleEditSetTest, AskEveryTimeKeepsTheTarget) {
  // Mac ED:928-941: "Ask every time" sets the flag only; the stored target
  // is written back as it is.
  std::vector<UrlRuleRow> rows = LoadedRows(kStored);
  rows[1].ask = true;
  rows[1].ask_touched = true;
  const UrlRuleEditSet edits = ComputeUrlRuleEditSet(rows, {}, kStored);
  ASSERT_EQ(1u, edits.upserts.size());
  EXPECT_EQ("I1", edits.upserts[0].id);
  EXPECT_TRUE(edits.upserts[0].ask);
  EXPECT_EQ("work", edits.upserts[0].space_id);
  EXPECT_EQ("one.example", edits.upserts[0].host);
}

TEST(UrlRuleEditSetTest, ANewTargetKeepsTheStoredContent) {
  // Mac ED:457-460: the target unit alone; the content the store has stays
  // (here the stored form, not the editor's text).
  std::vector<UrlRule> stored = kStored;
  stored[1].ask = true;
  std::vector<UrlRuleRow> rows = LoadedRows(stored);
  rows[1].space_id = "home";
  rows[1].target_touched = true;
  // The target menu touches ask too (ED:931-932) and a real target clears
  // it: ask is content, so the content goes with its new flag.
  rows[1].ask = false;
  rows[1].ask_touched = true;
  const UrlRuleEditSet edits = ComputeUrlRuleEditSet(rows, {}, stored);
  ASSERT_EQ(1u, edits.upserts.size());
  EXPECT_EQ("home", edits.upserts[0].space_id);
  EXPECT_EQ("one.example", edits.upserts[0].host);
  EXPECT_FALSE(edits.upserts[0].ask);
}

TEST(UrlRuleEditSetTest, AnUntouchedContentIsTheStoresNotTheEditors) {
  std::vector<UrlRule> stored = {Stored("I5", "work", "*.a.example", "/p")};
  std::vector<UrlRuleRow> rows = LoadedRows(stored);
  rows[0].value = "something else";  // Not marked touched: the store wins.
  rows[0].space_id = "home";
  rows[0].target_touched = true;
  const UrlRuleEditSet edits = ComputeUrlRuleEditSet(rows, {}, stored);
  ASSERT_EQ(1u, edits.upserts.size());
  EXPECT_EQ("*.a.example", edits.upserts[0].host);
  EXPECT_EQ("/p", edits.upserts[0].path_prefix);
  EXPECT_EQ("home", edits.upserts[0].space_id);
}

TEST(UrlRuleEditSetTest,
     RulesWithUnresolvableTargetsAreNeitherRewrittenNorDropped) {
  // Mac KT:2628-2660: rows of dead targets are not touched, so not written;
  // an edit of another row keeps its own target.
  const std::vector<UrlRule> stored = {
      Stored("I0", "dead-space-a", "a.example", std::nullopt, true),
      Stored("I1", "dead-space-b", "b.example"),
      Stored("I2", "work", "c.example")};
  std::vector<UrlRuleRow> rows = LoadedRows(stored);
  rows[2].value = "c-changed.example";
  rows[2].value_touched = true;
  const UrlRuleEditSet edits = ComputeUrlRuleEditSet(rows, {}, stored);
  ASSERT_EQ(1u, edits.upserts.size());
  EXPECT_EQ("I2", edits.upserts[0].id);
  EXPECT_EQ("work", edits.upserts[0].space_id);
  EXPECT_TRUE(edits.deleted_ids.empty());
}

TEST(UrlRuleEditSetTest, ATouchedRowWhoseRuleIsGoneIsWrittenWholeUnderItsId) {
  // Mac KT:2931 and ED:425-440: a complete draft with the original id; an
  // untouched one is not brought back (ED:422-424).
  std::vector<UrlRuleRow> rows = LoadedRows(kStored);
  rows[0].value = "back.example";
  rows[0].value_touched = true;
  const std::vector<UrlRule> now = {kStored[2]};  // I0 and I1 went.
  const UrlRuleEditSet edits = ComputeUrlRuleEditSet(rows, {}, now);
  ASSERT_EQ(1u, edits.upserts.size());
  EXPECT_EQ("I0", edits.upserts[0].id);
  EXPECT_EQ("*.back.example", edits.upserts[0].host);
  EXPECT_EQ("work", edits.upserts[0].space_id);
}

TEST(UrlRuleEditSetTest, LockedRulesAreKeptAsTheyAre) {
  // A Linux choice: an App rule and a Kiosk target are shown
  // greyed; whatever the page sends of them, nothing is written or deleted.
  const std::vector<UrlRule> stored = {
      Stored("A", "work", "app:com.example"),
      Stored("K", kKioskRuleTarget, "kiosk.example")};
  EXPECT_TRUE(IsLockedUrlRule(stored[0]));
  EXPECT_TRUE(IsLockedUrlRule(stored[1]));
  EXPECT_FALSE(IsLockedUrlRule(kStored[0]));
  std::vector<UrlRuleRow> rows = LoadedRows(stored);
  rows[0].value = "";
  rows[1].value = "other.example";
  rows[1].value_touched = true;
  EXPECT_TRUE(ComputeUrlRuleEditSet(rows, {}, stored).empty());
  EXPECT_TRUE(ComputeUrlRuleEditSet({}, {"A", "K"}, stored).empty());
}

}  // namespace
}  // namespace phi_client
