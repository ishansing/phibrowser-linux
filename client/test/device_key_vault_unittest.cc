// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The data core's device key vault on the platform (the port
// datacore/sync/ports.h DeviceKeyVault) and the rotation of the key
// (DeviceKeyRotationVault). The
// keyring is client/test/fake_secret_service.py on a private bus, never this
// machine's; the FydeOS file is in a temp directory. No test prints a key:
// keys are compared as booleans with fixed messages.

#include "client/store/data_core/device_key_vault.h"

#include <dirent.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <fstream>
#include <functional>
#include <ios>
#include <iterator>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "client/secret_service_store.h"
#include "client/store/device_key_files.h"
#include "client/test/test_process.h"
#include "datacore/sync/ports.h"
#include "datacore/sync/secret.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using phi_datacore::sync::KeyRead;
using phi_datacore::sync::PublicKey;
using phi_datacore::sync::RotationView;
using phi_datacore::sync::SecretBytes;
using Status = KeyRead::Status;

constexpr char kFydeOsLsb[] =
    "CHROMEOS_RELEASE_NAME=FydeOS\nCHROMEOS_RELEASE_VERSION=1\n";
constexpr char kUbuntuLsb[] = "DISTRIB_ID=Ubuntu\nDISTRIB_RELEASE=24.04\n";
constexpr char kOctets[] = "application/octet-stream";

// The answers one test's callbacks received, any thread.
class Answers {
 public:
  struct One {
    Status status = Status::kUnreadable;
    std::vector<uint8_t> key;
    std::thread::id thread;
  };

  std::function<void(KeyRead)> Callback() {
    return [this](KeyRead read) {
      std::lock_guard<std::mutex> lock(mutex_);
      if (inside_call_) {
        ++inside_;
      }
      One one;
      one.status = read.status;
      one.key.assign(read.key.bytes().begin(), read.key.bytes().end());
      one.thread = std::this_thread::get_id();
      got_.push_back(std::move(one));
      changed_.notify_all();
    };
  }

  // Waits (at most 30 s) until |count| answers came.
  bool WaitFor(size_t count) {
    std::unique_lock<std::mutex> lock(mutex_);
    return changed_.wait_for(lock, std::chrono::seconds(30),
                             [&] { return got_.size() >= count; });
  }

  // Calls |call| with "inside a call" set, so that an answer given inside
  // it is counted.
  template <typename Call>
  void Inside(Call call) {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      inside_call_ = true;
    }
    call();
    std::lock_guard<std::mutex> lock(mutex_);
    inside_call_ = false;
  }

  std::vector<One> got() {
    std::lock_guard<std::mutex> lock(mutex_);
    return got_;
  }
  int inside() {
    std::lock_guard<std::mutex> lock(mutex_);
    return inside_;
  }

 private:
  std::mutex mutex_;
  std::condition_variable changed_;
  std::vector<One> got_;
  bool inside_call_ = false;
  int inside_ = 0;
};

// One Read, waited for.
Answers::One ReadNow(PlatformDeviceKeyVault& vault, bool create) {
  Answers answers;
  vault.Read(create, answers.Callback());
  if (!answers.WaitFor(1)) {
    ADD_FAILURE() << "the vault did not answer";
    return {};
  }
  return answers.got()[0];
}

bool AvailableNow(PlatformDeviceKeyVault& vault) {
  std::mutex mutex;
  std::condition_variable changed;
  int answers = 0;
  bool usable = false;
  vault.Availability([&](bool u) {
    std::lock_guard<std::mutex> lock(mutex);
    usable = u;
    ++answers;
    changed.notify_all();
  });
  std::unique_lock<std::mutex> lock(mutex);
  EXPECT_TRUE(changed.wait_for(lock, std::chrono::seconds(30),
                               [&] { return answers > 0; }));
  EXPECT_EQ(1, answers);
  return usable;
}

std::vector<uint8_t> FakeKey(size_t size, uint8_t salt = 0) {
  std::vector<uint8_t> key(size);
  for (size_t i = 0; i < size; ++i) {
    key[i] = static_cast<uint8_t>((i % 2 ? 0xff : i) ^ salt);
  }
  return key;
}

// Every buffer that held key bytes, as it was freed: the count and how
// many were not all zeros.
std::atomic<int> g_freed{0};
std::atomic<int> g_freed_dirty{0};
void CountFreed(std::span<const uint8_t> storage) {
  ++g_freed;
  for (uint8_t b : storage) {
    if (b != 0) {
      ++g_freed_dirty;
      return;
    }
  }
}
class WipeWatch {
 public:
  WipeWatch() {
    g_freed = 0;
    g_freed_dirty = 0;
    SecretBytes::SetFreeObserverForTesting(&CountFreed);
    KeyBuffer::SetWipeObserverForTesting(&CountFreed);
  }
  ~WipeWatch() {
    SecretBytes::SetFreeObserverForTesting(nullptr);
    KeyBuffer::SetWipeObserverForTesting(nullptr);
  }
  WipeWatch(const WipeWatch&) = delete;
  WipeWatch& operator=(const WipeWatch&) = delete;
};

// The private bus and the fake Secret Service, as
// client/test/secret_service_store_unittest.cc starts them; plus a temp
// account directory.
class DeviceKeyVaultTest : public ::testing::Test {
 protected:
  static void SetUpTestSuite() {
    std::string line;
    suite_bus = new TestProcess();
    if (suite_bus->Start(
            {"dbus-daemon", "--session", "--nofork", "--print-address=1"}, {},
            &line)) {
      suite_address = line;
      suite_script =
          TestProcess::FindRepoFile("client/test/fake_secret_service.py");
    } else {
      delete suite_bus;
      suite_bus = nullptr;
    }
  }
  static void TearDownTestSuite() {
    delete suite_bus;
    suite_bus = nullptr;
  }

  void SetUp() override {
    if (!suite_bus || suite_script.empty()) {
      GTEST_SKIP() << "no dbus-daemon or no fake service script";
    }
    char pattern[] = "/tmp/phi-device-key-vault-XXXXXX";
    ASSERT_NE(nullptr, mkdtemp(pattern));
    dir_ = pattern;
    config_.storage_id = "account-a";
    config_.account_dir = dir_;
    config_.lsb_release = kUbuntuLsb;
    config_.keyring.bus_address = suite_address;
    config_.keyring.call_timeout_ms = 3000;
    config_.keyring.user_data_scope = "scope-s";
  }
  void TearDown() override {
    service_.reset();
    if (!dir_.empty()) {
      std::string cmd = "rm -rf '" + dir_ + "'";
      if (system(cmd.c_str()) != 0) {
        ADD_FAILURE();
      }
    }
  }

  bool StartService(const std::vector<std::string>& flags = {}) {
    service_ = std::make_unique<TestProcess>();
    std::vector<std::string> argv = {
        access("/usr/bin/python3", X_OK) == 0 ? "/usr/bin/python3" : "python3",
        suite_script};
    argv.insert(argv.end(), flags.begin(), flags.end());
    std::string line;
    if (!service_->Start(argv, {"DBUS_SESSION_BUS_ADDRESS=" + suite_address},
                         &line) ||
        line != "READY") {
      service_.reset();
      ADD_FAILURE() << "the fake Secret Service did not start: " << line;
      return false;
    }
    return true;
  }

  // The keyring item of |config| as the client's byte path reads it.
  LoadStatus Item(const PlatformDeviceKeyVault::Config& config,
                  std::vector<uint8_t>* bytes) {
    SecretServiceStore store(config.keyring);
    return store.LoadBytes(
        "device-x25519-v1:" + config.storage_id,
        [&](std::span<const uint8_t> b) { bytes->assign(b.begin(), b.end()); });
  }
  bool PutItem(const PlatformDeviceKeyVault::Config& config,
               const std::vector<uint8_t>& bytes) {
    SecretServiceStore store(config.keyring);
    return store.SaveBytes("device-x25519-v1:" + config.storage_id, bytes,
                           kOctets);
  }

  std::string KeyPath() const { return dir_ + "/sync-device-key"; }
  std::vector<uint8_t> ReadRaw(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(in)),
                                std::istreambuf_iterator<char>());
  }
  void WriteRaw(const std::string& path, const std::vector<uint8_t>& bytes) {
    std::ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<const char*>(bytes.data()),
              static_cast<std::streamsize>(bytes.size()));
  }
  bool Exists(const std::string& path) {
    struct stat info = {};
    return stat(path.c_str(), &info) == 0;
  }

  static TestProcess* suite_bus;
  static std::string suite_address;
  static std::string suite_script;
  std::unique_ptr<TestProcess> service_;
  PlatformDeviceKeyVault::Config config_;
  std::string dir_;
};

TestProcess* DeviceKeyVaultTest::suite_bus = nullptr;
std::string DeviceKeyVaultTest::suite_address;
std::string DeviceKeyVaultTest::suite_script;

// --- the keyring ---

// Mac DeviceKeyStore.swift:150: no item -> nil.
TEST_F(DeviceKeyVaultTest, ReadingAnEmptyKeyringIsAbsentAndCreatesNothing) {
  ASSERT_TRUE(StartService());
  PlatformDeviceKeyVault vault(config_);
  EXPECT_EQ(Status::kAbsent, ReadNow(vault, false).status);
  std::vector<uint8_t> bytes;
  EXPECT_EQ(LoadStatus::kAbsent, Item(config_, &bytes));
}

// proto create_device_key; Mac DeviceKeyStore.swift:52-63. A new vault
// reads the kept key from the store (no cache: AccountDataCore.swift:
// 1109-1112).
TEST_F(DeviceKeyVaultTest, CreatingKeepsA32ByteKeyThatANewVaultReads) {
  ASSERT_TRUE(StartService());
  Answers::One created;
  {
    PlatformDeviceKeyVault vault(config_);
    created = ReadNow(vault, true);
  }
  ASSERT_EQ(Status::kFound, created.status);
  EXPECT_EQ(32u, created.key.size());
  std::vector<uint8_t> item;
  ASSERT_EQ(LoadStatus::kFound, Item(config_, &item));
  EXPECT_TRUE(item == created.key) << "the item is not the key answered";
  PlatformDeviceKeyVault again(config_);
  Answers::One read = ReadNow(again, false);
  EXPECT_EQ(Status::kFound, read.status);
  EXPECT_TRUE(read.key == created.key) << "a new vault read another key";
}

TEST_F(DeviceKeyVaultTest, CreatingWithAKeyKeptAnswersThatKeyUnchanged) {
  ASSERT_TRUE(StartService());
  const std::vector<uint8_t> kept = FakeKey(32);
  ASSERT_TRUE(PutItem(config_, kept));
  PlatformDeviceKeyVault vault(config_);
  Answers::One read = ReadNow(vault, true);
  EXPECT_EQ(Status::kFound, read.status);
  EXPECT_TRUE(read.key == kept) << "the answer is not the kept key";
  std::vector<uint8_t> item;
  ASSERT_EQ(LoadStatus::kFound, Item(config_, &item));
  EXPECT_TRUE(item == kept) << "the kept key was replaced";
}

// An item that is not a key is answered as found and not replaced
// (Mac DeviceKeyStore.swift:144-155: it throws, nothing is created); the
// kernel answers missing for its size.
TEST_F(DeviceKeyVaultTest, AnItemOfTheWrongSizeIsFoundAndNotReplaced) {
  ASSERT_TRUE(StartService());
  const std::vector<uint8_t> short_key = FakeKey(31);
  ASSERT_TRUE(PutItem(config_, short_key));
  {
    PlatformDeviceKeyVault vault(config_);
    Answers::One read = ReadNow(vault, true);
    EXPECT_EQ(Status::kFound, read.status);
    EXPECT_TRUE(read.key == short_key) << "not the 31 bytes kept";
  }
  std::vector<uint8_t> item;
  ASSERT_EQ(LoadStatus::kFound, Item(config_, &item));
  EXPECT_TRUE(item == short_key) << "the item was replaced";
}

TEST_F(DeviceKeyVaultTest, AnEmptyItemIsFoundWithNoBytesAndNotReplaced) {
  // Seeds carry no user_data_dir attribute: a vault without a scope.
  ASSERT_TRUE(StartService({"--seed-empty=device-x25519-v1:account-a"}));
  config_.keyring.user_data_scope.clear();
  PlatformDeviceKeyVault vault(config_);
  Answers::One read = ReadNow(vault, true);
  EXPECT_EQ(Status::kFound, read.status);
  EXPECT_TRUE(read.key.empty());
  std::vector<uint8_t> item = {9};
  ASSERT_EQ(LoadStatus::kFound, Item(config_, &item));
  EXPECT_TRUE(item.empty()) << "the empty item was replaced";
}

// A store that cannot be read is no answer about the key,
// and nothing is created. The next ask sees a keyring unlocked meanwhile.
TEST_F(DeviceKeyVaultTest, ALockedKeyringIsUnreadableUntilItIsUnlocked) {
  const std::string unlock = dir_ + "/unlocked";
  ASSERT_TRUE(StartService({"--locked", "--unlock-file=" + unlock}));
  PlatformDeviceKeyVault vault(config_);
  EXPECT_EQ(Status::kUnreadable, ReadNow(vault, true).status);
  WriteRaw(unlock, {});
  EXPECT_EQ(Status::kAbsent, ReadNow(vault, false).status);
  Answers::One read = ReadNow(vault, true);
  EXPECT_EQ(Status::kFound, read.status);
  EXPECT_EQ(32u, read.key.size());
}

TEST_F(DeviceKeyVaultTest, NoUsableKeyringIsUnreadableAndCreatesNothing) {
  ASSERT_TRUE(StartService({"--no-default"}));
  {
    PlatformDeviceKeyVault vault(config_);
    EXPECT_EQ(Status::kUnreadable, ReadNow(vault, true).status);
  }
  service_.reset();  // No service on the bus.
  {
    PlatformDeviceKeyVault vault(config_);
    EXPECT_EQ(Status::kUnreadable, ReadNow(vault, true).status);
  }
  {
    PlatformDeviceKeyVault::Config no_bus = config_;
    no_bus.keyring.bus_address = "unix:path=" + dir_ + "/no-bus";
    PlatformDeviceKeyVault vault(no_bus);
    EXPECT_EQ(Status::kUnreadable, ReadNow(vault, true).status);
  }
  {
    PlatformDeviceKeyVault::Config no_library = config_;
    no_library.keyring.sonames = {"libphi-no-such-dbus.so.9"};
    PlatformDeviceKeyVault vault(no_library);
    EXPECT_EQ(Status::kUnreadable, ReadNow(vault, true).status);
  }
  ASSERT_TRUE(StartService());
  std::vector<uint8_t> item;
  EXPECT_EQ(LoadStatus::kAbsent, Item(config_, &item));
}

TEST_F(DeviceKeyVaultTest, AHostileReplyIsUnreadable) {
  ASSERT_TRUE(StartService(
      {"--hostile=secret-notbytes", "--seed=device-x25519-v1:account-a=abc"}));
  config_.keyring.user_data_scope.clear();
  PlatformDeviceKeyVault vault(config_);
  EXPECT_EQ(Status::kUnreadable, ReadNow(vault, true).status);
}

// The keyring is never asked to unlock and no prompt is
// made, however often the vault is asked.
TEST_F(DeviceKeyVaultTest, ALockedKeyringIsNeverPromptedFor) {
  const std::string dismissed = dir_ + "/dismissed";
  ASSERT_TRUE(StartService({"--locked", "--dismiss-file=" + dismissed}));
  PlatformDeviceKeyVault vault(config_);
  for (int i = 0; i < 5; ++i) {
    EXPECT_EQ(Status::kUnreadable, ReadNow(vault, i % 2 == 0).status);
  }
  EXPECT_FALSE(Exists(dismissed));
}

// A write the keyring refuses (it asks
// for a prompt) keeps nothing: the prompt is dismissed, the new key wiped,
// and every buffer that held it is zeros; the answer is kAbsent (Mac
// DeviceKeyStore.swift:62-63, DataCoreDeviceKey.swift:48-53).
TEST_F(DeviceKeyVaultTest, ARefusedWriteKeepsNothingAndAnswersAbsent) {
  const std::string dismissed = dir_ + "/dismissed";
  ASSERT_TRUE(StartService({"--prompt", "--dismiss-file=" + dismissed}));
  int freed = 0;
  int dirty = 0;
  {
    WipeWatch watch;
    PlatformDeviceKeyVault vault(config_);
    EXPECT_EQ(Status::kAbsent, ReadNow(vault, true).status);
    freed = g_freed;
    dirty = g_freed_dirty;
  }
  EXPECT_LE(1, freed) << "no key buffer was seen being freed";
  EXPECT_EQ(0, dirty);
  EXPECT_TRUE(Exists(dismissed));
  std::vector<uint8_t> item;
  EXPECT_EQ(LoadStatus::kAbsent, Item(config_, &item));
}

// Mac's names and one item per user data directory.
TEST_F(DeviceKeyVaultTest, EachAccountAndEachDirectoryHasItsOwnKey) {
  ASSERT_TRUE(StartService());
  Answers::One created;
  {
    PlatformDeviceKeyVault vault(config_);
    created = ReadNow(vault, true);
  }
  ASSERT_EQ(Status::kFound, created.status);
  PlatformDeviceKeyVault::Config other_account = config_;
  other_account.storage_id = "account-b";
  PlatformDeviceKeyVault::Config other_directory = config_;
  other_directory.keyring.user_data_scope = "scope-t";
  {
    PlatformDeviceKeyVault vault(other_account);
    EXPECT_EQ(Status::kAbsent, ReadNow(vault, false).status);
  }
  {
    PlatformDeviceKeyVault vault(other_directory);
    EXPECT_EQ(Status::kAbsent, ReadNow(vault, false).status);
  }
  std::vector<uint8_t> item;
  ASSERT_EQ(LoadStatus::kFound, Item(config_, &item));
  EXPECT_TRUE(item == created.key);
}

// The keyring is asked off the caller's thread: a vault whose
// refused thread is the caller's still reads, and answers elsewhere.
TEST_F(DeviceKeyVaultTest, TheKeyringIsAskedOffTheCallersThread) {
  ASSERT_TRUE(StartService());
  config_.keyring.refuse_thread = std::this_thread::get_id();
  PlatformDeviceKeyVault vault(config_);
  Answers::One read = ReadNow(vault, true);
  EXPECT_EQ(Status::kFound, read.status);
  EXPECT_NE(std::this_thread::get_id(), read.thread);
}

// Two vaults of one account create at once: one key, answered to
// both (proto create_device_key: "two answers never name two keys"). The
// delay only widens the race.
TEST_F(DeviceKeyVaultTest, TwoVaultsCreatingAtOnceGetTheSameKey) {
  ASSERT_TRUE(StartService({"--delay=0.2"}));
  PlatformDeviceKeyVault first(config_);
  PlatformDeviceKeyVault second(config_);
  Answers answers;
  first.Read(true, answers.Callback());
  second.Read(true, answers.Callback());
  ASSERT_TRUE(answers.WaitFor(2));
  std::vector<Answers::One> got = answers.got();
  EXPECT_EQ(Status::kFound, got[0].status);
  EXPECT_EQ(Status::kFound, got[1].status);
  EXPECT_EQ(32u, got[0].key.size());
  EXPECT_TRUE(got[0].key == got[1].key) << "two keys were created";
}

TEST_F(DeviceKeyVaultTest, AvailabilityIsWhetherTheKeyringIsUsable) {
  ASSERT_TRUE(StartService());
  {
    PlatformDeviceKeyVault vault(config_);
    EXPECT_TRUE(AvailableNow(vault));
  }
  ASSERT_TRUE(StartService({"--locked"}));
  PlatformDeviceKeyVault vault(config_);
  EXPECT_FALSE(AvailableNow(vault));
}

// The destructor waits for the call in hand and drops the queued one,
// whose answer never comes.
TEST_F(DeviceKeyVaultTest, DestructionFinishesTheCallInHandAndDropsTheRest) {
  ASSERT_TRUE(StartService({"--delay=1"}));
  Answers in_hand;
  Answers queued;
  {
    PlatformDeviceKeyVault vault(config_);
    vault.Read(false, in_hand.Callback());
    // The first call is in the keyring (each of its calls takes a second)
    // before the second is queued.
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    vault.Read(true, queued.Callback());
  }
  EXPECT_EQ(1u, in_hand.got().size());
  EXPECT_EQ(0u, queued.got().size());
  std::this_thread::sleep_for(std::chrono::milliseconds(200));
  EXPECT_EQ(0u, queued.got().size());
}

// Once per Read, never inside it.
TEST_F(DeviceKeyVaultTest, EachReadIsAnsweredOnceAndNeverInsideTheCall) {
  ASSERT_TRUE(StartService());
  PlatformDeviceKeyVault vault(config_);
  Answers answers;
  answers.Inside([&] {
    vault.Read(true, answers.Callback());
    vault.Read(false, answers.Callback());
    vault.Read(true, answers.Callback());
  });
  ASSERT_TRUE(answers.WaitFor(3));
  std::this_thread::sleep_for(std::chrono::milliseconds(200));
  EXPECT_EQ(3u, answers.got().size());
  EXPECT_EQ(0, answers.inside());
}

// On the found and the created paths: every buffer that held the key
// is zeros when it is freed. The answer comes before the worker has freed
// its holder, so the counts are read once the vault is gone (it joins the
// worker).
TEST_F(DeviceKeyVaultTest, EveryKeyBufferIsWipedOnTheKeyringPaths) {
  ASSERT_TRUE(StartService());
  WipeWatch watch;
  {
    PlatformDeviceKeyVault vault(config_);
    ASSERT_EQ(Status::kFound, ReadNow(vault, true).status);
  }
  const int after_create = g_freed;
  EXPECT_LE(2, after_create) << "the new key and the answer's holder";
  {
    PlatformDeviceKeyVault vault(config_);
    ASSERT_EQ(Status::kFound, ReadNow(vault, false).status);
  }
  EXPECT_LT(after_create, g_freed.load());
  EXPECT_EQ(0, g_freed_dirty.load());
}

// --- FydeOS: a file in the account directory ---

TEST_F(DeviceKeyVaultTest, FydeOsKeepsTheKeyInAFileWithoutABus) {
  config_.lsb_release = kFydeOsLsb;
  config_.keyring.bus_address = "unix:path=" + dir_ + "/no-bus";
  Answers::One created;
  {
    PlatformDeviceKeyVault vault(config_);
    EXPECT_EQ(Status::kAbsent, ReadNow(vault, false).status);
    EXPECT_FALSE(Exists(KeyPath()));
    created = ReadNow(vault, true);
  }
  ASSERT_EQ(Status::kFound, created.status);
  EXPECT_EQ(32u, created.key.size());
  struct stat info = {};
  ASSERT_EQ(0, stat(KeyPath().c_str(), &info));
  EXPECT_EQ(0600u, info.st_mode & 0777);
  EXPECT_TRUE(ReadRaw(KeyPath()) == created.key) << "the file is not the key";
  PlatformDeviceKeyVault again(config_);
  Answers::One read = ReadNow(again, false);
  EXPECT_EQ(Status::kFound, read.status);
  EXPECT_TRUE(read.key == created.key) << "a new vault read another key";
}

// FydeOS saves in the file even with a usable keyring, and touches no
// keyring item.
TEST_F(DeviceKeyVaultTest, FydeOsUsesTheFileEvenWithAKeyring) {
  ASSERT_TRUE(StartService());
  config_.lsb_release = kFydeOsLsb;
  PlatformDeviceKeyVault vault(config_);
  ASSERT_EQ(Status::kFound, ReadNow(vault, true).status);
  EXPECT_TRUE(Exists(KeyPath()));
  std::vector<uint8_t> item;
  EXPECT_EQ(LoadStatus::kAbsent, Item(config_, &item));
}

// A directory where the file should be (not chmod 000, which root
// could read).
TEST_F(DeviceKeyVaultTest, FydeOsAFileThatCannotBeReadIsUnreadable) {
  config_.lsb_release = kFydeOsLsb;
  ASSERT_EQ(0, mkdir(KeyPath().c_str(), 0700));
  PlatformDeviceKeyVault vault(config_);
  EXPECT_EQ(Status::kUnreadable, ReadNow(vault, true).status);
  struct stat info = {};
  ASSERT_EQ(0, stat(KeyPath().c_str(), &info));
  EXPECT_TRUE(S_ISDIR(info.st_mode));
}

TEST_F(DeviceKeyVaultTest, FydeOsAFileOfTheWrongSizeIsFoundAndNotReplaced) {
  config_.lsb_release = kFydeOsLsb;
  const std::vector<uint8_t> short_key = FakeKey(31, 0x33);
  WriteRaw(KeyPath(), short_key);
  PlatformDeviceKeyVault vault(config_);
  Answers::One read = ReadNow(vault, true);
  EXPECT_EQ(Status::kFound, read.status);
  EXPECT_TRUE(read.key == short_key) << "not the 31 bytes kept";
  EXPECT_TRUE(ReadRaw(KeyPath()) == short_key) << "the file was replaced";
}

// The temp file's name taken by a directory: the write cannot be made, and
// every buffer that held the key is zeros.
TEST_F(DeviceKeyVaultTest, FydeOsAFailedWriteKeepsNothingAndAnswersAbsent) {
  config_.lsb_release = kFydeOsLsb;
  ASSERT_EQ(0, mkdir((KeyPath() + ".tmp").c_str(), 0700));
  WipeWatch watch;
  {
    PlatformDeviceKeyVault vault(config_);
    EXPECT_EQ(Status::kAbsent, ReadNow(vault, true).status);
  }
  EXPECT_FALSE(Exists(KeyPath()));
  EXPECT_LE(1, g_freed.load());
  const int after_failure = g_freed;
  ASSERT_EQ(0, rmdir((KeyPath() + ".tmp").c_str()));
  {
    PlatformDeviceKeyVault vault(config_);
    ASSERT_EQ(Status::kFound, ReadNow(vault, true).status);
    ASSERT_EQ(Status::kFound, ReadNow(vault, false).status);
  }
  EXPECT_LE(after_failure + 3, g_freed.load())
      << "the new key, the file read buffer and the answers' holders";
  EXPECT_EQ(0, g_freed_dirty.load());
}

// On FydeOS.
TEST_F(DeviceKeyVaultTest, FydeOsIsAlwaysAvailable) {
  config_.lsb_release = kFydeOsLsb;
  config_.keyring.bus_address = "unix:path=" + dir_ + "/no-bus";
  PlatformDeviceKeyVault vault(config_);
  EXPECT_TRUE(AvailableNow(vault));
}

// --- the rotation (Mac AccountDataCore.swift:1171-1198) ---

// The first answer of a port call that answers with a T, and how many
// answers came, from any thread.
template <typename T>
class Await {
 public:
  std::function<void(T)> Callback() {
    std::shared_ptr<State> state = state_;
    return [state](T value) {
      std::lock_guard<std::mutex> lock(state->mutex);
      state->answers.push_back(std::move(value));
      state->threads.push_back(std::this_thread::get_id());
      state->changed.notify_all();
    };
  }
  // The first answer (at most 30 s); T{} with a failure when none came.
  T Get() {
    std::unique_lock<std::mutex> lock(state_->mutex);
    if (!state_->changed.wait_for(lock, std::chrono::seconds(30),
                                  [&] { return !state_->answers.empty(); })) {
      ADD_FAILURE() << "the vault did not answer";
      return T{};
    }
    return state_->answers.front();
  }
  size_t count() {
    std::lock_guard<std::mutex> lock(state_->mutex);
    return state_->answers.size();
  }
  std::thread::id thread() {
    std::lock_guard<std::mutex> lock(state_->mutex);
    return state_->threads.empty() ? std::thread::id() : state_->threads[0];
  }

 private:
  struct State {
    std::mutex mutex;
    std::condition_variable changed;
    std::vector<T> answers;
    std::vector<std::thread::id> threads;
  };
  std::shared_ptr<State> state_ = std::make_shared<State>();
};

std::vector<uint8_t> FromHex(const std::string& hex) {
  std::vector<uint8_t> bytes;
  for (size_t i = 0; i + 1 < hex.size(); i += 2) {
    bytes.push_back(
        static_cast<uint8_t>(std::stoi(hex.substr(i, 2), nullptr, 16)));
  }
  return bytes;
}

// RFC 7748 section 6.1 (public test vectors).
const std::vector<uint8_t> kAlicePrivate =
    FromHex("77076d0a7318a57d3c16c17251b26645df4c2f87ebc0992ab177fba51db92c2a");
const std::vector<uint8_t> kAlicePublic =
    FromHex("8520f0098930a754748b7ddcb43ef75a0dbf3a0d26381af4eba4a98eaa9b4e6a");
const std::vector<uint8_t> kBobPrivate =
    FromHex("5dab087e624a8a4b79e17f8b83800ee66f3bb1292618b6fd1c2f8b27ff88e0eb");
const std::vector<uint8_t> kBobPublic =
    FromHex("de9edb7d7b7dc1b4d35b61c2ece435373f8343c85b78674dadfc7e146f882b4f");

// The core's form of a reference (phi-store data_rotation.rs:423-447).
const std::string kRef1 = "phi.device.rotation.v1/" + std::string(64, 'a');
const std::string kRef2 = "phi.device.rotation.v1/" + std::string(64, 'b');

bool SameKey(const std::optional<PublicKey>& got,
             const std::vector<uint8_t>& want) {
  return got && std::equal(got->begin(), got->end(), want.begin(), want.end());
}

std::optional<RotationView> RotationNow(PlatformDeviceKeyVault& vault,
                                        const std::string& reference) {
  Await<std::optional<RotationView>> answer;
  vault.Rotation(reference, answer.Callback());
  return answer.Get();
}
bool StageNow(PlatformDeviceKeyVault& vault,
              const std::string& reference,
              const std::vector<uint8_t>& key) {
  Await<bool> answer;
  vault.Stage(reference, SecretBytes(key), answer.Callback());
  return answer.Get();
}
bool ActivateNow(PlatformDeviceKeyVault& vault, const std::string& reference) {
  Await<bool> answer;
  vault.Activate(reference, answer.Callback());
  return answer.Get();
}
bool RetireNow(PlatformDeviceKeyVault& vault, const std::string& reference) {
  Await<bool> answer;
  vault.Retire(reference, answer.Callback());
  return answer.Get();
}

enum class Slot { kActive, kCandidate, kOld };

// The rotation's items, in the keyring (false) or in FydeOS files (true).
class RotationTest : public DeviceKeyVaultTest,
                     public ::testing::WithParamInterface<bool> {
 protected:
  void SetUp() override {
    DeviceKeyVaultTest::SetUp();
    if (IsSkipped() || HasFatalFailure()) {
      return;
    }
    if (GetParam()) {
      config_.lsb_release = kFydeOsLsb;
      config_.keyring.bus_address = "unix:path=" + dir_ + "/no-bus";
    } else {
      ASSERT_TRUE(StartService());
    }
  }

  // Mac's names (AccountDataCore.swift:1114-1116), and the files ('/' made
  // '_').
  std::string Where(Slot slot, const std::string& reference) const {
    std::string ref = reference;
    std::replace(ref.begin(), ref.end(), '/', '_');
    if (GetParam()) {
      switch (slot) {
        case Slot::kActive:
          return KeyPath();
        case Slot::kCandidate:
          return KeyPath() + ".candidate." + ref;
        case Slot::kOld:
          return KeyPath() + ".old." + ref;
      }
    }
    std::string active = "device-x25519-v1:" + config_.storage_id;
    switch (slot) {
      case Slot::kActive:
        return active;
      case Slot::kCandidate:
        return active + ":candidate:" + reference;
      case Slot::kOld:
        return active + ":old:" + reference;
    }
    return active;
  }

  // The vault's keyring, asked from the test's thread.
  SecretServiceOptions TestKeyring() const {
    SecretServiceOptions options = config_.keyring;
    options.refuse_thread = std::thread::id();
    return options;
  }

  void Put(Slot slot,
           const std::vector<uint8_t>& bytes,
           const std::string& reference = kRef1) {
    if (GetParam()) {
      WriteRaw(Where(slot, reference), bytes);
      return;
    }
    SecretServiceStore store(TestKeyring());
    ASSERT_TRUE(store.SaveBytes(Where(slot, reference), bytes, kOctets));
  }

  // Whether the item is there, and its bytes when it is.
  bool Get(Slot slot,
           std::vector<uint8_t>* bytes,
           const std::string& reference = kRef1) {
    if (GetParam()) {
      if (!Exists(Where(slot, reference))) {
        return false;
      }
      *bytes = ReadRaw(Where(slot, reference));
      return true;
    }
    SecretServiceStore store(TestKeyring());
    const LoadStatus status = store.LoadBytes(
        Where(slot, reference),
        [&](std::span<const uint8_t> b) { bytes->assign(b.begin(), b.end()); });
    EXPECT_NE(LoadStatus::kError, status);
    return status == LoadStatus::kFound;
  }
  bool Holds(Slot slot,
             const std::vector<uint8_t>& want,
             const std::string& reference = kRef1) {
    std::vector<uint8_t> bytes;
    return Get(slot, &bytes, reference) && bytes == want;
  }
  bool Has(Slot slot, const std::string& reference = kRef1) {
    std::vector<uint8_t> bytes;
    return Get(slot, &bytes, reference);
  }
};

INSTANTIATE_TEST_SUITE_P(KeyringAndFydeOs,
                         RotationTest,
                         ::testing::Values(false, true),
                         [](const ::testing::TestParamInfo<bool>& info) {
                           return info.param ? "FydeOs" : "Keyring";
                         });

// proto DeviceKeyRotation STAGE: "unless one is staged there already
// (the first one stays)"; Mac AccountDataCore.swift:1175-1178. Both keys
// given are wiped.
TEST_P(RotationTest, StagingKeepsTheFirstCandidate) {
  int freed = 0;
  int dirty = 0;
  {
    WipeWatch watch;
    PlatformDeviceKeyVault vault(config_);
    EXPECT_TRUE(StageNow(vault, kRef1, kAlicePrivate));
    EXPECT_TRUE(StageNow(vault, kRef1, kBobPrivate));
    freed = g_freed;
    dirty = g_freed_dirty;
  }
  EXPECT_TRUE(Holds(Slot::kCandidate, kAlicePrivate))
      << "the candidate is not the first key staged";
  EXPECT_FALSE(Has(Slot::kActive));
  EXPECT_LE(2, freed) << "the two keys given";
  EXPECT_EQ(0, dirty);
}

// The port's key is 32 bytes (the kernel decodes 64 hex characters); any
// other size is not kept.
TEST_P(RotationTest, StagingRefusesAKeyThatIsNot32Bytes) {
  PlatformDeviceKeyVault vault(config_);
  EXPECT_FALSE(StageNow(vault, kRef1, FakeKey(31)));
  EXPECT_FALSE(Has(Slot::kCandidate));
}

// Mac DataCoreSyncCleanup.swift:256-259: the public keys of the active
// key and the candidate, and whether an old key is kept.
TEST_P(RotationTest, TheViewHasThePublicKeysOfWhatIsKept) {
  PlatformDeviceKeyVault vault(config_);
  std::optional<RotationView> empty = RotationNow(vault, kRef1);
  if (!(empty.has_value())) {
    FAIL() << "no empty";
  }
  EXPECT_EQ(RotationView{}, *empty);

  Put(Slot::kActive, kAlicePrivate);
  Put(Slot::kCandidate, kBobPrivate);
  std::optional<RotationView> view = RotationNow(vault, kRef1);
  if (!(view.has_value())) {
    FAIL() << "no view";
  }
  EXPECT_TRUE(SameKey(view->current_public, kAlicePublic))
      << "not the active key's public key";
  EXPECT_TRUE(SameKey(view->candidate_public, kBobPublic))
      << "not the candidate's public key";
  EXPECT_FALSE(view->old_kept);

  std::optional<RotationView> other = RotationNow(vault, kRef2);
  if (!(other.has_value())) {
    FAIL() << "no other";
  }
  EXPECT_TRUE(SameKey(other->current_public, kAlicePublic));
  EXPECT_FALSE(other->candidate_public.has_value());

  Put(Slot::kOld, FakeKey(32));
  view = RotationNow(vault, kRef1);
  if (!(view.has_value())) {
    FAIL() << "no view";
  }
  EXPECT_TRUE(view->old_kept);
}

// A key that is not 32 bytes makes the whole view unavailable,
// as Mac's throw does (DataCoreSyncCleanup.swift:268-271); never "absent".
TEST_P(RotationTest, AKeyOfTheWrongSizeMakesTheViewUnavailable) {
  PlatformDeviceKeyVault vault(config_);
  Put(Slot::kActive, kAlicePrivate);
  Put(Slot::kCandidate, FakeKey(31));
  EXPECT_FALSE(RotationNow(vault, kRef1).has_value());
  ASSERT_TRUE(RotationNow(vault, kRef2).has_value());
  Put(Slot::kActive, FakeKey(33));
  EXPECT_FALSE(RotationNow(vault, kRef2).has_value());
}

// Mac AccountDataCore.swift:1180-1190: the active key is kept as the
// old one, the candidate becomes active; again: nothing changes.
TEST_P(RotationTest, ActivatingKeepsTheOldKeyAndMakesTheCandidateActive) {
  Put(Slot::kActive, kAlicePrivate);
  Put(Slot::kCandidate, kBobPrivate);
  PlatformDeviceKeyVault vault(config_);
  EXPECT_TRUE(ActivateNow(vault, kRef1));
  EXPECT_TRUE(Holds(Slot::kActive, kBobPrivate))
      << "the candidate is not active";
  EXPECT_TRUE(Holds(Slot::kOld, kAlicePrivate)) << "the old key was not kept";
  EXPECT_TRUE(Holds(Slot::kCandidate, kBobPrivate)) << "the candidate went";
  std::optional<RotationView> view = RotationNow(vault, kRef1);
  if (!(view.has_value())) {
    FAIL() << "no view";
  }
  EXPECT_TRUE(SameKey(view->current_public, kBobPublic));
  EXPECT_TRUE(SameKey(view->candidate_public, kBobPublic));
  EXPECT_TRUE(view->old_kept);

  EXPECT_TRUE(ActivateNow(vault, kRef1));
  EXPECT_TRUE(Holds(Slot::kActive, kBobPrivate));
  EXPECT_TRUE(Holds(Slot::kOld, kAlicePrivate));
}

// Mac :1187: an old key kept already stays (the first one kept).
TEST_P(RotationTest, ActivatingKeepsAnOldKeyKeptBefore) {
  const std::vector<uint8_t> first_old = FakeKey(32, 0x5a);
  Put(Slot::kActive, kAlicePrivate);
  Put(Slot::kCandidate, kBobPrivate);
  Put(Slot::kOld, first_old);
  PlatformDeviceKeyVault vault(config_);
  EXPECT_TRUE(ActivateNow(vault, kRef1));
  EXPECT_TRUE(Holds(Slot::kActive, kBobPrivate));
  EXPECT_TRUE(Holds(Slot::kOld, first_old)) << "the old key kept was replaced";
}

// proto DeviceKeyRotation ACTIVATE: with no active key the candidate
// becomes active and there is no old key to keep.
TEST_P(RotationTest, ActivatingWithNoActiveKeyKeepsNoOldKey) {
  Put(Slot::kCandidate, kBobPrivate);
  PlatformDeviceKeyVault vault(config_);
  EXPECT_TRUE(ActivateNow(vault, kRef1));
  EXPECT_TRUE(Holds(Slot::kActive, kBobPrivate));
  EXPECT_FALSE(Has(Slot::kOld));
}

// Mac :1181: no candidate -> a failure; nothing is written.
TEST_P(RotationTest, ActivatingWithoutACandidateChangesNothing) {
  Put(Slot::kActive, kAlicePrivate);
  PlatformDeviceKeyVault vault(config_);
  EXPECT_FALSE(ActivateNow(vault, kRef1));
  EXPECT_TRUE(Holds(Slot::kActive, kAlicePrivate));
  EXPECT_FALSE(Has(Slot::kOld));
  EXPECT_FALSE(Has(Slot::kCandidate));
}

// A candidate or an active key that is not 32 bytes is no key (the view
// is unavailable then): nothing is activated.
TEST_P(RotationTest, ActivatingRefusesKeysOfTheWrongSize) {
  Put(Slot::kActive, kAlicePrivate);
  Put(Slot::kCandidate, FakeKey(31));
  PlatformDeviceKeyVault vault(config_);
  EXPECT_FALSE(ActivateNow(vault, kRef1));
  EXPECT_TRUE(Holds(Slot::kActive, kAlicePrivate));
  EXPECT_FALSE(Has(Slot::kOld));

  Put(Slot::kActive, FakeKey(31));
  Put(Slot::kCandidate, kBobPrivate, kRef2);
  EXPECT_FALSE(ActivateNow(vault, kRef2));
  EXPECT_TRUE(Holds(Slot::kActive, FakeKey(31)));
  EXPECT_FALSE(Has(Slot::kOld, kRef2));
}

// proto RETIRE; Mac :1196-1198: the old key goes, nothing else; an
// absent old key counts as deleted.
TEST_P(RotationTest, RetiringDeletesOnlyTheOldKey) {
  Put(Slot::kActive, kBobPrivate);
  Put(Slot::kCandidate, kBobPrivate);
  Put(Slot::kOld, kAlicePrivate);
  PlatformDeviceKeyVault vault(config_);
  EXPECT_TRUE(RetireNow(vault, kRef1));
  EXPECT_FALSE(Has(Slot::kOld));
  EXPECT_TRUE(Holds(Slot::kActive, kBobPrivate));
  EXPECT_TRUE(Holds(Slot::kCandidate, kBobPrivate));
  EXPECT_TRUE(RetireNow(vault, kRef1));
}

// Each reference has its own candidate and old key.
TEST_P(RotationTest, TwoReferencesKeepTheirOwnItems) {
  Put(Slot::kActive, kAlicePrivate);
  PlatformDeviceKeyVault vault(config_);
  EXPECT_TRUE(StageNow(vault, kRef1, kBobPrivate));
  EXPECT_TRUE(StageNow(vault, kRef2, FakeKey(32, 0x11)));
  EXPECT_TRUE(Holds(Slot::kCandidate, kBobPrivate, kRef1));
  EXPECT_TRUE(Holds(Slot::kCandidate, FakeKey(32, 0x11), kRef2));
  EXPECT_TRUE(ActivateNow(vault, kRef1));
  EXPECT_TRUE(Holds(Slot::kOld, kAlicePrivate, kRef1));
  EXPECT_FALSE(Has(Slot::kOld, kRef2));
  EXPECT_TRUE(RetireNow(vault, kRef2));
  EXPECT_TRUE(Holds(Slot::kOld, kAlicePrivate, kRef1));
}

// Every step answers once, on the worker, never inside the call (A.1 for
// the rotation); every buffer that held a key is zeros when it goes.
TEST_P(RotationTest, EachStepAnswersOnceOffTheCallersThread) {
  config_.keyring.refuse_thread = std::this_thread::get_id();
  Put(Slot::kActive, kAlicePrivate);
  WipeWatch watch;
  {
    PlatformDeviceKeyVault vault(config_);
    Await<bool> staged;
    Await<bool> activated;
    Await<bool> retired;
    Await<std::optional<RotationView>> viewed;
    vault.Stage(kRef1, SecretBytes(kBobPrivate), staged.Callback());
    vault.Activate(kRef1, activated.Callback());
    vault.Rotation(kRef1, viewed.Callback());
    vault.Retire(kRef1, retired.Callback());
    EXPECT_TRUE(staged.Get());
    EXPECT_TRUE(activated.Get());
    EXPECT_TRUE(viewed.Get().has_value());
    EXPECT_TRUE(retired.Get());
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    EXPECT_EQ(4u, staged.count() + activated.count() + retired.count() +
                      viewed.count());
    EXPECT_NE(std::this_thread::get_id(), staged.thread());
    EXPECT_NE(std::this_thread::get_id(), activated.thread());
  }
  EXPECT_TRUE(Holds(Slot::kActive, kBobPrivate));
  EXPECT_FALSE(Has(Slot::kOld));
  EXPECT_LE(3, g_freed.load()) << "the staged key and the activation's keys";
  EXPECT_EQ(0, g_freed_dirty.load());
}

// Keyring: the activation's two writes (the old key, then the active
// one) each fail in turn (--fail-create counts from the service's start:
// the test's own two writes are the first two): the active item holds the
// old key or the candidate afterwards, never nothing.
TEST_F(DeviceKeyVaultTest, AFailedActivationWriteLeavesAnActiveKey) {
  const std::string active = "device-x25519-v1:account-a";
  const std::string candidate = active + ":candidate:" + kRef1;
  const std::string old = active + ":old:" + kRef1;
  for (int fail = 3; fail <= 5; ++fail) {
    SCOPED_TRACE(fail);
    ASSERT_TRUE(StartService({"--fail-create=" + std::to_string(fail)}));
    SecretServiceStore store(config_.keyring);
    ASSERT_TRUE(store.SaveBytes(active, kAlicePrivate, kOctets));
    ASSERT_TRUE(store.SaveBytes(candidate, kBobPrivate, kOctets));
    bool activated = false;
    {
      PlatformDeviceKeyVault vault(config_);
      activated = ActivateNow(vault, kRef1);
    }
    std::vector<uint8_t> now;
    ASSERT_EQ(LoadStatus::kFound,
              store.LoadBytes(active, [&](std::span<const uint8_t> b) {
                now.assign(b.begin(), b.end());
              }));
    if (fail == 5) {
      EXPECT_TRUE(activated);
      EXPECT_TRUE(now == kBobPrivate) << "the candidate is not active";
    } else {
      EXPECT_FALSE(activated);
      EXPECT_TRUE(now == kAlicePrivate) << "the active key changed";
    }
    std::vector<uint8_t> kept;
    const LoadStatus old_status = store.LoadBytes(
        old,
        [&](std::span<const uint8_t> b) { kept.assign(b.begin(), b.end()); });
    EXPECT_EQ(fail == 3 ? LoadStatus::kAbsent : LoadStatus::kFound, old_status);
  }
}

// FydeOS: a write made impossible by a directory in the place of its
// temp file, first the old key's, then the active key's.
TEST_F(DeviceKeyVaultTest, FydeOsAFailedActivationWriteLeavesAnActiveKey) {
  config_.lsb_release = kFydeOsLsb;
  std::string ref = kRef1;
  std::replace(ref.begin(), ref.end(), '/', '_');
  const std::string candidate = KeyPath() + ".candidate." + ref;
  const std::string old = KeyPath() + ".old." + ref;
  WriteRaw(KeyPath(), kAlicePrivate);
  WriteRaw(candidate, kBobPrivate);
  PlatformDeviceKeyVault vault(config_);

  ASSERT_EQ(0, mkdir((old + ".tmp").c_str(), 0700));
  EXPECT_FALSE(ActivateNow(vault, kRef1));
  EXPECT_TRUE(ReadRaw(KeyPath()) == kAlicePrivate) << "the active key changed";
  EXPECT_FALSE(Exists(old));
  ASSERT_EQ(0, rmdir((old + ".tmp").c_str()));

  ASSERT_EQ(0, mkdir((KeyPath() + ".tmp").c_str(), 0700));
  EXPECT_FALSE(ActivateNow(vault, kRef1));
  EXPECT_TRUE(ReadRaw(KeyPath()) == kAlicePrivate) << "the active key changed";
  EXPECT_TRUE(ReadRaw(old) == kAlicePrivate);
  ASSERT_EQ(0, rmdir((KeyPath() + ".tmp").c_str()));

  EXPECT_TRUE(ActivateNow(vault, kRef1));
  EXPECT_TRUE(ReadRaw(KeyPath()) == kBobPrivate)
      << "the candidate is not active";
  EXPECT_TRUE(ReadRaw(old) == kAlicePrivate);
}

// Keyring: locked at each step: nothing is answered as known and nothing
// is written.
TEST_F(DeviceKeyVaultTest, ALockedKeyringFailsEveryRotationStep) {
  const std::string unlock = dir_ + "/unlocked";
  ASSERT_TRUE(StartService({"--locked", "--unlock-file=" + unlock}));
  const std::string active = "device-x25519-v1:account-a";
  WriteRaw(unlock, {});
  {
    SecretServiceStore store(config_.keyring);
    ASSERT_TRUE(store.SaveBytes(active, kAlicePrivate, kOctets));
    ASSERT_TRUE(
        store.SaveBytes(active + ":candidate:" + kRef1, kBobPrivate, kOctets));
    ASSERT_TRUE(
        store.SaveBytes(active + ":old:" + kRef2, FakeKey(32), kOctets));
  }
  ASSERT_EQ(0, unlink(unlock.c_str()));
  {
    PlatformDeviceKeyVault vault(config_);
    EXPECT_FALSE(RotationNow(vault, kRef1).has_value());
    EXPECT_FALSE(StageNow(vault, kRef2, FakeKey(32, 7)));
    EXPECT_FALSE(ActivateNow(vault, kRef1));
    EXPECT_FALSE(RetireNow(vault, kRef2));
  }
  WriteRaw(unlock, {});
  SecretServiceStore store(config_.keyring);
  std::vector<uint8_t> bytes;
  auto keep = [&](std::span<const uint8_t> b) {
    bytes.assign(b.begin(), b.end());
  };
  ASSERT_EQ(LoadStatus::kFound, store.LoadBytes(active, keep));
  EXPECT_TRUE(bytes == kAlicePrivate);
  EXPECT_EQ(LoadStatus::kAbsent,
            store.LoadBytes(active + ":old:" + kRef1, keep));
  EXPECT_EQ(LoadStatus::kAbsent,
            store.LoadBytes(active + ":candidate:" + kRef2, keep));
  EXPECT_EQ(LoadStatus::kFound,
            store.LoadBytes(active + ":old:" + kRef2, keep));
}

// FydeOS: a file that cannot be read (a directory in its place) at
// each step.
TEST_F(DeviceKeyVaultTest, FydeOsAFileThatCannotBeReadFailsTheRotation) {
  config_.lsb_release = kFydeOsLsb;
  std::string ref1 = kRef1;
  std::replace(ref1.begin(), ref1.end(), '/', '_');
  std::string ref2 = kRef2;
  std::replace(ref2.begin(), ref2.end(), '/', '_');
  WriteRaw(KeyPath() + ".candidate." + ref1, kBobPrivate);
  ASSERT_EQ(0, mkdir(KeyPath().c_str(), 0700));
  ASSERT_EQ(0, mkdir((KeyPath() + ".candidate." + ref2).c_str(), 0700));
  ASSERT_EQ(0, mkdir((KeyPath() + ".old." + ref2).c_str(), 0700));
  PlatformDeviceKeyVault vault(config_);
  EXPECT_FALSE(RotationNow(vault, kRef1).has_value());
  EXPECT_FALSE(ActivateNow(vault, kRef1));
  EXPECT_FALSE(StageNow(vault, kRef2, FakeKey(32)));
  EXPECT_FALSE(RetireNow(vault, kRef2));
  EXPECT_FALSE(Exists(KeyPath() + ".old." + ref1));
  struct stat info = {};
  ASSERT_EQ(0, stat(KeyPath().c_str(), &info));
  EXPECT_TRUE(S_ISDIR(info.st_mode));
}

// The core's reference maps to one file name ('/' made
// '_'); a reference the mapping cannot keep apart from another is refused
// at every step and writes nothing.
TEST_F(DeviceKeyVaultTest, FydeOsMapsTheReferenceAndRefusesAmbiguousOnes) {
  config_.lsb_release = kFydeOsLsb;
  const std::string hex(64, 'c');
  PlatformDeviceKeyVault vault(config_);
  ASSERT_TRUE(StageNow(vault, "phi.device.rotation.v1/" + hex, kBobPrivate));
  EXPECT_TRUE(ReadRaw(dir_ +
                      "/sync-device-key.candidate.phi.device.rotation."
                      "v1_" +
                      hex) == kBobPrivate)
      << "not the expected file";
  WriteRaw(KeyPath(), kAlicePrivate);
  for (const char* raw :
       {"", ".", "..", "a_b", "a b", "a\\b", "a:b", "a\xc3\xa4"}) {
    const std::string bad = raw;
    SCOPED_TRACE(bad.size());
    EXPECT_FALSE(StageNow(vault, bad, FakeKey(32)));
    EXPECT_FALSE(RotationNow(vault, bad).has_value());
    EXPECT_FALSE(ActivateNow(vault, bad));
    EXPECT_FALSE(RetireNow(vault, bad));
  }
  EXPECT_TRUE(ReadRaw(KeyPath()) == kAlicePrivate);
  int entries = 0;
  if (DIR* listing = opendir(dir_.c_str())) {
    while (dirent* entry = readdir(listing)) {
      if (entry->d_name[0] != '.') {
        ++entries;
      }
    }
    closedir(listing);
  }
  EXPECT_EQ(2, entries) << "the candidate and the active key only";
}

}  // namespace
}  // namespace phi_client
