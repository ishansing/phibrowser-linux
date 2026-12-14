// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/secret_service_store.h"

#include <stdlib.h>
#include <unistd.h>
#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <vector>

#include "client/cached_secret_store.h"
#include "client/secret_store.h"
#include "client/test/test_process.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using Clock = std::chrono::steady_clock;

int Ms(Clock::time_point from) {
  return static_cast<int>(
      std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - from)
          .count());
}

// A private session bus for the whole suite, and a fake Secret Service (the
// API of freedesktop.org's Secret Service specification, "plain" sessions)
// per test, started with the flags the test needs. Skips when dbus-daemon,
// python3 with dbus-python or the fake's script are missing.
class SecretServiceStoreTest : public ::testing::Test {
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
    options_.bus_address = suite_address;
    options_.call_timeout_ms = 3000;
  }
  void TearDown() override { service_.reset(); }

  // Starts the fake service with `flags`; false (and a skip) if it cannot.
  bool StartService(const std::vector<std::string>& flags = {}) {
    service_ = std::make_unique<TestProcess>();
    // The system python: dbus-python and PyGObject are system packages, and
    // a pyenv python earlier on PATH has neither.
    std::vector<std::string> argv = {
        access("/usr/bin/python3", X_OK) == 0 ? "/usr/bin/python3" : "python3",
        suite_script};
    argv.insert(argv.end(), flags.begin(), flags.end());
    std::string line;
    if (!service_->Start(argv, {"DBUS_SESSION_BUS_ADDRESS=" + suite_address},
                         &line) ||
        line != "READY") {
      service_.reset();
      ADD_FAILURE() << "the fake Secret Service did not start (python3 with "
                       "dbus-python and PyGObject is needed): "
                    << line;
      return false;
    }
    return true;
  }

  static TestProcess* suite_bus;
  static std::string suite_address;
  static std::string suite_script;
  SecretServiceOptions options_;
  std::unique_ptr<TestProcess> service_;
};

TestProcess* SecretServiceStoreTest::suite_bus = nullptr;
std::string SecretServiceStoreTest::suite_address;
std::string SecretServiceStoreTest::suite_script;

TEST_F(SecretServiceStoreTest, ASecretRoundTrips) {
  ASSERT_TRUE(StartService());
  SecretServiceStore store(options_);
  ASSERT_TRUE(store.Probe().usable) << store.Probe().reason;
  EXPECT_FALSE(store.Load("refresh-token").has_value());
  ASSERT_TRUE(store.Save("refresh-token", "r1.abc"));
  EXPECT_EQ("r1.abc", store.Load("refresh-token"));
}

TEST_F(SecretServiceStoreTest, SavingAgainReplacesAndNamesAreSeparate) {
  ASSERT_TRUE(StartService());
  SecretServiceStore store(options_);
  ASSERT_TRUE(store.Save("a", "one"));
  ASSERT_TRUE(store.Save("b", "two"));
  ASSERT_TRUE(store.Save("a", "three"));
  EXPECT_EQ("three", store.Load("a"));
  EXPECT_EQ("two", store.Load("b"));
}

TEST_F(SecretServiceStoreTest, BinaryAndLargeValuesSurvive) {
  ASSERT_TRUE(StartService());
  SecretServiceStore store(options_);
  const std::string binary("a\0b\xff\x01", 5);
  ASSERT_TRUE(store.Save("bin", binary));
  EXPECT_EQ(binary, store.Load("bin"));
  const std::string large(size_t{200} * 1024, 'x');
  ASSERT_TRUE(store.Save("large", large));
  EXPECT_EQ(large, store.Load("large"));
}

TEST_F(SecretServiceStoreTest, RemoveLeavesNothingAndMissingIsFine) {
  ASSERT_TRUE(StartService());
  SecretServiceStore store(options_);
  EXPECT_TRUE(store.Remove("never-there"));
  ASSERT_TRUE(store.Save("a", "x"));
  ASSERT_TRUE(store.Save("b", "y"));
  EXPECT_TRUE(store.Remove("a"));
  EXPECT_FALSE(store.Load("a").has_value());
  EXPECT_EQ("y", store.Load("b"));
}

TEST_F(SecretServiceStoreTest, AnotherApplicationsItemIsNotTouched) {
  ASSERT_TRUE(StartService());
  SecretServiceOptions other = options_;
  other.application = "someone-else";
  SecretServiceStore theirs(other);
  SecretServiceStore ours(options_);
  ASSERT_TRUE(theirs.Save("token", "theirs"));
  EXPECT_FALSE(ours.Load("token").has_value());
  ASSERT_TRUE(ours.Save("token", "ours"));
  EXPECT_TRUE(ours.Remove("token"));
  EXPECT_EQ("theirs", theirs.Load("token"));
}

// One item per user data directory.
TEST_F(SecretServiceStoreTest, EachUserDataDirectoryHasItsOwnItem) {
  ASSERT_TRUE(StartService());
  SecretServiceOptions a = options_;
  a.user_data_scope = "dir-a";
  SecretServiceOptions b = options_;
  b.user_data_scope = "dir-b";
  SecretServiceStore in_a(a);
  SecretServiceStore in_b(b);
  ASSERT_TRUE(in_a.Save("t", "from-a"));
  EXPECT_FALSE(in_b.Load("t").has_value());
  ASSERT_TRUE(in_b.Save("t", "from-b"));
  EXPECT_TRUE(in_b.Remove("t"));
  EXPECT_EQ("from-a", in_a.Load("t"));
  SecretServiceStore again_a(a);
  EXPECT_EQ("from-a", again_a.Load("t"));
}

// The old machine-wide item (no directory attribute) is not read.
TEST_F(SecretServiceStoreTest, TheOldMachineWideItemIsNotUsedByADirectory) {
  ASSERT_TRUE(StartService());
  SecretServiceStore old_style(options_);
  ASSERT_TRUE(old_style.Save("t", "old"));
  SecretServiceOptions a = options_;
  a.user_data_scope = "dir-a";
  SecretServiceStore in_a(a);
  EXPECT_FALSE(in_a.Load("t").has_value());
  EXPECT_TRUE(in_a.Remove("t"));
  EXPECT_EQ("old", old_style.Load("t"));
}

TEST_F(SecretServiceStoreTest, TwoStoresShareWhatIsSaved) {
  ASSERT_TRUE(StartService());
  SecretServiceStore first(options_);
  ASSERT_TRUE(first.Save("t", "v"));
  SecretServiceStore second(options_);
  EXPECT_EQ("v", second.Load("t"));
}

TEST_F(SecretServiceStoreTest, ALockedKeyringIsNotUsableAndStoresNothing) {
  ASSERT_TRUE(StartService({"--locked"}));
  SecretServiceStore store(options_);
  KeyringProbe probe = store.Probe();
  EXPECT_FALSE(probe.usable);
  EXPECT_NE(std::string::npos, probe.reason.find("locked")) << probe.reason;
  EXPECT_FALSE(store.Save("t", "v"));
  EXPECT_FALSE(store.Load("t").has_value());
}

TEST_F(SecretServiceStoreTest, NoDefaultCollectionIsNotUsable) {
  ASSERT_TRUE(StartService({"--no-default"}));
  SecretServiceStore store(options_);
  KeyringProbe probe = store.Probe();
  EXPECT_FALSE(probe.usable);
  EXPECT_NE(std::string::npos, probe.reason.find("default")) << probe.reason;
  EXPECT_FALSE(store.Save("t", "v"));
}

TEST_F(SecretServiceStoreTest, APromptIsAFailureNotAHang) {
  ASSERT_TRUE(StartService({"--prompt"}));
  SecretServiceStore store(options_);
  EXPECT_FALSE(store.Save("t", "v"));
  EXPECT_FALSE(store.Load("t").has_value());
}

TEST_F(SecretServiceStoreTest, LoadSaysAbsentOrErrorOrFound) {
  ASSERT_TRUE(StartService());
  SecretServiceStore store(options_);
  LoadResult none = store.LoadDetailed("nothing");
  EXPECT_EQ(LoadStatus::kAbsent, none.status);
  ASSERT_TRUE(store.Save("t", "v"));
  LoadResult found = store.LoadDetailed("t");
  EXPECT_EQ(LoadStatus::kFound, found.status);
  EXPECT_EQ("v", found.value);
}

TEST_F(SecretServiceStoreTest, ErrorsAreNotAbsent) {
  ASSERT_TRUE(StartService({"--locked"}));
  SecretServiceStore locked(options_);
  LoadResult r = locked.LoadDetailed("t");
  EXPECT_EQ(LoadStatus::kError, r.status);
  EXPECT_FALSE(r.reason.empty());
  EXPECT_FALSE(locked.Load("t").has_value());
  service_.reset();
  SecretServiceStore gone(options_);  // No service on the bus any more.
  EXPECT_EQ(LoadStatus::kError, gone.LoadDetailed("t").status);
}

TEST_F(SecretServiceStoreTest, AnEmptySecretIsAbsentAndNeverWritten) {
  ASSERT_TRUE(StartService({"--seed-empty=blank"}));
  SecretServiceStore store(options_);
  LoadResult r = store.LoadDetailed("blank");
  EXPECT_EQ(LoadStatus::kAbsent, r.status);
  EXPECT_FALSE(r.reason.empty());
  EXPECT_FALSE(store.Load("blank").has_value());
  EXPECT_FALSE(store.Save("t", ""));
  EXPECT_EQ(LoadStatus::kAbsent, store.LoadDetailed("t").status);
  options_.max_secret_bytes = 100;
  SecretServiceStore small(options_);
  EXPECT_TRUE(small.Save("ok", std::string(100, 'x')));
  EXPECT_FALSE(small.Save("big", std::string(101, 'x')));
}

// A service that answers against the contract (the Secret Service API) must
// make the store fail closed: no read of a value out of its type, no crash.
TEST_F(SecretServiceStoreTest, HostileRepliesFailClosed) {
  for (const char* mode :
       {"alias-type", "session-few", "session-many", "search-type",
        "secret-path", "secret-short", "secret-members", "secret-big",
        "secret-nostring", "secret-notbytes"}) {
    SCOPED_TRACE(mode);
    ASSERT_TRUE(
        StartService({std::string("--hostile=") + mode, "--seed=tok=abc"}));
    SecretServiceStore store(options_);
    const std::string alias_or_session = mode;
    if (alias_or_session == "alias-type" || alias_or_session == "session-few" ||
        alias_or_session == "session-many") {
      EXPECT_FALSE(store.Probe().usable);
      EXPECT_FALSE(store.Save("t", "v"));
    }
    LoadResult r = store.LoadDetailed("tok");
    EXPECT_EQ(LoadStatus::kError, r.status) << r.value;
    EXPECT_TRUE(r.value.empty());
    EXPECT_FALSE(store.Load("tok").has_value());
    service_.reset();
  }
}

TEST_F(SecretServiceStoreTest, TheUiThreadIsRefusedWithoutTouchingTheBus) {
  options_.refuse_thread = std::this_thread::get_id();
  SecretServiceStore store(options_);  // No service is running.
  KeyringProbe probe = store.Probe();
  EXPECT_FALSE(probe.usable);
  EXPECT_NE(std::string::npos, probe.reason.find("thread")) << probe.reason;
  EXPECT_FALSE(store.Save("t", "v"));
  EXPECT_EQ(LoadStatus::kError, store.LoadDetailed("t").status);
  EXPECT_FALSE(store.Remove("t"));
  // Another thread is served as usual.
  ASSERT_TRUE(StartService());
  bool worked = false;
  std::thread worker([&] {
    worked =
        store.Probe().usable && store.Save("t", "v") && store.Load("t") == "v";
  });
  worker.join();
  EXPECT_TRUE(worked);
}

TEST_F(SecretServiceStoreTest, ARefusedPromptIsDismissedSoItCannotLandLater) {
  const std::string marker = "/tmp/phi-dismiss-" + std::to_string(getpid());
  unlink(marker.c_str());
  ASSERT_TRUE(StartService({"--prompt", "--dismiss-file=" + marker}));
  SecretServiceStore store(options_);
  EXPECT_FALSE(store.Save("t", "v"));
  EXPECT_EQ(0, access(marker.c_str(), F_OK));  // Prompt.Dismiss was called.
  unlink(marker.c_str());
}

TEST_F(SecretServiceStoreTest, ARepliesWithoutArgumentsAreAFailureNotACrash) {
  ASSERT_TRUE(StartService({"--empty-replies"}));
  SecretServiceStore store(options_);
  EXPECT_FALSE(store.Probe().usable);
  EXPECT_FALSE(store.Save("t", "v"));
  EXPECT_FALSE(store.Load("t").has_value());
  EXPECT_FALSE(store.Remove("t"));
}

TEST_F(SecretServiceStoreTest, ADeleteThatNeedsAPromptIsNotReportedAsDone) {
  ASSERT_TRUE(StartService({"--prompt-delete"}));
  SecretServiceStore store(options_);
  ASSERT_TRUE(store.Save("t", "v"));
  EXPECT_FALSE(store.Remove("t"));  // Something is left under the name.
  EXPECT_EQ("v", store.Load("t"));
}

TEST_F(SecretServiceStoreTest, TheBusGoingAwayDoesNotEndTheProcess) {
  // libdbus calls exit() when a connection closes unless told not to.
  TestProcess own_bus;
  std::string line;
  ASSERT_TRUE(own_bus.Start(
      {"dbus-daemon", "--session", "--nofork", "--print-address=1"}, {},
      &line));
  TestProcess service;
  std::string ready;
  ASSERT_TRUE(service.Start(
      {access("/usr/bin/python3", X_OK) == 0 ? "/usr/bin/python3" : "python3",
       suite_script},
      {"DBUS_SESSION_BUS_ADDRESS=" + line}, &ready));
  options_.bus_address = line;
  SecretServiceStore store(options_);
  ASSERT_TRUE(store.Save("t", "v"));
  service.Stop();
  own_bus.Stop();
  EXPECT_FALSE(store.Save("t", "v"));  // Still here to say so.
  EXPECT_FALSE(store.Load("t").has_value());
}

TEST_F(SecretServiceStoreTest, NoServiceOnTheBusIsNotUsable) {
  SecretServiceStore store(options_);  // The fake is not started.
  KeyringProbe probe = store.Probe();
  EXPECT_FALSE(probe.usable);
  EXPECT_FALSE(probe.reason.empty());
  EXPECT_FALSE(store.Save("t", "v"));
}

TEST_F(SecretServiceStoreTest, AServiceThatNeverAnswersIsBoundedByTheTimeout) {
  ASSERT_TRUE(StartService({"--hang"}));
  options_.call_timeout_ms = 400;
  SecretServiceStore store(options_);
  auto start = Clock::now();
  EXPECT_FALSE(store.Save("t", "v"));
  EXPECT_LT(Ms(start), 3000);
  start = Clock::now();
  EXPECT_FALSE(store.Probe().usable);
  EXPECT_LT(Ms(start), 3000);
}

TEST_F(SecretServiceStoreTest, NoBusIsNotUsable) {
  options_.bus_address = "unix:path=/nonexistent/phi-no-bus";
  SecretServiceStore store(options_);
  KeyringProbe probe = store.Probe();
  EXPECT_FALSE(probe.usable);
  EXPECT_FALSE(probe.reason.empty());
  EXPECT_FALSE(store.Save("t", "v"));
  EXPECT_FALSE(store.Load("t").has_value());
  EXPECT_FALSE(store.Remove("t"));
}

TEST_F(SecretServiceStoreTest, ALibraryThatIsNotThereIsNotUsable) {
  ASSERT_TRUE(StartService());
  options_.sonames = {"libphi-no-such-dbus.so.9"};
  SecretServiceStore store(options_);
  KeyringProbe probe = store.Probe();
  EXPECT_FALSE(probe.usable);
  EXPECT_NE(std::string::npos, probe.reason.find("libphi-no-such-dbus"))
      << probe.reason;
  EXPECT_FALSE(store.Save("t", "v"));
}

TEST_F(SecretServiceStoreTest, ThreadsMayShareOneStore) {
  ASSERT_TRUE(StartService());
  SecretServiceStore store(options_);
  std::vector<std::thread> threads;
  threads.reserve(4);
  std::vector<int> ok(4, 0);
  for (int t = 0; t < 4; ++t) {
    threads.emplace_back([&, t] {
      for (int i = 0; i < 5; ++i) {
        std::string name = "n" + std::to_string(t);
        std::string value = "v" + std::to_string(i);
        if (store.Save(name, value) && store.Load(name) == value) {
          ++ok[t];
        }
      }
    });
  }
  for (auto& th : threads) {
    th.join();
  }
  for (int t = 0; t < 4; ++t) {
    EXPECT_EQ(5, ok[t]);
  }
}

// --- the byte path (the device key of the data core's sync) ---

// What LoadBytes handed to `use`: how often, and a copy of the last bytes.
struct BytesSeen {
  int calls = 0;
  std::vector<uint8_t> bytes;
};

LoadStatus LoadInto(SecretServiceStore& store,
                    const std::string& name,
                    BytesSeen* seen) {
  return store.LoadBytes(name, [seen](std::span<const uint8_t> bytes) {
    ++seen->calls;
    seen->bytes.assign(bytes.begin(), bytes.end());
  });
}

TEST_F(SecretServiceStoreTest, BytesRoundTripWithZerosAndHighBytes) {
  ASSERT_TRUE(StartService());
  SecretServiceStore store(options_);
  std::vector<uint8_t> value(32);
  for (size_t i = 0; i < value.size(); ++i) {
    value[i] =
        i % 3 == 0 ? 0x00 : (i % 3 == 1 ? 0xff : static_cast<uint8_t>(i));
  }
  ASSERT_TRUE(store.SaveBytes("k", value, "application/octet-stream"));
  BytesSeen seen;
  EXPECT_EQ(LoadStatus::kFound, LoadInto(store, "k", &seen));
  EXPECT_EQ(1, seen.calls);
  EXPECT_TRUE(seen.bytes == value) << "the bytes read differ from those saved";
}

TEST_F(SecretServiceStoreTest,
       BytesOfNoItemAreAbsentAndOfALockedKeyringAnError) {
  ASSERT_TRUE(StartService());
  SecretServiceStore store(options_);
  BytesSeen seen;
  EXPECT_EQ(LoadStatus::kAbsent, LoadInto(store, "none", &seen));
  EXPECT_EQ(0, seen.calls);
  ASSERT_TRUE(StartService({"--locked", "--seed=k=abc"}));
  SecretServiceStore locked(options_);
  EXPECT_EQ(LoadStatus::kError, LoadInto(locked, "k", &seen));
  EXPECT_EQ(0, seen.calls);
  const uint8_t one[] = {1};
  EXPECT_FALSE(locked.SaveBytes("k", one, "application/octet-stream"));
}

// An item whose secret is empty is found with 0 bytes on the byte path (an
// absent answer would make the vault create a key over it), while the
// token's path still calls it absent.
TEST_F(SecretServiceStoreTest, AnEmptyItemIsFoundWithNoBytesOnTheBytePath) {
  ASSERT_TRUE(StartService({"--seed-empty=blank"}));
  SecretServiceStore store(options_);
  BytesSeen seen;
  seen.bytes = {9};
  EXPECT_EQ(LoadStatus::kFound, LoadInto(store, "blank", &seen));
  EXPECT_EQ(1, seen.calls);
  EXPECT_TRUE(seen.bytes.empty());
  EXPECT_EQ(LoadStatus::kAbsent, store.LoadDetailed("blank").status);
  EXPECT_FALSE(store.SaveBytes("t", {}, "application/octet-stream"));
}

TEST_F(SecretServiceStoreTest, TheBytePathIsRefusedOnTheUiThread) {
  ASSERT_TRUE(StartService({"--seed=k=abc"}));
  options_.refuse_thread = std::this_thread::get_id();
  SecretServiceStore store(options_);
  BytesSeen seen;
  EXPECT_EQ(LoadStatus::kError, LoadInto(store, "k", &seen));
  EXPECT_EQ(0, seen.calls);
  const uint8_t one[] = {1};
  EXPECT_FALSE(store.SaveBytes("k", one, "application/octet-stream"));
}

// --- where a token may be saved ---

constexpr char kFydeOsLsb[] =
    "CHROMEOS_RELEASE_NAME=FydeOS\nCHROMEOS_RELEASE_VERSION=1\n";
constexpr char kUbuntuLsb[] = "DISTRIB_ID=Ubuntu\nDISTRIB_RELEASE=24.04\n";

class TokenStoreChoiceTest : public SecretServiceStoreTest {
 protected:
  void SetUp() override {
    SecretServiceStoreTest::SetUp();
    char pattern[] = "/tmp/phi-token-store-XXXXXX";
    ASSERT_NE(nullptr, mkdtemp(pattern));
    dir_ = pattern;
  }
  void TearDown() override {
    SecretServiceStoreTest::TearDown();
    std::string cmd = "rm -rf '" + dir_ + "'";
    if (system(cmd.c_str()) != 0) {
      ADD_FAILURE();
    }
  }
  std::string dir_;
};

TEST_F(TokenStoreChoiceTest, FydeOsAlwaysSavesInTheFileStoreEvenWithAKeyring) {
  ASSERT_TRUE(StartService());
  TokenStoreChoice choice = OpenTokenStore(kFydeOsLsb, dir_, options_);
  EXPECT_EQ(TokenStorage::kCryptohome, choice.storage);
  ASSERT_NE(nullptr, choice.store);
  ASSERT_TRUE(choice.store->Save("t", "v"));
  EXPECT_EQ("v", choice.store->Load("t"));
  // It is a file in the directory, not an item in the keyring.
  SecretServiceStore keyring(options_);
  EXPECT_FALSE(keyring.Load("t").has_value());
  EXPECT_EQ(0, access((dir_ + "/t").c_str(), F_OK));
}

TEST_F(TokenStoreChoiceTest, FydeOsDoesNotNeedABus) {
  options_.bus_address = "unix:path=/nonexistent/phi-no-bus";
  TokenStoreChoice choice = OpenTokenStore(kFydeOsLsb, dir_, options_);
  EXPECT_EQ(TokenStorage::kCryptohome, choice.storage);
  ASSERT_NE(nullptr, choice.store);
  EXPECT_TRUE(choice.store->Save("t", "v"));
}

TEST_F(TokenStoreChoiceTest, ADesktopWithAKeyringUsesIt) {
  ASSERT_TRUE(StartService());
  TokenStoreChoice choice = OpenTokenStore(kUbuntuLsb, dir_, options_);
  EXPECT_EQ(TokenStorage::kKeyring, choice.storage);
  ASSERT_NE(nullptr, choice.store);
  ASSERT_TRUE(choice.store->Save("t", "v"));
  EXPECT_EQ("v", choice.store->Load("t"));
  EXPECT_NE(0, access((dir_ + "/t").c_str(), F_OK));  // not a file
}

TEST_F(TokenStoreChoiceTest, ADesktopWithoutAKeyringSavesNothing) {
  TokenStoreChoice choice = OpenTokenStore(kUbuntuLsb, dir_, options_);
  EXPECT_EQ(TokenStorage::kNone, choice.storage);
  EXPECT_EQ(nullptr, choice.store);
  EXPECT_FALSE(choice.why.empty());
}

TEST_F(TokenStoreChoiceTest, ALockedKeyringSavesNothingAndIsNotAFileFallback) {
  ASSERT_TRUE(StartService({"--locked"}));
  TokenStoreChoice choice = OpenTokenStore(kUbuntuLsb, dir_, options_);
  EXPECT_EQ(TokenStorage::kNone, choice.storage);
  EXPECT_EQ(nullptr, choice.store);
  EXPECT_NE(std::string::npos, choice.why.find("locked")) << choice.why;
}

TEST_F(TokenStoreChoiceTest, TheUiThreadCannotOpenTheKeyringStore) {
  ASSERT_TRUE(StartService());
  options_.refuse_thread = std::this_thread::get_id();
  TokenStoreChoice choice = OpenTokenStore(kUbuntuLsb, dir_, options_);
  EXPECT_EQ(TokenStorage::kNone, choice.storage);
  EXPECT_NE(std::string::npos, choice.why.find("thread")) << choice.why;
  // FydeOS's file store does no D-Bus and is not refused.
  EXPECT_EQ(TokenStorage::kCryptohome,
            OpenTokenStore(kFydeOsLsb, dir_, options_).storage);
}

TEST_F(TokenStoreChoiceTest, AMissingLsbReleaseIsNotFydeOs) {
  TokenStoreChoice choice = OpenTokenStore("", dir_, options_);
  EXPECT_EQ(TokenStorage::kNone, choice.storage);
}

// --- the keyring behind a memory copy, read once on a worker ---

class CachedKeyringTest : public TokenStoreChoiceTest {
 protected:
  std::unique_ptr<CachedSecretStore> Open() {
    options_.refuse_thread = std::this_thread::get_id();  // The "UI" thread.
    return std::make_unique<CachedSecretStore>(
        [this] { return OpenTokenStore(kUbuntuLsb, dir_, options_); },
        std::vector<std::string>{"PhiAuth"}, "tomb", nullptr);
  }
};

TEST_F(CachedKeyringTest,
       ASavedSessionIsReadOnceAndLaterWritesReachTheKeyring) {
  ASSERT_TRUE(StartService({"--seed=PhiAuth=saved"}));
  std::unique_ptr<CachedSecretStore> store = Open();
  store->WaitForFirstRead();
  EXPECT_EQ(TokenStorage::kKeyring, store->storage());
  EXPECT_EQ("saved", store->Load("PhiAuth"));
  EXPECT_TRUE(store->Save("PhiAuth", "newer"));
  EXPECT_EQ("newer", store->Load("PhiAuth"));
  store.reset();  // Lets the queued write finish.
  SecretServiceStore keyring(options_);
  options_.refuse_thread = std::thread::id();
  SecretServiceStore other(options_);
  EXPECT_EQ("newer", other.Load("PhiAuth"));
}

TEST_F(CachedKeyringTest, ALockedKeyringIsNoKeyringAndNothingIsAsked) {
  ASSERT_TRUE(StartService({"--locked", "--seed=PhiAuth=saved"}));
  std::unique_ptr<CachedSecretStore> store = Open();
  store->WaitForFirstRead();
  EXPECT_EQ(TokenStorage::kNone, store->storage());
  EXPECT_EQ(std::nullopt, store->Load("PhiAuth"));
  // The save looks again on the worker; still locked, nothing is saved.
  EXPECT_TRUE(store->Save("PhiAuth", "x"));
  store->Flush();
  EXPECT_EQ(TokenStorage::kNone, store->storage());
  EXPECT_EQ(std::nullopt, store->Load("PhiAuth"));
}

// No default collection is no keyring: nothing is created, no prompt.
TEST_F(CachedKeyringTest, NoDefaultCollectionIsNoKeyring) {
  ASSERT_TRUE(StartService({"--no-default", "--prompt"}));
  std::unique_ptr<CachedSecretStore> store = Open();
  store->WaitForFirstRead();
  EXPECT_EQ(TokenStorage::kNone, store->storage());
  EXPECT_TRUE(store->Save("PhiAuth", "x"));
  store->Flush();
  EXPECT_EQ(TokenStorage::kNone, store->storage());
  EXPECT_EQ(std::nullopt, store->Load("PhiAuth"));
}

TEST_F(CachedKeyringTest, AKeyringThatNeverAnswersEndsTheWaitByTheCallBound) {
  ASSERT_TRUE(StartService({"--hang"}));
  options_.call_timeout_ms = 300;
  const Clock::time_point start = Clock::now();
  std::unique_ptr<CachedSecretStore> store = Open();
  store->WaitForFirstRead();
  EXPECT_EQ(TokenStorage::kNone, store->storage());
  EXPECT_LT(Ms(start), 10000) << "the first read is bounded by the call bound";
}

// --- the real keyring: opt-in, a round trip on the machine's own service ---

TEST(RealKeyringTest, ARoundTripOnTheSessionBus) {
  if (!getenv("PHI_TEST_REAL_KEYRING")) {
    GTEST_SKIP() << "set PHI_TEST_REAL_KEYRING=1 to touch this machine's own "
                    "keyring (one item, removed afterwards)";
  }
  SecretServiceOptions options;
  options.application = "phi-browser-unit-test-" + std::to_string(getpid());
  SecretServiceStore store(options);
  KeyringProbe probe = store.Probe();
  if (!probe.usable) {
    GTEST_SKIP() << "no usable keyring on the session bus: " << probe.reason;
  }
  ASSERT_TRUE(store.Save("round-trip", "value-1"));
  EXPECT_EQ("value-1", store.Load("round-trip"));
  EXPECT_TRUE(store.Remove("round-trip"));
  EXPECT_FALSE(store.Load("round-trip").has_value());
}

}  // namespace
}  // namespace phi_client
