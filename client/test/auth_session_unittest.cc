// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The Auth0 session over fakes. No test talks to Auth0 or to Phi's servers.
// The flow and its edge cases are those of Windows PhiAuth (phibrowser-win
// phi_auth.cc:495-800); the URLs and bodies are the Auth0 Authentication API's
// (authorization code flow with PKCE, refresh token, revoke).

#include "client/auth_session.h"
#include <cstddef>
#include "client/http_client.h"
#include "client/secret_store.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "client/auth_codec.h"
#include "client/auth_wiring.h"
#include "client/test/fake_auth.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

constexpr char kSecret[] = "PhiAuth";

AuthConfig TestConfig() {
  AuthConfig config;
  config.domain = "auth.example.test";
  config.client_id = "CLIENT";
  config.audience = "https://api.example.test/";
  config.bundle_id = "com.example.App";
  return config;
}

std::string IdToken(const std::string& sub, const std::string& name = "Ann") {
  return Base64UrlEncode(R"({"alg":"none"})") + "." +
         Base64UrlEncode(R"({"sub":")" + sub + R"(","name":")" + name +
                         R"(","email":"a@x.org"})") +
         ".sig";
}

std::string TokenJson(const std::string& sub,
                      const std::string& refresh,
                      const std::string& access = "AT-1") {
  return R"({"access_token":")" + access + R"(","refresh_token":")" + refresh +
         R"(","id_token":")" + IdToken(sub) + R"(","expires_in":86400})";
}

// Deterministic "random": 'a', 'b', ... so a test can predict the state.
AuthSession::RandomBytes Counting() {
  auto next = std::make_shared<char>('a');
  return [next](size_t n) {
    std::string out(n, *next);
    ++*next;
    return out;
  };
}

std::string QueryOf(const std::string& url, const std::string& key) {
  const std::string needle = key + "=";
  size_t at = url.find("?" + needle);
  if (at == std::string::npos) {
    at = url.find("&" + needle);
  }
  if (at == std::string::npos) {
    return "<absent>";
  }
  at += 1 + needle.size();
  const size_t end = url.find('&', at);
  return UrlDecode(url.substr(at, end == std::string::npos ? end : end - at));
}

class AuthSessionTest : public testing::Test {
 protected:
  AuthSession Make(TokenStorage storage = TokenStorage::kCryptohome) {
    return AuthSession(TestConfig(), &http_, &secrets_, storage, Counting());
  }
  // Runs a whole sign-in as `sub` and returns the callback URL it used.
  void SignIn(AuthSession& auth,
              const std::string& sub = "auth0|abc",
              const std::string& refresh = "RT-1") {
    const std::string url = auth.BeginSignIn();
    ASSERT_FALSE(url.empty());
    http_.Answer(FakeHttp::Ok(TokenJson(sub, refresh)));
    auth.HandleCallbackUrl(Callback(QueryOf(url, "state"), "CODE-1"));
  }
  std::string Callback(const std::string& state, const std::string& code) {
    return "com.example.App://auth.example.test/macos/com.example.App/"
           "callback?code=" +
           UrlEncode(code) + "&state=" + UrlEncode(state);
  }
  FakeHttp http_;
  FakeSecrets secrets_;
};

TEST_F(AuthSessionTest, TheAuthorizeUrlCarriesPkceAndTheRegisteredCallback) {
  AuthSession auth = Make();
  const std::string url = auth.BeginSignIn();
  EXPECT_EQ(0u, url.find("https://auth.example.test/authorize?"));
  EXPECT_EQ("code", QueryOf(url, "response_type"));
  EXPECT_EQ("CLIENT", QueryOf(url, "client_id"));
  EXPECT_EQ(
      "com.example.App://auth.example.test/macos/com.example.App/callback",
      QueryOf(url, "redirect_uri"));
  EXPECT_EQ("openid profile email offline_access", QueryOf(url, "scope"));
  EXPECT_EQ("https://api.example.test/", QueryOf(url, "audience"));
  EXPECT_EQ("S256", QueryOf(url, "code_challenge_method"));
  // The verifier is 32 bytes (the first random draw), the state 16.
  const std::string verifier = Base64UrlEncode(std::string(32, 'a'));
  EXPECT_EQ(PkceChallenge(verifier), QueryOf(url, "code_challenge"));
  EXPECT_EQ(Base64UrlEncode(std::string(16, 'b')), QueryOf(url, "state"));
  EXPECT_TRUE(auth.signing_in());
  EXPECT_FALSE(auth.signed_in());
}

TEST_F(AuthSessionTest, ASecondSignInWhileOneRunsGivesNoUrl) {
  AuthSession auth = Make();
  ASSERT_FALSE(auth.BeginSignIn().empty());
  EXPECT_EQ("", auth.BeginSignIn());
}

TEST_F(AuthSessionTest, NoRandomBytesMeansNoSignIn) {
  AuthSession auth(TestConfig(), &http_, &secrets_, TokenStorage::kCryptohome,
                   [](size_t) { return std::string(); });
  EXPECT_EQ("", auth.BeginSignIn());
  EXPECT_FALSE(auth.signing_in());
}

TEST_F(AuthSessionTest, TheCodeIsExchangedWithTheVerifier) {
  AuthSession auth = Make();
  SignIn(auth);
  ASSERT_EQ(1u, http_.requests.size());
  const HttpRequest& request = http_.requests[0];
  EXPECT_EQ("POST", request.method);
  EXPECT_EQ("https://auth.example.test/oauth/token", request.url);
  EXPECT_NE(std::string::npos,
            request.body.find("grant_type=authorization_code"));
  EXPECT_NE(std::string::npos, request.body.find("client_id=CLIENT"));
  EXPECT_NE(std::string::npos, request.body.find("code=CODE-1"));
  EXPECT_NE(std::string::npos,
            request.body.find("code_verifier=" +
                              Base64UrlEncode(std::string(32, 'a'))));
  EXPECT_NE(std::string::npos,
            request.body.find(
                "redirect_uri=com.example.App%3A%2F%2Fauth.example.test"));
  bool form = false;
  for (const auto& [name, value] : request.headers) {
    form = form || (name == "Content-Type" &&
                    value == "application/x-www-form-urlencoded");
  }
  EXPECT_TRUE(form);
}

TEST_F(AuthSessionTest, ASuccessfulExchangeSignsInAndSavesTheSession) {
  AuthSession auth = Make();
  int changes = 0;
  auth.SetOnChanged([&] { ++changes; });
  SignIn(auth);
  EXPECT_TRUE(auth.signed_in());
  EXPECT_FALSE(auth.signing_in());
  EXPECT_EQ("auth0|abc", auth.user().sub);
  EXPECT_EQ("Ann", auth.user().name);
  EXPECT_EQ("auth0|abc", auth.View().sub);
  EXPECT_GE(changes, 1);
  ASSERT_EQ(1u, secrets_.values.count(kSecret));
  EXPECT_NE(std::string::npos, secrets_.values[kSecret].find("RT-1"));
  // The access token is kept in memory only, never saved.
  EXPECT_EQ(std::string::npos, secrets_.values[kSecret].find("AT-1"));
}

TEST_F(AuthSessionTest, WithoutAKeyringTheSessionIsNotSaved) {
  AuthSession auth = Make(TokenStorage::kNone);
  SignIn(auth);
  EXPECT_TRUE(auth.signed_in());
  EXPECT_TRUE(secrets_.values.empty());
  EXPECT_EQ(0, secrets_.saves);
  // A new run starts signed out: sign in again at every start.
  AuthSession next = Make(TokenStorage::kNone);
  next.Restore();
  EXPECT_FALSE(next.signed_in());
}

TEST_F(AuthSessionTest, ARestartRestoresTheSavedSessionWithoutNetwork) {
  {
    AuthSession auth = Make();
    SignIn(auth);
  }
  http_.requests.clear();
  AuthSession again = Make();
  again.Restore();
  EXPECT_TRUE(again.signed_in());
  EXPECT_EQ("auth0|abc", again.user().sub);
  EXPECT_TRUE(http_.requests.empty());
}

TEST_F(AuthSessionTest, ACallbackFromAnotherAttemptIsIgnored) {
  AuthSession auth = Make();
  ASSERT_FALSE(auth.BeginSignIn().empty());
  EXPECT_EQ(AuthSession::CallbackResult::kStateMismatch,
            auth.HandleCallbackUrl(Callback("someone-elses-state", "CODE")));
  EXPECT_TRUE(auth.signing_in());
  EXPECT_TRUE(http_.requests.empty());
}

TEST_F(AuthSessionTest, ARedirectOfAnotherApplicationIsNotOurs) {
  AuthSession auth = Make();
  const std::string url = auth.BeginSignIn();
  const std::string state = QueryOf(url, "state");
  for (const char* other :
       {"com.other.App://auth.example.test/macos/com.example.App/callback",
        "com.example.App://evil.example.test/macos/com.example.App/callback",
        "com.example.App://auth.example.test/other/path",
        "https://auth.example.test/macos/com.example.App/callback"}) {
    EXPECT_EQ(
        AuthSession::CallbackResult::kNotOurs,
        auth.HandleCallbackUrl(std::string(other) + "?code=C&state=" + state))
        << other;
  }
  EXPECT_EQ(AuthSession::CallbackResult::kNotOurs,
            auth.HandleCallbackUrl("garbage"));
  EXPECT_TRUE(auth.signing_in());
  EXPECT_TRUE(http_.requests.empty());
}

TEST_F(AuthSessionTest, TheLogoutReturnWithNoSignInIsAcknowledged) {
  AuthSession auth = Make();
  EXPECT_EQ(AuthSession::CallbackResult::kAcknowledged,
            auth.HandleCallbackUrl(Callback("", "")));
  EXPECT_TRUE(http_.requests.empty());
}

TEST_F(AuthSessionTest, ARefusalEndsTheSignIn) {
  AuthSession auth = Make();
  const std::string state = QueryOf(auth.BeginSignIn(), "state");
  EXPECT_EQ(
      AuthSession::CallbackResult::kRefused,
      auth.HandleCallbackUrl(
          "com.example.App://auth.example.test/macos/com.example.App/callback"
          "?error=access_denied&state=" +
          UrlEncode(state)));
  EXPECT_FALSE(auth.signing_in());
  EXPECT_EQ("refused", auth.last_error());
  EXPECT_TRUE(http_.requests.empty());
}

TEST_F(AuthSessionTest, ACallbackWithNoCodeEndsTheSignInAsIncomplete) {
  AuthSession auth = Make();
  const std::string state = QueryOf(auth.BeginSignIn(), "state");
  auth.HandleCallbackUrl(
      "com.example.App://auth.example.test/macos/com.example.App/callback"
      "?state=" +
      UrlEncode(state));
  EXPECT_FALSE(auth.signing_in());
  EXPECT_EQ("incomplete", auth.last_error());
}

TEST_F(AuthSessionTest, ACodeIsExchangedOnlyOnce) {
  AuthSession auth = Make();
  const std::string state = QueryOf(auth.BeginSignIn(), "state");
  http_.hold = true;
  EXPECT_EQ(AuthSession::CallbackResult::kExchanging,
            auth.HandleCallbackUrl(Callback(state, "CODE")));
  // The same redirect again (a replay): its state was used up (Windows
  // phi_auth.cc:575-577 clears it as the code is taken).
  EXPECT_EQ(AuthSession::CallbackResult::kStateMismatch,
            auth.HandleCallbackUrl(Callback(state, "CODE")));
  EXPECT_EQ(1u, http_.requests.size());
}

TEST_F(AuthSessionTest, ARefusedExchangeEndsTheSignIn) {
  AuthSession auth = Make();
  const std::string state = QueryOf(auth.BeginSignIn(), "state");
  http_.Answer(FakeHttp::Status(403, R"({"error":"invalid_grant"})"));
  auth.HandleCallbackUrl(Callback(state, "CODE"));
  EXPECT_FALSE(auth.signed_in());
  EXPECT_FALSE(auth.signing_in());
  EXPECT_EQ("refused", auth.last_error());
  EXPECT_TRUE(secrets_.values.empty());
}

TEST_F(AuthSessionTest, AnOfflineExchangeIsIncomplete) {
  AuthSession auth = Make();
  const std::string state = QueryOf(auth.BeginSignIn(), "state");
  http_.Answer(FakeHttp::Offline());
  auth.HandleCallbackUrl(Callback(state, "CODE"));
  EXPECT_FALSE(auth.signed_in());
  EXPECT_EQ("incomplete", auth.last_error());
}

TEST_F(AuthSessionTest, AnExchangeWithoutARefreshTokenOrASubIsIncomplete) {
  {
    AuthSession auth = Make();
    const std::string state = QueryOf(auth.BeginSignIn(), "state");
    http_.Answer(FakeHttp::Ok(R"({"access_token":"AT","id_token":")" +
                              IdToken("auth0|abc") + R"("})"));
    auth.HandleCallbackUrl(Callback(state, "CODE"));
    EXPECT_FALSE(auth.signed_in());
    EXPECT_EQ("incomplete", auth.last_error());
  }
  AuthSession auth = Make();
  const std::string state = QueryOf(auth.BeginSignIn(), "state");
  http_.Answer(FakeHttp::Ok(
      R"({"access_token":"AT","refresh_token":"RT","id_token":"nope"})"));
  auth.HandleCallbackUrl(Callback(state, "CODE"));
  EXPECT_FALSE(auth.signed_in());
  EXPECT_EQ("incomplete", auth.last_error());
}

TEST_F(AuthSessionTest, ACancelledSignInIgnoresTheExchangeThatLandsLater) {
  AuthSession auth = Make();
  const std::string state = QueryOf(auth.BeginSignIn(), "state");
  http_.hold = true;
  auth.HandleCallbackUrl(Callback(state, "CODE"));
  auth.CancelSignIn();
  EXPECT_FALSE(auth.signing_in());
  EXPECT_EQ("incomplete", auth.last_error());
  http_.Release(0, FakeHttp::Ok(TokenJson("auth0|abc", "RT-1")));
  EXPECT_FALSE(auth.signed_in());
  EXPECT_TRUE(secrets_.values.empty());
}

TEST_F(AuthSessionTest, ANewSignInIgnoresTheExchangeOfTheCancelledOne) {
  AuthSession auth = Make();
  const std::string first = QueryOf(auth.BeginSignIn(), "state");
  http_.hold = true;
  auth.HandleCallbackUrl(Callback(first, "CODE"));
  auth.CancelSignIn();
  ASSERT_FALSE(auth.BeginSignIn().empty());
  http_.Release(0, FakeHttp::Ok(TokenJson("auth0|abc", "RT-1")));
  EXPECT_FALSE(auth.signed_in());
  EXPECT_TRUE(auth.signing_in());  // The second one is still waiting.
}

// --- Access token and refresh ---------------------------------------------

TEST_F(AuthSessionTest,
       TheAccessTokenFromTheExchangeIsGivenWithoutANetworkCall) {
  AuthSession auth = Make();
  SignIn(auth);
  http_.requests.clear();
  std::string got = "<unset>";
  auth.GetAccessToken([&](const std::string& token) { got = token; });
  EXPECT_EQ("AT-1", got);
  EXPECT_TRUE(http_.requests.empty());
}

TEST_F(AuthSessionTest, AfterARestartTheFirstTokenIsRefreshed) {
  {
    AuthSession auth = Make();
    SignIn(auth);
  }
  http_.requests.clear();
  AuthSession again = Make();
  again.Restore();
  http_.Answer(FakeHttp::Ok(
      R"({"access_token":"AT-2","expires_in":86400,"token_type":"Bearer"})"));
  std::string got;
  again.GetAccessToken([&](const std::string& token) { got = token; });
  EXPECT_EQ("AT-2", got);
  ASSERT_EQ(1u, http_.requests.size());
  EXPECT_NE(std::string::npos,
            http_.requests[0].body.find("grant_type=refresh_token"));
  EXPECT_NE(std::string::npos,
            http_.requests[0].body.find("refresh_token=RT-1"));
  EXPECT_NE(std::string::npos, http_.requests[0].body.find("client_id=CLIENT"));
}

TEST_F(AuthSessionTest, ARotatedRefreshTokenIsSavedBeforeItIsUsed) {
  {
    AuthSession auth = Make();
    SignIn(auth);
  }
  AuthSession again = Make();
  again.Restore();
  http_.Answer(FakeHttp::Ok(
      R"({"access_token":"AT-2","refresh_token":"RT-2","expires_in":1})"));
  again.GetAccessToken([](const std::string&) {});
  EXPECT_NE(std::string::npos, secrets_.values[kSecret].find("RT-2"));
  // The next refresh sends the new one.
  again.InvalidateAccessToken();
  http_.Answer(FakeHttp::Ok(R"({"access_token":"AT-3"})"));
  again.GetAccessToken([](const std::string&) {});
  EXPECT_NE(std::string::npos,
            http_.requests.back().body.find("refresh_token=RT-2"));
}

TEST_F(AuthSessionTest, ARotatedTokenThatCannotBeSavedKeepsTheStoredOne) {
  {
    AuthSession auth = Make();
    SignIn(auth);
  }
  AuthSession again = Make();
  again.Restore();
  secrets_.fail_saves = true;
  http_.Answer(FakeHttp::Ok(
      R"({"access_token":"AT-2","refresh_token":"RT-2","expires_in":1})"));
  again.GetAccessToken([](const std::string&) {});
  // The token on disk is still the one that works; it is the one used next.
  EXPECT_NE(std::string::npos, secrets_.values[kSecret].find("RT-1"));
  again.InvalidateAccessToken();
  http_.Answer(FakeHttp::Ok(R"({"access_token":"AT-3"})"));
  again.GetAccessToken([](const std::string&) {});
  EXPECT_NE(std::string::npos,
            http_.requests.back().body.find("refresh_token=RT-1"));
}

TEST_F(AuthSessionTest, TwoAskersShareOneRefresh) {
  {
    AuthSession auth = Make();
    SignIn(auth);
  }
  http_.requests.clear();
  AuthSession again = Make();
  again.Restore();
  http_.hold = true;
  std::vector<std::string> got;
  again.GetAccessToken([&](const std::string& token) { got.push_back(token); });
  again.GetAccessToken([&](const std::string& token) { got.push_back(token); });
  EXPECT_EQ(1u, http_.requests.size());
  http_.Release(0, FakeHttp::Ok(R"({"access_token":"AT-2"})"));
  ASSERT_EQ(2u, got.size());
  EXPECT_EQ("AT-2", got[0]);
  EXPECT_EQ("AT-2", got[1]);
}

TEST_F(AuthSessionTest, OfflineKeepsTheSessionAndGivesNoToken) {
  {
    AuthSession auth = Make();
    SignIn(auth);
  }
  AuthSession again = Make();
  again.Restore();
  http_.Answer(FakeHttp::Offline());
  std::string got = "<unset>";
  again.GetAccessToken([&](const std::string& token) { got = token; });
  EXPECT_EQ("", got);
  EXPECT_TRUE(again.signed_in());
  EXPECT_FALSE(again.reauth_required());
}

TEST_F(AuthSessionTest, AnotherTenantErrorKeepsTheSession) {
  {
    AuthSession auth = Make();
    SignIn(auth);
  }
  AuthSession again = Make();
  again.Restore();
  http_.Answer(FakeHttp::Status(429, R"({"error":"too_many_requests"})"));
  again.Validate();
  EXPECT_TRUE(again.signed_in());
  EXPECT_FALSE(again.reauth_required());
}

TEST_F(AuthSessionTest,
       InvalidGrantRequiresReauthenticationAndKeepsTheIdentity) {
  {
    AuthSession auth = Make();
    SignIn(auth);
  }
  AuthSession again = Make();
  again.Restore();
  http_.Answer(FakeHttp::Status(403, R"({"error":"invalid_grant"})"));
  std::string got = "<unset>";
  again.GetAccessToken([&](const std::string& token) { got = token; });
  EXPECT_EQ("", got);
  EXPECT_TRUE(again.reauth_required());
  EXPECT_EQ("auth0|abc", again.user().sub);  // The identity stays.
  // No token is handed out while it is required, and none is asked for.
  http_.requests.clear();
  again.GetAccessToken([&](const std::string& token) { got = token; });
  EXPECT_EQ("", got);
  EXPECT_TRUE(http_.requests.empty());
  // The state survives a restart.
  AuthSession next = Make();
  next.Restore();
  EXPECT_TRUE(next.reauth_required());
}

TEST_F(AuthSessionTest, ReauthenticationAcceptsTheSameAccountOnly) {
  {
    AuthSession auth = Make();
    SignIn(auth);
  }
  AuthSession again = Make();
  again.Restore();
  http_.Answer(FakeHttp::Status(403, R"({"error":"invalid_grant"})"));
  again.Validate();
  ASSERT_TRUE(again.reauth_required());

  // Another account is refused and the old identity stays.
  SignIn(again, "auth0|other", "RT-9");
  EXPECT_TRUE(again.reauth_required());
  EXPECT_EQ("auth0|abc", again.user().sub);
  EXPECT_EQ("wrong_account", again.last_error());
  EXPECT_NE(std::string::npos, secrets_.values[kSecret].find("auth0|abc"));

  // The same account is taken, with its new refresh token.
  SignIn(again, "auth0|abc", "RT-3");
  EXPECT_FALSE(again.reauth_required());
  EXPECT_TRUE(again.signed_in());
  EXPECT_EQ("", again.last_error());
  EXPECT_NE(std::string::npos, secrets_.values[kSecret].find("RT-3"));
}

TEST_F(AuthSessionTest, ARefreshThatLandsAfterSignOutIsDropped) {
  {
    AuthSession auth = Make();
    SignIn(auth);
  }
  AuthSession again = Make();
  again.Restore();
  http_.hold = true;
  std::string got = "<unset>";
  again.GetAccessToken([&](const std::string& token) { got = token; });
  again.SignOut();
  http_.Release(
      0, FakeHttp::Ok(R"({"access_token":"AT-2","refresh_token":"RT-2"})"));
  EXPECT_EQ("", got);
  EXPECT_FALSE(again.signed_in());
  EXPECT_TRUE(secrets_.values.empty());  // Nothing was saved back.
}

TEST_F(AuthSessionTest, ARevokedSessionThatLandsAfterSignOutDoesNotReauth) {
  {
    AuthSession auth = Make();
    SignIn(auth);
  }
  AuthSession again = Make();
  again.Restore();
  http_.hold = true;
  again.Validate();
  again.SignOut();
  http_.Release(0, FakeHttp::Status(403, R"({"error":"invalid_grant"})"));
  EXPECT_FALSE(again.reauth_required());
  EXPECT_FALSE(again.signed_in());
}

// --- Sign-out --------------------------------------------------------------

TEST_F(AuthSessionTest, SignOutRevokesTheRefreshTokenAndClearsEverything) {
  AuthSession auth = Make();
  SignIn(auth);
  http_.requests.clear();
  const std::string logout = auth.SignOut();
  EXPECT_FALSE(auth.signed_in());
  EXPECT_EQ("", auth.user().sub);
  EXPECT_TRUE(secrets_.values.empty());
  ASSERT_EQ(1u, http_.requests.size());
  EXPECT_EQ("POST", http_.requests[0].method);
  EXPECT_EQ("https://auth.example.test/oauth/revoke", http_.requests[0].url);
  EXPECT_EQ(R"({"client_id":"CLIENT","token":"RT-1"})", http_.requests[0].body);
  EXPECT_EQ(
      "https://auth.example.test/v2/logout?client_id=CLIENT&returnTo="
      "com.example.App%3A%2F%2Fauth.example.test%2Fmacos%2Fcom.example.App%2F"
      "callback",
      logout);
  std::string got = "<unset>";
  auth.GetAccessToken([&](const std::string& token) { got = token; });
  EXPECT_EQ("", got);
}

TEST_F(AuthSessionTest, ARevokeThatFailsStillSignsOut) {
  AuthSession auth = Make();
  SignIn(auth);
  http_.Answer(FakeHttp::Offline());
  auth.SignOut();
  EXPECT_FALSE(auth.signed_in());
  EXPECT_TRUE(secrets_.values.empty());
}

TEST_F(AuthSessionTest, SignOutWhenSignedOutSendsNothing) {
  AuthSession auth = Make();
  auth.SignOut();
  EXPECT_TRUE(http_.requests.empty());
}

TEST_F(AuthSessionTest, DiscardSessionDropsItLocallyAndSendsNothing) {
  AuthSession auth = Make();
  SignIn(auth);
  http_.requests.clear();
  auth.DiscardSession();
  EXPECT_FALSE(auth.signed_in());
  EXPECT_TRUE(secrets_.values.empty());
  EXPECT_TRUE(http_.requests.empty());
}

TEST_F(AuthSessionTest, SignOutCancelsASignInUnderWay) {
  AuthSession auth = Make();
  const std::string state = QueryOf(auth.BeginSignIn(), "state");
  auth.SignOut();
  EXPECT_FALSE(auth.signing_in());
  // The redirect that arrives later finds nothing waiting.
  EXPECT_EQ(AuthSession::CallbackResult::kAcknowledged,
            auth.HandleCallbackUrl(Callback(state, "CODE")));
}

// Windows phi_auth.cc:487-491: a session with no refresh token that is not in
// re-authentication has nothing to refresh with, so it is signed out.
TEST_F(AuthSessionTest, AStoredSessionWithoutARefreshTokenIsSignedOut) {
  secrets_.values[kSecret] =
      R"({"refreshToken":"","user":{"sub":"auth0|abc"},"reauthRequired":false})";
  AuthSession auth = Make();
  auth.Restore();
  EXPECT_FALSE(auth.signed_in());
  EXPECT_EQ("", auth.user().sub);
  std::string got = "<unset>";
  auth.GetAccessToken([&](const std::string& token) { got = token; });
  EXPECT_EQ("", got);
  EXPECT_TRUE(http_.requests.empty());
}

TEST_F(AuthSessionTest, AStoredSessionInReauthenticationMayHaveNoRefreshToken) {
  secrets_.values[kSecret] =
      R"({"refreshToken":"","user":{"sub":"auth0|abc"},"reauthRequired":true})";
  AuthSession auth = Make();
  auth.Restore();
  EXPECT_TRUE(auth.signed_in());
  EXPECT_TRUE(auth.reauth_required());
}

// Results that must not be ignored.
TEST_F(AuthSessionTest,
       ASessionThatCannotBeRemovedDoesNotComeBackAtTheNextStart) {
  {
    AuthSession auth = Make();
    SignIn(auth);
    secrets_.fail_removes = true;
    auth.SignOut();
    EXPECT_FALSE(auth.signed_in());
  }
  AuthSession again = Make();
  again.Restore();
  EXPECT_FALSE(again.signed_in());
}

TEST_F(AuthSessionTest, ASignInThatCouldNotBeSavedSaysSo) {
  secrets_.fail_saves = true;
  AuthSession auth = Make(TokenStorage::kCryptohome);
  SignIn(auth);
  // Signed in for this run, but it does not look as if it would survive one.
  EXPECT_TRUE(auth.signed_in());
  EXPECT_EQ("not_saved", auth.last_error());
  AuthSession next = Make();
  next.Restore();
  EXPECT_FALSE(next.signed_in());
}

TEST_F(AuthSessionTest, ASignInThatIsNotMeantToBeSavedHasNoComplaint) {
  AuthSession auth = Make(TokenStorage::kNone);
  SignIn(auth);
  EXPECT_TRUE(auth.signed_in());
  EXPECT_EQ("", auth.last_error());
}

TEST_F(AuthSessionTest, AnUnreadableSavedSessionIsSignedOut) {
  secrets_.values[kSecret] = "garbage";
  AuthSession auth = Make();
  auth.Restore();
  EXPECT_FALSE(auth.signed_in());
}

// --- The fresh sign-in of the signed-in account ----------------------------
// Mac reauthenticateInteractively (the Mac client's data-core branch,
// AuthManager.swift:1018-1066): a new interactive sign-in of the SAME account,
// whose access token carries a fresh sign-in time for the sync service's start
// over.

using Outcome = AuthSession::FreshLoginOutcome;

class FreshSignInTest : public AuthSessionTest {
 protected:
  // A signed-in session as `sub` with refresh token RT-1 and access token
  // AT-1 cached.
  void SetUp() override {
    SignIn(auth_);
    ASSERT_TRUE(auth_.signed_in());
    http_.requests.clear();
  }
  // Begins a fresh attempt that records its outcomes; returns its URL.
  std::string Begin() {
    return auth_.BeginFreshSignIn(
        [this](Outcome outcome) { outcomes_.push_back(outcome); });
  }
  // A whole fresh attempt whose exchange answers `response`.
  void RunFresh(HttpResponse response) {
    const std::string url = Begin();
    ASSERT_FALSE(url.empty());
    http_.Answer(std::move(response));
    auth_.HandleCallbackUrl(Callback(QueryOf(url, "state"), "CODE-2"));
  }
  // The token a GetAccessToken hands out now; "<waiting>" if it waits.
  std::string TokenNow() {
    std::string got = "<waiting>";
    auth_.GetAccessToken([&](const std::string& token) { got = token; });
    return got;
  }
  AuthSession auth_ = Make();
  std::vector<Outcome> outcomes_;
};

TEST_F(FreshSignInTest, FreshUrlHasPromptAndMaxAge) {
  // AUTH:1037-1041: prompt=login and max_age=0 on top of the ordinary
  // request.
  const std::string url = Begin();
  ASSERT_FALSE(url.empty());
  EXPECT_EQ(0u, url.find("https://auth.example.test/authorize?"));
  EXPECT_EQ("login", QueryOf(url, "prompt"));
  EXPECT_EQ("0", QueryOf(url, "max_age"));
  for (const char* key :
       {"response_type", "client_id", "redirect_uri", "scope", "audience",
        "code_challenge", "code_challenge_method", "state"}) {
    EXPECT_NE("<absent>", QueryOf(url, key)) << key;
  }
  EXPECT_EQ("openid profile email offline_access", QueryOf(url, "scope"));
  EXPECT_TRUE(auth_.signing_in());
  EXPECT_TRUE(auth_.signed_in());
  // The ordinary sign-in is unchanged.
  auth_.CancelSignIn();
  const std::string plain = auth_.BeginSignIn();
  EXPECT_EQ("<absent>", QueryOf(plain, "prompt"));
  EXPECT_EQ("<absent>", QueryOf(plain, "max_age"));
}

TEST_F(FreshSignInTest, OneAttemptAtATime) {
  // Choice: Linux has one sign-in at a time; a fresh one is
  // refused while the onboarding's runs and the other way round.
  ASSERT_FALSE(auth_.BeginSignIn().empty());
  EXPECT_EQ("", Begin());
  auth_.CancelSignIn();
  ASSERT_FALSE(Begin().empty());
  EXPECT_EQ("", auth_.BeginSignIn());
  EXPECT_EQ("", Begin());
  EXPECT_TRUE(outcomes_.empty());  // A refusal calls nobody back.
}

TEST_F(FreshSignInTest, RefusedWhileSignedOutOrInReauthentication) {
  // Only a signed-in account signs in afresh.
  AuthSession signed_out = Make(TokenStorage::kNone);
  EXPECT_EQ("", signed_out.BeginFreshSignIn([](Outcome) {}));
  EXPECT_FALSE(signed_out.signing_in());
  http_.Answer(FakeHttp::Status(403, R"({"error":"invalid_grant"})"));
  auth_.InvalidateAccessToken();
  auth_.Validate();
  ASSERT_TRUE(auth_.reauth_required());
  EXPECT_EQ("", Begin());
  EXPECT_FALSE(auth_.signing_in());
}

TEST_F(FreshSignInTest, SameAccountOnly) {
  const std::string saved = secrets_.values[kSecret];
  RunFresh(FakeHttp::Ok(TokenJson("auth0|other", "RT-9", "AT-9")));
  ASSERT_EQ(std::vector<Outcome>{Outcome::kWrongAccount}, outcomes_);
  // AUTH:1047-1050, :1028-1030: nothing stored, the session as it was.
  EXPECT_TRUE(auth_.signed_in());
  EXPECT_FALSE(auth_.signing_in());
  EXPECT_EQ("auth0|abc", auth_.user().sub);
  EXPECT_EQ(saved, secrets_.values[kSecret]);
  EXPECT_EQ("AT-1", TokenNow());
  EXPECT_EQ("", auth_.last_error());
}

TEST_F(FreshSignInTest, SuccessKeepsTheIdentity) {
  int changes = 0;
  auth_.SetOnChanged([&] { ++changes; });
  const SessionView before = auth_.View();
  RunFresh(FakeHttp::Ok(TokenJson("auth0|abc", "RT-2", "AT-2")));
  ASSERT_EQ(std::vector<Outcome>{Outcome::kSignedIn}, outcomes_);
  // What the client reads of an account (ClientDelegate: View() for the
  // access state, user().sub for the mount and the sync host): the same.
  EXPECT_EQ(before.signed_in, auth_.View().signed_in);
  EXPECT_EQ(before.sub, auth_.View().sub);
  EXPECT_EQ("auth0|abc", auth_.user().sub);
  EXPECT_FALSE(auth_.reauth_required());
  EXPECT_FALSE(auth_.signing_in());
  EXPECT_EQ("", auth_.last_error());
  EXPECT_GE(changes, 1);
  // The new tokens: the access token at once, the refresh token on disk and
  // in the next refresh.
  EXPECT_EQ("AT-2", TokenNow());
  EXPECT_NE(std::string::npos, secrets_.values[kSecret].find("RT-2"));
  EXPECT_EQ(std::string::npos, secrets_.values[kSecret].find("AT-2"));
  auth_.InvalidateAccessToken();
  http_.Answer(FakeHttp::Ok(R"({"access_token":"AT-3"})"));
  EXPECT_EQ("AT-3", TokenNow());
  EXPECT_NE(std::string::npos,
            http_.requests.back().body.find("refresh_token=RT-2"));
  // A restart restores the same account with the new refresh token.
  AuthSession next = Make();
  next.Restore();
  EXPECT_EQ("auth0|abc", next.user().sub);
}

TEST_F(FreshSignInTest, FailuresKeepTheSession) {
  struct Case {
    const char* name;
    std::optional<HttpResponse> exchange;  // nullopt: refused callback.
    bool fail_saves = false;
  };
  const Case cases[] = {
      {"refused callback", std::nullopt},
      {"transport failure", FakeHttp::Offline()},
      {"token error", FakeHttp::Status(403, R"({"error":"invalid_grant"})")},
      // The id token is IdToken("auth0|abc"), written out (no JSON put
      // together from strings).
      {"no refresh token",
       FakeHttp::Ok(
           R"({"access_token":"AT-9","id_token":")"
           R"(eyJhbGciOiJub25lIn0.eyJzdWIiOiJhdXRoMHxhYmMiLCJuYW1lIjoiQW5uIiwiZW1haWwiOiJhQHgub3JnIn0.sig"})")},
      {"no identity", FakeHttp::Ok(R"({"access_token":"AT-9",)"
                                   R"("refresh_token":"RT-9"})")},
      {"persist failure", FakeHttp::Ok(TokenJson("auth0|abc", "RT-9", "AT-9")),
       true},
  };
  for (const Case& c : cases) {
    SCOPED_TRACE(c.name);
    outcomes_.clear();
    secrets_.fail_saves = c.fail_saves;
    const std::string saved = secrets_.values[kSecret];
    const std::string url = Begin();
    ASSERT_FALSE(url.empty());
    if (c.exchange) {
      http_.Answer(*c.exchange);
      auth_.HandleCallbackUrl(Callback(QueryOf(url, "state"), "CODE-2"));
    } else {
      EXPECT_EQ(AuthSession::CallbackResult::kRefused,
                auth_.HandleCallbackUrl(
                    "com.example.App://auth.example.test/macos/"
                    "com.example.App/callback?error=access_denied&state=" +
                    UrlEncode(QueryOf(url, "state"))));
    }
    secrets_.fail_saves = false;
    ASSERT_EQ(std::vector<Outcome>{Outcome::kFailed}, outcomes_);
    EXPECT_TRUE(auth_.signed_in());
    EXPECT_FALSE(auth_.signing_in());
    EXPECT_FALSE(auth_.reauth_required());
    EXPECT_EQ("auth0|abc", auth_.user().sub);
    EXPECT_EQ("", auth_.last_error());
    EXPECT_EQ(saved, secrets_.values[kSecret]);
    EXPECT_EQ("AT-1", TokenNow());
  }
  // The refresh token in use is still the old one.
  auth_.InvalidateAccessToken();
  http_.Answer(FakeHttp::Ok(R"({"access_token":"AT-3"})"));
  EXPECT_EQ("AT-3", TokenNow());
  EXPECT_NE(std::string::npos,
            http_.requests.back().body.find("refresh_token=RT-1"));
}

TEST_F(FreshSignInTest, ReauthenticationThatBeganMeanwhileFails) {
  // Mac storeReauthenticatedCredentials (AuthManager.swift:2544-2547)
  // checks again when it stores: a refresh token the tenant refused while
  // the identity page showed leaves the re-authentication state as it is,
  // and the new tokens are not stored.
  http_.hold = true;
  const std::string url = Begin();
  ASSERT_FALSE(url.empty());
  auth_.InvalidateAccessToken();
  auth_.Validate();
  ASSERT_EQ(1u, http_.held.size());
  http_.Release(0, FakeHttp::Status(403, R"({"error":"invalid_grant"})"));
  ASSERT_TRUE(auth_.reauth_required());
  const std::string saved = secrets_.values[kSecret];
  auth_.HandleCallbackUrl(Callback(QueryOf(url, "state"), "CODE-2"));
  ASSERT_EQ(2u, http_.held.size());
  http_.Release(1, FakeHttp::Ok(TokenJson("auth0|abc", "RT-2", "AT-2")));
  EXPECT_EQ(std::vector<Outcome>{Outcome::kFailed}, outcomes_);
  EXPECT_TRUE(auth_.reauth_required());
  EXPECT_EQ(saved, secrets_.values[kSecret]);
  EXPECT_EQ(std::string::npos, secrets_.values[kSecret].find("RT-2"));
}

TEST_F(FreshSignInTest, CancelDropsTheLateAnswer) {
  // Mac DataCoreSyncSetup.swift:729-734, :745 (a cancelled attempt's
  // answer is dropped) and AuthManager.swift:1058-1060 (cancelled); the
  // onboarding's "incomplete" is not set (Mac: reauthenticationState is
  // never touched, AuthManager.swift:1028-1030).
  http_.hold = true;
  const std::string url = Begin();
  ASSERT_FALSE(url.empty());
  auth_.HandleCallbackUrl(Callback(QueryOf(url, "state"), "CODE-2"));
  ASSERT_EQ(1u, http_.held.size());
  auth_.CancelSignIn();
  ASSERT_EQ(std::vector<Outcome>{Outcome::kCancelled}, outcomes_);
  EXPECT_FALSE(auth_.signing_in());
  EXPECT_EQ("", auth_.last_error());  // No onboarding failure to show.
  http_.Release(0, FakeHttp::Ok(TokenJson("auth0|abc", "RT-2", "AT-2")));
  EXPECT_EQ(1u, outcomes_.size());
  http_.hold = false;
  EXPECT_EQ("AT-1", TokenNow());
  EXPECT_EQ(std::string::npos, secrets_.values[kSecret].find("RT-2"));
}

TEST_F(FreshSignInTest, SignOutWhileWaitingFails) {
  // Mac AuthManager.swift:1043-1046: an answer for an auth session that is
  // gone is a failure.
  ASSERT_FALSE(Begin().empty());
  auth_.SignOut();
  EXPECT_EQ(std::vector<Outcome>{Outcome::kFailed}, outcomes_);
  EXPECT_FALSE(auth_.signing_in());
}

TEST_F(FreshSignInTest, ARefreshInFlightDoesNotOverwriteTheFreshTokens) {
  // Mac AuthManager.swift:2557 (storing the credentials advances the auth
  // session generation). A refresh with RT-1 is under way when the fresh
  // sign-in lands: its
  // tokens must not replace the new ones, and its invalid_grant (the tenant
  // may have revoked RT-1) must not require re-authentication.
  for (const bool revoked : {false, true}) {
    SCOPED_TRACE(revoked ? "invalid_grant" : "tokens");
    AuthSession auth = Make();
    SignIn(auth);
    auth.InvalidateAccessToken();
    http_.requests.clear();
    http_.held.clear();
    http_.hold = true;
    std::vector<std::string> got;
    auth.GetAccessToken(
        [&](const std::string& token) { got.push_back(token); });
    ASSERT_EQ(1u, http_.held.size());  // The refresh with RT-1.
    std::vector<Outcome> outcomes;
    const std::string url = auth.BeginFreshSignIn(
        [&](Outcome outcome) { outcomes.push_back(outcome); });
    ASSERT_FALSE(url.empty());
    auth.HandleCallbackUrl(Callback(QueryOf(url, "state"), "CODE-2"));
    ASSERT_EQ(2u, http_.held.size());  // The exchange.
    http_.Release(1, FakeHttp::Ok(TokenJson("auth0|abc", "RT-2", "AT-2")));
    ASSERT_EQ(std::vector<Outcome>{Outcome::kSignedIn}, outcomes);
    http_.hold = false;
    http_.Answer(FakeHttp::Ok(R"({"access_token":"AT-3"})"));
    http_.Release(0, revoked
                         ? FakeHttp::Status(403, R"({"error":"invalid_grant"})")
                         : FakeHttp::Ok(R"({"access_token":"AT-OLD",)"
                                        R"("refresh_token":"RT-OLD"})"));
    EXPECT_FALSE(auth.reauth_required());
    EXPECT_TRUE(auth.signed_in());
    EXPECT_NE(std::string::npos, secrets_.values[kSecret].find("RT-2"));
    // The asker of the dropped refresh gets a token of the new session.
    ASSERT_EQ(1u, got.size());
    EXPECT_NE("", got[0]);
    EXPECT_NE("AT-OLD", got[0]);
    std::string now;
    auth.GetAccessToken([&](const std::string& token) { now = token; });
    EXPECT_NE("AT-OLD", now);
    EXPECT_NE("", now);
  }
}

TEST_F(FreshSignInTest, NothingLogged) {
  // No token in any log line (Mac logs names
  // only, docs/phi-data-core.md:726): no URL, code, state, verifier or
  // token in a log line, whatever the outcome (a save that fails logs its
  // fixed line only).
  testing::internal::CaptureStderr();
  std::vector<std::string> urls;
  const HttpResponse answers[] = {
      FakeHttp::Ok(TokenJson("auth0|other", "RT-9", "AT-9")),
      FakeHttp::Offline(),
      FakeHttp::Ok(TokenJson("auth0|abc", "RT-8", "AT-8")),
      FakeHttp::Ok(TokenJson("auth0|abc", "RT-2", "AT-2")),
  };
  for (const HttpResponse& answer : answers) {
    secrets_.fail_saves = answer.body.find("RT-8") != std::string::npos;
    urls.push_back(Begin());
    EXPECT_FALSE(urls.back().empty());
    http_.Answer(answer);
    auth_.HandleCallbackUrl(Callback(QueryOf(urls.back(), "state"), "CODE-2"));
  }
  secrets_.fail_saves = false;
  urls.push_back(Begin());
  auth_.CancelSignIn();
  const std::string log = testing::internal::GetCapturedStderr();
  ASSERT_FALSE(urls.back().empty());
  EXPECT_EQ((std::vector<Outcome>{Outcome::kWrongAccount, Outcome::kFailed,
                                  Outcome::kFailed, Outcome::kSignedIn,
                                  Outcome::kCancelled}),
            outcomes_);
  for (const std::string& url : urls) {
    for (const char* key : {"state", "code_challenge"}) {
      EXPECT_EQ(std::string::npos, log.find(QueryOf(url, key))) << key;
    }
  }
  for (const char* secret :
       {"authorize", "CODE-2", "RT-", "AT-", "auth0|", "oauth/token"}) {
    EXPECT_EQ(std::string::npos, log.find(secret)) << secret;
  }
  // The verifiers: the counting random's 32-byte draws.
  for (char c = 'a'; c <= 'z'; ++c) {
    EXPECT_EQ(std::string::npos, log.find(Base64UrlEncode(std::string(32, c))));
  }
}

// --- Configuration -----------------------------------------------------------

TEST(AuthConfigTest, TheTwoTenantsAreTheWindowsClientsOnes) {
  // phibrowser-win phi_auth.cc:44-60.
  const AuthConfig production = ProductionAuthConfig();
  EXPECT_EQ("auth.phibrowser.com", production.domain);
  EXPECT_EQ("jrFgfm2FA8DoPBzs4ysOePZKwFCcDbo4", production.client_id);
  EXPECT_EQ("https://phibrowser.us.auth0.com/api/v2/", production.audience);
  EXPECT_EQ("com.phibrowser.Mac", production.bundle_id);
#if !defined(PHI_CLIENT_RELEASE_CHANNEL)
  const AuthConfig staging = StagingAuthConfig();
  EXPECT_EQ("auth.stag.phibrowser.com", staging.domain);
  EXPECT_EQ("360ZYEcp1T2AexR9rzoUkIn0VTVWc0pv", staging.client_id);
  EXPECT_EQ("https://phibrowser-stag.us.auth0.com/api/v2/", staging.audience);
  EXPECT_EQ("com.phibrowser.canary.Mac", staging.bundle_id);
#endif
}

TEST_F(AuthSessionTest, TheAccountServiceFollowsTheTenant) {
  EXPECT_EQ("https://account.phibrowser.com",
            AuthSession(ProductionAuthConfig(), &http_, &secrets_,
                        TokenStorage::kNone, Counting())
                .AccountBaseUrl());
#if !defined(PHI_CLIENT_RELEASE_CHANNEL)
  EXPECT_EQ("https://account.stag.phibrowser.com",
            AuthSession(StagingAuthConfig(), &http_, &secrets_,
                        TokenStorage::kNone, Counting())
                .AccountBaseUrl());
#endif
}

#if !defined(PHI_CLIENT_RELEASE_CHANNEL)
// Under the test switch the
// account service is the test origin itself, never a real host. The test
// tenant's address is the only account service address the client builds
// (AccountBaseUrl; the feedback paths are appended to it).
TEST_F(AuthSessionTest, UnderTheTestSwitchTheAccountServiceIsTheTestOrigin) {
  for (const char* origin : {"http://127.0.0.1:43111", "http://localhost:80",
                             "http://[::1]:8080", "http://127.0.0.1:1"}) {
    const std::optional<AuthConfig> config = TestAuthConfig(origin);
    if (!config.has_value()) {
      FAIL() << origin;
    }
    // A domain with ".stag." would have picked staging before: the test
    // tenant keeps the staging tenant's other values.
    EXPECT_EQ(origin, AuthSession(*config, &http_, &secrets_,
                                  TokenStorage::kNone, Counting())
                          .AccountBaseUrl());
  }
}
#endif

}  // namespace
}  // namespace phi_client
