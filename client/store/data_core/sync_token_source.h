// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_STORE_DATA_CORE_SYNC_TOKEN_SOURCE_H_
#define CLIENT_STORE_DATA_CORE_SYNC_TOKEN_SOURCE_H_

#include <functional>
#include <memory>
#include <string>

namespace phi_client {

// The bearer token of the sync requests, shared by the HTTP port and the
// invalidation stream. Mac asks for the token per request and binds it to the
// mount's account (phibrowser-mac
// Sources/DataCore/AccountDataCore.swift:1036-1049,
// DataCoreSyncBackend.swift:52-55). The token never reaches a log line.
class SyncTokenSource {
 public:
  virtual ~SyncTokenSource() = default;
  // Any thread. `done` gets the bearer token of the mount's account, or ""
  // when there is none to send (signed out, another account signed in,
  // re-authentication required, the refresh failed, shutting down). `done`
  // runs once, on any thread, possibly inside Get.
  virtual void Get(std::function<void(std::string)> done) = 0;
  // Any thread. The service answered 401 to a request sent with `token`:
  // the cached token is dropped if it is still `token`.
  virtual void Invalidate(std::string token) = 0;
};

class AuthSession;

// The SyncTokenSource of a signed-in account's mount, over the account session.
// Get reads the token on the UI thread for every request, as Mac does
// (AccountDataCore.swift:1041-1049): "" unless the session is signed in as
// `sub` (Mac DataCoreSyncBackend.swift:52-55, boundToken), and when the session
// holds no token it waits for the session's refresh
// (AuthSession::GetAccessToken) where Mac answers nil and renews. Invalidate
// drops the session's token only while it is still the one that got the 401
// (AuthSession::InvalidateAccessToken(token); Linux keeps no expiry, so a 401
// is how an expired token goes).
//
// Threads: Get and Invalidate from any thread, the destructor too. `post` runs
// a task on the UI thread from a later task, from any thread, and answers false
// when the UI thread takes no more tasks (the product binds
// DataCoreHost::post_from_any_thread). `done` runs once: on the UI thread, or
// inside Get when the post was refused. A Get whose task has not run yet is
// answered "" when the source is destroyed and when the task is destroyed
// without running (the framework may drop posted tasks at shutdown,
// phi_linux_shell_api.h rules 7 and 63); the task then touches nothing. Such a
// `done` runs on the thread that destroys the source or the task, so neither is
// destroyed under a lock that `done` takes. A Get whose task has run and waits
// for the session's refresh is answered by the session, on the UI thread, also
// after the source is gone. Invalidate posts too; when the post is refused, the
// token stays (the next 401 tries again). `session` outlives the source and
// every task it posted.
class AuthSyncTokenSource : public SyncTokenSource {
 public:
  using Post = std::function<bool(std::function<void()>)>;
  AuthSyncTokenSource(std::string sub, AuthSession* session, Post post);
  ~AuthSyncTokenSource() override;
  AuthSyncTokenSource(const AuthSyncTokenSource&) = delete;
  AuthSyncTokenSource& operator=(const AuthSyncTokenSource&) = delete;

  void Get(std::function<void(std::string)> done) override;
  void Invalidate(std::string token) override;

  struct State;  // Shared with the posted tasks.

 private:
  std::shared_ptr<State> state_;
  Post post_;
};

}  // namespace phi_client

#endif  // CLIENT_STORE_DATA_CORE_SYNC_TOKEN_SOURCE_H_
