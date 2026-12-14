// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The device-wide preferences file, on a real file in a temporary directory.

#include "client/store/global_preferences_file.h"
#include <ios>
#include <utility>
#include <vector>
#include "client/access_state.h"

#include <sys/stat.h>
#include <unistd.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>

#include "base/json/json_reader.h"
#include "base/values.h"
#include "client/access_controller.h"
#include "client/agent_autoview.h"
#include "client/agent_page_theme.h"
#include "client/agent_user_space.h"
#include "gtest/gtest.h"
#include "port/store/phi_store_files.h"

namespace phi_client {
namespace {

namespace fs = std::filesystem;

class GlobalPreferencesFileTest : public testing::Test {
 protected:
  void SetUp() override {
    root_ = fs::temp_directory_path() /
            ("phi_global_prefs_" + std::to_string(::getpid()) + "_" +
             testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(root_);
    fs::create_directories(root_);
  }
  void TearDown() override { fs::remove_all(root_); }

  // The log goes into feedback reports: a line about the file names
  // it by its base name, never by a directory (the home directory).
  void ExpectNoDirectory(const std::string& log) const {
    EXPECT_EQ(std::string::npos, log.find(UserDataDir())) << log;
  }

  std::string UserDataDir() const { return root_.string(); }
  fs::path File() const { return root_ / "Phi" / "PhiPreferences.json"; }
  void WriteRaw(const std::string& text) {
    fs::create_directories(File().parent_path());
    std::ofstream(File(), std::ios::binary) << text;
  }
  std::string ReadRaw() const {
    std::ifstream in(File(), std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)),
                       std::istreambuf_iterator<char>());
  }
  base::DictValue ReadDict() const {
    std::optional<base::DictValue> dict =
        base::JSONReader::ReadDict(ReadRaw(), base::JSON_PARSE_RFC);
    return dict ? std::move(*dict) : base::DictValue();
  }

  fs::path root_;
};

TEST(GuestAccountIdTest, MatchesTheCoresGuestAccount) {
  EXPECT_STREQ(port::kGuestAccountId, kGuestDataAccountId);
}

TEST_F(GlobalPreferencesFileTest, NoFileMeansDefaultsAndWritesNothing) {
  auto prefs = OpenGlobalPreferences(UserDataDir());
  EXPECT_FALSE(prefs->GuestModeEnabled());
  EXPECT_EQ(0, prefs->LoginPhase("auth0|abc"));
  EXPECT_FALSE(fs::exists(File()));
}

TEST_F(GlobalPreferencesFileTest, GuestChoiceSurvivesARestartUnderWindowsKey) {
  {
    auto prefs = OpenGlobalPreferences(UserDataDir());
    prefs->SetGuestModeEnabled(true);
  }
  EXPECT_TRUE(OpenGlobalPreferences(UserDataDir())->GuestModeEnabled());
  // Windows phi_app_model.cc:425: the key is spelled guestModeEnabled.
  const base::DictValue dict = ReadDict();
  EXPECT_EQ(true, dict.FindBool("guestModeEnabled"));
  EXPECT_EQ(1, dict.FindInt("schema"));
}

TEST_F(GlobalPreferencesFileTest, GuestChoiceCanBeCleared) {
  auto prefs = OpenGlobalPreferences(UserDataDir());
  prefs->SetGuestModeEnabled(true);
  prefs->SetGuestModeEnabled(false);
  EXPECT_FALSE(OpenGlobalPreferences(UserDataDir())->GuestModeEnabled());
  EXPECT_EQ(false, ReadDict().FindBool("guestModeEnabled"));
}

TEST_F(GlobalPreferencesFileTest, PhasesAreKeptPerAccountAndMirrored) {
  {
    auto prefs = OpenGlobalPreferences(UserDataDir());
    prefs->SetLoginPhase("auth0|abc", 5);
    prefs->SetLoginPhase("auth0|xyz", 1);
  }
  auto prefs = OpenGlobalPreferences(UserDataDir());
  EXPECT_EQ(5, prefs->LoginPhase("auth0|abc"));
  EXPECT_EQ(1, prefs->LoginPhase("auth0|xyz"));
  EXPECT_EQ(0, prefs->LoginPhase("auth0|other"));
  // Windows phiLoginPhase: the phase last written for any account.
  EXPECT_EQ(1, ReadDict().FindInt("phiLoginPhase"));
}

TEST_F(GlobalPreferencesFileTest, AnEmptySubjectHasNoPhase) {
  auto prefs = OpenGlobalPreferences(UserDataDir());
  prefs->SetLoginPhase("", 6);
  EXPECT_EQ(0, prefs->LoginPhase(""));
  EXPECT_FALSE(fs::exists(File()));
}

TEST_F(GlobalPreferencesFileTest, AnalyticsConsentIsSaved) {
  {
    auto prefs = OpenGlobalPreferences(UserDataDir());
    prefs->SetAnalyticsEnabled(true);
  }
  EXPECT_EQ(true, ReadDict().FindBool("analyticsEnabled"));
}

// Skipping is a Canary switch and is never saved. A key an
// older build wrote opens nothing and stays in the file like any unknown key.
TEST_F(GlobalPreferencesFileTest, ASavedSkipOnboardingKeyIsKeptAndIgnored) {
  WriteRaw(R"({"schema":1,"skipOnboarding":true})");
  auto prefs = OpenGlobalPreferences(UserDataDir());
  EXPECT_FALSE(prefs->GuestModeEnabled());
  prefs->SetAnalyticsEnabled(true);
  EXPECT_EQ(true, ReadDict().FindBool("skipOnboarding"));
}

// The application settings, under Mac's UserDefaults key names and
// types (SyncableSettings.swift:115-160); unset means Mac's default.
TEST_F(GlobalPreferencesFileTest, AnApplicationSettingDefaultsLikeMac) {
  auto prefs = OpenGlobalPreferences(UserDataDir());
  // PhiPreferences openNewTabPageOnCmdT defaults to true (New Tab Page).
  EXPECT_TRUE(prefs->Setting(kOpenNewTabPageOnCmdT));
  EXPECT_FALSE(fs::exists(File())) << "reading writes nothing";
}

TEST_F(GlobalPreferencesFileTest, AnApplicationSettingSurvivesARestart) {
  OpenGlobalPreferences(UserDataDir())
      ->SetSetting(kOpenNewTabPageOnCmdT, false);
  EXPECT_EQ(false, ReadDict().FindBool("openNewTabPageOnCmdT"));
  EXPECT_FALSE(
      OpenGlobalPreferences(UserDataDir())->Setting(kOpenNewTabPageOnCmdT));
}

// Mac's two bottom bar settings under their names,
// true when the key is missing (PhiPreferences.swift:160-161, :215-230).
TEST_F(GlobalPreferencesFileTest, TheBottomBarButtonsDefaultToOnAndAreKept) {
  auto prefs = OpenGlobalPreferences(UserDataDir());
  EXPECT_TRUE(prefs->Setting(kSidebarBottomBarShowsProfile));
  EXPECT_TRUE(prefs->Setting(kSidebarBottomBarShowsDownloads));
  prefs->SetSetting(kSidebarBottomBarShowsDownloads, false);
  EXPECT_EQ(false, ReadDict().FindBool("sidebarBottomBarShowsDownloads"));
  auto again = OpenGlobalPreferences(UserDataDir());
  EXPECT_TRUE(again->Setting(kSidebarBottomBarShowsProfile));
  EXPECT_FALSE(again->Setting(kSidebarBottomBarShowsDownloads));
  again->SetSetting(kSidebarBottomBarShowsProfile, false);
  EXPECT_EQ(false, ReadDict().FindBool("sidebarBottomBarShowsProfile"));
}

// Tab groups: Mac GeneralSettings.groupTabsOpenedFromLinks defaults to
// false (PhiPreferences.swift:211-212), key = the case name (:153).
TEST_F(GlobalPreferencesFileTest,
       GroupTabsOpenedFromLinksDefaultsToOffAndIsKept) {
  auto prefs = OpenGlobalPreferences(UserDataDir());
  EXPECT_FALSE(prefs->Setting(kGroupTabsOpenedFromLinks));
  prefs->SetSetting(kGroupTabsOpenedFromLinks, true);
  EXPECT_EQ(true, ReadDict().FindBool("groupTabsOpenedFromLinks"));
  EXPECT_TRUE(
      OpenGlobalPreferences(UserDataDir())->Setting(kGroupTabsOpenedFromLinks));
}

// Session restore: "Restore last session" is on by default; the key is the
// Windows client's (phi_app_model.cc:441).
TEST_F(GlobalPreferencesFileTest, RestoreLastSessionDefaultsToOnAndIsKept) {
  auto prefs = OpenGlobalPreferences(UserDataDir());
  EXPECT_TRUE(prefs->Setting(kRestoreLastSession));
  prefs->SetSetting(kRestoreLastSession, false);
  EXPECT_EQ(false, ReadDict().FindBool("restoreLastSession"));
  EXPECT_FALSE(
      OpenGlobalPreferences(UserDataDir())->Setting(kRestoreLastSession));
  prefs->SetSetting(kRestoreLastSession, true);
  EXPECT_TRUE(
      OpenGlobalPreferences(UserDataDir())->Setting(kRestoreLastSession));
}

// Settings, Advanced: Mac GeneralSettings.doubleClickToCloseTabs defaults
// to false (PhiPreferences.swift:207-208), key = the case name (:151).
TEST_F(GlobalPreferencesFileTest,
       DoubleClickToCloseTabsDefaultsToOffAndIsKept) {
  auto prefs = OpenGlobalPreferences(UserDataDir());
  EXPECT_FALSE(prefs->Setting(kDoubleClickToCloseTabs));
  EXPECT_FALSE(fs::exists(File())) << "reading writes nothing";
  prefs->SetSetting(kDoubleClickToCloseTabs, true);
  EXPECT_EQ(true, ReadDict().FindBool("doubleClickToCloseTabs"));
  EXPECT_TRUE(
      OpenGlobalPreferences(UserDataDir())->Setting(kDoubleClickToCloseTabs));
}

// Settings, Advanced: Mac GeneralSettings.newTabsAtTop defaults to false
// (PhiPreferences.swift:140, :185-186).
TEST_F(GlobalPreferencesFileTest, TheNewTabsAtTopKeyHasMacsDefault) {
  auto prefs = OpenGlobalPreferences(UserDataDir());
  EXPECT_FALSE(prefs->Setting(kNewTabsAtTop));
  EXPECT_FALSE(fs::exists(File())) << "reading writes nothing";
  prefs->SetSetting(kNewTabsAtTop, true);
  EXPECT_EQ(true, ReadDict().FindBool("newTabsAtTop"));
  auto again = OpenGlobalPreferences(UserDataDir());
  EXPECT_TRUE(again->Setting(kNewTabsAtTop));
}

// Settings, Advanced: "Color appearance" is Mac's PhiUserAppearanceChoice
// (PhiPreferences.swift:898), an integer: 0 System (the default), 1 Light,
// 2 Dark (ThemeManager.swift:20-35); anything else reads as System.
TEST_F(GlobalPreferencesFileTest, TheAppearanceChoiceDefaultsToSystem) {
  auto prefs = OpenGlobalPreferences(UserDataDir());
  EXPECT_EQ(0, prefs->IntSetting(kUserAppearanceChoice));
  EXPECT_FALSE(fs::exists(File())) << "reading writes nothing";
}

TEST_F(GlobalPreferencesFileTest, EachAppearanceChoiceIsKeptAsMacsInteger) {
  for (int choice : {1, 2, 0}) {
    OpenGlobalPreferences(UserDataDir())
        ->SetIntSetting(kUserAppearanceChoice, choice);
    EXPECT_EQ(choice, ReadDict().FindInt("PhiUserAppearanceChoice"));
    EXPECT_EQ(choice, OpenGlobalPreferences(UserDataDir())
                          ->IntSetting(kUserAppearanceChoice));
  }
}

TEST_F(GlobalPreferencesFileTest, AnAppearanceChoiceOutOfRangeReadsAsSystem) {
  for (const char* raw : {R"({"schema":1,"PhiUserAppearanceChoice":3})",
                          R"({"schema":1,"PhiUserAppearanceChoice":-1})",
                          R"({"schema":1,"PhiUserAppearanceChoice":"2"})",
                          R"({"schema":1,"PhiUserAppearanceChoice":true})"}) {
    WriteRaw(raw);
    EXPECT_EQ(
        0,
        OpenGlobalPreferences(UserDataDir())->IntSetting(kUserAppearanceChoice))
        << raw;
  }
}

TEST_F(GlobalPreferencesFileTest, WritingAnIntegerSettingKeepsTheOtherKeys) {
  WriteRaw(R"({"schema":1,"newTabsAtTop":true,"guestModeEnabled":true})");
  OpenGlobalPreferences(UserDataDir())->SetIntSetting(kUserAppearanceChoice, 2);
  const base::DictValue dict = ReadDict();
  EXPECT_EQ(true, dict.FindBool("newTabsAtTop"));
  EXPECT_EQ(true, dict.FindBool("guestModeEnabled"));
  EXPECT_EQ(2, dict.FindInt("PhiUserAppearanceChoice"));
}

// Reader View: a text setting (Mac keeps the reader's style axes as
// strings, PhiPreferences.swift:795-860): unset or of another type reads as
// "", a value written survives a restart and the other keys stay.
constexpr StringSettingKey kSomeText{"PhiReaderTheme"};

TEST_F(GlobalPreferencesFileTest, ATextSettingIsEmptyUntilSet) {
  EXPECT_EQ("", OpenGlobalPreferences(UserDataDir())->StringSetting(kSomeText));
  EXPECT_FALSE(fs::exists(File())) << "reading writes nothing";
}

TEST_F(GlobalPreferencesFileTest, ATextSettingSurvivesARestart) {
  WriteRaw(R"({"schema":1,"newTabsAtTop":true})");
  OpenGlobalPreferences(UserDataDir())->SetStringSetting(kSomeText, "sepia");
  const base::DictValue dict = ReadDict();
  EXPECT_EQ(true, dict.FindBool("newTabsAtTop"));
  ASSERT_NE(nullptr, dict.FindString("PhiReaderTheme"));
  EXPECT_EQ("sepia", *dict.FindString("PhiReaderTheme"));
  EXPECT_EQ("sepia",
            OpenGlobalPreferences(UserDataDir())->StringSetting(kSomeText));
}

TEST_F(GlobalPreferencesFileTest, ATextSettingOfAnotherTypeReadsAsEmpty) {
  for (const char* raw : {R"({"schema":1,"PhiReaderTheme":3})",
                          R"({"schema":1,"PhiReaderTheme":true})",
                          R"({"schema":1,"PhiReaderTheme":["dark"]})"}) {
    WriteRaw(raw);
    EXPECT_EQ("",
              OpenGlobalPreferences(UserDataDir())->StringSetting(kSomeText))
        << raw;
  }
}

// Settings, Advanced: Mac GeneralSettings.showOpenTabIndicators defaults to
// off and showUnloadedTabIndicators to on (PhiPreferences.swift:229-234).
TEST_F(GlobalPreferencesFileTest, TheTabIndicatorSwitchesHaveMacsDefaults) {
  auto prefs = OpenGlobalPreferences(UserDataDir());
  EXPECT_FALSE(prefs->Setting(kShowOpenTabIndicators));
  EXPECT_TRUE(prefs->Setting(kShowUnloadedTabIndicators));
  EXPECT_FALSE(fs::exists(File())) << "reading writes nothing";
  prefs->SetSetting(kShowOpenTabIndicators, true);
  prefs->SetSetting(kShowUnloadedTabIndicators, false);
  EXPECT_EQ(true, ReadDict().FindBool("showOpenTabIndicators"));
  EXPECT_EQ(false, ReadDict().FindBool("showUnloadedTabIndicators"));
  auto again = OpenGlobalPreferences(UserDataDir());
  EXPECT_TRUE(again->Setting(kShowOpenTabIndicators));
  EXPECT_FALSE(again->Setting(kShowUnloadedTabIndicators));
}

// Keep pinned tabs loaded: Mac GeneralSettings.keepPinnedTabsLoaded
// defaults to on (PhiPreferences.swift:235-236) and is kept under Mac's name.
TEST_F(GlobalPreferencesFileTest, KeepPinnedTabsLoadedIsOnByDefaultAndKept) {
  auto prefs = OpenGlobalPreferences(UserDataDir());
  EXPECT_TRUE(prefs->Setting(kKeepPinnedTabsLoaded));
  EXPECT_FALSE(fs::exists(File())) << "reading writes nothing";
  prefs->SetSetting(kKeepPinnedTabsLoaded, false);
  EXPECT_EQ(false, ReadDict().FindBool("keepPinnedTabsLoaded"));
  auto again = OpenGlobalPreferences(UserDataDir());
  EXPECT_FALSE(again->Setting(kKeepPinnedTabsLoaded));
}

// Mac's PhiAgentSpaceAutoView (PhiPreferences.swift:493, :602-610),
// off until the user turns it on, and kept over a restart.
TEST_F(GlobalPreferencesFileTest, AgentAutoviewIsOffUntilSetAndIsKept) {
  EXPECT_FALSE(
      OpenGlobalPreferences(UserDataDir())->Setting(kAgentSpaceAutoView));
  OpenGlobalPreferences(UserDataDir())->SetSetting(kAgentSpaceAutoView, true);
  EXPECT_EQ(true, ReadDict().FindBool("PhiAgentSpaceAutoView"));
  EXPECT_TRUE(
      OpenGlobalPreferences(UserDataDir())->Setting(kAgentSpaceAutoView));
}

// Mac's PhiAgentUnstyledOperatingPage (PhiPreferences.swift:497,
// :617-623), off until the user turns it on, and kept over a restart.
TEST_F(GlobalPreferencesFileTest, UnstyledOperatingPageIsOffUntilSetAndIsKept) {
  EXPECT_FALSE(OpenGlobalPreferences(UserDataDir())
                   ->Setting(kAgentUnstyledOperatingPage));
  EXPECT_FALSE(fs::exists(File())) << "reading writes nothing";
  OpenGlobalPreferences(UserDataDir())
      ->SetSetting(kAgentUnstyledOperatingPage, true);
  EXPECT_EQ(true, ReadDict().FindBool("PhiAgentUnstyledOperatingPage"));
  EXPECT_TRUE(OpenGlobalPreferences(UserDataDir())
                  ->Setting(kAgentUnstyledOperatingPage));
}

// Mac's PhiAgentUserSpaceOperationsEnabled (PhiPreferences.swift
// :517), off until the user turns it on (Mac's default is on,
// :563-566), and kept over a restart.
TEST_F(GlobalPreferencesFileTest, UserSpaceOperationsAreOffUntilSetAndKept) {
  EXPECT_FALSE(OpenGlobalPreferences(UserDataDir())
                   ->Setting(kAgentUserSpaceOperationsEnabled));
  EXPECT_FALSE(fs::exists(File())) << "reading writes nothing";
  OpenGlobalPreferences(UserDataDir())
      ->SetSetting(kAgentUserSpaceOperationsEnabled, true);
  EXPECT_EQ(true, ReadDict().FindBool("PhiAgentUserSpaceOperationsEnabled"));
  EXPECT_TRUE(OpenGlobalPreferences(UserDataDir())
                  ->Setting(kAgentUserSpaceOperationsEnabled));
}

TEST_F(GlobalPreferencesFileTest, ASettingOfAnotherTypeReadsAsTheDefault) {
  WriteRaw(R"({"schema":1,"openNewTabPageOnCmdT":"no"})");
  EXPECT_TRUE(
      OpenGlobalPreferences(UserDataDir())->Setting(kOpenNewTabPageOnCmdT));
}

TEST_F(GlobalPreferencesFileTest, WritingASettingKeepsTheOtherKeys) {
  WriteRaw(R"({"schema":1,"newTabsAtTop":true,"guestModeEnabled":true})");
  OpenGlobalPreferences(UserDataDir())
      ->SetSetting(kOpenNewTabPageOnCmdT, false);
  const base::DictValue dict = ReadDict();
  EXPECT_EQ(true, dict.FindBool("newTabsAtTop"));
  EXPECT_EQ(true, dict.FindBool("guestModeEnabled"));
  EXPECT_EQ(false, dict.FindBool("openNewTabPageOnCmdT"));
}

TEST_F(GlobalPreferencesFileTest, MembersItDoesNotKnowAreKept) {
  WriteRaw(R"({"schema":1,"layoutMode":"balanced","list":[1,2]})");
  auto prefs = OpenGlobalPreferences(UserDataDir());
  prefs->SetGuestModeEnabled(true);
  const base::DictValue dict = ReadDict();
  ASSERT_NE(nullptr, dict.FindString("layoutMode"));
  EXPECT_EQ("balanced", *dict.FindString("layoutMode"));
  ASSERT_NE(nullptr, dict.FindList("list"));
  EXPECT_EQ(2u, dict.FindList("list")->size());
}

// What Windows does with a file a newer build wrote (phi_store.h:239-245):
// reads the known fields, keeps every key, stamps its own schema at the next
// save. Nothing is lost.
TEST_F(GlobalPreferencesFileTest, ANewerSchemaIsReadAndItsKeysAreKept) {
  WriteRaw(R"({"schema":3,"guestModeEnabled":true,"future":{"a":[1,2]}})");
  auto prefs = OpenGlobalPreferences(UserDataDir());
  EXPECT_TRUE(prefs->GuestModeEnabled());
  prefs->SetAnalyticsEnabled(true);
  const base::DictValue dict = ReadDict();
  ASSERT_NE(nullptr, dict.FindDict("future"));
  EXPECT_EQ(true, dict.FindBool("guestModeEnabled"));
  EXPECT_EQ(1, dict.FindInt("schema"));
}

TEST_F(GlobalPreferencesFileTest, AFileThatIsNotAnObjectIsSetAsideAndReplaced) {
  WriteRaw("[1,2,3]");
  testing::internal::CaptureStderr();
  auto prefs = OpenGlobalPreferences(UserDataDir());
  const std::string log = testing::internal::GetCapturedStderr();
  EXPECT_NE(std::string::npos,
            log.find("[PhiClient] PhiPreferences.json is not a JSON object; "
                     "set aside as PhiPreferences.json.corrupt-"))
      << log;
  ExpectNoDirectory(log);
  EXPECT_FALSE(prefs->GuestModeEnabled());
  prefs->SetGuestModeEnabled(true);
  EXPECT_TRUE(OpenGlobalPreferences(UserDataDir())->GuestModeEnabled());
  int aside = 0;
  for (const auto& entry : fs::directory_iterator(File().parent_path())) {
    aside += entry.path().filename().string().find(
                 "PhiPreferences.json.corrupt-") == 0;
  }
  EXPECT_EQ(1, aside);
}

TEST_F(GlobalPreferencesFileTest, AWriteThatFailsLeavesTheValueAsItWas) {
  // The directory the file lives in cannot be written.
  fs::create_directories(File().parent_path());
  ASSERT_EQ(0, ::chmod(File().parent_path().c_str(), 0500));
  if (::geteuid() == 0) {
    GTEST_SKIP() << "root ignores directory permissions";
  }
  auto prefs = OpenGlobalPreferences(UserDataDir());
  testing::internal::CaptureStderr();
  prefs->SetGuestModeEnabled(true);
  const std::string log = testing::internal::GetCapturedStderr();
  EXPECT_NE(std::string::npos,
            log.find("[PhiClient] PhiPreferences.json: write failed\n"))
      << log;
  ExpectNoDirectory(log);
  EXPECT_FALSE(prefs->GuestModeEnabled());
  ::chmod(File().parent_path().c_str(), 0700);
}

TEST_F(GlobalPreferencesFileTest, AFileThatCannotBeSetAsideIsLoggedByName) {
  if (::geteuid() == 0) {
    GTEST_SKIP() << "root ignores directory permissions";
  }
  WriteRaw("[1,2,3]");
  // Readable, but its directory refuses the rename.
  ASSERT_EQ(0, ::chmod(File().parent_path().c_str(), 0500));
  testing::internal::CaptureStderr();
  auto prefs = OpenGlobalPreferences(UserDataDir());
  const std::string log = testing::internal::GetCapturedStderr();
  ::chmod(File().parent_path().c_str(), 0700);
  EXPECT_NE(std::string::npos,
            log.find("[PhiClient] PhiPreferences.json is not a JSON object and "
                     "could not be set aside\n"))
      << log;
  ExpectNoDirectory(log);
}

TEST_F(GlobalPreferencesFileTest, AFileThatCannotBeReadIsLoggedByName) {
  if (::geteuid() == 0) {
    GTEST_SKIP() << "root ignores file permissions";
  }
  WriteRaw(R"({"schema":1,"guestModeEnabled":true})");
  ASSERT_EQ(0, ::chmod(File().c_str(), 0000));
  testing::internal::CaptureStderr();
  auto prefs = OpenGlobalPreferences(UserDataDir());
  const std::string log = testing::internal::GetCapturedStderr();
  ::chmod(File().c_str(), 0644);
  EXPECT_NE(std::string::npos,
            log.find("[PhiClient] PhiPreferences.json could not be read; saves "
                     "off\n"))
      << log;
  ExpectNoDirectory(log);
  EXPECT_FALSE(prefs->GuestModeEnabled());
}

TEST_F(GlobalPreferencesFileTest, AnUnchangedValueDoesNotRewriteTheFile) {
  auto prefs = OpenGlobalPreferences(UserDataDir());
  prefs->SetGuestModeEnabled(true);
  prefs->SetLoginPhase("auth0|abc", 3);
  ASSERT_TRUE(fs::remove(File()));
  prefs->SetGuestModeEnabled(true);
  prefs->SetLoginPhase("auth0|abc", 3);
  EXPECT_FALSE(fs::exists(File()));
  prefs->SetLoginPhase("auth0|abc", 4);
  EXPECT_TRUE(fs::exists(File()));
}

}  // namespace
// A list of strings under a Mac UserDefaults name
// (PhiAgentDisallowedProfileIds, Mac PhiPreferences.swift:549, Windows
// phi_app_model.h:317).
constexpr StringListSettingKey kList{"PhiAgentDisallowedProfileIds"};

TEST_F(GlobalPreferencesFileTest, AStringListIsEmptyUntilSet) {
  auto prefs = OpenGlobalPreferences(UserDataDir());
  EXPECT_TRUE(prefs->StringList(kList).empty());
  EXPECT_FALSE(fs::exists(File()));
}

TEST_F(GlobalPreferencesFileTest,
       AStringListIsWrittenAtOnceAndReadBackAtStart) {
  {
    auto prefs = OpenGlobalPreferences(UserDataDir());
    prefs->SetStringList(kList, {"Profile 1", "Profile 7"});
    const base::DictValue dict = ReadDict();
    const base::ListValue* list = dict.FindList(kList.name);
    ASSERT_NE(list, nullptr);
    ASSERT_EQ(2u, list->size());
    EXPECT_EQ("Profile 1", (*list)[0].GetString());
    EXPECT_EQ("Profile 7", (*list)[1].GetString());
  }
  auto again = OpenGlobalPreferences(UserDataDir());
  EXPECT_EQ((std::vector<std::string>{"Profile 1", "Profile 7"}),
            again->StringList(kList));
}

TEST_F(GlobalPreferencesFileTest, AnEmptiedStringListIsWrittenAsEmpty) {
  auto prefs = OpenGlobalPreferences(UserDataDir());
  prefs->SetStringList(kList, {"a"});
  prefs->SetStringList(kList, {});
  EXPECT_TRUE(prefs->StringList(kList).empty());
  const base::DictValue dict = ReadDict();
  const base::ListValue* list = dict.FindList(kList.name);
  ASSERT_NE(list, nullptr);
  EXPECT_TRUE(list->empty());
}

TEST_F(GlobalPreferencesFileTest,
       AListOfAnotherKindOrWithNonStringsReadsAsWhatIsText) {
  WriteRaw(R"({"schema":1,"PhiAgentDisallowedProfileIds":"not a list"})");
  EXPECT_TRUE(OpenGlobalPreferences(UserDataDir())->StringList(kList).empty());
  WriteRaw(R"({"schema":1,"PhiAgentDisallowedProfileIds":["a",3,"b"]})");
  EXPECT_EQ((std::vector<std::string>{"a", "b"}),
            OpenGlobalPreferences(UserDataDir())->StringList(kList));
}

TEST_F(GlobalPreferencesFileTest, AStringListKeepsTheOtherKeysAndSettings) {
  WriteRaw(R"({"schema":1,"somethingNew":7,"PhiDeveloperModeEnabled":true})");
  auto prefs = OpenGlobalPreferences(UserDataDir());
  prefs->SetStringList(kList, {"x"});
  const base::DictValue dict = ReadDict();
  EXPECT_EQ(7, dict.FindInt("somethingNew").value_or(0));
  EXPECT_EQ(true, dict.FindBool("PhiDeveloperModeEnabled").value_or(false));
}

// Session restore: the mark "this installation has
// written a restore record", a key of Linux's own; unset until set, read
// back from the file, and the file's other keys are kept.
TEST_F(GlobalPreferencesFileTest, TheRestoreRecordMarkIsKeptWithTheOtherKeys) {
  WriteRaw(R"({"schema":1,"aKeyOfAnotherBuild":"kept"})");
  auto prefs = OpenGlobalPreferences(UserDataDir());
  EXPECT_FALSE(prefs->Setting(kRestoreRecordWritten));
  prefs->SetSetting(kRestoreRecordWritten, true);
  EXPECT_EQ(true, ReadDict().FindBool("linuxSessionRestoreRecordWritten"));
  EXPECT_EQ("kept", *ReadDict().FindString("aKeyOfAnotherBuild"));
  EXPECT_TRUE(
      OpenGlobalPreferences(UserDataDir())->Setting(kRestoreRecordWritten));
}

}  // namespace phi_client
