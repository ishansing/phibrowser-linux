// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/auth_session.h"
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>
#include "client/auth_json.h"
#include "client/http_client.h"
#include "client/secret_store.h"

#include <cstdio>
#include <utility>

#include "client/auth_codec.h"

namespace phi_client {

namespace {

// What a session that could not be removed is overwritten with: no user, so
// ParseStoredSession refuses it.
// The Mac WebAuth's scope: offline_access buys the refresh token (Windows
// phi_auth.cc:57).
constexpr char kScope[] = "openid profile email offline_access";
constexpr size_t kVerifierBytes = 32;
constexpr size_t kStateBytes = 16;

}  // namespace

// The two tenants of phibrowser-win phi_auth.cc:44-66: production, and
// staging under the canary bundle id (the pairing follows the tenant).
AuthConfig ProductionAuthConfig() {
  return {"auth.phibrowser.com", "jrFgfm2FA8DoPBzs4ysOePZKwFCcDbo4",
          "https://phibrowser.us.auth0.com/api/v2/", "com.phibrowser.Mac"};
}

#if !defined(PHI_CLIENT_RELEASE_CHANNEL)
AuthConfig StagingAuthConfig() {
  return {"auth.stag.phibrowser.com", "360ZYEcp1T2AexR9rzoUkIn0VTVWc0pv",
          "https://phibrowser-stag.us.auth0.com/api/v2/",
          "com.phibrowser.canary.Mac"};
}
#endif

AuthSession::AuthSession(AuthConfig config,
                         HttpClient* http,
                         SecretStore* secrets,
                         TokenStorage storage,
                         RandomBytes random)
    : config_(std::move(config)),
      http_(http),
      secrets_(secrets),
      storage_(storage),
      random_(std::move(random)) {}

std::string AuthSession::RedirectUri() const {
  return CallbackUri(config_.bundle_id, config_.domain);
}

std::string AuthSession::LogoutUrl() const {
  // The Mac's clearSession: returnTo is the callback URL, which the
  // application's logout allow-list carries for the same reason.
  return config_.scheme + "://" + config_.domain +
         "/v2/logout?client_id=" + UrlEncode(config_.client_id) +
         "&returnTo=" + UrlEncode(RedirectUri());
}

std::string AuthSession::AccountBaseUrl() const {
#if !defined(PHI_CLIENT_RELEASE_CHANNEL)
  // The loopback test tenant (auth_wiring.h TestAuthConfig, the only
  // configuration with "http") serves the account service on its own origin:
  // a test run never reaches a real host.
  if (config_.scheme == "http") {
    return config_.scheme + "://" + config_.domain;
  }
#endif
  return AccountBaseUrlForDomain(config_.domain);
}

void AuthSession::Changed() {
  if (on_changed_) {
    on_changed_();
  }
}

void AuthSession::Persist() {
  persist_failed_ = false;
  if (storage_ == TokenStorage::kNone || !secrets_) {
    return;
  }
  StoredSession session;
  session.refresh_token = refresh_token_;
  session.user = user_;
  session.reauth_required = reauth_required_;
  if (!secrets_->Save(kSessionSecretName, EncodeStoredSession(session))) {
    std::fprintf(stderr, "[PhiClient] the Auth0 session could not be saved\n");
    persist_failed_ = true;
  }
}

void AuthSession::Restore() {
  if (storage_ == TokenStorage::kNone || !secrets_) {
    return;
  }
  const std::optional<std::string> saved = secrets_->Load(kSessionSecretName);
  if (!saved) {
    return;
  }
  const std::optional<StoredSession> session = ParseStoredSession(*saved);
  if (!session) {
    std::fprintf(stderr, "[PhiClient] the saved Auth0 session is unreadable\n");
    return;
  }
  // Windows phi_auth.cc:487-491: nothing to refresh with and no
  // re-authentication under way is a signed-out state.
  if (session->refresh_token.empty() && !session->reauth_required) {
    return;
  }
  user_ = session->user;
  refresh_token_ = session->refresh_token;
  reauth_required_ = session->reauth_required;
  signed_in_ = true;
  ++generation_;
  Changed();
}

void AuthSession::Clear() {
  signed_in_ = false;
  signing_in_ = false;
  reauth_required_ = false;
  user_ = AuthUser();
  refresh_token_.clear();
  access_token_.clear();
  last_error_.clear();
  pending_verifier_.clear();
  pending_state_.clear();
  ++attempt_;
  ++generation_;
  if (secrets_ && !secrets_->Remove(kSessionSecretName)) {
    // A session that stays on disk would sign the user in again at the next
    // start. Overwrite it with a state Restore reads as signed out.
    std::fprintf(stderr,
                 "[PhiClient] the saved Auth0 session could not be removed\n");
    if (!secrets_->Save(kSessionSecretName, kSessionSignedOutMarker)) {
      std::fprintf(stderr,
                   "[PhiClient] nor could it be overwritten: the session may "
                   "come back at the next start\n");
    }
  }
  // Whoever waits for a token learns there is none.
  std::vector<std::function<void(std::string)>> waiting;
  waiting.swap(waiting_);
  for (auto& done : waiting) {
    done(std::string());
  }
  if (fresh_done_) {
    // A fresh sign-in under way ends with the session it was for.
    FinishFresh(FreshLoginOutcome::kFailed);
    return;
  }
  Changed();
}

std::string AuthSession::StartAttempt(const char* extra) {
  const std::string verifier_bytes = random_(kVerifierBytes);
  const std::string state_bytes = random_(kStateBytes);
  if (verifier_bytes.size() != kVerifierBytes ||
      state_bytes.size() != kStateBytes) {
    return std::string();
  }
  const std::string verifier = Base64UrlEncode(verifier_bytes);
  const std::string state = Base64UrlEncode(state_bytes);
  const std::string url =
      config_.scheme + "://" + config_.domain +
      "/authorize?response_type=code&client_id=" +
      UrlEncode(config_.client_id) +
      "&redirect_uri=" + UrlEncode(RedirectUri()) +
      "&scope=" + UrlEncode(kScope) +
      "&audience=" + UrlEncode(config_.audience) +
      "&code_challenge=" + PkceChallenge(verifier) +
      "&code_challenge_method=S256&state=" + UrlEncode(state) + extra;
  signing_in_ = true;
  pending_verifier_ = verifier;
  pending_state_ = state;
  ++attempt_;
  return url;
}

std::string AuthSession::BeginSignIn() {
  if (signing_in_) {
    return std::string();
  }
  const std::string url = StartAttempt("");
  if (url.empty()) {
    return url;
  }
  last_error_.clear();
  Changed();
  return url;
}

std::string AuthSession::BeginFreshSignIn(
    std::function<void(FreshLoginOutcome)> done) {
  // One sign-in at a time, and only for a signed-in account whose session
  // works: the re-authentication path owns a refused refresh token
  // (Mac refuses while automatic recovery is blocked,
  // AuthManager.swift:1034).
  if (signing_in_ || !signed_in_ || reauth_required_ || !done) {
    return std::string();
  }
  // Mac AuthManager.swift:1037-1041: always the identity page, never a
  // session the tenant remembers, so the token's sign-in time is new.
  const std::string url = StartAttempt("&prompt=login&max_age=0");
  if (url.empty()) {
    return url;
  }
  fresh_done_ = std::move(done);
  Changed();
  return url;
}

void AuthSession::FinishFresh(FreshLoginOutcome outcome) {
  signing_in_ = false;
  std::function<void(FreshLoginOutcome)> done = std::move(fresh_done_);
  fresh_done_ = nullptr;
  // The caller hears the outcome before the listeners: one of them may end
  // the session, and the outcome is of the session as it was here.
  if (done) {
    done(outcome);
  }
  Changed();
}

void AuthSession::CancelSignIn() {
  if (!signing_in_) {
    return;
  }
  signing_in_ = false;
  pending_verifier_.clear();
  pending_state_.clear();
  ++attempt_;  // An exchange already running lands on a dead attempt.
  if (fresh_done_) {
    FinishFresh(FreshLoginOutcome::kCancelled);
    return;
  }
  last_error_ = "incomplete";
  Changed();
}

AuthSession::CallbackResult AuthSession::HandleCallbackUrl(
    const std::string& url) {
  const std::optional<CallbackUrl> callback = ParseCallbackUrl(url);
  const std::optional<CallbackUrl> expected = ParseCallbackUrl(RedirectUri());
  if (!callback || !expected || callback->scheme != expected->scheme ||
      callback->host != expected->host || callback->path != expected->path) {
    return CallbackResult::kNotOurs;
  }
  if (!signing_in_) {
    // The logout page's return, or a stray replay: nothing to exchange.
    return CallbackResult::kAcknowledged;
  }
  if (callback->state != pending_state_ || pending_state_.empty()) {
    return CallbackResult::kStateMismatch;
  }
  const std::string verifier = pending_verifier_;
  pending_verifier_.clear();
  pending_state_.clear();
  if (callback->code.empty()) {
    // Refused (access_denied and friends) or malformed.
    signing_in_ = false;
    if (fresh_done_) {
      FinishFresh(FreshLoginOutcome::kFailed);
      return CallbackResult::kRefused;
    }
    last_error_ = callback->error.empty() ? "incomplete" : "refused";
    Changed();
    return CallbackResult::kRefused;
  }
  ExchangeCode(callback->code, verifier, attempt_);
  Changed();
  return CallbackResult::kExchanging;
}

void AuthSession::PostToken(const std::string& body,
                            const std::function<void(HttpResponse)>& done) {
  HttpRequest request;
  request.method = "POST";
  request.url = config_.scheme + "://" + config_.domain + "/oauth/token";
  request.headers = {{"Content-Type", "application/x-www-form-urlencoded"}};
  request.body = body;
  http_->Send(request, done);
}

void AuthSession::ExchangeCode(const std::string& code,
                               const std::string& verifier,
                               uint64_t attempt) {
  const std::string body =
      "grant_type=authorization_code&client_id=" +
      UrlEncode(config_.client_id) + "&code_verifier=" + verifier +
      "&code=" + UrlEncode(code) + "&redirect_uri=" + UrlEncode(RedirectUri());
  PostToken(body, [this, attempt](const HttpResponse& response) {
    if (attempt != attempt_) {
      return;  // Cancelled, or another sign-in began: nobody waits for it.
    }
    std::string failure = "incomplete";
    std::optional<TokenResponse> tokens;
    if (response.transport_ok) {
      tokens = ParseTokenResponse(response.body);
    }
    if (tokens && !tokens->error.empty()) {
      failure = "refused";
      tokens.reset();
    }
    std::optional<AuthUser> user;
    if (tokens && !tokens->refresh_token.empty()) {
      user = UserFromIdToken(tokens->id_token);
    }
    if (fresh_done_) {
      if (tokens && user) {
        ApplyFreshSignIn(*tokens, *user);
      } else {
        FinishFresh(FreshLoginOutcome::kFailed);
      }
      return;
    }
    if (!tokens || !user) {
      signing_in_ = false;
      last_error_ = failure;
      Changed();
      return;
    }
    ApplySignIn(*tokens, *user);
  });
}

void AuthSession::ApplySignIn(const TokenResponse& tokens,
                              const AuthUser& user) {
  signing_in_ = false;
  if (reauth_required_ && user.sub != user_.sub) {
    // Re-authentication must come back as the same account (Mac
    // AuthenticatedAccountIdentityPolicy): the other one is refused and the
    // saved session stays as it was.
    last_error_ = "wrong_account";
    Changed();
    return;
  }
  user_ = user;
  refresh_token_ = tokens.refresh_token;
  access_token_ = tokens.access_token;
  signed_in_ = true;
  reauth_required_ = false;
  last_error_.clear();
  ++generation_;
  Persist();
  if (persist_failed_) {
    // Signed in for this run, but it will not survive one: the caller can
    // tell (a sign-in whose token could not be stored must not look saved).
    last_error_ = "not_saved";
  }
  Changed();
}

void AuthSession::ApplyFreshSignIn(const TokenResponse& tokens,
                                   const AuthUser& user) {
  if (reauth_required_) {
    // The tenant refused the refresh token while the identity page showed:
    // the re-authentication path owns that state (Mac checks again when it
    // stores, AuthManager.swift:2544-2547).
    FinishFresh(FreshLoginOutcome::kFailed);
    return;
  }
  if (user.sub != user_.sub) {
    // Mac AuthManager.swift:1047-1050, :1028-1030: another account is
    // refused and the session stays as it was.
    FinishFresh(FreshLoginOutcome::kWrongAccount);
    return;
  }
  const bool previous_persist_failed = persist_failed_;
  const AuthUser previous_user = user_;
  const std::string previous_refresh = refresh_token_;
  const std::string previous_access = access_token_;
  user_ = user;
  refresh_token_ = tokens.refresh_token;
  access_token_ = tokens.access_token;
  Persist();
  if (persist_failed_) {
    // Mac AuthManager.swift:1051-1054: credentials that were not stored are
    // not used; the session on disk and in memory is the one before.
    user_ = previous_user;
    refresh_token_ = previous_refresh;
    access_token_ = previous_access;
    persist_failed_ = previous_persist_failed;
    FinishFresh(FreshLoginOutcome::kFailed);
    return;
  }
  // A refresh still under way with the replaced refresh token lands on an
  // older generation: its tokens are not written over these and its
  // invalid_grant does not require re-authentication (FinishRefresh). The
  // identity is the same, so nothing reads this as an account change.
  ++generation_;
  FinishFresh(FreshLoginOutcome::kSignedIn);
}

void AuthSession::GetAccessToken(std::function<void(std::string)> done) {
  if (!signed_in_ || reauth_required_) {
    done(std::string());
    return;
  }
  if (!access_token_.empty()) {
    done(access_token_);
    return;
  }
  waiting_.push_back(std::move(done));
  if (!refreshing_) {
    RefreshNow();
  }
}

void AuthSession::InvalidateAccessToken(const std::string& token) {
  if (!token.empty() && token == access_token_) {
    access_token_.clear();
  }
}

void AuthSession::Validate() {
  if (!signed_in_ || reauth_required_ || refreshing_) {
    return;
  }
  RefreshNow();
}

void AuthSession::RefreshNow() {
  const std::string used = refresh_token_;
  if (used.empty()) {
    std::vector<std::function<void(std::string)>> waiting;
    waiting.swap(waiting_);
    for (auto& done : waiting) {
      done(std::string());
    }
    return;
  }
  refreshing_ = true;
  const uint64_t generation = generation_;
  const std::string body =
      "grant_type=refresh_token&client_id=" + UrlEncode(config_.client_id) +
      "&refresh_token=" + UrlEncode(used);
  PostToken(body, [this, generation, used](const HttpResponse& response) {
    FinishRefresh(response, generation, used);
  });
}

void AuthSession::FinishRefresh(const HttpResponse& response,
                                uint64_t generation,
                                const std::string& used_token) {
  refreshing_ = false;
  std::string access;
  if (generation == generation_) {
    // Offline or a tenant that is not answering sensibly keeps the cached
    // session, as the Mac's offline launch does; only the refresh token being
    // refused (invalid_grant) ends it (Windows phi_auth.cc:690-700).
    const std::optional<TokenResponse> tokens =
        response.transport_ok ? ParseTokenResponse(response.body)
                              : std::nullopt;
    if (tokens && tokens->error == "invalid_grant") {
      reauth_required_ = true;
      access_token_.clear();
      refresh_token_.clear();
      Persist();
      Changed();
    } else if (tokens && tokens->error.empty()) {
      access_token_ = tokens->access_token;
      access = access_token_;
      if (!tokens->refresh_token.empty() &&
          tokens->refresh_token != used_token) {
        // Rotation: the new token is on disk before anyone uses it, and one
        // that could not be stored is not used (Windows phi_auth.cc:728-745).
        const std::string previous = refresh_token_;
        refresh_token_ = tokens->refresh_token;
        persist_failed_ = false;
        Persist();
        if (persist_failed_) {
          refresh_token_ = previous;
        }
      }
      if (const std::optional<AuthUser> user =
              UserFromIdToken(tokens->id_token);
          user && user->sub == user_.sub && !(*user == user_)) {
        user_ = *user;
        Persist();
        Changed();
      }
    }
  }
  std::vector<std::function<void(std::string)>> waiting;
  waiting.swap(waiting_);
  if (generation != generation_ && signed_in_ && !reauth_required_ &&
      !waiting.empty()) {
    // The result was of a session that is gone, and a new one has askers.
    waiting_ = std::move(waiting);
    RefreshNow();
    return;
  }
  for (auto& done : waiting) {
    done(access);
  }
}

std::string AuthSession::SignOut() {
  const bool had_token = signed_in_ && !refresh_token_.empty();
  const std::string token = refresh_token_;
  Clear();
  if (had_token) {
    // Best effort and fire and forget: a failure leaves a token the tenant
    // expires on its own (Windows phi_auth.cc:757-775).
    HttpRequest request;
    request.method = "POST";
    request.url = config_.scheme + "://" + config_.domain + "/oauth/revoke";
    request.headers = {{"Content-Type", "application/json"}};
    request.body = EncodeRevokeBody(config_.client_id, token);
    http_->Send(request, [](const HttpResponse&) {});
  }
  return LogoutUrl();
}

void AuthSession::DiscardSession() {
  Clear();
}

}  // namespace phi_client
