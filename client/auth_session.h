// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_AUTH_SESSION_H_
#define CLIENT_AUTH_SESSION_H_

#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "client/access_controller.h"
#include "client/auth_json.h"
#include "client/http_client.h"
#include "client/secret_store.h"

namespace phi_client {

// One Auth0 tenant and the application registered in it. The two tenants are
// the ones the Windows client carries (phibrowser-win phi_auth.cc:44-60); the
// numbers are public client ids, not secrets.
struct AuthConfig {
  std::string domain;
  std::string client_id;
  std::string audience;
  // The bundle id whose callback URL the tenant's application lists
  // (CallbackUri); Windows phi_auth.cc:64-66.
  std::string bundle_id;
  // "https" for the tenants. "http" only for the loopback test tenant a
  // feature starts (--phi-auth-test-origin, auth_wiring.h); never set
  // otherwise.
  std::string scheme = "https";
};
// The name the session is saved under, and what it is overwritten with when
// it cannot be removed (Restore reads it as signed out).
inline constexpr char kSessionSecretName[] = "PhiAuth";
inline constexpr char kSessionSignedOutMarker[] = "{\"signedOut\":true}";

AuthConfig ProductionAuthConfig();
#if !defined(PHI_CLIENT_RELEASE_CHANNEL)
// Canary only: a Release library does not contain the staging tenant.
AuthConfig StagingAuthConfig();
#endif

// The Auth0 session of the signed-in account: Authorization Code with PKCE,
// refresh, re-authentication and sign-out, the Windows PhiAuth
// (phibrowser-win phi_auth.{h,cc}) with Windows' simplifications of the
// Mac's AuthManager (lazy refresh, no shared-token Sentinel; docs/login-port.md
// section 2). Pure logic over three ports: HttpClient, SecretStore and a
// source of random bytes. UI thread only; the HttpClient calls back there.
//
// Sign-in: BeginSignIn gives the authorize URL, which the (embedded) login
// loads; the tenant redirects to the callback URL, which the framework hands
// to HandleCallbackUrl (PhiFrameworkDelegate::OnAuthCallbackUrl).
class AuthSession {
 public:
  using RandomBytes = std::function<std::string(size_t)>;
  AuthSession(AuthConfig config,
              HttpClient* http,
              SecretStore* secrets,
              TokenStorage storage,
              RandomBytes random);

  // Called after every change of what the getters say.
  void SetOnChanged(std::function<void()> on_changed) {
    on_changed_ = std::move(on_changed);
  }

  // Reads the saved session (no network). A session saved with the
  // re-authentication flag comes back in that state.
  void Restore();

  bool signed_in() const { return signed_in_; }
  bool signing_in() const { return signing_in_; }
  // The tenant refused the refresh token (invalid_grant): the identity is
  // kept, no token is handed out, and the next sign-in must be the same
  // account (Mac AuthenticatedAccountIdentityPolicy; Windows login-port.md
  // section 2).
  bool reauth_required() const { return reauth_required_; }
  const AuthUser& user() const { return user_; }
  // Why the last sign-in did not finish: "incomplete" (no code, a transport
  // failure), "refused" (the tenant said no) or "wrong_account" (re-
  // authentication with another account); empty otherwise. Windows
  // phi_auth.cc:540-545.
  const std::string& last_error() const { return last_error_; }
  SessionView View() const { return {signed_in_, user_.sub}; }

  // Starts a sign-in and returns the authorize URL; empty when one is under
  // way already or no random bytes could be had.
  std::string BeginSignIn();
  void CancelSignIn();

  // A fresh interactive sign-in of the signed-in account (Mac
  // AuthManager.reauthenticateInteractively, Mac's data-core branch
  // AuthManager.swift:1018-1066): the sync service's start over asks for an
  // access token whose sign-in time is new. Not the re-authentication path:
  // the outcome goes to `done` only, last_error() and reauth_required() stay
  // as they were, and the session is touched only on kSignedIn.
  enum class FreshLoginOutcome {
    kSignedIn,      // The same account; its new tokens are stored and used.
    kCancelled,     // CancelSignIn while it ran.
    kWrongAccount,  // Another account signed in: nothing stored.
    // Refused, incomplete, not saved, or the session signed out or entered
    // re-authentication meanwhile.
    kFailed,
  };
  // Starts it and returns the authorize URL (BeginSignIn's, with
  // prompt=login and max_age=0, AuthManager.swift:1037-1041). Empty, and
  // `done` never called, while any sign-in runs, while signed out or in
  // re-authentication, or without random bytes. Otherwise `done` is called
  // exactly once, from HandleCallbackUrl's exchange, CancelSignIn, SignOut
  // or DiscardSession; a late answer of an ended attempt is dropped.
  std::string BeginFreshSignIn(std::function<void(FreshLoginOutcome)> done);

  enum class CallbackResult {
    kNotOurs,        // Not this application's redirect: left alone.
    kAcknowledged,   // Ours, but no sign-in is waiting (a logout return).
    kStateMismatch,  // Ours, from another attempt: ignored.
    kRefused,        // The tenant sent an error or no code: sign-in ended.
    kExchanging,     // The code is being exchanged.
  };
  CallbackResult HandleCallbackUrl(const std::string& url);

  // An access token for the account service, refreshing when none is held.
  // `done` gets "" when there is none to give (signed out, re-authentication
  // required, offline, the tenant refused). Always called, never before this
  // returns when a token is cached.
  void GetAccessToken(std::function<void(std::string)> done);
  // The account service said 401: the cached token is dropped.
  void InvalidateAccessToken() { access_token_.clear(); }
  // The sync service said 401 to a request sent with `token`: the cached
  // token is dropped only while it is still `token`, so a late 401 of an
  // older token keeps a newer one.
  void InvalidateAccessToken(const std::string& token);
  // Checks the saved session with the tenant (the Mac's refreshAuthStatus at
  // launch): a revoked session enters re-authentication.
  void Validate();

  // Signs out: the refresh token is revoked best effort, the saved session
  // and the identity go. Returns the tenant's logout URL (Windows
  // PhiAuth::LogoutUrl), for a page that wants to clear the tenant's own
  // cookie.
  std::string SignOut();
  // Drops the session without telling the tenant: a guest choice never
  // revives an unfinished session (Windows PhiAuth::DiscardSession).
  void DiscardSession();

  std::string RedirectUri() const;
  std::string LogoutUrl() const;
  // The account service of the tenant (AccountBaseUrlForDomain); the test
  // tenant's own origin under the test switch (Canary only).
  std::string AccountBaseUrl() const;
  const AuthConfig& config() const { return config_; }

 private:
  void ExchangeCode(const std::string& code,
                    const std::string& verifier,
                    uint64_t attempt);
  void ApplySignIn(const TokenResponse& tokens, const AuthUser& user);
  // The PKCE pair, the state and the authorize URL with `extra` appended;
  // marks the attempt as running. Empty without random bytes.
  std::string StartAttempt(const char* extra);
  void ApplyFreshSignIn(const TokenResponse& tokens, const AuthUser& user);
  // Ends the fresh attempt: its caller hears `outcome` once.
  void FinishFresh(FreshLoginOutcome outcome);
  void RefreshNow();
  void FinishRefresh(const HttpResponse& response,
                     uint64_t generation,
                     const std::string& used_token);
  void Persist();
  void Clear();
  void Changed();
  void PostToken(const std::string& body,
                 const std::function<void(HttpResponse)>& done);

  AuthConfig config_;
  HttpClient* http_;
  SecretStore* secrets_;
  TokenStorage storage_;
  RandomBytes random_;
  std::function<void()> on_changed_;

  bool signed_in_ = false;
  bool signing_in_ = false;
  bool reauth_required_ = false;
  AuthUser user_;
  std::string refresh_token_;
  std::string access_token_;
  std::string last_error_;
  std::string pending_verifier_;
  std::string pending_state_;
  // Bumped by every start and end of a sign-in: a result of an earlier one
  // lands on a dead attempt (Windows attempt_).
  uint64_t attempt_ = 0;
  // Bumped when the session is replaced or cleared: a refresh result of an
  // earlier session is dropped (Windows generation_).
  uint64_t generation_ = 0;
  bool refreshing_ = false;
  // The last Persist did not reach the store.
  bool persist_failed_ = false;
  std::vector<std::function<void(std::string)>> waiting_;
  // Set while the attempt under way is a fresh sign-in (BeginFreshSignIn):
  // its caller. Empty for the onboarding's sign-in.
  std::function<void(FreshLoginOutcome)> fresh_done_;
};

}  // namespace phi_client

#endif  // CLIENT_AUTH_SESSION_H_
