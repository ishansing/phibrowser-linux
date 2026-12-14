// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/emoji_catalog.h"

#include <string>

#include "gtest/gtest.h"

namespace phi_client {
namespace {

// UTF-8 of the emoji the tests use.
constexpr char kRocket[] = "\xF0\x9F\x9A\x80";  // 1F680
constexpr char kThumbsUpLight[] = "\xF0\x9F\x91\x8D\xF0\x9F\x8F\xBB";
constexpr char kWomanTechnologist[] =  // ZWJ
    "\xF0\x9F\x91\xA9\xE2\x80\x8D\xF0\x9F\x92\xBB";
constexpr char kFlagJapan[] = "\xF0\x9F\x87\xAF\xF0\x9F\x87\xB5";
constexpr char kKeycapHash[] = "#\xEF\xB8\x8F\xE2\x83\xA3";  // 0023-FE0F-20E3
constexpr char kHeart[] = "\xE2\x9D\xA4";                    // 2764
constexpr char kVs16[] = "\xEF\xB8\x8F";                     // FE0F
constexpr char kVs15[] = "\xEF\xB8\x8E";                     // FE0E

TEST(EmojiCatalogTest, TheTextOfEachKindOfId) {
  EXPECT_EQ(kRocket, EmojiTextForId("1F680"));
  EXPECT_EQ(kThumbsUpLight, EmojiTextForId("1F44D-1F3FB"));  // A skin variant.
  EXPECT_EQ(kWomanTechnologist, EmojiTextForId("1F469-200D-1F4BB"));
  EXPECT_EQ(kFlagJapan, EmojiTextForId("1F1EF-1F1F5"));
  EXPECT_EQ(kKeycapHash, EmojiTextForId("0023-FE0F-20E3"));
  EXPECT_EQ(std::string(kHeart) + kVs16, EmojiTextForId("2764-FE0F"));
}

TEST(EmojiCatalogTest, TheBuiltInSpaceIconsAreInTheCatalog) {
  EXPECT_EQ("\xF0\x9F\xA5\xB7", EmojiTextForId("1F977"));  // Incognito.
  EXPECT_EQ("\xF0\x9F\xA4\x96", EmojiTextForId("1F916"));  // Agent.
}

TEST(EmojiCatalogTest, AnIdNotInTheCatalogHasNoText) {
  EXPECT_EQ("", EmojiTextForId("1f680"));         // Exact, as Mac text(for:).
  EXPECT_EQ("", EmojiTextForId("23-FE0F-20E3"));  // Not padded.
  EXPECT_EQ("", EmojiTextForId("2764"));  // Only the fully-qualified one.
  EXPECT_EQ("", EmojiTextForId("1F680-1F680"));
  EXPECT_EQ("", EmojiTextForId("0041"));
  EXPECT_EQ("", EmojiTextForId(""));
  EXPECT_EQ("", EmojiTextForId(kRocket));
}

TEST(EmojiCatalogTest, TheIdOfEachKindOfText) {
  EXPECT_EQ("1F680", EmojiIdForText(kRocket));
  EXPECT_EQ("1F44D-1F3FB", EmojiIdForText(kThumbsUpLight));
  EXPECT_EQ("1F469-200D-1F4BB", EmojiIdForText(kWomanTechnologist));
  EXPECT_EQ("1F1EF-1F1F5", EmojiIdForText(kFlagJapan));
  EXPECT_EQ("0023-FE0F-20E3", EmojiIdForText(kKeycapHash));
}

TEST(EmojiCatalogTest, VariationSelectorsAreIgnored) {
  EXPECT_EQ("2764-FE0F", EmojiIdForText(kHeart));
  EXPECT_EQ("2764-FE0F", EmojiIdForText(std::string(kHeart) + kVs16));
  EXPECT_EQ("2764-FE0F", EmojiIdForText(std::string(kHeart) + kVs15));
  EXPECT_EQ("1F680", EmojiIdForText(std::string(kRocket) + kVs16));
  EXPECT_EQ("0023-FE0F-20E3", EmojiIdForText("#\xE2\x83\xA3"));
}

TEST(EmojiCatalogTest, TextThatIsNoCatalogEmojiHasNoId) {
  EXPECT_EQ("", EmojiIdForText(""));
  EXPECT_EQ("", EmojiIdForText(kVs16));
  EXPECT_EQ("", EmojiIdForText("#"));
  EXPECT_EQ("", EmojiIdForText("1F680"));
  EXPECT_EQ("", EmojiIdForText(std::string(kRocket) + kRocket));
  EXPECT_EQ("", EmojiIdForText(std::string(kRocket) + " "));
  EXPECT_EQ("", EmojiIdForText("\xF0\x9F\x9A"));              // Cut short.
  EXPECT_EQ("", EmojiIdForText("\xC0\xA3"));                  // Overlong "#".
  EXPECT_EQ("", EmojiIdForText("\xED\xA0\xBD\xED\xBA\x80"));  // Surrogates.
}

}  // namespace
}  // namespace phi_client
