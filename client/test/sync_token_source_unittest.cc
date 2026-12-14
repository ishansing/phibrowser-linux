// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The bearer token of the sync requests over a real AuthSession on a fake
// HTTP client.
// The token is read on the UI thread for every request and bound to the
// mount's account (Mac AccountDataCore.swift:1036-1049,
// DataCoreSyncBackend.swift:52-55); a 401 drops exactly the token that got
// it (Linux keeps no expiry).

#include "client/store/data_core/sync_token_source.h"

#include <cstddef>
#include <deque>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "base/json/json_writer.h"
#include "base/values.h"
#include "client/auth_codec.h"
#include "client/auth_session.h"
#include "client/secret_store.h"
#include "client/test/fake_auth.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

constexpr char kSub[] = "auth0|mount-account";

std::string Json(base::DictValue dict) {
  std::string text;
  base::JSONWriter::Write(base::Value(std::move(dict)), &text);
  return text;
}

std::string IdToken(const std::string& sub) {
  return Base64UrlEncode(Json(base::DictValue().Set("alg", "none"))) + "." +
         Base64UrlEncode(Json(base::DictValue()
                                  .Set("sub", sub)
                                  .Set("name", "Ann")
                                  .Set("email", "a@x.org"))) +
         ".sig";
}

std::string TokenJson(const std::string& sub, const std::string& access) {
  return Json(base::DictValue()
                  .Set("access_token", access)
                  .Set("refresh_token", "RT-1")
                  .Set("id_token", IdToken(sub))
                  .Set("expires_in", 86400));
}

AuthConfig TestConfig() {
  AuthConfig config;
  config.domain = "auth.example.test";
  config.client_id = "CLIENT";
  config.audience = "https://api.example.test/";
  config.bundle_id = "com.example.App";
  return config;
}

// The `state` parameter of the authorize URL `url` (a URL, not JSON).
std::string StateOf(const std::string& url) {
  const std::string needle = "&state=";
  const size_t at = url.find(needle);
  if (at == std::string::npos) {
    return "";
  }
  const size_t from = at + needle.size();
  const size_t end = url.find('&', from);
  return UrlDecode(
      url.substr(from, end == std::string::npos ? end : end - from));
}

// The UI thread of the tests: tasks wait until the test runs them; it can
// refuse them (shutting down) or drop them without running them.
class TestPoster {
 public:
  std::function<bool(std::function<void()>)> Poster() {
    return [this](std::function<void()> task) {
      if (refuse) {
        return false;
      }
      tasks.push_back(std::move(task));
      return true;
    };
  }
  void RunAll() {
    while (!tasks.empty()) {
      std::function<void()> task = std::move(tasks.front());
      tasks.pop_front();
      task();
    }
  }
  bool refuse = false;
  std::deque<std::function<void()>> tasks;
};

// What `done` got, once per call.
struct Got {
  std::vector<std::string> tokens;
  std::function<void(std::string)> Done() {
    return [this](std::string token) { tokens.push_back(std::move(token)); };
  }
};

class AuthSyncTokenSourceTest : public testing::Test {
 protected:
  AuthSyncTokenSourceTest()
      : auth_(TestConfig(),
              &http_,
              &secrets_,
              TokenStorage::kCryptohome,
              [](size_t n) { return std::string(n, 'r'); }) {}

  void SignInAs(const std::string& sub, const std::string& access) {
    const std::string url = auth_.BeginSignIn();
    ASSERT_FALSE(url.empty());
    http_.Answer(FakeHttp::Ok(TokenJson(sub, access)));
    auth_.HandleCallbackUrl(
        "com.example.App://auth.example.test/macos/com.example.App/"
        "callback?code=C&state=" +
        UrlEncode(StateOf(url)));
    ASSERT_TRUE(auth_.signed_in());
    ASSERT_EQ(sub, auth_.user().sub);
  }
  std::unique_ptr<AuthSyncTokenSource> Make() {
    return std::make_unique<AuthSyncTokenSource>(kSub, &auth_,
                                                 poster_.Poster());
  }

  FakeHttp http_;
  FakeSecrets secrets_;
  AuthSession auth_;
  TestPoster poster_;
};

TEST_F(AuthSyncTokenSourceTest, SignedOutGivesNoToken) {
  auto source = Make();
  Got got;
  source->Get(got.Done());
  poster_.RunAll();
  EXPECT_EQ(std::vector<std::string>{""}, got.tokens);
}

TEST_F(AuthSyncTokenSourceTest, TheTokenIsReadOnTheUiThread) {
  SignInAs(kSub, "AT-1");
  auto source = Make();
  Got got;
  source->Get(got.Done());
  // Nothing before the UI thread ran the task (Mac MainActor.run).
  EXPECT_TRUE(got.tokens.empty());
  ASSERT_EQ(1u, poster_.tasks.size());
  poster_.RunAll();
  EXPECT_EQ(std::vector<std::string>{"AT-1"}, got.tokens);
}

TEST_F(AuthSyncTokenSourceTest, AnotherSignedInAccountGivesNoToken) {
  SignInAs("auth0|someone-else", "AT-OTHER");
  auto source = Make();
  Got got;
  source->Get(got.Done());
  poster_.RunAll();
  EXPECT_EQ(std::vector<std::string>{""}, got.tokens);
}

TEST_F(AuthSyncTokenSourceTest, NoCachedTokenWaitsForTheRefresh) {
  SignInAs(kSub, "AT-1");
  auth_.InvalidateAccessToken();
  auto source = Make();
  Got got;
  http_.hold = true;
  const size_t before = http_.requests.size();
  source->Get(got.Done());
  poster_.RunAll();
  // The refresh went out and `done` waits for it (a Linux choice).
  ASSERT_EQ(before + 1, http_.requests.size());
  EXPECT_TRUE(got.tokens.empty());
  http_.Release(http_.held.size() - 1, FakeHttp::Ok(TokenJson(kSub, "AT-2")));
  EXPECT_EQ(std::vector<std::string>{"AT-2"}, got.tokens);
}

TEST_F(AuthSyncTokenSourceTest, AnAccountChangedDuringTheRefreshGivesNoToken) {
  // AuthSession hands a refresh's waiters to the next session's refresh
  // (auth_session.cc FinishRefresh): the token must still be the mount's
  // account's when it comes (Mac reads both at once).
  SignInAs(kSub, "AT-1");
  auth_.InvalidateAccessToken();
  auto source = Make();
  Got got;
  http_.hold = true;
  source->Get(got.Done());
  poster_.RunAll();
  const size_t refresh = http_.held.size() - 1;
  // A sign-in on top of the session replaces it without clearing it (Clear
  // answers the waiters "" by itself).
  http_.hold = false;
  SignInAs("auth0|someone-else", "AT-OTHER");
  http_.Answer(FakeHttp::Ok(TokenJson("auth0|someone-else", "AT-OTHER-2")));
  http_.Release(refresh, FakeHttp::Ok(TokenJson(kSub, "AT-OLD")));
  EXPECT_EQ(std::vector<std::string>{""}, got.tokens);
}

TEST_F(AuthSyncTokenSourceTest, ARefusedPostAnswersAtOnce) {
  SignInAs(kSub, "AT-1");
  auto source = Make();
  poster_.refuse = true;
  Got got;
  source->Get(got.Done());
  EXPECT_EQ(std::vector<std::string>{""}, got.tokens);
}

TEST_F(AuthSyncTokenSourceTest, GetFromAnotherThreadIsAnsweredOnce) {
  SignInAs(kSub, "AT-1");
  auto source = Make();
  Got got;
  std::thread other([&] { source->Get(got.Done()); });
  other.join();
  poster_.RunAll();
  EXPECT_EQ(std::vector<std::string>{"AT-1"}, got.tokens);
}

TEST_F(AuthSyncTokenSourceTest, ASourceGoneBeforeTheTaskRanAnswersEmpty) {
  SignInAs(kSub, "AT-1");
  auto source = Make();
  Got got;
  source->Get(got.Done());
  source.reset();
  // Answered once, with no token, and the task touches nothing later.
  EXPECT_EQ(std::vector<std::string>{""}, got.tokens);
  poster_.RunAll();
  EXPECT_EQ(std::vector<std::string>{""}, got.tokens);
}

TEST_F(AuthSyncTokenSourceTest, ATaskDroppedUnrunAnswersEmpty) {
  // The framework may drop a posted task at shutdown without running it
  // (phi_linux_shell_api.h rules 7 and 63).
  SignInAs(kSub, "AT-1");
  auto source = Make();
  Got got;
  source->Get(got.Done());
  poster_.tasks.clear();
  EXPECT_EQ(std::vector<std::string>{""}, got.tokens);
}

TEST_F(AuthSyncTokenSourceTest, InvalidatingAnOldTokenKeepsTheNewerOne) {
  SignInAs(kSub, "AT-1");
  auto source = Make();
  // A 401 of a request sent with AT-1 arrives after the session moved on.
  auth_.InvalidateAccessToken();
  http_.Answer(FakeHttp::Ok(TokenJson(kSub, "AT-2")));
  Got refreshed;
  auth_.GetAccessToken(refreshed.Done());
  ASSERT_EQ(std::vector<std::string>{"AT-2"}, refreshed.tokens);
  source->Invalidate("AT-1");
  poster_.RunAll();
  Got got;
  const size_t before = http_.requests.size();
  source->Get(got.Done());
  poster_.RunAll();
  EXPECT_EQ(std::vector<std::string>{"AT-2"}, got.tokens);
  EXPECT_EQ(before, http_.requests.size()) << "no refresh";
}

TEST_F(AuthSyncTokenSourceTest, InvalidatingTheCurrentTokenRefreshesNextTime) {
  SignInAs(kSub, "AT-1");
  auto source = Make();
  source->Invalidate("AT-1");
  poster_.RunAll();
  http_.Answer(FakeHttp::Ok(TokenJson(kSub, "AT-2")));
  Got got;
  const size_t before = http_.requests.size();
  source->Get(got.Done());
  poster_.RunAll();
  EXPECT_EQ(before + 1, http_.requests.size());
  EXPECT_EQ(std::vector<std::string>{"AT-2"}, got.tokens);
}

TEST(AuthSessionInvalidateTest, TheTokenOverloadClearsOnlyThatToken) {
  FakeHttp http;
  FakeSecrets secrets;
  AuthSession auth(TestConfig(), &http, &secrets, TokenStorage::kCryptohome,
                   [](size_t n) { return std::string(n, 'r'); });
  const std::string url = auth.BeginSignIn();
  http.Answer(FakeHttp::Ok(TokenJson(kSub, "AT-1")));
  auth.HandleCallbackUrl(
      "com.example.App://auth.example.test/macos/com.example.App/"
      "callback?code=C&state=" +
      UrlEncode(StateOf(url)));
  ASSERT_TRUE(auth.signed_in());
  auth.InvalidateAccessToken("AT-0");
  auth.InvalidateAccessToken("");
  Got kept;
  auth.GetAccessToken(kept.Done());
  EXPECT_EQ(std::vector<std::string>{"AT-1"}, kept.tokens);
  auth.InvalidateAccessToken("AT-1");
  http.Answer(FakeHttp::Ok(TokenJson(kSub, "AT-2")));
  Got fresh;
  auth.GetAccessToken(fresh.Done());
  EXPECT_EQ(std::vector<std::string>{"AT-2"}, fresh.tokens);
}

}  // namespace
}  // namespace phi_client
