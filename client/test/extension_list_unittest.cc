// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The extension list the address row is built from:
// the framework's ListExtensionsJson read (phi_framework_api.h, the row
// format; the rows an experiment saw), Phi's own extensions left out and Mac's
// order.

#include <string>
#include <vector>

#include "client/extension_list.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

constexpr char kA[] = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
constexpr char kB[] = "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";
constexpr char kC[] = "cccccccccccccccccccccccccccccccc";

std::vector<std::string> Ids(const std::vector<ExtensionItem>& items) {
  std::vector<std::string> ids;
  ids.reserve(items.size());
  for (const ExtensionItem& item : items) {
    ids.push_back(item.id);
  }
  return ids;
}

// A row as an experiment saw it.
TEST(ExtensionListTest, ARowOfTheFrameworkIsRead) {
  const std::vector<ExtensionItem> items = ParseExtensionList(
      R"([{"id":"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa","name":"Exp Popup",)"
      R"("version":"1.0","pinned":true,"pinnedIndex":0,"forcePinned":false,)"
      R"("badgeText":"7","badgeBackground":"#FFFF0000",)"
      R"("badgeTextColor":"#FF202124","visible":true,"enabled":false,)"
      R"("grayscale":true}])");
  ASSERT_EQ(1u, items.size());
  ExtensionItem expected;
  expected.id = kA;
  expected.name = "Exp Popup";
  expected.pinned = true;
  expected.pinned_index = 0;
  expected.badge_text = "7";
  expected.badge_background = "#FFFF0000";
  expected.badge_text_color = "#FF202124";
  expected.visible = true;
  expected.enabled = false;
  expected.grayscale = true;
  EXPECT_EQ(expected, items[0]);
}

TEST(ExtensionListTest, MissingFlagsTakeTheirDefaults) {
  const std::vector<ExtensionItem> items = ParseExtensionList(
      R"([{"id":"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa","name":"N"}])");
  ASSERT_EQ(1u, items.size());
  EXPECT_FALSE(items[0].pinned);
  EXPECT_EQ(-1, items[0].pinned_index);
  EXPECT_TRUE(items[0].visible);
  EXPECT_TRUE(items[0].enabled);
  EXPECT_FALSE(items[0].grayscale);
  EXPECT_EQ("", items[0].badge_text);
  // No badge colour (the experiment: "" without a badge).
  EXPECT_EQ("", items[0].badge_background);
}

TEST(ExtensionListTest, AMalformedListIsEmpty) {
  for (const char* json :
       {"", "null", "{}", "[", "not json", "{\"id\":1}", "[1,2]", "[[]]"}) {
    EXPECT_TRUE(ParseExtensionList(json).empty()) << json;
  }
}

TEST(ExtensionListTest, ARowWithoutAValidIdOrNameIsSkipped) {
  const std::vector<ExtensionItem> items = ParseExtensionList(
      R"([{"name":"no id"},)"
      R"({"id":"short","name":"short id"},)"
      R"({"id":"zzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzz","name":"not a..p"},)"
      R"({"id":"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa/","name":"too long"},)"
      R"({"id":"AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA","name":"upper case"},)"
      R"({"id":"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"},)"
      R"({"id":"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa","name":7},)"
      R"(5,)"
      R"({"id":"bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb","name":"kept"}])");
  EXPECT_EQ(std::vector<std::string>{kB}, Ids(items));
}

// Choice: a colour the page could not read is dropped (the stylesheet's
// then), as is a fractional pinnedIndex (the header says integer).
TEST(ExtensionListTest, AColourNotInTheFormAARRGGBBIsDropped) {
  const std::vector<ExtensionItem> items = ParseExtensionList(
      R"([{"id":"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa","name":"N",)"
      R"("badgeBackground":"red","badgeTextColor":"#FF2021"},)"
      R"({"id":"bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb","name":"M",)"
      R"("badgeBackground":"#ffaa00GG","badgeTextColor":"#80aBcDeF"}])");
  ASSERT_EQ(2u, items.size());
  EXPECT_EQ("", items[0].badge_background);
  EXPECT_EQ("", items[0].badge_text_color);
  EXPECT_EQ("", items[1].badge_background);
  EXPECT_EQ("#80aBcDeF", items[1].badge_text_color);
}

// Choice: see above.
TEST(ExtensionListTest, AFractionalPinnedIndexIsMinusOne) {
  const std::vector<ExtensionItem> items = ParseExtensionList(
      R"([{"id":"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa","name":"N",)"
      R"("pinned":true,"pinnedIndex":1.5}])");
  ASSERT_EQ(1u, items.size());
  EXPECT_EQ(-1, items[0].pinned_index);
}

// Mac ExtensionManager.swift:311-327.
TEST(ExtensionListTest, PhisOwnExtensionsAreHiddenAsMacsBuildsHideThem) {
  for (const char* id :
       {"pjlnhbfabokjejbhmgghmjiaknfhnima", "pjgdkljlcbjgedgeppodjijjphfcplno",
        "fenmfiepnpdlhplemgijlimpbebebljo",
        "ickhcgejficcoofnjnnobadfdnfbilnm"}) {
    EXPECT_TRUE(IsHiddenPhiExtension(id, /*canary=*/false)) << id;
  }
  // A Canary build (NIGHTLY_BUILD) hides only one of them.
  EXPECT_TRUE(IsHiddenPhiExtension("fenmfiepnpdlhplemgijlimpbebebljo",
                                   /*canary=*/true));
  EXPECT_FALSE(IsHiddenPhiExtension("pjlnhbfabokjejbhmgghmjiaknfhnima",
                                    /*canary=*/true));
  EXPECT_FALSE(IsHiddenPhiExtension(kA, /*canary=*/false));
}

// Mac ExtensionManager.swift:323-337: pinned first by pinnedIndex, then the
// others by name.
TEST(ExtensionListTest, ShownExtensionsArePinnedFirstThenByName) {
  ExtensionItem a;
  a.id = kA;
  a.name = "Zeta";
  ExtensionItem b;
  b.id = kB;
  b.name = "Alpha";
  ExtensionItem c;
  c.id = kC;
  c.name = "Mid";
  c.pinned = true;
  c.pinned_index = 1;
  ExtensionItem d = a;
  d.id = "dddddddddddddddddddddddddddddddd";
  d.name = "Last pinned";
  d.pinned = true;
  d.pinned_index = 0;
  ExtensionItem hidden = a;
  hidden.id = "fenmfiepnpdlhplemgijlimpbebebljo";
  EXPECT_EQ((std::vector<std::string>{d.id, kC, kB, kA}),
            Ids(ShownExtensions({a, b, c, d, hidden}, /*canary=*/true)));
}

}  // namespace
}  // namespace phi_client
