// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/store/data_core/account_sync.h"

#include <cstdint>
#include <cstdio>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>

#include "client/auth_wiring.h"
#include "client/curl_http_client.h"
#include "client/i18n.h"
#include "client/secret_store.h"
#include "client/store/data_core/cleanup_record_file.h"
#include "client/store/data_core/data_core_sync_pane.h"
#include "client/store/data_core/data_core_sync_setup.h"
#include "client/store/data_core/device_key_vault.h"
#include "client/store/data_core/replace_record_file.h"
#include "client/store/data_core/sync_host.h"
#include "client/store/data_core/sync_http_port.h"
#include "client/store/data_core/sync_stream_port.h"
#include "client/store/data_core/sync_token_source.h"
#include "client/store/data_core_host.h"
#include "client/store/sync_pane_source.h"
#include "client/store/sync_setup_source.h"
#include "datacore/codec/host_v1.h"
#include "datacore/sync/ports.h"
#include "datacore/sync/setup_flow.h"

namespace phi_client {

namespace {

namespace sync = phi_datacore::sync;
namespace host_v1 = phi_datacore::host_v1;

// The decorator of WatchTokenRenewal.
class RenewalWatch final : public SyncTokenSource {
 public:
  RenewalWatch(std::unique_ptr<SyncTokenSource> inner,
               std::function<void()> renewed)
      : inner_(std::move(inner)), state_(std::make_shared<State>()) {
    state_->renewed = std::move(renewed);
  }

  void Get(std::function<void(std::string)> done) override {
    // The answer may come after this object is gone (the session answers a
    // waiting Get later): it holds only the shared state.
    inner_->Get([state = state_, done = std::move(done)](std::string token) {
      if (state->TakeRenewal(token) && state->renewed) {
        state->renewed();
      }
      done(std::move(token));
    });
  }

  void Invalidate(std::string token) override {
    state_->Refused(token);
    inner_->Invalidate(std::move(token));
  }

 private:
  struct State {
    std::mutex mutex;
    // The token the service refused last, until a newer one is handed out.
    std::optional<std::string> refused;
    std::function<void()> renewed;

    void Refused(const std::string& token) {
      std::lock_guard<std::mutex> lock(mutex);
      refused = token;
    }
    bool TakeRenewal(const std::string& token) {
      std::lock_guard<std::mutex> lock(mutex);
      if (!refused || token.empty() || token == *refused) {
        return false;
      }
      refused.reset();
      return true;
    }
  };

  std::unique_ptr<SyncTokenSource> inner_;
  std::shared_ptr<State> state_;
};

// A closure carried through a DataCoreTask.
struct ClosureTask {
  std::function<void()> run;

  static void Run(void* context) {
    std::unique_ptr<ClosureTask> task(static_cast<ClosureTask*>(context));
    if (task->run) {
      task->run();
    }
  }
};

void SyncNote(const std::string& line) {
  std::fprintf(stderr, "[PhiClient] sync: %s\n", line.c_str());
}

// The `http` port of one account's mount: the SyncHttpPort over the mount's
// token source, which outlives it (the members' order; the stream's port shares
// it).
class AccountHttpPort final : public sync::HttpPort {
 public:
  AccountHttpPort(std::shared_ptr<SyncTokenSource> tokens,
                  std::string base_url,
                  CurlHttpClient* client)
      : tokens_(std::move(tokens)),
        port_(std::move(base_url), tokens_.get(), client, SyncNote) {}

  void Send(sync::HttpCall call,
            std::function<void(sync::HttpResult)> done) override {
    port_.Send(std::move(call), std::move(done));
  }

 private:
  std::shared_ptr<SyncTokenSource> tokens_;
  SyncHttpPort port_;
};

// The invalidation stream's port of one account's mount: the SyncStreamPort
// over the same token source as the `http` port (Mac hands one endpoint to
// both, DataCoreEffects.swift:60, 68).
class AccountStreamPort final : public sync::StreamPort {
 public:
  AccountStreamPort(std::shared_ptr<SyncTokenSource> tokens,
                    std::string base_url,
                    CurlHttpClient* client)
      : tokens_(std::move(tokens)),
        port_(std::move(base_url), tokens_.get(), client, SyncNote) {}

  uint64_t Open(sync::HttpCall call,
                std::shared_ptr<sync::StreamEvents> events) override {
    return port_.Open(std::move(call), std::move(events));
  }
  void Close(uint64_t id) override { port_.Close(id); }

 private:
  std::shared_ptr<SyncTokenSource> tokens_;
  SyncStreamPort port_;
};

// The process's client of the sync requests, in the mode without a channel:
// made at the first sync mount, left to the process at the exit, as the mount
// registry is.
CurlHttpClient* SyncCurlClient() {
  static CurlHttpClient* const kClient = new CurlHttpClient(SyncHttpOptions());
  return kClient;
}

// The process's client of the invalidation streams, with the stream's limits,
// made and left like SyncCurlClient.
CurlHttpClient* SyncStreamCurlClient() {
  static CurlHttpClient* const kClient =
      new CurlHttpClient(SyncStreamOptions());
  return kClient;
}

}  // namespace

// --- SyncInputs ---

void SyncInputs::OnSignInCompleted() {
  std::lock_guard<std::recursive_mutex> lock(mutex_);
  if (host_) {
    host_->OnSignInCompleted();
  }
}

void SyncInputs::OnTokenRenewed() {
  std::lock_guard<std::recursive_mutex> lock(mutex_);
  if (host_) {
    host_->OnTokenRenewed();
  }
}

void SyncInputs::OnForeground() {
  std::lock_guard<std::recursive_mutex> lock(mutex_);
  if (host_) {
    host_->OnForeground();
  }
}

void SyncInputs::RetryHeldKeys() {
  std::lock_guard<std::recursive_mutex> lock(mutex_);
  if (host_) {
    host_->RetryHeldKeys();
  }
}

std::unique_ptr<SyncPaneSource> SyncInputs::OpenPane(
    std::function<bool(std::function<void()>)> post) {
  std::unique_ptr<data_core::SyncPaneHandle> handle;
  {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (host_) {
      handle = host_->OpenPane();
    }
  }
  if (!handle) {
    return nullptr;
  }
  // The entries reach this mount's host only: a later mount has other
  // inputs, and these do nothing once the host detached.
  const std::weak_ptr<SyncInputs> self = weak_from_this();
  data_core::SyncPaneEntries entries;
  entries.sync_now = [self] {
    if (const std::shared_ptr<SyncInputs> inputs = self.lock()) {
      inputs->SyncNow();
    }
  };
  entries.retry_keys = [self] {
    if (const std::shared_ptr<SyncInputs> inputs = self.lock()) {
      inputs->RetryHeldKeys();
    }
  };
  entries.availability = [self](std::function<void(bool)> done) {
    if (const std::shared_ptr<SyncInputs> inputs = self.lock()) {
      inputs->KeyStoreAvailability(std::move(done));
    }
  };
  entries.post = std::move(post);
  entries.run_cleanup = [self](SyncCleanupAction action) {
    if (const std::shared_ptr<SyncInputs> inputs = self.lock()) {
      inputs->RunCleanup(action);
    }
  };
  entries.retry_cleanup = [self] {
    if (const std::shared_ptr<SyncInputs> inputs = self.lock()) {
      inputs->RetryPendingCleanup();
    }
  };
  entries.open_setup = [self]() -> std::unique_ptr<SyncSetupSource> {
    if (const std::shared_ptr<SyncInputs> inputs = self.lock()) {
      return inputs->OpenSetup();
    }
    return nullptr;
  };
  return data_core::MakeDataCoreSyncPane(std::move(handle), std::move(entries));
}

std::unique_ptr<SyncSetupSource> SyncInputs::OpenSetup() {
  std::unique_ptr<data_core::SyncSetupHandle> handle;
  {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (host_) {
      handle = host_->MakeSetup();
    }
  }
  return data_core::MakeDataCoreSyncSetup(std::move(handle));
}

void SyncInputs::RunCleanup(SyncCleanupAction action) {
  host_v1::SyncCleanupMode mode = host_v1::SyncCleanupMode::kReconfigure;
  switch (action) {
    case SyncCleanupAction::kRemoveThisDevice:
      mode = host_v1::SyncCleanupMode::kRemoveThisDevice;
      break;
    case SyncCleanupAction::kResetAccountSyncData:
      mode = host_v1::SyncCleanupMode::kResetAccountSyncData;
      break;
    case SyncCleanupAction::kSetUpAgain:
      mode = host_v1::SyncCleanupMode::kReconfigure;
      break;
  }
  std::lock_guard<std::recursive_mutex> lock(mutex_);
  if (host_) {
    host_->RunCleanup(mode);
  }
}

void SyncInputs::RetryPendingCleanup() {
  std::lock_guard<std::recursive_mutex> lock(mutex_);
  if (host_) {
    host_->RetryPendingCleanup();
  }
}

void SyncInputs::SyncNow() {
  std::lock_guard<std::recursive_mutex> lock(mutex_);
  if (host_) {
    host_->SyncNow();
  }
}

void SyncInputs::KeyStoreAvailability(std::function<void(bool)> done) {
  std::unique_lock<std::recursive_mutex> lock(mutex_);
  if (!host_) {
    lock.unlock();
    done(false);
    return;
  }
  host_->KeyStoreAvailability(std::move(done));
}

void SyncInputs::Attach(data_core::SyncHost* host) {
  std::lock_guard<std::recursive_mutex> lock(mutex_);
  host_ = host;
}

void SyncInputs::Detach(data_core::SyncHost* host) {
  std::lock_guard<std::recursive_mutex> lock(mutex_);
  if (host_ == host) {
    host_ = nullptr;
  }
}

// --- The rest ---

std::unique_ptr<SyncTokenSource> WatchTokenRenewal(
    std::unique_ptr<SyncTokenSource> inner,
    std::function<void()> renewed) {
  return std::make_unique<RenewalWatch>(std::move(inner), std::move(renewed));
}

std::function<bool(std::function<void()>)> ClosurePoster(
    std::function<bool(DataCoreTask task, void* context)> post) {
  return [post = std::move(post)](std::function<void()> closure) {
    if (!post) {
      return false;
    }
    auto task = std::make_unique<ClosureTask>();
    task->run = std::move(closure);
    if (!post(&ClosureTask::Run, task.get())) {
      return false;
    }
    // The task owns itself from here (ClosureTask::Run).
    [[maybe_unused]] ClosureTask* const posted = task.release();
    return true;
  };
}

std::shared_ptr<const SyncHostConfig> MakeAccountSyncConfig(
    const AccountSyncSetup& setup) {
  if (setup.sub.empty() || !setup.session || !setup.post) {
    return nullptr;
  }
  auto config = std::make_shared<SyncHostConfig>();
  config->start_over_requests = setup.start_over_requests;
  // Mac DataCoreSyncSetup.swift:388-391.
  config->new_profile_name = [] {
    return std::string(i18n::T("sync.core.pairing.newProfileName"));
  };
  config->inputs = setup.inputs;
  // The fresh sign-in, its outcome one to one (Mac FLOW:47-55, the same four).
  if (setup.begin_fresh_sign_in && setup.cancel_fresh_sign_in) {
    config->begin_fresh_sign_in =
        [begin = setup.begin_fresh_sign_in](
            std::function<void(sync::FreshSignInResult)> done) {
          begin([done = std::move(done)](AuthSession::FreshLoginOutcome o) {
            switch (o) {
              case AuthSession::FreshLoginOutcome::kSignedIn:
                return done(sync::FreshSignInResult::kSignedIn);
              case AuthSession::FreshLoginOutcome::kCancelled:
                return done(sync::FreshSignInResult::kCancelled);
              case AuthSession::FreshLoginOutcome::kWrongAccount:
                return done(sync::FreshSignInResult::kWrongAccount);
              case AuthSession::FreshLoginOutcome::kFailed:
                return done(sync::FreshSignInResult::kFailed);
            }
            done(sync::FreshSignInResult::kFailed);
          });
        };
    config->cancel_fresh_sign_in = setup.cancel_fresh_sign_in;
  }
  const std::weak_ptr<SyncInputs> inputs = setup.inputs;
  // The account-bound token source (Mac AccountDataCore.swift: 1036-1049),
  // watched for a renewal, ONE per mount and shared by its two ports (Mac hands
  // one endpoint to both). SyncHost::Make calls make_http, then make_stream, on
  // the UI thread when the mount opens: make_http makes the mount's source and
  // make_stream takes the one made last (held weakly here, owned by the ports
  // alone).
  auto latest_tokens = std::make_shared<std::weak_ptr<SyncTokenSource>>();
  config->make_http = [latest_tokens, sub = setup.sub, session = setup.session,
                       post = setup.post, base_url = setup.base_url,
                       inputs]() -> std::unique_ptr<sync::HttpPort> {
    std::shared_ptr<SyncTokenSource> tokens = WatchTokenRenewal(
        std::make_unique<AuthSyncTokenSource>(sub, session, post),
        [post, inputs] {
          post([inputs] {
            if (std::shared_ptr<SyncInputs> live = inputs.lock()) {
              live->OnTokenRenewed();
            }
          });
        });
    *latest_tokens = tokens;
    return std::make_unique<AccountHttpPort>(std::move(tokens), base_url,
                                             SyncCurlClient());
  };
  // The stream's port, over its own curl client for the process.
  config->make_stream =
      [latest_tokens,
       base_url = setup.base_url]() -> std::unique_ptr<sync::StreamPort> {
    std::shared_ptr<SyncTokenSource> tokens = latest_tokens->lock();
    if (!tokens) {
      return nullptr;  // No http port: SyncHost::Make made none.
    }
    return std::make_unique<AccountStreamPort>(std::move(tokens), base_url,
                                               SyncStreamCurlClient());
  };
  // The vault of this account, on the UI thread when the mount opens (its
  // keyring calls refuse this thread), with the token store's scope.
  config->make_vault = [user_data_dir =
                            setup.user_data_dir](const DataCoreAccount& account)
      -> std::unique_ptr<sync::DeviceKeyVault> {
    PlatformDeviceKeyVault::Config vault;
    vault.storage_id = account.storage_id;
    vault.account_dir = account.account_dir;
    vault.lsb_release = ReadLsbRelease();
    vault.keyring.refuse_thread = std::this_thread::get_id();
    vault.keyring.user_data_scope = UserDataScope(user_data_dir);
    return std::make_unique<PlatformDeviceKeyVault>(std::move(vault));
  };
  // The cleanup's record in the account's directory and the rotation side of
  // the same vault (Mac AccountDataCore.swift:644-650: DataCoreCleanupEffects
  // over the record and the account's Keychain device keys).
  config->make_record = [](const DataCoreAccount& account)
      -> std::unique_ptr<sync::CleanupRecordStore> {
    return std::make_unique<CleanupRecordFile>(account.account_dir);
  };
  config->rotation =
      [](sync::DeviceKeyVault& vault) -> sync::DeviceKeyRotationVault* {
    return &static_cast<PlatformDeviceKeyVault&>(vault);
  };
  // The replace's record beside the cleanup's, and the delegate's duties.
  config->make_replace_record = [](const DataCoreAccount& account)
      -> std::unique_ptr<sync::ReplaceRecordStore> {
    return std::make_unique<ReplaceRecordFile>(account.account_dir);
  };
  config->replace_duties = setup.replace_duties;
  // The vault's Availability, for the pane's "Set up sync".
  config->availability = [](sync::DeviceKeyVault& vault,
                            std::function<void(bool)> done) {
    static_cast<PlatformDeviceKeyVault&>(vault).Availability(std::move(done));
  };
  return config;
}

}  // namespace phi_client
