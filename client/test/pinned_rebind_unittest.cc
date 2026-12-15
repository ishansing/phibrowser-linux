// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Pairing a Space instance's records across a change
// of the pinned tab scope (Mac BrowserState+PinnedTabScope.swift:27-90).

#include "client/pinned_rebind.h"

#include <map>
#include <optional>
#include <string>
#include <vector>

#include "gtest/gtest.h"

namespace phi_client {
namespace {

using Pairs = std::map<std::string, std::string>;

PinVariant V(const char* guid, const char* lineage, const char* url) {
  PinVariant v;
  v.guid = guid;
  v.lineage = lineage;
  v.url = url;
  v.title = "T";
  return v;
}

// An unchanged physical row is the strongest match (Mac :48-52), also when
// another record has its variant.
TEST(PinnedRebindTest, TheSameGuidPairsFirst) {
  const std::vector<PinVariant> before{V("A", "L", "https://a/")};
  const std::vector<PinVariant> after{V("N", "L", "https://a/"),
                                      V("A", "L", "https://a/")};
  EXPECT_EQ(PairAcrossScopeChange(before, after), (Pairs{{"A", "A"}}));
}

// A migration gives every record a new guid; the lineage and the variant
// find it (Mac :54-63), whatever the order.
TEST(PinnedRebindTest, TheSameVariantPairsNewGuids) {
  const std::vector<PinVariant> before{V("g1", "L1", "https://a/"),
                                       V("g2", "L2", "https://b/")};
  const std::vector<PinVariant> after{V("n2", "L2", "https://b/"),
                                      V("n1", "L1", "https://a/")};
  EXPECT_EQ(PairAcrossScopeChange(before, after),
            (Pairs{{"g1", "n1"}, {"g2", "n2"}}));
}

// Two variants of one pin (copies changed apart and kept apart by a merge)
// each follow their own: a greedy lineage match would bind both live tabs
// to the first.
TEST(PinnedRebindTest, TwoVariantsOfOnePinFollowTheirOwnRecords) {
  const std::vector<PinVariant> before{V("g1", "L", "https://a/"),
                                       V("g2", "L", "https://b/")};
  const std::vector<PinVariant> after{V("n1", "L", "https://b/"),
                                      V("n2", "L", "https://a/")};
  EXPECT_EQ(PairAcrossScopeChange(before, after),
            (Pairs{{"g1", "n2"}, {"g2", "n1"}}));
}

// The variant's other fields count too: a partner or a title tells two
// records of one URL apart.
TEST(PinnedRebindTest, TheTitleAndThePartnerArePartOfTheVariant) {
  PinVariant g1 = V("g1", "L", "https://a/");
  PinVariant g2 = V("g2", "L", "https://a/");
  g2.title = "Other";
  PinVariant n1 = g2;
  n1.guid = "n1";
  PinVariant n2 = g1;
  n2.guid = "n2";
  EXPECT_EQ(PairAcrossScopeChange({g1, g2}, {n1, n2}),
            (Pairs{{"g1", "n2"}, {"g2", "n1"}}));
  PinVariant p1 = V("p1", "L", "https://a/");
  p1.partner_lineage = "M";
  p1.partner_url = "https://m/";
  PinVariant p2 = V("p2", "L", "https://a/");
  PinVariant q1 = p2;
  q1.guid = "q1";
  PinVariant q2 = p1;
  q2.guid = "q2";
  EXPECT_EQ(PairAcrossScopeChange({p1, p2}, {q1, q2}),
            (Pairs{{"p1", "q2"}, {"p2", "q1"}}));
}

// Lineage alone pairs when one record of it is left on each side (Mac
// :65-85): the record changed but it is the same pin.
TEST(PinnedRebindTest, ALineageWithOneRecordOnEachSidePairs) {
  EXPECT_EQ(PairAcrossScopeChange({V("g1", "L", "https://a/")},
                                  {V("n1", "L", "https://changed/")}),
            (Pairs{{"g1", "n1"}}));
}

// More than one left on a side: nothing is guessed (Mac :65-67).
TEST(PinnedRebindTest, NoGreedyLineageMatch) {
  EXPECT_EQ(PairAcrossScopeChange(
                {V("g1", "L", "https://a/"), V("g2", "L", "https://b/")},
                {V("n1", "L", "https://c/")}),
            Pairs{});
  EXPECT_EQ(PairAcrossScopeChange(
                {V("g1", "L", "https://a/"), V("g2", "L", "https://b/")},
                {V("n1", "L", "https://c/"), V("n2", "L", "https://d/")}),
            Pairs{});
}

// The exact variant is taken before the lineage pass: the record that only
// shares the lineage stays unpaired instead of taking the other's record.
TEST(PinnedRebindTest, TheExactVariantIsNotTakenByTheLineagePass) {
  EXPECT_EQ(PairAcrossScopeChange(
                {V("g1", "L", "https://a/"), V("g2", "L", "https://b/")},
                {V("n2", "L", "https://b/")}),
            (Pairs{{"g2", "n2"}}));
}

// Other lineages never pair, and every record pairs at most once.
TEST(PinnedRebindTest, OtherLineagesNeverPair) {
  EXPECT_EQ(PairAcrossScopeChange({V("g1", "L1", "https://a/")},
                                  {V("n1", "L2", "https://a/")}),
            Pairs{});
  EXPECT_EQ(PairAcrossScopeChange(
                {V("g1", "L", "https://a/"), V("g2", "L", "https://a/")},
                {V("n1", "L", "https://a/")}),
            (Pairs{{"g1", "n1"}}));
}

// ---- By the store's map of the change (PairAfterScopeChange) ----

// A member of a split of four and its copy in a split of three: one
// lineage, one page, so their variants are equal here. The map pairs each
// with its own copy, whatever the order after.
TEST(PinnedRebindTest, TheMapPairsAMemberWithItsOwnCopy) {
  const std::vector<PinVariant> four{V("f0", "L", "https://a/"),
                                     V("f3", "L3", "https://d/")};
  const std::vector<PinVariant> three{V("g0", "L", "https://a/")};
  const std::vector<PinVariant> after{V("n3", "L", "https://a/"),
                                      V("n4", "L", "https://a/"),
                                      V("n5", "L3", "https://d/")};
  EXPECT_EQ(
      PairAfterScopeChange(four, after, Pairs{{"f0", "n4"}, {"f3", "n5"}}),
      (Pairs{{"f0", "n4"}, {"f3", "n5"}}));
  EXPECT_EQ(PairAfterScopeChange(three, after, Pairs{{"g0", "n3"}}),
            (Pairs{{"g0", "n3"}}));
  // The variants alone give the four's member the first copy listed.
  EXPECT_EQ(PairAfterScopeChange(four, after, std::nullopt).at("f0"), "n3");
}

// A record the map does not name keeps its guid while it is listed; one
// whose answer is not listed is left unpaired, as is one that is gone.
TEST(PinnedRebindTest, WithAMapAnUnnamedRecordIsItselfOrUnpaired) {
  const std::vector<PinVariant> before{V("A", "L1", "https://a/"),
                                       V("B", "L2", "https://b/"),
                                       V("C", "L3", "https://c/")};
  const std::vector<PinVariant> after{V("A", "L1", "https://a/"),
                                      V("N", "L3", "https://c/")};
  EXPECT_EQ(PairAfterScopeChange(before, after, Pairs{{"B", "GONE"}}),
            (Pairs{{"A", "A"}}));
}

// Several old guids to one new one (a widening that merged equal copies).
TEST(PinnedRebindTest, TheMapPairsMergedCopiesWithTheOne) {
  const std::vector<PinVariant> after{V("M", "L", "https://a/")};
  EXPECT_EQ(PairAfterScopeChange(
                {V("A", "A", "https://a/"), V("B", "B", "https://a/")}, after,
                Pairs{{"A", "M"}, {"B", "M"}}),
            (Pairs{{"A", "M"}, {"B", "M"}}));
}

}  // namespace
}  // namespace phi_client
