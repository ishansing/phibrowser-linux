// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The client's one list of profiles: read from the
// framework's ListProfilesJson (phi_framework_api.h:952-956:
// [{"id":"Default","name":"Person 1","loaded":true}, ...]), kept when an
// answer cannot be read, with the count of Spaces bound to each profile (Mac
// ProfilesSettingsView.swift:179, spaceManager.spaces filtered by profileId).

#include "client/profile_list.h"

#include <algorithm>
#include <string>
#include <vector>

#include "client/space_model.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

constexpr char kTwo[] = R"([{"id":"Default","name":"Person 1","loaded":true},)"
                        R"({"id":"Profile 1","name":"Work","loaded":false}])";

SpaceInfo SpaceOf(const std::string& id, const std::string& profile) {
  SpaceInfo space;
  space.id = id;
  space.profile_id = profile;
  return space;
}

TEST(ProfileListTest, ReadsIdNameAndLoaded) {
  ProfileList list;
  ASSERT_TRUE(list.Update(kTwo));
  ASSERT_EQ(list.profiles().size(), 2u);
  EXPECT_EQ(list.profiles()[0].id, "Default");
  EXPECT_EQ(list.profiles()[0].name, "Person 1");
  EXPECT_TRUE(list.profiles()[0].loaded);
  EXPECT_EQ(list.profiles()[1].id, "Profile 1");
  EXPECT_EQ(list.profiles()[1].name, "Work");
  EXPECT_FALSE(list.profiles()[1].loaded);
}

// The framework lists profiles in hash order and Mac does not sort
// (ProfileManager.swift:132-149), so the order is Linux's own choice:
// Default first, the others by their id read naturally.
std::vector<std::string> Ids(const ProfileList& list) {
  std::vector<std::string> ids;
  for (const ProfileInfo& profile : list.profiles()) {
    ids.push_back(profile.id);
  }
  return ids;
}

TEST(ProfileListTest, TheOrderIsDefaultFirstThenTheIdsReadNaturally) {
  const std::vector<std::string> sorted = {"Default", "Profile 2", "Profile 10",
                                           "Profile 11"};
  for (const char* shuffled :
       {R"([{"id":"Profile 11","name":"d"},{"id":"Profile 2","name":"b"},)"
        R"({"id":"Default","name":"a"},{"id":"Profile 10","name":"c"}])",
        R"([{"id":"Profile 10","name":"c"},{"id":"Profile 11","name":"d"},)"
        R"({"id":"Profile 2","name":"b"},{"id":"Default","name":"a"}])"}) {
    ProfileList list;
    ASSERT_TRUE(list.Update(shuffled));
    EXPECT_EQ(Ids(list), sorted) << shuffled;
    const auto entries = list.Entries({});
    ASSERT_EQ(entries.size(), 4u);
    EXPECT_EQ(entries[0].id, "Default");
    EXPECT_EQ(entries[3].id, "Profile 11");
  }
}

TEST(ProfileListTest, OnlyTheProfileNamedDefaultIsTheDefault) {
  ProfileList list;
  ASSERT_TRUE(list.Update(kTwo));
  EXPECT_TRUE(list.profiles()[0].IsDefault());
  EXPECT_FALSE(list.profiles()[1].IsDefault());
}

TEST(ProfileListTest, AnUnreadableOrEmptyAnswerLeavesTheLastGoodList) {
  for (const char* bad : {"", "{", "{}", "[]", "null", "[1]",
                          R"([{"id":"","name":"x"}])", R"([{"name":"x"}])"}) {
    ProfileList list;
    ASSERT_TRUE(list.Update(kTwo));
    EXPECT_FALSE(list.Update(bad)) << bad;
    ASSERT_EQ(list.profiles().size(), 2u) << bad;
    EXPECT_EQ(list.profiles()[1].name, "Work") << bad;
  }
  ProfileList list;
  ASSERT_TRUE(list.Update(kTwo));
  EXPECT_FALSE(list.Update(nullptr));
  EXPECT_EQ(list.profiles().size(), 2u);
}

TEST(ProfileListTest, AnAnswerThatCannotBeReadLogsOneLine) {
  ProfileList list;
  ASSERT_TRUE(list.Update(kTwo));
  testing::internal::CaptureStderr();
  EXPECT_FALSE(list.Update("{"));
  const std::string log = testing::internal::GetCapturedStderr();
  EXPECT_NE(log.find("profile list could not be read"), std::string::npos);
  EXPECT_EQ(std::count(log.begin(), log.end(), '\n'), 1);
  testing::internal::CaptureStderr();
  EXPECT_TRUE(list.Update(kTwo));
  EXPECT_EQ(testing::internal::GetCapturedStderr(), "");
}

TEST(ProfileListTest, ABadAnswerBeforeAnyGoodOneLeavesTheListEmpty) {
  ProfileList list;
  EXPECT_FALSE(list.Update("{"));
  EXPECT_TRUE(list.profiles().empty());
}

TEST(ProfileListTest, ANewAnswerReplacesTheListEntirely) {
  ProfileList list;
  ASSERT_TRUE(list.Update(kTwo));
  ASSERT_TRUE(
      list.Update(R"([{"id":"Default","name":"Renamed","loaded":true}])"));
  ASSERT_EQ(list.profiles().size(), 1u);
  EXPECT_EQ(list.profiles()[0].name, "Renamed");
}

TEST(ProfileListTest, AnEntryWithoutAnIdOrANameIsLeftOut) {
  ProfileList list;
  ASSERT_TRUE(
      list.Update(R"([{"id":"","name":"A"},{"id":"b","name":2},{"name":"C"},)"
                  R"({"id":"d","name":"D"}])"));
  ASSERT_EQ(list.profiles().size(), 1u);
  EXPECT_EQ(list.profiles()[0].id, "d");
}

TEST(ProfileListTest, AFlagMissingMeansNotLoaded) {
  ProfileList list;
  ASSERT_TRUE(list.Update(R"([{"id":"d","name":"D"}])"));
  EXPECT_FALSE(list.profiles()[0].loaded);
}

TEST(ProfileListTest, MarkLoadedSetsTheFlagOfAKnownProfileOnly) {
  ProfileList list;
  ASSERT_TRUE(list.Update(kTwo));
  list.MarkLoaded("Profile 1");
  list.MarkLoaded("Nobody");
  EXPECT_TRUE(list.profiles()[1].loaded);
  EXPECT_EQ(list.profiles().size(), 2u);
}

TEST(ProfileListTest, CountsTheSpacesBoundToEachProfile) {
  ProfileList list;
  ASSERT_TRUE(list.Update(kTwo));
  const std::vector<ProfileEntry> entries =
      list.Entries({SpaceOf("a", "Default"), SpaceOf("b", "Profile 1"),
                    SpaceOf("c", "Default")});
  ASSERT_EQ(entries.size(), 2u);
  EXPECT_EQ(entries[0].space_count, 2);
  EXPECT_EQ(entries[1].space_count, 1);
}

TEST(ProfileListTest, ASpaceOfNoKnownProfileCountsForNone) {
  // The Incognito Space has no profile of its own to show,
  // and a Space bound to a profile the framework does not list is no one's.
  ProfileList list;
  ASSERT_TRUE(list.Update(kTwo));
  const std::vector<ProfileEntry> entries =
      list.Entries({SpaceOf("i", ""), SpaceOf("x", "Gone")});
  EXPECT_EQ(entries[0].space_count, 0);
  EXPECT_EQ(entries[1].space_count, 0);
}

TEST(ProfileListTest, TheEntriesCarryTheDefaultFlagAndTheName) {
  ProfileList list;
  ASSERT_TRUE(list.Update(kTwo));
  const std::vector<ProfileEntry> entries = list.Entries({});
  EXPECT_EQ(entries[0].id, "Default");
  EXPECT_TRUE(entries[0].is_default);
  EXPECT_EQ(entries[1].name, "Work");
  EXPECT_FALSE(entries[1].is_default);
}

// The name rule (Mac ProfileManager.swift:176-189 and
// :217-228): trimmed, not empty, no other profile of that name, case ignored.
TEST(ProfileNameTest, TrimsTheWhitespaceAroundAName) {
  EXPECT_EQ(ProfileList::TrimName("  Work \t\n"), "Work");
  EXPECT_EQ(ProfileList::TrimName("a  b"), "a  b");
  EXPECT_EQ(ProfileList::TrimName(" \t"), "");
}

TEST(ProfileNameTest, AnEmptyOrBlankNameIsRefused) {
  ProfileList list;
  ASSERT_TRUE(list.Update(kTwo));
  EXPECT_EQ(list.CheckName(""), ProfileList::NameCheck::kEmpty);
  EXPECT_EQ(list.CheckName("  \t "), ProfileList::NameCheck::kEmpty);
}

TEST(ProfileNameTest, ANameOfAnotherProfileIsRefusedWhateverTheCase) {
  ProfileList list;
  ASSERT_TRUE(list.Update(kTwo));
  EXPECT_EQ(list.CheckName("Work"), ProfileList::NameCheck::kDuplicate);
  EXPECT_EQ(list.CheckName("work"), ProfileList::NameCheck::kDuplicate);
  EXPECT_EQ(list.CheckName("  Work  "), ProfileList::NameCheck::kDuplicate);
  EXPECT_EQ(list.CheckName("PERSON 1"), ProfileList::NameCheck::kDuplicate);
}

TEST(ProfileNameTest, AnUnusedNameIsAccepted) {
  ProfileList list;
  ASSERT_TRUE(list.Update(kTwo));
  EXPECT_EQ(list.CheckName("Home"), ProfileList::NameCheck::kOk);
  // Only the whole name counts, not a part of one.
  EXPECT_EQ(list.CheckName("Wor"), ProfileList::NameCheck::kOk);
  EXPECT_EQ(list.CheckName("Work 2"), ProfileList::NameCheck::kOk);
}

// A rename passes the profile being renamed: its own name is not a
// duplicate (Mac displayNameExists(_:excluding:)).
TEST(ProfileNameTest, TheProfileBeingRenamedIsExcepted) {
  ProfileList list;
  ASSERT_TRUE(list.Update(kTwo));
  EXPECT_EQ(list.CheckName("work", "Profile 1"), ProfileList::NameCheck::kOk);
  EXPECT_EQ(list.CheckName("Person 1", "Profile 1"),
            ProfileList::NameCheck::kDuplicate);
}

}  // namespace
}  // namespace phi_client
