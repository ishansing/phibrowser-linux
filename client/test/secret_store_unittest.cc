// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/secret_store.h"
#include <optional>

#include <sys/stat.h>
#include <unistd.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

#include "client/store/file_secret_store.h"
#include "client/store/make_directories.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

namespace fs = std::filesystem;

// FydeOS saves always; a
// plain desktop saves only with a keyring.
TEST(ChooseTokenStorageTest, FydeOsAlwaysSaves) {
  EXPECT_EQ(TokenStorage::kCryptohome, ChooseTokenStorage(false, true));
  EXPECT_EQ(TokenStorage::kCryptohome, ChooseTokenStorage(true, true));
}

TEST(ChooseTokenStorageTest, AKeyringSavesElsewhere) {
  EXPECT_EQ(TokenStorage::kKeyring, ChooseTokenStorage(true, false));
}

TEST(ChooseTokenStorageTest, NoKeyringOffFydeOsSavesNothing) {
  EXPECT_EQ(TokenStorage::kNone, ChooseTokenStorage(false, false));
}

// FydeOS (ChromiumOS) is recognised by the CHROMEOS_RELEASE_*
// keys of /etc/lsb-release.
TEST(IsFydeOsTest, RecognisesTheChromeOsReleaseKeys) {
  EXPECT_TRUE(
      IsFydeOs("CHROMEOS_RELEASE_NAME=Chromium OS\n"
               "CHROMEOS_RELEASE_VERSION=15000.1\n"));
  EXPECT_TRUE(IsFydeOs("DISTRIB_ID=x\nCHROMEOS_RELEASE_BOARD=amd64-generic"));
  EXPECT_TRUE(IsFydeOs("CHROMEOS_RELEASE_TRACK=stable-channel"));
}

TEST(IsFydeOsTest, OtherSystemsAreNot) {
  EXPECT_FALSE(IsFydeOs(""));
  EXPECT_FALSE(IsFydeOs("DISTRIB_ID=Ubuntu\nDISTRIB_RELEASE=24.04\n"));
  // Only a key counts, not a value or a comment that names it.
  EXPECT_FALSE(IsFydeOs("DISTRIB_DESCRIPTION=CHROMEOS_RELEASE_NAME=x\n"));
  EXPECT_FALSE(IsFydeOs("# CHROMEOS_RELEASE_NAME=x\n"));
  EXPECT_FALSE(IsFydeOs(" CHROMEOS_RELEASE_NAME=x\n"));
}

TEST(ReadLsbReleaseTest, ReadsThePathItIsGiven) {
  const std::string path = testing::TempDir() + "phi_lsb_release_test";
  {
    std::ofstream(path) << "CHROMEOS_RELEASE_NAME=Chromium OS\n";
  }
  EXPECT_TRUE(IsFydeOs(ReadLsbRelease(path)));
  std::remove(path.c_str());
  EXPECT_EQ("", ReadLsbRelease(path));
}

class FileSecretStoreTest : public testing::Test {
 protected:
  void SetUp() override {
    dir_ = fs::temp_directory_path() /
           ("phi_secret_" + std::to_string(::getpid()) + "_" +
            testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(dir_);
  }
  void TearDown() override { fs::remove_all(dir_); }
  fs::path dir_;
};

TEST_F(FileSecretStoreTest, SavesLoadsAndRemoves) {
  auto store = NewFileSecretStore(dir_.string());
  EXPECT_EQ(std::nullopt, store->Load("PhiAuth"));
  ASSERT_TRUE(store->Save("PhiAuth", "secret-1"));
  EXPECT_EQ("secret-1", store->Load("PhiAuth"));
  ASSERT_TRUE(store->Save("PhiAuth", "secret-2"));
  EXPECT_EQ("secret-2", store->Load("PhiAuth"));
  EXPECT_TRUE(store->Remove("PhiAuth"));
  EXPECT_EQ(std::nullopt, store->Load("PhiAuth"));
  EXPECT_TRUE(store->Remove("PhiAuth"));  // Nothing left is a success.
}

TEST_F(FileSecretStoreTest, TheFileIsPrivateToTheUser) {
  auto store = NewFileSecretStore(dir_.string());
  ASSERT_TRUE(store->Save("PhiAuth", "x"));
  struct stat st;
  ASSERT_EQ(0, ::stat((dir_ / "PhiAuth").c_str(), &st));
  EXPECT_EQ(0600u, st.st_mode & 0777);
}

TEST_F(FileSecretStoreTest, ASecretSurvivesANewInstance) {
  ASSERT_TRUE(NewFileSecretStore(dir_.string())->Save("PhiAuth", "kept"));
  EXPECT_EQ("kept", NewFileSecretStore(dir_.string())->Load("PhiAuth"));
}

TEST_F(FileSecretStoreTest, ANameThatIsAPathIsRefused) {
  auto store = NewFileSecretStore(dir_.string());
  EXPECT_FALSE(store->Save("../escape", "x"));
  EXPECT_FALSE(store->Save("a/b", "x"));
  EXPECT_FALSE(store->Save("", "x"));
  EXPECT_FALSE(store->Save("..", "x"));
  EXPECT_EQ(std::nullopt, store->Load("../escape"));
  EXPECT_FALSE(store->Remove("../escape"));
  EXPECT_FALSE(fs::exists(dir_.parent_path() / "escape"));
}

TEST_F(FileSecretStoreTest, AFailedSaveLeavesTheOldValue) {
  auto store = NewFileSecretStore(dir_.string());
  ASSERT_TRUE(store->Save("PhiAuth", "old"));
  if (::geteuid() == 0) {
    GTEST_SKIP() << "root ignores directory permissions";
  }
  ASSERT_EQ(0, ::chmod(dir_.c_str(), 0500));
  EXPECT_FALSE(store->Save("PhiAuth", "new"));
  ::chmod(dir_.c_str(), 0700);
  EXPECT_EQ("old", store->Load("PhiAuth"));
}

TEST_F(FileSecretStoreTest, MakeDirectoriesMakesTheWholePath) {
  const std::string deep = (dir_ / "a" / "b" / "c").string();
  EXPECT_TRUE(MakeDirectories(deep));
  EXPECT_TRUE(fs::is_directory(deep));
  EXPECT_TRUE(MakeDirectories(deep));  // Already there.
  EXPECT_FALSE(MakeDirectories(""));
  // A file in the way is no directory.
  std::ofstream(dir_ / "file") << "x";
  EXPECT_FALSE(MakeDirectories((dir_ / "file" / "x").string()));
}

}  // namespace
}  // namespace phi_client
