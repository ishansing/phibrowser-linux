// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The keyring behind a memory copy: read once on a worker
// thread, the copy afterwards, writes posted to the worker.

#include "client/cached_secret_store.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "client/secret_service_store.h"
#include "client/secret_store.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

// A keyring in memory that notes which thread called it, can fail, and can
// hold a write until the test lets it go.
struct FakeKeyring {
  std::mutex mutex;
  std::condition_variable changed;
  std::map<std::string, std::string> items;
  std::vector<std::thread::id> callers;
  std::vector<std::string> log;
  bool fail_save = false;
  bool fail_remove = false;
  bool hold_writes = false;
  int loads = 0;
};

class FakeStore final : public SecretStore {
 public:
  explicit FakeStore(FakeKeyring* keyring) : keyring_(keyring) {}
  bool Save(const std::string& name, const std::string& value) override {
    std::unique_lock<std::mutex> lock(keyring_->mutex);
    keyring_->callers.push_back(std::this_thread::get_id());
    keyring_->changed.wait(lock, [&] { return !keyring_->hold_writes; });
    keyring_->log.push_back("save " + name + "=" + value);
    if (keyring_->fail_save) {
      return false;
    }
    keyring_->items[name] = value;
    return true;
  }
  std::optional<std::string> Load(const std::string& name) override {
    std::lock_guard<std::mutex> lock(keyring_->mutex);
    keyring_->callers.push_back(std::this_thread::get_id());
    ++keyring_->loads;
    auto it = keyring_->items.find(name);
    if (it == keyring_->items.end()) {
      return std::nullopt;
    }
    return it->second;
  }
  bool Remove(const std::string& name) override {
    std::unique_lock<std::mutex> lock(keyring_->mutex);
    keyring_->callers.push_back(std::this_thread::get_id());
    keyring_->changed.wait(lock, [&] { return !keyring_->hold_writes; });
    keyring_->log.push_back("remove " + name);
    if (keyring_->fail_remove) {
      return false;
    }
    keyring_->items.erase(name);
    return true;
  }

 private:
  FakeKeyring* keyring_;
};

class CachedSecretStoreTest : public testing::Test {
 protected:
  CachedSecretStore::Opener Opener(bool usable = true) {
    return [this, usable] {
      opened_on_ = std::this_thread::get_id();
      TokenStoreChoice choice;
      if (usable) {
        choice.storage = TokenStorage::kKeyring;
        choice.store = std::make_unique<FakeStore>(&keyring_);
      } else {
        choice.why = "no usable keyring: test";
      }
      return choice;
    };
  }
  CachedSecretStore::Poster Poster() {
    return [this](std::function<void()> task) {
      std::lock_guard<std::mutex> lock(posted_mutex_);
      posted_.push_back(std::move(task));
    };
  }
  void RunPosted() {
    std::vector<std::function<void()>> tasks;
    {
      std::lock_guard<std::mutex> lock(posted_mutex_);
      tasks.swap(posted_);
    }
    for (auto& task : tasks) {
      task();
    }
  }
  void ReleaseWrites() {
    std::lock_guard<std::mutex> lock(keyring_.mutex);
    keyring_.hold_writes = false;
    keyring_.changed.notify_all();
  }
  bool WaitFor(const std::function<bool()>& done) {
    for (int i = 0; i < 400; ++i) {
      {
        std::lock_guard<std::mutex> lock(keyring_.mutex);
        if (done()) {
          return true;
        }
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return false;
  }

  FakeKeyring keyring_;
  std::thread::id opened_on_;
  std::mutex posted_mutex_;
  std::vector<std::function<void()>> posted_;
};

TEST_F(CachedSecretStoreTest, TheFirstReadIsOnTheWorkerAndOnlyOnce) {
  keyring_.items["PhiAuth"] = "token";
  CachedSecretStore store(Opener(), {"PhiAuth"}, "tomb", Poster());
  store.WaitForFirstRead();
  EXPECT_EQ(store.storage(), TokenStorage::kKeyring);
  EXPECT_NE(opened_on_, std::this_thread::get_id());
  EXPECT_EQ(store.Load("PhiAuth"), "token");
  EXPECT_EQ(store.Load("PhiAuth"), "token");
  EXPECT_EQ(store.Load("Other"), std::nullopt);
  std::lock_guard<std::mutex> lock(keyring_.mutex);
  EXPECT_EQ(keyring_.loads, 1) << "the copy answers after the first read";
  for (std::thread::id caller : keyring_.callers) {
    EXPECT_NE(caller, std::this_thread::get_id());
  }
}

TEST_F(CachedSecretStoreTest, TheWaitEndsOnlyWhenTheFirstReadIsDone) {
  std::mutex gate;
  gate.lock();
  CachedSecretStore store(
      [&] {
        std::lock_guard<std::mutex> wait(gate);  // The keyring is slow.
        return Opener()();
      },
      {"PhiAuth"}, "tomb", Poster());
  auto waited = std::async(std::launch::async, [&] {
    store.WaitForFirstRead();
    return true;
  });
  EXPECT_EQ(waited.wait_for(std::chrono::milliseconds(200)),
            std::future_status::timeout);
  gate.unlock();
  EXPECT_EQ(waited.wait_for(std::chrono::seconds(10)),
            std::future_status::ready);
}

TEST_F(CachedSecretStoreTest, ASaveIsInTheCopyAtOnceAndOnTheWorkerLater) {
  CachedSecretStore store(Opener(), {"PhiAuth"}, "tomb", Poster());
  store.WaitForFirstRead();
  {
    std::lock_guard<std::mutex> lock(keyring_.mutex);
    keyring_.hold_writes = true;
  }
  EXPECT_TRUE(store.Save("PhiAuth", "v1"));
  EXPECT_EQ(store.Load("PhiAuth"), "v1") << "not waiting for the keyring";
  ReleaseWrites();
  ASSERT_TRUE(WaitFor([&] { return keyring_.items.count("PhiAuth") != 0; }));
  EXPECT_EQ(keyring_.items["PhiAuth"], "v1");
  for (std::thread::id caller : keyring_.callers) {
    EXPECT_NE(caller, std::this_thread::get_id());
  }
}

TEST_F(CachedSecretStoreTest, WritesReachTheKeyringInOrder) {
  CachedSecretStore store(Opener(), {"PhiAuth"}, "tomb", Poster());
  store.WaitForFirstRead();
  store.Save("PhiAuth", "a");
  store.Save("PhiAuth", "b");
  store.Remove("PhiAuth");
  store.Save("PhiAuth", "c");
  ASSERT_TRUE(WaitFor([&] { return keyring_.log.size() == 4; }));
  EXPECT_EQ(keyring_.log,
            (std::vector<std::string>{"save PhiAuth=a", "save PhiAuth=b",
                                      "remove PhiAuth", "save PhiAuth=c"}));
}

TEST_F(CachedSecretStoreTest,
       AFailedSaveIsReportedOnTheUiThreadNotOnTheWorker) {
  CachedSecretStore store(Opener(), {"PhiAuth"}, "tomb", Poster());
  std::thread::id handled_on;
  int handled = 0;
  store.SetOutcomeHandler([&](WriteOutcome outcome) {
    if (outcome == WriteOutcome::kSaveFailed) {
      handled_on = std::this_thread::get_id();
      ++handled;
    }
  });
  store.WaitForFirstRead();
  {
    std::lock_guard<std::mutex> lock(keyring_.mutex);
    keyring_.fail_save = true;
  }
  EXPECT_TRUE(store.Save("PhiAuth", "v1")) << "the caller is not made to wait";
  ASSERT_TRUE(WaitFor([&] { return keyring_.log.size() == 1; }));
  for (int i = 0; i < 400 && handled == 0; ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
    bool any;
    {
      std::lock_guard<std::mutex> lock(posted_mutex_);
      any = !posted_.empty();
    }
    if (any) {
      RunPosted();
    }
  }
  EXPECT_EQ(handled, 1);
  EXPECT_EQ(handled_on, std::this_thread::get_id());
}

TEST_F(CachedSecretStoreTest, ARemoveThatFailsLeavesTheMarkerNotTheToken) {
  keyring_.items["PhiAuth"] = "token";
  keyring_.fail_remove = true;
  CachedSecretStore store(Opener(), {"PhiAuth"}, "tomb", Poster());
  store.WaitForFirstRead();
  EXPECT_TRUE(store.Remove("PhiAuth"));
  EXPECT_EQ(store.Load("PhiAuth"), std::nullopt);
  ASSERT_TRUE(WaitFor([&] { return keyring_.log.size() == 2; }));
  EXPECT_EQ(keyring_.items["PhiAuth"], "tomb");
}

TEST_F(CachedSecretStoreTest, NoUsableKeyringSavesNothingAndSaysWhy) {
  CachedSecretStore store(Opener(/*usable=*/false), {"PhiAuth"}, "tomb",
                          Poster());
  store.WaitForFirstRead();
  EXPECT_EQ(store.storage(), TokenStorage::kNone);
  EXPECT_NE(store.why().find("no usable keyring"), std::string::npos);
  // The save asks the keyring again; a locked one stays unusable, so
  // nothing is saved and nothing is said.
  EXPECT_TRUE(store.Save("PhiAuth", "v"));
  store.Flush();
  EXPECT_EQ(store.storage(), TokenStorage::kNone);
  EXPECT_EQ(store.Load("PhiAuth"), std::nullopt);
  EXPECT_TRUE(keyring_.log.empty());
  RunPosted();
}

// A keyring that was locked at start and is unlocked when the sign-in
// writes the token is used then; the start-up read did not ask twice.
TEST_F(CachedSecretStoreTest, ASaveUsesAKeyringThatHasBecomeUsable) {
  std::atomic<int> opens{0};
  std::atomic<bool> unlocked{false};
  std::vector<std::thread::id> open_threads;
  std::mutex threads_mutex;
  CachedSecretStore::Opener open = [&] {
    ++opens;
    {
      std::lock_guard<std::mutex> lock(threads_mutex);
      open_threads.push_back(std::this_thread::get_id());
    }
    return Opener(unlocked)();
  };
  CachedSecretStore store(open, {"PhiAuth"}, "tomb", Poster());
  store.WaitForFirstRead();
  EXPECT_EQ(store.storage(), TokenStorage::kNone);
  EXPECT_EQ(opens.load(), 1);
  unlocked = true;
  EXPECT_TRUE(store.Save("PhiAuth", "v"));
  store.Flush();
  EXPECT_EQ(opens.load(), 2);
  EXPECT_EQ(store.storage(), TokenStorage::kKeyring);
  EXPECT_EQ(store.Load("PhiAuth"), "v");
  ASSERT_TRUE(WaitFor([&] { return keyring_.items["PhiAuth"] == "v"; }));
  {
    std::lock_guard<std::mutex> lock(threads_mutex);
    EXPECT_NE(open_threads.back(), std::this_thread::get_id());
  }
  RunPosted();
}

TEST_F(CachedSecretStoreTest, EachWriteIsBegunHereAndEndedByAPostedTask) {
  int begun = 0;
  int ended = 0;
  CachedSecretStore store(Opener(), {"PhiAuth"}, "tomb", Poster(),
                          {[&] { ++begun; }, [&] { ++ended; }});
  store.WaitForFirstRead();
  store.Save("PhiAuth", "a");
  store.Remove("PhiAuth");
  EXPECT_EQ(begun, 2) << "counted on the caller, before the keyring is asked";
  ASSERT_TRUE(WaitFor([&] { return keyring_.log.size() == 2; }));
  for (int i = 0; i < 400 && ended < 2; ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
    RunPosted();
  }
  EXPECT_EQ(ended, 2) << "the end of each write is posted, not run on the "
                         "worker";
}

TEST_F(CachedSecretStoreTest, TheDestructorLetsTheQueuedWritesFinish) {
  {
    CachedSecretStore store(Opener(), {"PhiAuth"}, "tomb", Poster());
    store.WaitForFirstRead();
    store.Save("PhiAuth", "last");
  }
  EXPECT_EQ(keyring_.items["PhiAuth"], "last");
}

TEST_F(CachedSecretStoreTest, FlushReturnsOnlyWhenTheQueuedWritesWereTried) {
  keyring_.items["PhiAuth"] = "token";
  CachedSecretStore store(Opener(), {"PhiAuth"}, "tomb", Poster());
  store.WaitForFirstRead();
  {
    std::lock_guard<std::mutex> lock(keyring_.mutex);
    keyring_.hold_writes = true;
  }
  store.Remove("PhiAuth");
  std::promise<void> flushed;
  std::thread flusher([&] {
    store.Flush();
    flushed.set_value();
  });
  EXPECT_EQ(flushed.get_future().wait_for(std::chrono::milliseconds(300)),
            std::future_status::timeout)
      << "the write is held at the keyring: Flush must still wait";
  ReleaseWrites();
  flusher.join();
  std::lock_guard<std::mutex> lock(keyring_.mutex);
  EXPECT_EQ(keyring_.log, std::vector<std::string>({"remove PhiAuth"}))
      << "the remove was tried before Flush returned";
}

TEST_F(CachedSecretStoreTest, FlushWithNothingQueuedReturnsAtOnce) {
  CachedSecretStore store(Opener(), {"PhiAuth"}, "tomb", Poster());
  store.WaitForFirstRead();
  store.Flush();
  CachedSecretStore none(Opener(/*usable=*/false), {"PhiAuth"}, "tomb",
                         Poster());
  none.Flush();  // Also before the first read is done: nothing to wait for.
}

TEST_F(CachedSecretStoreTest, AnOutcomeIsReportedForTheLastKindOfWrite) {
  keyring_.items["PhiAuth"] = "token";
  keyring_.fail_remove = true;
  CachedSecretStore store(Opener(), {"PhiAuth"}, "tomb", Poster());
  std::vector<WriteOutcome> seen;
  store.SetOutcomeHandler([&](WriteOutcome o) { seen.push_back(o); });
  store.WaitForFirstRead();
  {
    std::lock_guard<std::mutex> lock(keyring_.mutex);
    keyring_.fail_save = true;  // The marker cannot be written either.
  }
  store.Remove("PhiAuth");
  store.Flush();
  RunPosted();
  ASSERT_EQ(seen.size(), 1u);
  EXPECT_EQ(seen[0], WriteOutcome::kSessionMayReturn);
  {
    std::lock_guard<std::mutex> lock(keyring_.mutex);
    keyring_.fail_save = false;
    keyring_.fail_remove = false;
  }
  store.Save("PhiAuth", "next");
  store.Flush();
  RunPosted();
  ASSERT_EQ(seen.size(), 2u);
  EXPECT_EQ(seen[1], WriteOutcome::kWritten)
      << "a write that works lets the page drop either message";
}

// With no usable keyring every Save used to queue a full re-open (a probe of
// up to five D-Bus calls, each bounded by seconds): N token refreshes meant N
// re-opens that the exit flush waits behind. At most one is running and one
// waiting; the waiting one saves the newest values.
TEST_F(CachedSecretStoreTest, SavesWithNoKeyringQueueOneReopenNotOnePerSave) {
  std::atomic<int> opens{0};
  std::atomic<bool> unlocked{false};
  std::mutex gate_mutex;
  std::condition_variable gate_changed;
  bool gate_open = false;
  CachedSecretStore::Opener open = [&] {
    const int call = ++opens;
    if (call >= 2) {
      std::unique_lock<std::mutex> lock(gate_mutex);
      gate_changed.wait(lock, [&] { return gate_open; });
    }
    return Opener(unlocked)();
  };
  CachedSecretStore store(open, {"PhiAuth"}, "tomb", Poster());
  store.WaitForFirstRead();
  ASSERT_EQ(opens.load(), 1);
  store.Save("PhiAuth", "v1");
  for (int i = 0; i < 400 && opens.load() < 2; ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  ASSERT_EQ(opens.load(), 2);  // The first re-open is running, held.
  store.Save("PhiAuth", "v2");
  store.Save("PhiAuth", "v3");
  store.Save("PhiAuth", "v4");
  unlocked = true;
  {
    std::lock_guard<std::mutex> lock(gate_mutex);
    gate_open = true;
  }
  gate_changed.notify_all();
  store.Flush();
  // One running and one waiting, not four; the keyring that became usable
  // ends with the newest value, and the second job did not re-open again.
  EXPECT_LE(opens.load(), 3);
  EXPECT_EQ(store.storage(), TokenStorage::kKeyring);
  EXPECT_EQ(store.Load("PhiAuth"), "v4");
  ASSERT_TRUE(WaitFor([&] { return keyring_.items["PhiAuth"] == "v4"; }));
  RunPosted();
}

// A re-open that is held inside the opener, then usable: what a token refresh
// races with when the user signs out.
class GatedReopenTest : public CachedSecretStoreTest {
 protected:
  void SetUp() override {
    open_ = [this] {
      const int call = ++opens_;
      if (call >= 2) {
        std::unique_lock<std::mutex> lock(gate_mutex_);
        gate_changed_.wait(lock, [&] { return gate_open_; });
      }
      return Opener(unlocked_)();
    };
  }
  // The first re-open is running (held), after the first Save.
  void StartHeldReopen(CachedSecretStore& store,
                       const std::string& name,
                       const std::string& value) {
    store.WaitForFirstRead();
    ASSERT_EQ(opens_.load(), 1);
    store.Save(name, value);
    for (int i = 0; i < 400 && opens_.load() < 2; ++i) {
      std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    ASSERT_EQ(opens_.load(), 2);
  }
  void Release() {
    unlocked_ = true;
    {
      std::lock_guard<std::mutex> lock(gate_mutex_);
      gate_open_ = true;
    }
    gate_changed_.notify_all();
  }
  int SavesOf(const std::string& name) {
    std::lock_guard<std::mutex> lock(keyring_.mutex);
    int n = 0;
    for (const std::string& line : keyring_.log) {
      if (line.rfind("save " + name + "=", 0) == 0) {
        ++n;
      }
    }
    return n;
  }

  std::atomic<int> opens_{0};
  std::atomic<bool> unlocked_{false};
  std::mutex gate_mutex_;
  std::condition_variable gate_changed_;
  bool gate_open_ = false;
  CachedSecretStore::Opener open_;
};

// A sign-out (Remove) that arrives while a re-open is running wins over the
// value that re-open holds, and it reaches the keyring that became usable.
TEST_F(GatedReopenTest, ARemoveDuringAReopenBeatsTheValueItHolds) {
  keyring_.items["A"] = "old";
  CachedSecretStore store(open_, {"A"}, "tomb", Poster());
  StartHeldReopen(store, "A", "v1");
  store.Save("B", "b");
  store.Remove("A");
  Release();
  store.Flush();
  EXPECT_EQ(SavesOf("A"), 0);
  {
    std::lock_guard<std::mutex> lock(keyring_.mutex);
    EXPECT_EQ(keyring_.items.count("A"), 0u) << "the old item must go too";
    EXPECT_EQ(keyring_.items["B"], "b");
  }
  EXPECT_EQ(store.Load("A"), std::nullopt);
  RunPosted();
}

TEST_F(GatedReopenTest, ASaveAfterTheRemoveWinsAgain) {
  CachedSecretStore store(open_, {"A"}, "tomb", Poster());
  StartHeldReopen(store, "A", "v1");
  store.Remove("A");
  store.Save("A", "v2");
  Release();
  store.Flush();
  EXPECT_EQ(SavesOf("A"), 1);
  {
    std::lock_guard<std::mutex> lock(keyring_.mutex);
    EXPECT_EQ(keyring_.items["A"], "v2");
  }
  EXPECT_EQ(store.Load("A"), "v2");
  RunPosted();
}

TEST_F(CachedSecretStoreTest, ARemoveWithNoKeyringTriesTheOldItemLater) {
  // The keyring was locked at start and is usable when the user signs out:
  // an item an earlier run left there goes too.
  std::atomic<bool> unlocked{false};
  keyring_.items["A"] = "old";
  CachedSecretStore::Opener open = [&] { return Opener(unlocked)(); };
  CachedSecretStore store(open, {"A"}, "tomb", Poster());
  store.WaitForFirstRead();
  unlocked = true;
  store.Remove("A");
  store.Flush();
  std::lock_guard<std::mutex> lock(keyring_.mutex);
  EXPECT_EQ(keyring_.items.count("A"), 0u);
}

}  // namespace
}  // namespace phi_client
