// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The account's defaults file (client/store/account_defaults.h) on its own:
// what is read, set aside or left alone, and that the session keeps only
// what reached the disk.

#include "client/store/account_defaults.h"

#include <sys/stat.h>
#include <unistd.h>

#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "client/session_restore/restore_record.h"
#include "client/test/space_source_contract.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

namespace fs = std::filesystem;

class AccountDefaultsTest : public testing::Test {
 protected:
  void SetUp() override {
    dir_ = fs::temp_directory_path() /
           ("phi_account_defaults_" + std::to_string(::getpid()) + "_" +
            testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(dir_);
    // The account directory as the store's open makes it (defaults/
    // included: the file is written into it, not the directory made).
    fs::create_directories(dir_ / "defaults");
  }
  void TearDown() override {
    if (fs::exists(File())) {
      ::chmod(File().c_str(), 0644);
    }
    fs::remove_all(dir_);
  }
  fs::path File() const { return dir_ / "defaults" / "account_defaults.json"; }
  void Write(const std::string& text) const {
    fs::create_directories(File().parent_path());
    std::ofstream(File()) << text;
  }
  std::vector<std::string> Names() const {
    std::vector<std::string> names;
    for (const auto& entry : fs::directory_iterator(File().parent_path())) {
      names.push_back(entry.path().filename().string());
    }
    return names;
  }

  fs::path dir_;
};

// Windows: phi_file_io.cc:140-162 (an absent file reads as empty); the
// file and its keys are Mac's AccountUserDefaults (AccountUserDefaults.swift:
// 316 activeSpaceId).
TEST_F(AccountDefaultsTest, AnAbsentFileReadsEmptyAndCanBeWritten) {
  AccountDefaults defaults(dir_.string());
  EXPECT_TRUE(defaults.writable());
  EXPECT_EQ(defaults.LastActiveSpace(), "");
  EXPECT_EQ(defaults.LastSidebarWidth(), 0);
  EXPECT_TRUE(defaults.LoadRestoreRecord().empty());
  EXPECT_TRUE(defaults.ExpandedFolders().empty());
  EXPECT_EQ(defaults.DefaultSpace(), "");
  defaults.SaveLastActiveSpace("s2");
  EXPECT_EQ(defaults.LastActiveSpace(), "s2");
  EXPECT_EQ(AccountDefaults(dir_.string()).LastActiveSpace(), "s2");
}

// Windows: phi_file_io.cc:140-162, phi_account_storage.cc:112-120: a
// file that is no JSON object is renamed aside as <file>.corrupt-<ms> and
// read as empty; saving works.
TEST_F(AccountDefaultsTest, AFileThatIsNoJsonObjectIsSetAside) {
  Write("[1,2");
  testing::internal::CaptureStderr();
  AccountDefaults defaults(dir_.string());
  const std::string log = testing::internal::GetCapturedStderr();
  // The log goes into feedback reports: the file's base name only,
  // no directory (the account directory's name identifies the user).
  EXPECT_NE(log.find("set aside as account_defaults.json.corrupt-"),
            std::string::npos)
      << log;
  EXPECT_EQ(log.find(dir_.string()), std::string::npos) << log;
  EXPECT_FALSE(fs::exists(File()));
  const std::vector<std::string> names = Names();
  ASSERT_EQ(names.size(), 1u);
  EXPECT_EQ(names[0].rfind("account_defaults.json.corrupt-", 0), 0u)
      << names[0];
  defaults.SaveSidebarWidth(280);
  EXPECT_EQ(AccountDefaults(dir_.string()).LastSidebarWidth(), 280);
}

// Windows: phi_account_storage.cc:112-120 save_blocked_: a file that exists
// but cannot be read is left as it is and nothing is written for the session.
TEST_F(AccountDefaultsTest, AFileThatCannotBeReadTurnsSavingOff) {
  Write(R"({"activeSpaceId":"x"})");
  ::chmod(File().c_str(), 0000);
  if (::access(File().c_str(), R_OK) == 0) {
    GTEST_SKIP() << "the file stays readable (root?)";
  }
  testing::internal::CaptureStderr();
  AccountDefaults defaults(dir_.string());
  defaults.SaveLastActiveSpace("y");
  EXPECT_FALSE(defaults.SetFolderExpanded("f1", true));
  EXPECT_FALSE(defaults.SaveRestoreRecord({}));
  EXPECT_FALSE(defaults.SetSpaceTheme("s1", "mint"));
  const std::string log = testing::internal::GetCapturedStderr();
  EXPECT_NE(log.find("saves off"), std::string::npos) << log;
  // A refused write gives the true reason: saves are off because the file
  // could not be read (one that is no JSON object is set aside instead).
  EXPECT_NE(log.find("[PhiClient] account defaults cannot be written: the "
                     "file could not be read, so nothing is saved this "
                     "session\n"),
            std::string::npos)
      << log;
  EXPECT_EQ(log.find("not a JSON object"), std::string::npos) << log;
  ::chmod(File().c_str(), 0644);
  EXPECT_EQ(ReadFile(File()), R"({"activeSpaceId":"x"})");
  EXPECT_EQ(Names(), std::vector<std::string>{"account_defaults.json"});
}

// Mac: SpaceManager.swift:7276 applies nothing when its persist fails (the
// core source's rule before the move): a write the disk refuses is rolled
// back, the session shows what the disk has.
TEST_F(AccountDefaultsTest, AFailedWriteLeavesTheSessionAsItWas) {
  ReadOnlyDefaults guard(File().parent_path());
  if (!guard.Effective()) {
    GTEST_SKIP() << "the directory stays writable (root?)";
  }
  AccountDefaults defaults(dir_.string());
  testing::internal::CaptureStderr();
  EXPECT_FALSE(defaults.SetSpaceTheme("s1", "coral"));
  EXPECT_FALSE(defaults.SetRootCollapsed("s1", true));
  defaults.SaveLastActiveSpace("s1");
  const std::string log = testing::internal::GetCapturedStderr();
  EXPECT_NE(log.find("write failed"), std::string::npos) << log;
  EXPECT_EQ(defaults.SpaceTheme("s1"), "");
  EXPECT_FALSE(defaults.RootCollapsed("s1"));
  EXPECT_EQ(defaults.LastActiveSpace(), "");
  guard.Restore();
  EXPECT_TRUE(defaults.SetSpaceTheme("s1", "coral"));
  EXPECT_EQ(defaults.SpaceTheme("s1"), "coral");
}

// Windows: phi_coordinator.cc:3711-3722, phi_space_manager.cc:97-99 (a store
// that did not open keeps nothing; core_space_source.h): its defaults are
// empty and refuse every write (before the move every save checked that the
// store was open).
TEST_F(AccountDefaultsTest, DefaultsWithoutAFileRefuseEveryWrite) {
  AccountDefaults defaults;
  EXPECT_FALSE(defaults.writable());
  defaults.SaveLastActiveSpace("s1");
  defaults.SaveSidebarWidth(300);
  EXPECT_FALSE(defaults.SaveRestoreRecord({}));
  EXPECT_FALSE(defaults.SetRootCollapsed("s1", true));
  EXPECT_FALSE(defaults.SetFolderExpanded("f1", true));
  EXPECT_FALSE(defaults.SetSplitBookmarkBindings({{"S", "g"}}));
  EXPECT_FALSE(defaults.SetSpaceTheme("s1", "mint"));
  EXPECT_FALSE(defaults.ForgetSpace("s1", "s2"));
  EXPECT_EQ(defaults.LastActiveSpace(), "");
  EXPECT_EQ(defaults.LastSidebarWidth(), 0);
  EXPECT_EQ(defaults.DefaultSpace(), "");
}

// Mac: SpaceManager.swift:6578-6590: a deleted Space's theme record goes and
// the default role moves; the next launch does not start on it.
TEST_F(AccountDefaultsTest, ForgettingASpaceTakesItsRecordsAndMovesTheRole) {
  Write(R"({"activeSpaceId":"s1","defaultSpaceId":"s1",)"
        R"("spaceThemeIds":{"s1":"mint","s2":"iris"},"other":7})");
  AccountDefaults defaults(dir_.string());
  ASSERT_TRUE(defaults.ForgetSpace("s1", "s2"));
  EXPECT_EQ(defaults.SpaceTheme("s1"), "");
  EXPECT_EQ(defaults.SpaceTheme("s2"), "iris");
  EXPECT_EQ(defaults.DefaultSpace(), "s2");
  EXPECT_EQ(defaults.LastActiveSpace(), "");
  const AccountDefaults again(dir_.string());
  EXPECT_EQ(again.DefaultSpace(), "s2");
  EXPECT_NE(ReadFile(File()).find("\"other\":7"), std::string::npos)
      << ReadFile(File());
}

// The operation of an open Space
// deletion is kept across a restart (16 bytes, as 32 hex digits under
// Linux's own key), dropped on request and with the Space's other records;
// a value that is not 32 hex digits reads as none.
TEST_F(AccountDefaultsTest, AnOpenDeletionsOperationIsKeptUntilDropped) {
  Write(R"({"linuxSpaceDeletionOperations":{"bad":"xyz","odd":"0g"},)"
        R"("other":7})");
  const std::string operation(
      "\x00\x01\x7f\x80\xfe\xff"
      "abcdefghij",
      16);
  {
    AccountDefaults defaults(dir_.string());
    EXPECT_EQ(defaults.SpaceDeletionOperation("bad"), "");
    EXPECT_EQ(defaults.SpaceDeletionOperation("odd"), "");
    EXPECT_EQ(defaults.SpaceDeletionOperation("s1"), "");
    ASSERT_TRUE(defaults.SetSpaceDeletionOperation("s1", operation));
    ASSERT_TRUE(defaults.SetSpaceDeletionOperation("s2", operation));
  }
  EXPECT_NE(ReadFile(File()).find(R"("s1":"00017f80feff6162636465666768696a")"),
            std::string::npos)
      << ReadFile(File());
  AccountDefaults again(dir_.string());
  EXPECT_EQ(again.SpaceDeletionOperation("s1"), operation);
  ASSERT_TRUE(again.SetSpaceDeletionOperation("s1", ""));
  EXPECT_EQ(again.SpaceDeletionOperation("s1"), "");
  EXPECT_TRUE(again.SetSpaceDeletionOperation("s1", ""));  // Nothing kept.
  ASSERT_TRUE(again.ForgetSpace("s2", ""));
  EXPECT_EQ(again.SpaceDeletionOperation("s2"), "");
  EXPECT_NE(ReadFile(File()).find("\"other\":7"), std::string::npos);
  EXPECT_FALSE(AccountDefaults().SetSpaceDeletionOperation("s1", operation));
}

}  // namespace
}  // namespace phi_client
