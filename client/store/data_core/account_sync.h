// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_STORE_DATA_CORE_ACCOUNT_SYNC_H_
#define CLIENT_STORE_DATA_CORE_ACCOUNT_SYNC_H_

#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "client/auth_session.h"
#include "client/store/data_core_host.h"
#include "client/store/sync_pane_source.h"
#include "client/store/sync_setup_source.h"

// The sync of a signed-in account's store in the browser: what the delegate
// hands the store code, standard types only (data_core_host.h's rule), so that
// the delegate never sees the kernel's headers.

namespace phi_client {

class AuthSession;
class SyncTokenSource;

namespace data_core {
class SyncHost;
}

// The client's inputs to the sync of ONE mount (the one made from the
// configuration that carries this object): the mount's sync host attaches
// itself when it is made and detaches at its end, after which every call
// does nothing. UI thread (RetryHeldKeys: any thread).
class SyncInputs : public std::enable_shared_from_this<SyncInputs> {
 public:
  SyncInputs() = default;
  SyncInputs(const SyncInputs&) = delete;
  SyncInputs& operator=(const SyncInputs&) = delete;
  ~SyncInputs() = default;

  // The account signed in again while its mount lives (the core's author: after
  // a sign-in always UnlockSync).
  void OnSignInCompleted();
  // The platform handed out a token newer than the one the service refused (one
  // unlock per refusal, the model's rule).
  void OnTokenRenewed();
  // The first Phi window's activation after none was active (Mac
  // AccountDataCore.swift:239-243).
  void OnForeground();
  // A Phi window's activation: the held device-key reads are asked again.
  void RetryHeldKeys();

  // The Sync pane: the work of a pane that opens now on this mount, null before
  // the mount is ready, after its end and without a host. |post| is
  // ClosurePoster(DataCoreHost::post_from_any_thread): the key store's answer
  // comes back through it. UI thread; the object must be held by a shared_ptr.
  std::unique_ptr<SyncPaneSource> OpenPane(
      std::function<bool(std::function<void()>)> post);
  // A new setup of sync on this mount, not started; null before the mount is
  // ready, after its end and without a host.
  std::unique_ptr<SyncSetupSource> OpenSetup();
  // The cleanup of this device and "Try again" (SyncHost::RunCleanup,
  // RetryPendingCleanup); nothing without a host.
  void RunCleanup(SyncCleanupAction action);
  void RetryPendingCleanup();
  // Sync Now (the model acts only while ready).
  void SyncNow();
  // Whether the device key's store can be used now: |done| once, on the
  // vault's thread, or at once with false without a host.
  void KeyStoreAvailability(std::function<void(bool usable)> done);

 private:
  friend class data_core::SyncHost;
  void Attach(data_core::SyncHost* host);
  void Detach(data_core::SyncHost* host);

  // Recursive: a call into the host under it may end the host.
  std::recursive_mutex mutex_;
  data_core::SyncHost* host_ = nullptr;
};

// Hands |inner|'s tokens on and tells |renewed| (on the thread the token is
// answered on) once when, after an Invalidate, a non-empty token other than the
// refused one is handed out. A decorator, so that the token source is not
// changed.
std::unique_ptr<SyncTokenSource> WatchTokenRenewal(
    std::unique_ptr<SyncTokenSource> inner,
    std::function<void()> renewed);

// A poster of closures over DataCoreHost::post_from_any_thread: the closure
// runs on the UI thread from a later task; false (and the closure is
// destroyed) when the post is refused. A task the framework drops without
// running leaks its closure (there is no destroy hook, rule 63).
std::function<bool(std::function<void()>)> ClosurePoster(
    std::function<bool(DataCoreTask task, void* context)> post);

// What the configuration of one account's mount is made of.
struct AccountSyncSetup {
  // The account's id: the session's `sub`, the store's storage id.
  std::string sub;
  // The browser's user data directory, as the token store's keyring scope is
  // made from it (AuthWiring::Start).
  std::string user_data_dir;
  // The sync host (SyncPlan::base_url) and OpenRequest.start_over_requests.
  std::string base_url;
  bool start_over_requests = false;
  // Outlives every mount (the process's session).
  AuthSession* session = nullptr;
  // ClosurePoster(DataCoreHost::post_from_any_thread).
  std::function<bool(std::function<void()>)> post;
  // The delegate's handle on the mount's sync.
  std::shared_ptr<SyncInputs> inputs;
  // The host duties of "Use your account's data"
  // (SyncHostConfig::replace_duties); unset: no replace is offered (the record
  // still resumes one at the mount).
  std::function<std::optional<std::string>(
      const std::vector<std::string>& removed_profiles)>
      replace_duties;
  // The user's fresh sign-in before a request to start sync over
  // (SyncHostConfig::begin_fresh_sign_in): `begin` hands the session's outcome
  // to `done` exactly once, later or from inside; `cancel` ends a running one.
  // Unset: no setup offers starting over.
  std::function<void(std::function<void(AuthSession::FreshLoginOutcome)> done)>
      begin_fresh_sign_in;
  std::function<void()> cancel_fresh_sign_in;
};

// The sync configuration of a signed-in account's mount: the
// PlatformDeviceKeyVault for that account, a SyncHttpPort over one process-wide
// CurlHttpClient (SyncHttpOptions), a SyncStreamPort over another
// (SyncStreamOptions), and one account-bound token source behind
// WatchTokenRenewal that the mount's two ports share. Null when
// |setup| lacks the session, the poster or the account.
std::shared_ptr<const SyncHostConfig> MakeAccountSyncConfig(
    const AccountSyncSetup& setup);

}  // namespace phi_client

#endif  // CLIENT_STORE_DATA_CORE_ACCOUNT_SYNC_H_
