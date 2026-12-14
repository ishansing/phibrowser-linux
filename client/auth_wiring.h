// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_AUTH_WIRING_H_
#define CLIENT_AUTH_WIRING_H_

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/auth_session.h"
#include "client/cached_secret_store.h"
#include "client/curl_http_client.h"
#include "client/secret_store.h"
#include "client/shell_ui_poster.h"
#include "client/ui_channel.h"

namespace phi_client {

// The switch that points the sign-in at a local identity server a test
// starts (a feature, never the product): `--phi-auth-test-origin=http://
// 127.0.0.1:PORT`. Only a loopback http origin with a port is taken; anything
// else leaves the real tenant, so the switch cannot send a sign-in to another
// host. Only the Canary channel has the switch (client/channel.h).

// The tenant a session at `origin` (host:port, http) uses: the production
// tenant's application, whose callback URL and ids the fake server expects.
#if !defined(PHI_CLIENT_RELEASE_CHANNEL)
std::optional<AuthConfig> TestAuthConfig(std::string_view origin_switch_value);
#endif

// The options of the product's HTTP client: the port's defaults, and its
// diagnostics (a short text, never a URL, a header or a body) written to the
// client's log as a `[PhiClient]` line.
CurlHttpOptions ProductHttpOptions();

// The tenant the channel signs in against: staging for Canary, production for
// Release (Mac AuthManager.swift:693-700, :816-823).
AuthConfig ChannelAuthConfig();
// The backend identity of a signed-in account's data core store for the
// tenant above: "staging" or "production" (Mac DataCoreImportCheckLiveInputs.
// swift:51-56).
const char* SyncBackendName();

// The test tenant `args` ask for, or nullopt: no switch, a switch that is not
// a loopback http origin (said on stderr), or a Release build.
std::optional<AuthConfig> AuthTestConfigFromArgs(
    const std::vector<std::string>& args);

// The value of `--name=value` in `args` (before any `--`), or nullopt. The
// last one wins, as for Chromium's own switches.
std::optional<std::string> SwitchValue(const std::vector<std::string>& args,
                                       std::string_view name);

// The keyring item's user data directory attribute: the first 16 bytes
// of the SHA-256 of the absolute path (no trailing slash), in hex. A hash, not
// the path: fixed length, and every keyring client may read attributes.
std::string UserDataScope(const std::string& user_data_dir);

// What the token storage is: FydeOS saves the
// refresh token in a file of the user data directory, always. Elsewhere a
// keyring holds it, behind a memory copy and a worker (AuthWiring::
// Start); this function is the part that needs no keyring: on a desktop it
// answers "none". `cryptohome_dir` is where the file goes.
struct TokenStoreWiring {
  TokenStorage storage = TokenStorage::kNone;
  std::unique_ptr<SecretStore> store;
};
TokenStoreWiring ChooseTokenStoreForUiThread(std::string_view lsb_release,
                                             const std::string& cryptohome_dir);

// The HTTP client, the random source and the session of the account, made
// once the process has its shell host (the UI poster) and its command line.
// Lives until the process ends.
class AuthWiring {
 public:
  AuthWiring(phi_framework::PhiLinuxShellHost* host,
             const std::vector<std::string>& args);
  // Makes the session, with its token file in `user_data_dir` (known at
  // OnFrameworkReady); the same session on a second call.
  AuthSession* Start(const std::string& user_data_dir);
  AuthSession* session() { return session_.get(); }
  // The HTTP client the session uses; the feedback upload uses it too.
  // Lives as long as this object.
  HttpClient* http() { return http_.get(); }
  // Called on the UI thread after each keyring write was tried: a refused
  // save or a sign-out that left the old session (WriteOutcome).
  // Set before Start.
  void SetTokenOutcomeHandler(std::function<void(WriteOutcome)> handler) {
    outcome_ = std::move(handler);
  }
  // Waits until the writes queued for the keyring were tried (CachedSecret
  // Store::Flush): the sign-out before it says "signed out", and the end of
  // the process (phi_client_main.cc). Returns at once when there is no
  // keyring behind a memory copy.
  void FlushTokenWrites();
  // What the session is saved in, after Start, and why not when it is not.
  TokenStorage storage() const { return storage_.storage; }

 private:
  std::vector<std::string> args_;
  ShellUiPoster poster_;
  UiChannel channel_;
  std::unique_ptr<CurlHttpClient> http_;
  TokenStoreWiring storage_;
  std::function<void(WriteOutcome)> outcome_;
  CachedSecretStore* cached_ = nullptr;
  AuthConfig config_;
  std::unique_ptr<AuthSession> session_;
};

}  // namespace phi_client

#endif  // CLIENT_AUTH_WIRING_H_
