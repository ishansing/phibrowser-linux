// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The custom shortcuts file (client/store/custom_shortcuts_file.h) on its
// own. The cases follow Mac's ShortcutConfigurationTests.swift (a command
// edit, a damaged file, a switch of account, a reset), without its alias
// exclusions, which this file has no member for.

#include "client/store/custom_shortcuts_file.h"

#include <sys/stat.h>
#include <unistd.h>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>
#include <string>
#include <system_error>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/shortcut_table.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

namespace fs = std::filesystem;
using FileAccess = CustomShortcutsFile::FileAccess;
using phi_framework::kShellKeyAlt;
using phi_framework::kShellKeyCtrl;
using phi_framework::kShellKeyShift;

constexpr int kReload = kCommandIdReload;

ShortcutOverride Custom(int32_t vk, uint32_t modifiers) {
  ShortcutOverride state;
  state.kind = ShortcutOverride::Kind::kCustom;
  state.key = {vk, modifiers};
  return state;
}

ShortcutOverride Disabled() {
  return ShortcutOverride();
}

bool SameState(const ShortcutOverride& a, const ShortcutOverride& b) {
  return a.kind == b.kind &&
         (a.kind == ShortcutOverride::Kind::kDisabled ||
          (a.key.vk == b.key.vk && a.key.modifiers == b.key.modifiers));
}

// Files in memory, with a switch for each way a call can fail.
struct FakeDisk {
  std::map<std::string, std::string> files;
  bool read_fails = false;
  bool write_fails = false;
  bool backup_fails = false;
  int writes = 0;

  FileAccess Access() {
    FileAccess access;
    access.read = [this](const std::string& path, std::string* data) {
      if (read_fails) {
        return FileAccess::ReadResult::kFailed;
      }
      const auto it = files.find(path);
      if (it == files.end()) {
        return FileAccess::ReadResult::kMissing;
      }
      *data = it->second;
      return FileAccess::ReadResult::kRead;
    };
    access.write = [this](const std::string& path, const std::string& data) {
      if (write_fails) {
        return false;
      }
      ++writes;
      files[path] = data;
      return true;
    };
    access.backup = [this](const std::string& from, const std::string& to) {
      if (backup_fails || files.count(to) || !files.count(from)) {
        return false;
      }
      files[to] = files[from];
      return true;
    };
    return access;
  }
};

class CustomShortcutsFileTest : public testing::Test {
 protected:
  const std::string path_ = "/data/Phi/CustomShortcuts.json";
  const ShortcutOverride custom_ = Custom('R', kShellKeyCtrl);
  FakeDisk disk_;

  // The file as another run left it: one record that reload is set to.
  CustomShortcutsFile Open() { return CustomShortcutsFile(disk_.Access()); }
  void Seed() {
    CustomShortcutsFile file = Open();
    ASSERT_TRUE(file.Set(path_, kReload, custom_));
    disk_.writes = 0;
  }
};

// Mac testMissingFileInheritsDefaultsWithoutWriting.
TEST_F(CustomShortcutsFileTest, AMissingFileIsEmptyAndNothingIsWritten) {
  CustomShortcutsFile file = Open();
  EXPECT_TRUE(file.Reload(path_));
  EXPECT_TRUE(file.overrides().empty());
  EXPECT_FALSE(file.load_failed());
  EXPECT_EQ(0, disk_.writes);
  EXPECT_TRUE(disk_.files.empty());
}

// Mac testExplicitDisabledAndRestoredDefaultRemainDistinctAfterReload.
TEST_F(CustomShortcutsFileTest, DisabledAndNoOverrideStayApartAfterReload) {
  CustomShortcutsFile file = Open();
  ASSERT_TRUE(file.Set(path_, kReload, custom_));
  ASSERT_TRUE(file.Set(path_, kReload, Disabled()));
  CustomShortcutsFile loaded = Open();
  ASSERT_TRUE(loaded.Reload(path_));
  ASSERT_EQ(1u, loaded.overrides().count(kReload));
  EXPECT_TRUE(SameState(Disabled(), loaded.overrides().at(kReload)));
  // The record keeps a null key, it is not left out.
  EXPECT_EQ(R"([{"commandId":33002,"key":null}])", disk_.files[path_]);

  ASSERT_TRUE(loaded.Set(path_, kReload, std::nullopt));
  ASSERT_TRUE(file.Reload(path_));
  EXPECT_EQ(0u, file.overrides().count(kReload));
  EXPECT_EQ("[]", disk_.files[path_]);
}

// Mac testLegacyOmittedKeyAndUnknownCommandSurviveAnotherEdit.
TEST_F(CustomShortcutsFileTest, AnOmittedKeyIsDisabledAndUnknownIdsSurvive) {
  disk_.files[path_] =
      R"([{"commandId":999991},{"commandId":999992,"key":)"
      R"({"vk":88,"ctrl":true,"shift":false,"alt":false,"future":1}}])";
  CustomShortcutsFile file = Open();
  ASSERT_TRUE(file.Reload(path_));
  ASSERT_TRUE(file.Set(path_, kReload, custom_));
  CustomShortcutsFile loaded = Open();
  ASSERT_TRUE(loaded.Reload(path_));
  EXPECT_TRUE(SameState(Disabled(), loaded.overrides().at(999991)));
  EXPECT_TRUE(
      SameState(Custom('X', kShellKeyCtrl), loaded.overrides().at(999992)));
  EXPECT_TRUE(SameState(custom_, loaded.overrides().at(kReload)));
}

// The exact bytes of one write: sorted by command id, every key member
// written, the modifiers by name.
TEST_F(CustomShortcutsFileTest, TheFileHasTheDocumentedBytes) {
  CustomShortcutsFile file = Open();
  ASSERT_TRUE(file.Set(path_, 99, Disabled()));
  ASSERT_TRUE(file.Set(path_, 3, Custom('N', kShellKeyCtrl | kShellKeyAlt)));
  EXPECT_EQ(R"([{"commandId":3,"key":{"alt":true,"ctrl":true,"shift":false,)"
            R"("vk":78}},{"commandId":99,"key":null}])",
            disk_.files[path_]);
}

// Mac testSerializationOrdersCommandsDeterministically.
TEST_F(CustomShortcutsFileTest, CommandsAreWrittenInIdOrder) {
  CustomShortcutsFile file = Open();
  ASSERT_TRUE(file.Set(path_, 99, Disabled()));
  ASSERT_TRUE(file.Set(path_, 3, Disabled()));
  EXPECT_EQ(R"([{"commandId":3,"key":null},{"commandId":99,"key":null}])",
            disk_.files[path_]);
}

// Mac testWriteFailureKeepsRuntimeAndDiskAndCanRetry.
TEST_F(CustomShortcutsFileTest, AFailedWriteKeepsMemoryAndDiskAndCanRetry) {
  Seed();
  const std::string original = disk_.files[path_];
  CustomShortcutsFile file = Open();
  ASSERT_TRUE(file.Reload(path_));
  disk_.write_fails = true;
  EXPECT_FALSE(file.Set(path_, kReload, Disabled()));
  EXPECT_TRUE(SameState(custom_, file.overrides().at(kReload)));
  EXPECT_EQ(original, disk_.files[path_]);
  disk_.write_fails = false;
  EXPECT_TRUE(file.Set(path_, kReload, Disabled()));
  EXPECT_TRUE(SameState(Disabled(), file.overrides().at(kReload)));
}

// Mac testCorruptReloadPreservesSameAccountAndBlocksSubsequentWrites.
TEST_F(CustomShortcutsFileTest,
       ADamagedReloadKeepsTheOverridesAndBlocksWrites) {
  Seed();
  CustomShortcutsFile file = Open();
  ASSERT_TRUE(file.Reload(path_));
  disk_.files[path_] = "not valid json";
  EXPECT_FALSE(file.Reload(path_));
  EXPECT_TRUE(SameState(custom_, file.overrides().at(kReload)));
  EXPECT_TRUE(file.load_failed());
  EXPECT_FALSE(file.load_error().empty());
  EXPECT_FALSE(file.Set(path_, kReload, Disabled()));
  EXPECT_EQ("not valid json", disk_.files[path_]);
  EXPECT_EQ(0, disk_.writes);
}

// Mac testReadPermissionFailureIsNotTreatedAsMissing.
TEST_F(CustomShortcutsFileTest, AReadErrorIsNotAMissingFile) {
  disk_.files[path_] = "[]";
  disk_.read_fails = true;
  CustomShortcutsFile file = Open();
  EXPECT_FALSE(file.Reload(path_));
  EXPECT_TRUE(file.load_failed());
  EXPECT_FALSE(file.Set(path_, kReload, custom_));
  EXPECT_EQ(0, disk_.writes);
}

// Mac testFailedAccountSwitchDoesNotExposePreviousAccountBindings.
TEST_F(CustomShortcutsFileTest, AFailedSwitchHandsOverNothingOfTheOldFile) {
  Seed();
  CustomShortcutsFile file = Open();
  ASSERT_TRUE(file.Reload(path_));
  const std::string other = "/data/Phi/users/other/CustomShortcuts.json";
  disk_.files[other] = "broken";
  EXPECT_FALSE(file.Reload(other));
  EXPECT_TRUE(file.overrides().empty());
  EXPECT_EQ(other, file.path());
  EXPECT_FALSE(file.Set(other, kReload, custom_));
  CustomShortcutsFile first = Open();
  ASSERT_TRUE(first.Reload(path_));
  EXPECT_TRUE(SameState(custom_, first.overrides().at(kReload)));
}

// Mac testExplicitResetPreservesDamagedBytesInRecoveryFile.
TEST_F(CustomShortcutsFileTest, ResetKeepsTheDamagedBytesInARecoveryFile) {
  disk_.files[path_] = "[{ partial json";
  CustomShortcutsFile file = Open();
  EXPECT_FALSE(file.Reload(path_));
  ASSERT_TRUE(file.RestoreDefaults(path_));
  ASSERT_FALSE(file.recovery_path().empty());
  EXPECT_EQ("[{ partial json", disk_.files[file.recovery_path()]);
  EXPECT_EQ("[]", disk_.files[path_]);
  EXPECT_TRUE(file.overrides().empty());
  EXPECT_FALSE(file.load_failed());
  // <name>.recovery-<upper-case v4 UUID>.json beside the file.
  const std::string prefix = "/data/Phi/CustomShortcuts.recovery-";
  ASSERT_EQ(0u, file.recovery_path().rfind(prefix, 0)) << file.recovery_path();
  const std::string uuid = file.recovery_path().substr(
      prefix.size(), file.recovery_path().size() - prefix.size() - 5);
  ASSERT_EQ(36u, uuid.size());
  EXPECT_EQ('4', uuid[14]);
  for (char c : uuid) {
    EXPECT_TRUE(c == '-' || (c >= '0' && c <= '9') || (c >= 'A' && c <= 'F'))
        << uuid;
  }
}

// Mac testBackupFailurePreventsResettingDamagedConfiguration.
TEST_F(CustomShortcutsFileTest, ResetWritesNothingWhenTheCopyFails) {
  disk_.files[path_] = "broken";
  disk_.backup_fails = true;
  CustomShortcutsFile file = Open();
  EXPECT_FALSE(file.RestoreDefaults(path_));
  EXPECT_EQ("broken", disk_.files[path_]);
  EXPECT_EQ(0, disk_.writes);
  EXPECT_TRUE(file.load_failed());
}

// Mac testResetWriteFailurePreservesOriginalAndRecovery.
TEST_F(CustomShortcutsFileTest, AFailedResetWriteLeavesTheOriginalAndTheCopy) {
  disk_.files[path_] = "broken";
  disk_.write_fails = true;
  CustomShortcutsFile file = Open();
  EXPECT_FALSE(file.RestoreDefaults(path_));
  EXPECT_EQ("broken", disk_.files[path_]);
  ASSERT_FALSE(file.recovery_path().empty());
  EXPECT_EQ("broken", disk_.files[file.recovery_path()]);
  EXPECT_TRUE(file.load_failed());
}

// Mac testRestoreAllWriteFailureRetainsValidOverrides.
TEST_F(CustomShortcutsFileTest, AFailedResetKeepsTheValidOverrides) {
  Seed();
  const std::string original = disk_.files[path_];
  CustomShortcutsFile file = Open();
  ASSERT_TRUE(file.Reload(path_));
  disk_.write_fails = true;
  EXPECT_FALSE(file.RestoreDefaults(path_));
  EXPECT_TRUE(SameState(custom_, file.overrides().at(kReload)));
  EXPECT_EQ(original, disk_.files[path_]);
  EXPECT_TRUE(file.recovery_path().empty());
}

// A good file is reset without a copy.
TEST_F(CustomShortcutsFileTest, ResettingAGoodFileMakesNoCopy) {
  Seed();
  CustomShortcutsFile file = Open();
  ASSERT_TRUE(file.Reload(path_));
  ASSERT_TRUE(file.RestoreDefaults(path_));
  EXPECT_EQ("[]", disk_.files[path_]);
  EXPECT_TRUE(file.recovery_path().empty());
  EXPECT_EQ(1u, disk_.files.size());
}

// Mac testDuplicateCommandIDsRejectAmbiguousConfiguration.
TEST_F(CustomShortcutsFileTest, ACommandListedTwiceFailsTheFile) {
  disk_.files[path_] =
      R"([{"commandId":1,"key":null},{"commandId":1,"key":null}])";
  CustomShortcutsFile file = Open();
  EXPECT_FALSE(file.Reload(path_));
  EXPECT_TRUE(file.load_failed());
  EXPECT_FALSE(file.Set(path_, kReload, custom_));
}

// Mac testSuccessfulReloadAfterRepairAllowsWritesAgain.
TEST_F(CustomShortcutsFileTest, ARepairedFileAllowsWritesAgain) {
  disk_.files[path_] = "broken";
  CustomShortcutsFile file = Open();
  EXPECT_FALSE(file.Reload(path_));
  disk_.files[path_] = "[]";
  ASSERT_TRUE(file.Reload(path_));
  ASSERT_TRUE(file.Set(path_, kReload, custom_));
  EXPECT_FALSE(file.load_failed());
  EXPECT_TRUE(SameState(custom_, file.overrides().at(kReload)));
}

// Mac testReassignmentPersistsTargetAndDisablesAllConflictingCommandsTogether.
TEST_F(CustomShortcutsFileTest, ConflictsAreWrittenWithTheTarget) {
  Seed();
  CustomShortcutsFile file = Open();
  ASSERT_TRUE(file.Reload(path_));
  ASSERT_TRUE(
      file.Set(path_, 99, custom_,
               {{kReload, Disabled()}, {100, Disabled()}, {99, Disabled()}}));
  CustomShortcutsFile loaded = Open();
  ASSERT_TRUE(loaded.Reload(path_));
  EXPECT_TRUE(SameState(custom_, loaded.overrides().at(99)));
  EXPECT_TRUE(SameState(Disabled(), loaded.overrides().at(kReload)));
  EXPECT_TRUE(SameState(Disabled(), loaded.overrides().at(100)));
}

// Mac testFailedReassignmentDoesNotDisableAnyPreviousOwner.
TEST_F(CustomShortcutsFileTest, AFailedReassignmentChangesNoOwner) {
  Seed();
  const std::string original = disk_.files[path_];
  CustomShortcutsFile file = Open();
  ASSERT_TRUE(file.Reload(path_));
  disk_.write_fails = true;
  EXPECT_FALSE(
      file.Set(path_, 99, custom_, {{kReload, Disabled()}, {100, Disabled()}}));
  EXPECT_TRUE(SameState(custom_, file.overrides().at(kReload)));
  EXPECT_EQ(0u, file.overrides().count(99));
  EXPECT_EQ(0u, file.overrides().count(100));
  EXPECT_EQ(original, disk_.files[path_]);
}

// What makes a file fail (Mac's decoder, :76-82).
TEST_F(CustomShortcutsFileTest, TheWrongShapesFailTheFile) {
  const std::vector<std::string> bad = {
      R"({"commandId":1})",                   // Not a list.
      R"([1])",                               // Not an object.
      R"([{"key":null}])",                    // No commandId.
      R"([{"commandId":"1"}])",               // commandId is no integer.
      R"([{"commandId":1,"key":5}])",         // key is no object.
      R"([{"commandId":1,"key":{"vk":1}}])",  // Members missing.
      R"([{"commandId":1,"key":{"vk":"A","ctrl":true,"shift":false,"alt":false}}])",
      R"([{"commandId":1,"key":{"vk":65,"ctrl":1,"shift":false,"alt":false}}])",
  };
  for (const std::string& text : bad) {
    disk_.files[path_] = text;
    CustomShortcutsFile file = Open();
    EXPECT_FALSE(file.Reload(path_)) << text;
    EXPECT_TRUE(file.overrides().empty()) << text;
  }
}

// The paths: the guest's beside the account directories, an account's in
// its own directory (the one its store is in).
TEST(CustomShortcutsPathTest, TheGuestAndAnAccountHaveTheirOwnFile) {
  EXPECT_EQ("/udd/Phi/CustomShortcuts.json", CustomShortcutsPath("/udd", ""));
  EXPECT_EQ("/udd/Phi/users/auth0_fakeuser1/CustomShortcuts.json",
            CustomShortcutsPath("/udd", "auth0|fakeuser1"));
}

class LiveCustomShortcutsFileTest : public testing::Test {
 protected:
  void SetUp() override {
    dir_ = fs::temp_directory_path() /
           ("phi_custom_shortcuts_" + std::to_string(::getpid()) + "_" +
            testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(dir_);
    fs::create_directories(dir_);
  }
  void TearDown() override {
    std::error_code ignore;
    for (const auto& entry : fs::recursive_directory_iterator(dir_, ignore)) {
      ::chmod(entry.path().c_str(), 0700);
    }
    fs::remove_all(dir_);
  }
  std::string Path() const { return (dir_ / "Phi" / "CustomShortcuts.json"); }
  fs::path dir_;
};

// The real calls: the directory is made, the file is written whole and read
// back, and a recovery copy never replaces a file.
TEST_F(LiveCustomShortcutsFileTest, AWriteMakesTheDirectoryAndReadsBack) {
  CustomShortcutsFile file;
  ASSERT_TRUE(file.Reload(Path()));  // Missing: empty, nothing made.
  EXPECT_FALSE(fs::exists(dir_ / "Phi"));
  ASSERT_TRUE(file.Set(Path(), kReload, Custom('R', kShellKeyShift)));
  std::ifstream in(Path());
  const std::string text((std::istreambuf_iterator<char>(in)),
                         std::istreambuf_iterator<char>());
  EXPECT_EQ(
      R"([{"commandId":33002,"key":{"alt":false,"ctrl":false,"shift":true,)"
      R"("vk":82}}])",
      text);
  CustomShortcutsFile loaded;
  ASSERT_TRUE(loaded.Reload(Path()));
  EXPECT_TRUE(
      SameState(Custom('R', kShellKeyShift), loaded.overrides().at(kReload)));
}

// Mac testReadPermissionFailureIsNotTreatedAsMissing, on a real file.
TEST_F(LiveCustomShortcutsFileTest, AFileThatCannotBeReadFailsAndIsKept) {
  fs::create_directories(dir_ / "Phi");
  std::ofstream(Path()) << "[]";
  ::chmod(Path().c_str(), 0000);
  if (::access(Path().c_str(), R_OK) == 0) {
    GTEST_SKIP() << "the file stays readable (root?)";
  }
  CustomShortcutsFile file;
  EXPECT_FALSE(file.Reload(Path()));
  EXPECT_TRUE(file.load_failed());
  EXPECT_FALSE(file.Set(Path(), kReload, Disabled()));
  ::chmod(Path().c_str(), 0644);
  std::ifstream in(Path());
  std::string text;
  std::getline(in, text);
  EXPECT_EQ("[]", text);
}

TEST_F(LiveCustomShortcutsFileTest, TheRecoveryCopyIsAFileOfItsOwn) {
  fs::create_directories(dir_ / "Phi");
  std::ofstream(Path()) << "damaged";
  CustomShortcutsFile file;
  EXPECT_FALSE(file.Reload(Path()));
  ASSERT_TRUE(file.RestoreDefaults(Path()));
  std::ifstream copy(file.recovery_path());
  std::string text;
  std::getline(copy, text);
  EXPECT_EQ("damaged", text);
  // The live backup refuses an existing target.
  EXPECT_FALSE(CustomShortcutsFile::LiveFileAccess().backup(
      Path(), file.recovery_path()));
}

}  // namespace
}  // namespace phi_client
