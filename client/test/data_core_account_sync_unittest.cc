// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The sync configuration of a signed-in account's mount and the
// renewed-token watch.

#include "client/store/data_core/account_sync.h"

#include <stdlib.h>

#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "client/auth_session.h"
#include "client/store/data_core/sync_host.h"
#include "client/store/data_core/sync_token_source.h"
#include "client/store/data_core_host.h"
#include "datacore/sync/ports.h"
#include "datacore/sync/setup_flow.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

// Answers each Get with the token it holds now, at once; records the
// Invalidates.
class FakeTokens final : public SyncTokenSource {
 public:
  explicit FakeTokens(std::shared_ptr<std::string> token)
      : token_(std::move(token)) {}
  void Get(std::function<void(std::string)> done) override { done(*token_); }
  void Invalidate(std::string token) override {
    invalidated.push_back(std::move(token));
  }
  std::vector<std::string> invalidated;

 private:
  std::shared_ptr<std::string> token_;
};

struct Watched {
  std::shared_ptr<std::string> token = std::make_shared<std::string>("t1");
  int renewed = 0;
  std::unique_ptr<SyncTokenSource> source;
  std::string last;

  Watched() {
    source = WatchTokenRenewal(std::make_unique<FakeTokens>(token),
                               [this] { ++renewed; });
  }
  void Get() {
    source->Get([this](std::string got) { last = std::move(got); });
  }
};

TEST(AccountSyncTest, TokensPassThroughUnchanged) {
  Watched watched;
  watched.Get();
  EXPECT_EQ("t1", watched.last);
  EXPECT_EQ(0, watched.renewed);
}

TEST(AccountSyncTest, ANewTokenAfterAnInvalidateIsToldOnce) {
  Watched watched;
  watched.Get();
  watched.source->Invalidate("t1");
  *watched.token = "t2";
  watched.Get();
  EXPECT_EQ("t2", watched.last);
  EXPECT_EQ(1, watched.renewed);
  // A second token without a new refusal: nothing.
  watched.Get();
  EXPECT_EQ(1, watched.renewed);
}

TEST(AccountSyncTest, NoTokenOrTheRefusedOneIsNoRenewal) {
  Watched watched;
  watched.source->Invalidate("t1");
  watched.Get();  // Still the refused one.
  *watched.token = "";
  watched.Get();  // None.
  EXPECT_EQ(0, watched.renewed);
  *watched.token = "t2";
  watched.Get();
  EXPECT_EQ(1, watched.renewed);
}

TEST(AccountSyncTest, WithoutAnInvalidateNoTokenIsARenewal) {
  Watched watched;
  *watched.token = "t2";
  watched.Get();
  EXPECT_EQ(0, watched.renewed);
}

TEST(AccountSyncTest, TheInvalidateReachesTheInnerSource) {
  auto token = std::make_shared<std::string>("t1");
  auto inner = std::make_unique<FakeTokens>(token);
  FakeTokens* const raw = inner.get();
  std::unique_ptr<SyncTokenSource> source =
      WatchTokenRenewal(std::move(inner), [] {});
  source->Invalidate("t1");
  EXPECT_EQ(std::vector<std::string>{"t1"}, raw->invalidated);
}

// --- ClosurePoster ---

struct Posted {
  std::vector<std::pair<DataCoreTask, void*>> tasks;
  bool refuse = false;
};

TEST(AccountSyncTest, APostedClosureRunsWhenItsTaskRuns) {
  Posted posted;
  auto post = ClosurePoster([&posted](DataCoreTask task, void* context) {
    if (posted.refuse) {
      return false;
    }
    posted.tasks.emplace_back(task, context);
    return true;
  });
  int ran = 0;
  EXPECT_TRUE(post([&ran] { ++ran; }));
  EXPECT_EQ(0, ran);
  ASSERT_EQ(1U, posted.tasks.size());
  posted.tasks[0].first(posted.tasks[0].second);
  EXPECT_EQ(1, ran);
  posted.refuse = true;
  EXPECT_FALSE(post([&ran] { ++ran; }));
  EXPECT_EQ(1, ran);
}

// --- MakeAccountSyncConfig ---

AccountSyncSetup TestSetup() {
  AccountSyncSetup setup;
  setup.sub = "auth0|account-1";
  setup.user_data_dir = "/nonexistent/user-data";
  setup.base_url = "http://127.0.0.1:1";
  // Never dereferenced here: the factories are not called.
  setup.session = reinterpret_cast<AuthSession*>(&setup);
  setup.post = [](const std::function<void()>&) { return false; };
  setup.inputs = std::make_shared<SyncInputs>();
  return setup;
}

TEST(AccountSyncTest, ASignedInAccountGetsItsPortsAndItsInputs) {
  AccountSyncSetup setup = TestSetup();
  setup.start_over_requests = true;
  std::shared_ptr<SyncInputs> inputs = setup.inputs;
  std::shared_ptr<const SyncHostConfig> config = MakeAccountSyncConfig(setup);
  ASSERT_NE(nullptr, config);
  EXPECT_TRUE(static_cast<bool>(config->make_http));
  EXPECT_TRUE(static_cast<bool>(config->make_vault));
  // The invalidation stream's port.
  EXPECT_TRUE(static_cast<bool>(config->make_stream));
  EXPECT_TRUE(config->start_over_requests);
  EXPECT_EQ(inputs, config->inputs);
  EXPECT_EQ(nullptr, config->sequence);
}

// The setup's name for a new Profile of the account is
// the client catalog's sync.core.pairing.newProfileName (Mac
// DataCoreSyncSetup.swift:388-391), in the language shown.
TEST(AccountSyncTest, TheNewProfileNameIsTheCatalogs) {
  std::shared_ptr<const SyncHostConfig> config =
      MakeAccountSyncConfig(TestSetup());
  ASSERT_NE(nullptr, config);
  ASSERT_TRUE(static_cast<bool>(config->new_profile_name));
  EXPECT_EQ("Profile", config->new_profile_name());
}

// The delegate's fresh sign-in reaches the host's
// configuration, its four outcomes one to one (Mac FLOW:47-55, the same
// four), and its cancel as it is; without it the host offers no start
// over (SyncHost::StartOverContextFor).
TEST(AccountSyncTest, TheFreshSignInPassesWithItsOutcomes) {
  using Outcome = AuthSession::FreshLoginOutcome;
  AccountSyncSetup setup = TestSetup();
  setup.start_over_requests = true;
  Outcome next = Outcome::kSignedIn;
  int cancelled = 0;
  setup.begin_fresh_sign_in =
      [&next](const std::function<void(Outcome)>& done) { done(next); };
  setup.cancel_fresh_sign_in = [&cancelled] { ++cancelled; };
  std::shared_ptr<const SyncHostConfig> config = MakeAccountSyncConfig(setup);
  ASSERT_NE(nullptr, config);
  ASSERT_TRUE(static_cast<bool>(config->begin_fresh_sign_in));
  ASSERT_TRUE(static_cast<bool>(config->cancel_fresh_sign_in));
  const std::pair<Outcome, phi_datacore::sync::FreshSignInResult> cases[] = {
      {Outcome::kSignedIn, phi_datacore::sync::FreshSignInResult::kSignedIn},
      {Outcome::kCancelled, phi_datacore::sync::FreshSignInResult::kCancelled},
      {Outcome::kWrongAccount,
       phi_datacore::sync::FreshSignInResult::kWrongAccount},
      {Outcome::kFailed, phi_datacore::sync::FreshSignInResult::kFailed},
  };
  for (const auto& [outcome, result] : cases) {
    next = outcome;
    std::optional<phi_datacore::sync::FreshSignInResult> heard;
    config->begin_fresh_sign_in(
        [&heard](phi_datacore::sync::FreshSignInResult r) { heard = r; });
    EXPECT_EQ(std::optional(result), heard) << static_cast<int>(outcome);
  }
  config->cancel_fresh_sign_in();
  EXPECT_EQ(1, cancelled);

  std::shared_ptr<const SyncHostConfig> unbound =
      MakeAccountSyncConfig(TestSetup());
  ASSERT_NE(nullptr, unbound);
  EXPECT_FALSE(static_cast<bool>(unbound->begin_fresh_sign_in));
  EXPECT_FALSE(static_cast<bool>(unbound->cancel_fresh_sign_in));
}

TEST(AccountSyncTest, WithoutASessionAPosterOrAnAccountThereIsNone) {
  AccountSyncSetup no_session = TestSetup();
  no_session.session = nullptr;
  EXPECT_EQ(nullptr, MakeAccountSyncConfig(no_session));
  AccountSyncSetup no_post = TestSetup();
  no_post.post = nullptr;
  EXPECT_EQ(nullptr, MakeAccountSyncConfig(no_post));
  AccountSyncSetup no_account = TestSetup();
  no_account.sub.clear();
  EXPECT_EQ(nullptr, MakeAccountSyncConfig(no_account));
}

// The account's cleanup record in its directory (CleanupRecordFile) and the
// rotation side of the account's vault.
TEST(AccountSyncTest, TheCleanupGetsTheAccountsRecordAndTheVaultsRotation) {
  std::filesystem::path dir =
      std::filesystem::temp_directory_path() / "phi-y8d-account-sync-XXXXXX";
  std::string path = dir.string();
  ASSERT_NE(nullptr, mkdtemp(path.data()));
  std::shared_ptr<const SyncHostConfig> config =
      MakeAccountSyncConfig(TestSetup());
  ASSERT_NE(nullptr, config);
  ASSERT_TRUE(static_cast<bool>(config->make_record));
  ASSERT_TRUE(static_cast<bool>(config->rotation));
  DataCoreAccount account;
  account.storage_id = "auth0|account-1";
  account.account_dir = path;
  {
    std::unique_ptr<phi_datacore::sync::DeviceKeyVault> vault =
        config->make_vault(account);
    ASSERT_NE(nullptr, vault);
    EXPECT_NE(nullptr, config->rotation(*vault));
    std::unique_ptr<phi_datacore::sync::CleanupRecordStore> record =
        config->make_record(account);
    ASSERT_NE(nullptr, record);
    // No file yet: an empty record (cleanup_record_file.h).
    std::mutex mutex;
    std::condition_variable answered;
    std::optional<std::optional<phi_datacore::sync::CleanupRecord>> read;
    record->Read([&](std::optional<phi_datacore::sync::CleanupRecord> got) {
      std::lock_guard<std::mutex> lock(mutex);
      read = std::move(got);
      answered.notify_all();
    });
    std::unique_lock<std::mutex> lock(mutex);
    // Test bound only.
    ASSERT_TRUE(answered.wait_for(lock, std::chrono::seconds(20),
                                  [&] { return read.has_value(); }));
    EXPECT_EQ(std::optional<phi_datacore::sync::CleanupRecord>(
                  phi_datacore::sync::CleanupRecord()),
              read.value_or(std::nullopt));
  }
  std::filesystem::remove_all(path);
}

}  // namespace
}  // namespace phi_client
