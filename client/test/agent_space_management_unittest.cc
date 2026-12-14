// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// agentSpace.spaces.create, .update and .delete over a fake of the user's
// Spaces. The Mac lines are of phibrowser-mac f616b194,
// Sources/States/AgentSpace/AgentSpaceRouter+Management.swift (MM).

#include "client/agent_space_management.h"

#include <optional>
#include <string>
#include <vector>

#include "client/agent_user_space.h"
#include "client/agent_verbs.h"
#include "client/profile_list.h"
#include "client/space_model.h"
#include "client/test/fake_access.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

constexpr char kCreate[] = "agentSpace.spaces.create";
constexpr char kUpdate[] = "agentSpace.spaces.update";
constexpr char kDelete[] = "agentSpace.spaces.delete";

class FakeUserSpaces : public AgentUserSpaceHost {
 public:
  FakeUserSpaces() {
    SpaceInfo work;
    work.id = "work";
    work.name = "Work";
    work.icon = "phi:phi-icon-mail";
    work.theme = "mint";
    work.profile_id = "Profile 1";
    stored = {work};
    SpaceInfo home;
    home.id = "default-space";
    home.name = "Home";
    home.profile_id = "Default";
    stored.push_back(home);
  }
  SpaceKind KindOfSpace(const std::string& space_id) const override {
    if (IsAgentSpaceId(space_id)) {
      return SpaceKind::kAgent;
    }
    if (IsIncognitoSpaceId(space_id)) {
      return SpaceKind::kIncognito;
    }
    return StoredSpace(space_id) ? SpaceKind::kStored : SpaceKind::kNone;
  }
  const SpaceInfo* StoredSpace(const std::string& space_id) const override {
    for (const SpaceInfo& space : stored) {
      if (space.id == space_id) {
        return &space;
      }
    }
    return nullptr;
  }
  std::vector<ProfileInfo> SpaceProfiles() const override { return profiles; }
  std::string ActiveSpace() const override { return active; }
  std::string ProfileOfUserSpace(const std::string& space_id) const override {
    if (IsIncognitoSpaceId(space_id)) {
      return kIncognitoSpaceProfileId;
    }
    if (IsAgentSpaceId(space_id)) {
      return "Profile 1";
    }
    const SpaceInfo* space = StoredSpace(space_id);
    return space ? space->profile_id : "";
  }
  std::string CreateUserSpace(const SpaceInfo& space, bool activate) override {
    created.push_back(space);
    activated.push_back(activate);
    if (refuse) {
      return "";
    }
    SpaceInfo made = space;
    made.id = "new-" + std::to_string(created.size());
    stored.push_back(made);
    return made.id;
  }
  void UpdateUserSpace(const std::string& space_id,
                       const std::optional<std::string>& name,
                       const std::optional<std::string>& icon,
                       const std::optional<std::string>& theme) override {
    updates.push_back({space_id, name, icon, theme});
    for (SpaceInfo& space : stored) {
      if (space.id == space_id) {
        space.name = name.value_or(space.name);
        space.icon = icon.value_or(space.icon);
        space.theme = theme.value_or(space.theme);
      }
    }
  }

  struct Update {
    std::string space_id;
    std::optional<std::string> name;
    std::optional<std::string> icon;
    std::optional<std::string> theme;
  };
  std::vector<SpaceInfo> stored;
  std::vector<ProfileInfo> profiles = {{"Default", "Person 1", true},
                                       {"Profile 1", "Work person", true}};
  std::string active = "work";
  bool refuse = false;
  std::vector<SpaceInfo> created;
  std::vector<bool> activated;
  std::vector<Update> updates;
};

class AgentSpaceManagementTest : public testing::Test {
 protected:
  AgentSpaceManagementTest() {
    preferences_.SetSetting(kAgentUserSpaceOperationsEnabled, true);
  }
  AgentVerbResult Run(const char* type, const std::string& payload) {
    return RunAgentSpaceManagementVerb(&spaces_, &preferences_, type, payload);
  }
  static void ExpectReason(const AgentVerbResult& result, const char* reason) {
    EXPECT_FALSE(result.ok);
    EXPECT_EQ(AgentErrorCode::kInvalidPayload, result.code);
    EXPECT_EQ(reason, result.reason);
  }

  FakeUserSpaces spaces_;
  FakePreferences preferences_;
};

TEST_F(AgentSpaceManagementTest, OnlyTheThreeVerbsAreHandledHere) {
  EXPECT_TRUE(IsAgentSpaceManagementVerb(kCreate));
  EXPECT_TRUE(IsAgentSpaceManagementVerb(kUpdate));
  EXPECT_TRUE(IsAgentSpaceManagementVerb(kDelete));
  EXPECT_FALSE(IsAgentSpaceManagementVerb("agentSpace.spaces.list"));
  EXPECT_FALSE(IsAgentSpaceManagementVerb("agentSpace.create"));
}

// Mac R:65-80, MM:40-48: the switch comes before the payload, so
// even a broken payload is answered user_space_operations_disabled, and
// nothing reaches the Spaces.
TEST_F(AgentSpaceManagementTest, TheSwitchOffRefusesEachVerbFirst) {
  preferences_.SetSetting(kAgentUserSpaceOperationsEnabled, false);
  for (const char* type : {kCreate, kUpdate, kDelete}) {
    for (const char* payload :
         {R"({"name":"New","spaceId":"work"})", "not json", "{}"}) {
      const AgentVerbResult result = Run(type, payload);
      EXPECT_FALSE(result.ok) << type << " " << payload;
      EXPECT_EQ(AgentErrorCode::kUserSpaceOperationsDisabled, result.code)
          << type << " " << payload;
    }
  }
  // No preferences at all refuses as well.
  EXPECT_EQ(AgentErrorCode::kUserSpaceOperationsDisabled,
            RunAgentSpaceManagementVerb(&spaces_, nullptr, kCreate,
                                        R"({"name":"New"})")
                .code);
  EXPECT_TRUE(spaces_.created.empty());
  EXPECT_TRUE(spaces_.updates.empty());
}

// --- spaces.create (MM:89-152) ---------------------------------------------

TEST_F(AgentSpaceManagementTest, CreateMakesASpaceAndAnswersWhatLanded) {
  const AgentVerbResult result = Run(
      kCreate,
      R"({"name":"  Trips  ","themeId":"coral","iconName":"phi:phi-icon-sun"})");
  ASSERT_TRUE(result.ok) << result.reason;
  ASSERT_EQ(1u, spaces_.created.size());
  const SpaceInfo& made = spaces_.created[0];
  EXPECT_EQ("Trips", made.name);  // Trimmed (MM:97).
  EXPECT_EQ("coral", made.theme);
  // The colour is the theme's light overlay (MM:138-140; themes.ts:49).
  EXPECT_EQ("#FF6666", made.color);
  EXPECT_EQ("phi:phi-icon-sun", made.icon);
  EXPECT_EQ("Profile 1", made.profile_id);  // The active Space's.
  EXPECT_FALSE(spaces_.activated[0]);       // MM:111: off by default.
  EXPECT_EQ(R"({"iconName":"phi:phi-icon-sun","profileId":"Profile 1",)"
            R"("spaceId":"new-1","themeId":"coral"})",
            result.fields_json);
}

TEST_F(AgentSpaceManagementTest, CreateActivatesOnlyWhenAsked) {
  ASSERT_TRUE(Run(kCreate, R"({"name":"A","activate":true})").ok);
  ASSERT_TRUE(Run(kCreate, R"({"name":"B","activate":false})").ok);
  // Not a bool: Mac's `as? Bool ?? false`.
  ASSERT_TRUE(Run(kCreate, R"({"name":"C","activate":"yes"})").ok);
  EXPECT_EQ((std::vector<bool>{true, false, false}), spaces_.activated);
}

TEST_F(AgentSpaceManagementTest, CreateNeedsANonEmptyName) {
  for (const char* payload :
       {"{}", R"({"name":"   "})", R"({"name":7})", "not json", "[]"}) {
    const AgentVerbResult result = Run(kCreate, payload);
    EXPECT_FALSE(result.ok) << payload;
    EXPECT_EQ(AgentErrorCode::kInvalidPayload, result.code) << payload;
  }
  EXPECT_TRUE(spaces_.created.empty());
}

// Without a theme: Mac pins the global theme (MM:137); Linux has none, the
// default theme the page draws (themes.ts:54). Without an icon: Mac's
// default (IconPickerSelection.swift:16-17).
TEST_F(AgentSpaceManagementTest, CreateFillsTheDefaults) {
  const AgentVerbResult result = Run(kCreate, R"({"name":"Plain"})");
  ASSERT_TRUE(result.ok);
  EXPECT_EQ("pure", spaces_.created[0].theme);
  EXPECT_EQ("#FFFFFF", spaces_.created[0].color);
  EXPECT_EQ("phi:phi-icon-view-grid-add", spaces_.created[0].icon);
  EXPECT_NE(
      std::string::npos,
      result.fields_json.find(R"("iconName":"phi:phi-icon-view-grid-add")"));
  EXPECT_NE(std::string::npos, result.fields_json.find(R"("themeId":"pure")"));
}

TEST_F(AgentSpaceManagementTest, CreateTakesAProfileByIdOrName) {
  ASSERT_TRUE(Run(kCreate, R"({"name":"A","profileId":"Default"})").ok);
  ASSERT_TRUE(Run(kCreate, R"({"name":"B","profileId":"Work person"})").ok);
  EXPECT_EQ("Default", spaces_.created[0].profile_id);
  EXPECT_EQ("Profile 1", spaces_.created[1].profile_id);
  ExpectReason(Run(kCreate, R"({"name":"C","profileId":"Nobody"})"),
               "unknown_profile");
  EXPECT_EQ(2u, spaces_.created.size());
}

// MM:125-132: the active Space's profile, unless it is an Incognito Space
// (or there is none): then the first profile.
TEST_F(AgentSpaceManagementTest, CreateWithoutAProfileFollowsTheActiveSpace) {
  spaces_.active = "space.incognito.1";
  ASSERT_TRUE(Run(kCreate, R"({"name":"A"})").ok);
  spaces_.active = "";
  ASSERT_TRUE(Run(kCreate, R"({"name":"B"})").ok);
  spaces_.active = "agentspace-1";
  ASSERT_TRUE(Run(kCreate, R"({"name":"C"})").ok);
  EXPECT_EQ("Default", spaces_.created[0].profile_id);
  EXPECT_EQ("Default", spaces_.created[1].profile_id);
  EXPECT_EQ("Profile 1", spaces_.created[2].profile_id);
}

TEST_F(AgentSpaceManagementTest, CreateRefusesABadThemeColourOrIcon) {
  ExpectReason(Run(kCreate, R"({"name":"A","themeId":"neon"})"),
               "unknown_theme");
  ExpectReason(Run(kCreate, R"({"name":"A","colorHex":"#12345"})"),
               "invalid_color");
  ExpectReason(Run(kCreate, R"({"name":"A","iconName":"Not An Icon!"})"),
               "invalid_icon");
  EXPECT_TRUE(spaces_.created.empty());
}

TEST_F(AgentSpaceManagementTest, CreateRefusedByTheStoreSaysSo) {
  spaces_.refuse = true;
  ExpectReason(Run(kCreate, R"({"name":"A"})"), "no_account");  // MM:141-144
}

// --- the fields both take (MM:208-266) --------------------------------------

TEST_F(AgentSpaceManagementTest, AThemeIsNamedByIdOrNameInAnyCase) {
  ASSERT_TRUE(Run(kCreate, R"({"name":"A","themeId":"Petal"})").ok);
  ASSERT_TRUE(Run(kCreate, R"({"name":"B","themeId":" IRIS "})").ok);
  // themeId wins over colorHex (MM:206-207).
  ASSERT_TRUE(
      Run(kCreate, R"({"name":"C","themeId":"mist","colorHex":"#FF0000"})").ok);
  EXPECT_EQ("petal", spaces_.created[0].theme);
  EXPECT_EQ("iris", spaces_.created[1].theme);
  EXPECT_EQ("mist", spaces_.created[2].theme);
}

// Mac BrowserMigrationPlanner.swift:339-385: the nearest hue among the
// themes but the default; a grey, dark or pale colour is the default.
TEST_F(AgentSpaceManagementTest, AColourSnapsToTheNearestThemeByHue) {
  EXPECT_EQ("coral", NearestThemeId("#E01010"));
  EXPECT_EQ("mint", NearestThemeId("22AA22"));
  EXPECT_EQ("aqua", NearestThemeId("#10E0E8"));
  EXPECT_EQ("iris", NearestThemeId("#3020F0"));
  EXPECT_EQ("amber", NearestThemeId("#F0C020"));
  EXPECT_EQ("petal", NearestThemeId("#C040F0"));
  EXPECT_EQ("mist", NearestThemeId("#40A8F0"));
  EXPECT_EQ("pure", NearestThemeId("#808080"));  // No saturation.
  EXPECT_EQ("pure", NearestThemeId("#100000"));  // Too dark.
  ASSERT_TRUE(Run(kCreate, R"({"name":"A","colorHex":"e01010"})").ok);
  EXPECT_EQ("coral", spaces_.created[0].theme);
}

// Mac MM:241-271 normalizedIconStorageValue, lookup by lookup against the
// catalogs (PhiIconCatalog.swift:183-197, exact and case-sensitive): the
// storage form with an asset or legacy name (IconPickerSelection.swift:
// 40-46) or an emoji id (:48-53), then the value without "phi:" and "emoji:"
// as an asset name, a legacy asset name, a catalog name, or either name after
// "phi-icon-"; then as emoji code points in any case (MM:263-266); then as
// the emoji's own text, variation selectors ignored, skin variants included
// (MM:267-269, EmojiCatalog.swift:41-61).
struct IconCase {
  const char* sent;
  const char* stored;
};
constexpr IconCase kAcceptedIcons[] = {
    {"phi:phi-icon-mail", "phi:phi-icon-mail"},  // The storage form.
    {"phi:phi-icon-47", "phi:phi-icon-mail"},    // Its legacy number.
    {"phi-icon-mail", "phi:phi-icon-mail"},      // The asset name.
    {"phi-icon-47", "phi:phi-icon-mail"},        // The legacy asset name.
    {"mail", "phi:phi-icon-mail"},               // The catalog name.
    {"47", "phi:phi-icon-mail"},                 // The legacy number.
    {"phi:mail", "phi:phi-icon-mail"},
    {"phi:47", "phi:phi-icon-mail"},
    {"emoji:mail", "phi:phi-icon-mail"},  // MM:255-257 drops "emoji:" too.
    {" mail ", "phi:phi-icon-mail"},      // MM:249 trims.
    {"\tmail\n", "phi:phi-icon-mail"},
    {"A", "phi:phi-icon-letter-a"},         // A name that is not the slug,
    {"letter-a", "phi:phi-icon-letter-a"},  // and the slug (MM:260).
    {"?", "phi:phi-icon-question-mark"},
    // The name "1" before the legacy number 1 (MM:258-260), and the legacy
    // asset name "phi-icon-1" before the name.
    {"1", "phi:phi-icon-number-1"},
    {"phi:1", "phi:phi-icon-number-1"},
    {"phi-icon-1", "phi:phi-icon-rss"},
    {"phi:phi-icon-1", "phi:phi-icon-rss"},
    // Emoji.
    {"emoji:1F680", "emoji:1F680"},             // The storage form.
    {"1F680", "emoji:1F680"},                   // Code points,
    {"1f680", "emoji:1F680"},                   // in any case,
    {"emoji:1f680", "emoji:1F680"},             // also after the prefix.
    {"phi:1F680", "emoji:1F680"},               // MM:255-257 drops "phi:" too.
    {"1f44d-1f3fb", "emoji:1F44D-1F3FB"},       // A skin variant's.
    {"emoji:1F977", "emoji:1F977"},             // The Incognito Space's.
    {"\xF0\x9F\x9A\x80", "emoji:1F680"},        // The text,
    {"emoji:\xF0\x9F\x9A\x80", "emoji:1F680"},  // after a prefix,
    {"phi:\xF0\x9F\x9A\x80", "emoji:1F680"},
    {" \xF0\x9F\x9A\x80 ", "emoji:1F680"},                      // trimmed.
    {"\xF0\x9F\x91\x8D\xF0\x9F\x8F\xBB", "emoji:1F44D-1F3FB"},  // Skin.
    {"\xF0\x9F\x91\xA9\xE2\x80\x8D\xF0\x9F\x92\xBB",
     "emoji:1F469-200D-1F4BB"},                                 // ZWJ.
    {"\xF0\x9F\x87\xAF\xF0\x9F\x87\xB5", "emoji:1F1EF-1F1F5"},  // Flag.
    // A heart with or without its selector (EmojiCatalog.swift:42, :59-61).
    {"\xE2\x9D\xA4", "emoji:2764-FE0F"},
    {"\xE2\x9D\xA4\xEF\xB8\x8F", "emoji:2764-FE0F"},
};
constexpr const char* kRefusedIcons[] = {
    "Not An Icon!",
    "unicorn",
    "phi:unicorn",
    // No such legacy number.
    "phi-icon-99",
    "99",
    "phi:99",
    "phi:phi-icon-99",
    // Another case.
    "Mail",
    "MAIL",
    "phi:phi-icon-Mail",
    "a",
    // Prefixes alone, a doubled prefix, a space inside.
    "phi:",
    "phi-icon-",
    "phi-icon-phi-icon-mail",
    "a b",
    // No emoji of the catalog: an id it lacks (only the fully-qualified
    // heart is in it), a broken id, another spelling of code points, two
    // emoji, an emoji with a letter, a prefix alone.
    "emoji:2764",
    "2764",
    "1F680-",
    "U+1F680",
    "0x1F680",
    "\xF0\x9F\x9A\x80\xF0\x9F\x9A\x80",
    "\xF0\x9F\x9A\x80\x61",  // An emoji and "a".
    "emoji:",
    "emoji:unicorn",
};

std::string IconPayload(const char* head, const char* icon) {
  std::string escaped;
  for (const char* c = icon; *c; ++c) {
    if (*c == '\t') {
      escaped += "\\t";
    } else if (*c == '\n') {
      escaped += "\\n";
    } else {
      escaped += *c;
    }
  }
  return std::string(head) + R"("iconName":")" + escaped + "\"}";
}

TEST_F(AgentSpaceManagementTest, CreateStoresEachSpellingAsTheCatalogIcon) {
  for (const IconCase& icon : kAcceptedIcons) {
    const AgentVerbResult result =
        Run(kCreate, IconPayload(R"({"name":"A",)", icon.sent));
    ASSERT_TRUE(result.ok) << icon.sent << " " << result.reason;
    EXPECT_EQ(icon.stored, spaces_.created.back().icon) << icon.sent;
    EXPECT_NE(std::string::npos,
              result.fields_json.find(std::string(R"("iconName":")") +
                                      icon.stored + "\""))
        << icon.sent;
  }
}

TEST_F(AgentSpaceManagementTest, CreateRefusesAnIconTheCatalogLacks) {
  for (const char* icon : kRefusedIcons) {
    ExpectReason(Run(kCreate, IconPayload(R"({"name":"A",)", icon)),
                 "invalid_icon");
  }
  EXPECT_TRUE(spaces_.created.empty());
}

// MM:233-234: an empty or blank iconName names none: the default icon.
TEST_F(AgentSpaceManagementTest, CreateWithABlankIconTakesTheDefault) {
  ASSERT_TRUE(Run(kCreate, R"({"name":"A","iconName":"  "})").ok);
  EXPECT_EQ("phi:phi-icon-view-grid-add", spaces_.created[0].icon);
}

TEST_F(AgentSpaceManagementTest, UpdateStoresEachSpellingAsTheCatalogIcon) {
  for (const IconCase& icon : kAcceptedIcons) {
    const AgentVerbResult result =
        Run(kUpdate, IconPayload(R"({"spaceId":"work",)", icon.sent));
    ASSERT_TRUE(result.ok) << icon.sent << " " << result.reason;
    EXPECT_EQ(icon.stored, spaces_.updates.back().icon) << icon.sent;
    // The answer carries the stored value (MM:189-191).
    EXPECT_NE(std::string::npos,
              result.fields_json.find(std::string(R"("iconName":")") +
                                      icon.stored + "\""))
        << icon.sent;
  }
}

TEST_F(AgentSpaceManagementTest, UpdateRefusesAnIconTheCatalogLacks) {
  for (const char* icon : kRefusedIcons) {
    ExpectReason(
        Run(kUpdate, IconPayload(R"({"spaceId":"work","name":"X",)", icon)),
        "invalid_icon");
  }
  EXPECT_TRUE(spaces_.updates.empty());
  EXPECT_EQ("Work", spaces_.stored[0].name);
}

// --- spaces.update (MM:154-195) --------------------------------------------

TEST_F(AgentSpaceManagementTest, UpdateWritesEachFieldAndAnswersWhatLanded) {
  const AgentVerbResult result = Run(
      kUpdate, R"({"spaceId":"work","name":" Office ","colorHex":"#3020F0",)"
               R"("iconName":"bell"})");
  ASSERT_TRUE(result.ok) << result.reason;
  ASSERT_EQ(1u, spaces_.updates.size());
  EXPECT_EQ("work", spaces_.updates[0].space_id);
  EXPECT_EQ("Office", spaces_.updates[0].name);
  EXPECT_EQ("phi:phi-icon-bell", spaces_.updates[0].icon);
  EXPECT_EQ("iris", spaces_.updates[0].theme);
  EXPECT_EQ(R"({"iconName":"phi:phi-icon-bell","themeId":"iris"})",
            result.fields_json);
}

// The answer carries the theme the Space has (Mac resolvedThemeId) and an
// iconName only when one was given; an empty name renames nothing.
TEST_F(AgentSpaceManagementTest, UpdateOfTheNameAloneAnswersTheTheme) {
  const AgentVerbResult result =
      Run(kUpdate, R"({"spaceId":"work","name":"Desk"})");
  ASSERT_TRUE(result.ok);
  EXPECT_EQ(R"({"themeId":"mint"})", result.fields_json);
  EXPECT_EQ("Desk", spaces_.updates[0].name);
  EXPECT_EQ(std::nullopt, spaces_.updates[0].icon);
  EXPECT_EQ(std::nullopt, spaces_.updates[0].theme);

  const AgentVerbResult blank =
      Run(kUpdate, R"({"spaceId":"default-space","name":"  "})");
  ASSERT_TRUE(blank.ok);
  // No pinned theme: the default one the page draws.
  EXPECT_EQ(R"({"themeId":"pure"})", blank.fields_json);
  EXPECT_EQ(std::nullopt, spaces_.updates[1].name);
}

// MM:167-178: every field is checked before anything is written.
TEST_F(AgentSpaceManagementTest, UpdateWithOneBadFieldChangesNothing) {
  ExpectReason(
      Run(kUpdate, R"({"spaceId":"work","name":"X","themeId":"neon"})"),
      "unknown_theme");
  ExpectReason(
      Run(kUpdate, R"({"spaceId":"work","name":"X","colorHex":"red"})"),
      "invalid_color");
  ExpectReason(
      Run(kUpdate,
          R"({"spaceId":"work","themeId":"mist","iconName":"unicorn"})"),
      "invalid_icon");
  EXPECT_TRUE(spaces_.updates.empty());
  EXPECT_EQ("Work", spaces_.stored[0].name);
}

// MM:158-166, and Linux's stricter choice: an Incognito Space is
// not one the agent may change.
TEST_F(AgentSpaceManagementTest, UpdateRefusesAnyButAStoredSpace) {
  for (const char* payload : {"{}", R"({"spaceId":7})", "not json"}) {
    const AgentVerbResult result = Run(kUpdate, payload);
    EXPECT_EQ(AgentErrorCode::kInvalidPayload, result.code) << payload;
    EXPECT_EQ("", result.reason) << payload;
  }
  ExpectReason(Run(kUpdate, R"({"spaceId":"nowhere","name":"X"})"),
               "unknown_space");
  ExpectReason(Run(kUpdate, R"({"spaceId":"agentspace-1","name":"X"})"),
               "agent_space");
  ExpectReason(Run(kUpdate, R"({"spaceId":"space.incognito.1","name":"X"})"),
               "unknown_space");
  EXPECT_TRUE(spaces_.updates.empty());
}

// --- spaces.delete ----------------------------------------------------------

TEST_F(AgentSpaceManagementTest, DeleteIsAlwaysRefused) {
  for (const char* payload : {R"({"spaceId":"work"})", "{}", "not json"}) {
    const AgentVerbResult result = Run(kDelete, payload);
    EXPECT_FALSE(result.ok);
    EXPECT_EQ(AgentErrorCode::kTestRigOnly, result.code) << payload;
  }
  EXPECT_EQ(2u, spaces_.stored.size());
}

TEST_F(AgentSpaceManagementTest, WithoutTheSpacesTheVerbsAreInternal) {
  EXPECT_EQ(AgentErrorCode::kInternal,
            RunAgentSpaceManagementVerb(nullptr, &preferences_, kCreate,
                                        R"({"name":"A"})")
                .code);
}

}  // namespace
}  // namespace phi_client
