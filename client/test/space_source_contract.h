// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_TEST_SPACE_SOURCE_CONTRACT_H_
#define CLIENT_TEST_SPACE_SOURCE_CONTRACT_H_

// The behaviour every SpaceSource shares, whatever store is behind it: the
// account defaults file, the restore record,
// a store that does not open. The tests are in
// space_source_contract_unittest.cc; each store's own test file instantiates
// them with its SpaceSourceImplementation (INSTANTIATE_TEST_SUITE_P).

#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/json/json_reader.h"
#include "base/values.h"
#include "client/space_host.h"
#include "client/space_model.h"
#include "gtest/gtest.h"

namespace phi_client {

// How a test opens one kind of store.
class SpaceSourceImplementation {
 public:
  virtual ~SpaceSourceImplementation() = default;
  // The source of `account_id` ("" the guest) under `<user_data_dir>/Phi`.
  virtual std::unique_ptr<SpaceSource> Open(
      const std::string& user_data_dir,
      const std::string& account_id) const = 0;
  // A source whose store cannot open: `<user_data_dir>/Phi` is a file.
  virtual std::unique_ptr<SpaceSource> OpenUnopenable(
      const std::string& user_data_dir) const = 0;
  // What such a source reports: the client core's store kOther, the
  // data core its own value.
  virtual StoreOpenFailure UnopenableFailure() const = 0;
  // The account's directory under `root` (the user data dir): the one place
  // that knows `Phi/users/<AccountDirName>`.
  virtual std::filesystem::path AccountDir(
      const std::filesystem::path& root,
      const std::string& account_id) const = 0;
  // Whether a Space's theme is kept in the account defaults file
  // (spaceThemeIds): the client core's store. The data core keeps it in the
  // Space's row (DIFFERENCE 13, data_core_contract_unittest.cc).
  virtual bool ThemesInDefaultsFile() const { return true; }
  // The instantiation's name in the test names.
  virtual std::string Name() const = 0;
  // At the end of each test, before its directory goes: waits until what
  // the test's sources left running has ended (the data core's mounts
  // close on their own thread). Nothing by default.
  virtual void Settle() const {}
};

class SpaceSourceContractTest
    : public testing::TestWithParam<const SpaceSourceImplementation*> {
 protected:
  void SetUp() override {
    // A parameterized test's name ends in "/<param>": one directory level.
    std::string name =
        testing::UnitTest::GetInstance()->current_test_info()->name();
    std::replace(name.begin(), name.end(), '/', '_');
    root_ = std::filesystem::temp_directory_path() /
            ("phi_space_source_contract_" + std::to_string(::getpid()) + "_" +
             name);
    std::filesystem::remove_all(root_);
    std::filesystem::create_directories(root_);
  }
  void TearDown() override {
    GetParam()->Settle();
    std::filesystem::remove_all(root_);
  }

  std::string UserDataDir() const { return root_.string(); }
  std::unique_ptr<SpaceSource> Open(const std::string& account_id = "") const {
    return GetParam()->Open(UserDataDir(), account_id);
  }
  std::unique_ptr<SpaceSource> OpenUnopenable() const {
    return GetParam()->OpenUnopenable(UserDataDir());
  }
  // The guest account's defaults file.
  std::filesystem::path DefaultsFile() const {
    return GetParam()->AccountDir(root_, "") / "defaults" /
           "account_defaults.json";
  }

  std::filesystem::path root_;
};

// The tests of a theme kept in the account defaults file: instantiated for
// the client core's store alone (DIFFERENCE 13).
class DefaultsThemeContractTest : public SpaceSourceContractTest {};

// The test names carry the implementation's name.
inline std::string SpaceSourceName(
    const testing::TestParamInfo<const SpaceSourceImplementation*>& info) {
  return info.param->Name();
}

// A Space as the New Space form makes it.
inline SpaceInfo NewSpace(const std::string& name,
                          const std::string& theme = "mint") {
  SpaceInfo info;
  info.name = name;
  info.color = "#8AE25A";
  info.icon = "phi:phi-icon-mail";
  info.theme = theme;
  info.profile_id = "Work";
  return info;
}

inline std::string ReadFile(const std::filesystem::path& file) {
  std::ifstream in(file);
  return std::string((std::istreambuf_iterator<char>(in)),
                     std::istreambuf_iterator<char>());
}

inline base::DictValue ReadDict(const std::filesystem::path& file) {
  std::optional<base::DictValue> dict =
      base::JSONReader::ReadDict(ReadFile(file), base::JSON_PARSE_RFC);
  EXPECT_TRUE(dict.has_value()) << ReadFile(file);
  return dict ? std::move(*dict) : base::DictValue();
}

// A directory the process cannot write into: the defaults write fails.
class ReadOnlyDefaults {
 public:
  explicit ReadOnlyDefaults(const std::filesystem::path& dir) : dir_(dir) {
    std::filesystem::create_directories(dir_);
    ::chmod(dir_.c_str(), 0555);
  }
  ~ReadOnlyDefaults() { Restore(); }
  ReadOnlyDefaults(const ReadOnlyDefaults&) = delete;
  ReadOnlyDefaults& operator=(const ReadOnlyDefaults&) = delete;
  void Restore() { ::chmod(dir_.c_str(), 0755); }
  bool Effective() const { return ::access(dir_.c_str(), W_OK) != 0; }

 private:
  std::filesystem::path dir_;
};

}  // namespace phi_client

#endif  // CLIENT_TEST_SPACE_SOURCE_CONTRACT_H_
