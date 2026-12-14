// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/i18n.h"

#include <string_view>

#include "client/i18n_catalog.h"
#include "gtest/gtest.h"

// The expected texts are the English of i18n/en/client.json, which the unit
// tests are built from (tools/gen-i18n-catalog.py): Mac's English where the
// key is Mac's (Resources/Localizable.xcstrings, the keys' notes in
// i18n/notes/client.json). The rules of lookup, formatting and plurals are
// those of i18n/README.md and ui/src/shared/i18n/ (the page's side).

namespace phi_client::i18n {
namespace {

class I18nTest : public testing::Test {
 protected:
  // Every test starts and ends in English, the language at start.
  void SetUp() override { SetLanguage("en"); }
  void TearDown() override { SetLanguage("en"); }
};

TEST_F(I18nTest, AKnownKeyGivesItsEnglishText) {
  // Mac: Localizable.xcstrings, localData.compatibilityAlert.*.
  EXPECT_EQ("Update Phi to Open Local Data",
            T("localData.compatibilityAlert.updateRequiredTitle"));
  EXPECT_EQ("OK", T("localData.compatibilityAlert.dismissButton"));
}

TEST_F(I18nTest, TextsOutsideAsciiAreUtf8) {
  // Mac: LocalStore.swift:262-267; U+2019 as UTF-8.
  EXPECT_EQ("Phi Couldn\xE2\x80\x99t Open Local Browser Data",
            T("localData.openFailedAlert.title"));
}

TEST_F(I18nTest, AnUnknownKeyGivesTheKeyItself) {
  // Windows: phi_i18n.cc PhiStr, the key comes back visibly.
  EXPECT_EQ("no.such.key", T("no.such.key"));
  EXPECT_EQ("", T(""));
}

TEST_F(I18nTest, ALanguageWithoutACatalogShowsEnglish) {
  SetLanguage("xx-Unknown");
  EXPECT_EQ("en", Language());
  EXPECT_EQ("OK", T("localData.compatibilityAlert.dismissButton"));
}

TEST_F(I18nTest, TheLanguageIsEnglishAtStartAndSetToOneWithACatalog) {
  EXPECT_EQ("en", Language());
  for (const Catalog& catalog : Catalogs()) {
    SetLanguage(catalog.language);
    EXPECT_EQ(catalog.language, Language());
  }
}

TEST_F(I18nTest, EnglishIsTheFirstCatalogAndItsKeysAreSorted) {
  ASSERT_FALSE(Catalogs().empty());
  EXPECT_EQ("en", Catalogs()[0].language);
  EXPECT_FALSE(CatalogFor("en").empty());
  EXPECT_TRUE(CatalogFor("xx-Unknown").empty());
  std::string_view previous;
  for (const CatalogEntry& entry : CatalogFor("en")) {
    EXPECT_LT(previous, entry.key);
    previous = entry.key;
  }
}

TEST_F(I18nTest, TfFillsThePositionsOfTheText) {
  // Mac: settings.spaces.deleteConfirmation.title, "Delete U+201C %@ U+201D?".
  EXPECT_EQ("Delete \xE2\x80\x9CWork\xE2\x80\x9D?",
            Tf("settings.spaces.deleteConfirmation.title", {"Work"}));
  // An argument is inserted as it is, braces and all.
  EXPECT_EQ("Delete \xE2\x80\x9C{1}\xE2\x80\x9D?",
            Tf("settings.spaces.deleteConfirmation.title", {"{1}", "x"}));
}

TEST_F(I18nTest, FormatPutsEachArgumentAtItsPosition) {
  EXPECT_EQ("b then a", Format("{1} then {0}", {"a", "b"}));
  EXPECT_EQ("a, a and b", Format("{0}, {0} and {1}", {"a", "b"}));
  EXPECT_EQ("no positions", Format("no positions", {"a"}));
  EXPECT_EQ("", Format("", {}));
}

TEST_F(I18nTest, FormatLeavesAPositionWithoutAnArgumentEmpty) {
  // The page's format() (ui/src/shared/i18n/index.ts); Windows keeps it.
  EXPECT_EQ("a and .", Format("{0} and {1}.", {"a"}));
  EXPECT_EQ("[]", Format("[{99999999999999999999999}]", {"a"}));
}

TEST_F(I18nTest, FormatLeavesBracesThatAreNoPositionAsTheyAre) {
  EXPECT_EQ("{} {x} {-1} { 0} {0 } a{",
            Format("{} {x} {-1} { 0} {0 } {0}{", {"a"}));
  EXPECT_EQ("}{a}", Format("}{{0}}", {"a"}));
}

TEST_F(I18nTest, EnglishTakesTheOneFormForExactlyOne) {
  // i18n/README.md rule 4; the page's tn uses Intl.PluralRules("en").
  EXPECT_EQ(PluralForm::kOther, PluralFor("en", 0));
  EXPECT_EQ(PluralForm::kOne, PluralFor("en", 1));
  EXPECT_EQ(PluralForm::kOther, PluralFor("en", 2));
  EXPECT_EQ(PluralForm::kOther, PluralFor("en", -1));
}

TEST_F(I18nTest, TnOfABaseTheCatalogLacksGivesTheChosenKey) {
  EXPECT_EQ("no.such.count.one", Tn("no.such.count", 1, {"1"}));
  EXPECT_EQ("no.such.count.other", Tn("no.such.count", 2, {"2"}));
  EXPECT_EQ("no.such.count.other", Tn("no.such.count", 0, {}));
}

}  // namespace
}  // namespace phi_client::i18n
