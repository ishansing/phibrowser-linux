// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The onboarding name step's save at the account service (Mac
// SetNameViewController.swift:144-212, APIClient.swift:136-176): the save
// over a fake HTTP client and a fake account.

#include "client/nickname_save.h"

#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "client/auth_json.h"
#include "client/http_client.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

constexpr char kSub[] = "auth0|ann";
constexpr char kBase[] = "http://127.0.0.1:9/svc";

// Requests are held until the test answers them.
class FakeHttp : public HttpClient {
 public:
  struct Held {
    HttpRequest request;
    std::function<void(HttpResponse)> done;
  };
  void Send(const HttpRequest& request,
            std::function<void(HttpResponse)> done) override {
    held.push_back({request, std::move(done)});
  }
  void Reply(size_t index, const HttpResponse& response) {
    ASSERT_LT(index, held.size());
    auto done = std::move(held[index].done);
    ASSERT_TRUE(done) << "answered twice";
    done(response);
  }
  static HttpResponse Ok(const std::string& body) {
    HttpResponse r;
    r.transport_ok = true;
    r.status = 200;
    r.body = body;
    r.content_type = "application/json";
    return r;
  }
  static HttpResponse Status(int status) {
    HttpResponse r;
    r.transport_ok = true;
    r.status = status;
    r.body = "{}";
    return r;
  }
  static HttpResponse NoAnswer() { return HttpResponse(); }
  std::vector<Held> held;
};

// Gives the tokens in order, the last one again and again; "" is none.
class FakePort : public NicknameSavePort {
 public:
  void GetAccessToken(std::function<void(std::string)> done) override {
    ++asked;
    const std::string token = tokens.empty() ? std::string() : tokens.front();
    if (tokens.size() > 1) {
      tokens.erase(tokens.begin());
    }
    done(token);
  }
  void DropAccessToken() override { ++dropped; }
  std::string AccountBaseUrl() const override { return kBase; }
  void KeepProfile(const AccountProfile& profile) override {
    kept.push_back(profile);
  }
  void Log(const std::string& line) override { logs.push_back(line); }

  std::vector<std::string> tokens = {"T1"};
  int asked = 0;
  int dropped = 0;
  std::vector<AccountProfile> kept;
  std::vector<std::string> logs;
};

std::string Header(const HttpRequest& request, const std::string& name) {
  for (const auto& [key, value] : request.headers) {
    if (key == name) {
      return value;
    }
  }
  return std::string();
}

// Mac's Response<Profile> (Models/Response.swift:6-10, Profile.swift:6-14).
std::string ProfileAnswer(int code,
                          const std::string& sub,
                          const std::string& name) {
  return R"({"code":)" + std::to_string(code) +
         R"(,"message":"ok","data":{"id":1,"auth0_id":")" + sub +
         R"(","email":"ann@x.test","name":")" + name +
         R"(","picture":"p","last_login":"l","created_at":"c"}})";
}

AuthUser Ann(const std::string& name) {
  AuthUser user;
  user.sub = kSub;
  user.name = name;
  user.email = "ann@x.test";
  return user;
}

class NicknameSaveTest : public ::testing::Test {
 protected:
  // Submits `name`; the outcome lands in outcome_ (nullopt while none).
  bool Submit(const std::string& name) {
    return save_.Submit(name, [this](bool go_on) {
      ++outcomes_;
      outcome_ = go_on;
    });
  }

  FakeHttp http_;
  FakePort port_;
  NicknameSave save_{port_, http_};
  std::optional<bool> outcome_;
  int outcomes_ = 0;
};

// Mac :154-158: the account's own name is not sent.
TEST_F(NicknameSaveTest, AnUnchangedNameIsNotSentAndGoesOn) {
  save_.SetAccount(Ann("Ann"));
  EXPECT_TRUE(Submit("Ann"));
  EXPECT_EQ(std::optional<bool>(true), outcome_);
  EXPECT_TRUE(http_.held.empty());
  EXPECT_EQ(0, port_.asked);
  EXPECT_FALSE(save_.busy());
}

// Mac APIClient.swift:149-163, Profile.swift:16-18; :94-109 (Next is off
// while the save runs).
TEST_F(NicknameSaveTest, AChangedNameIsSentOnceWithTheSessionsToken) {
  save_.SetAccount(Ann("Ann"));
  EXPECT_TRUE(Submit("Bea"));
  ASSERT_EQ(1u, http_.held.size());
  const HttpRequest& put = http_.held[0].request;
  EXPECT_EQ("PUT", put.method);
  EXPECT_EQ(std::string(kBase) + "/api/auth/profile", put.url);
  EXPECT_EQ("Bearer T1", Header(put, "Authorization"));
  EXPECT_EQ("application/json", Header(put, "Content-Type"));
  EXPECT_EQ(R"({"name":"Bea"})", put.body);
  EXPECT_TRUE(save_.busy());
  EXPECT_EQ(std::nullopt, outcome_);
  // A second press while it runs sends nothing.
  EXPECT_FALSE(Submit("Bea"));
  EXPECT_FALSE(Submit("Cy"));
  EXPECT_EQ(1u, http_.held.size());
  EXPECT_EQ(0, outcomes_);
}

// No account (a guest) sends nothing and goes on.
TEST_F(NicknameSaveTest, NoAccountSendsNothingAndGoesOn) {
  EXPECT_TRUE(Submit("Bea"));
  EXPECT_EQ(std::optional<bool>(true), outcome_);
  EXPECT_TRUE(http_.held.empty());
  EXPECT_EQ(0, port_.asked);
  save_.SetAccount(AuthUser());
  outcome_.reset();
  EXPECT_TRUE(Submit("Bea"));
  EXPECT_EQ(std::optional<bool>(true), outcome_);
  EXPECT_TRUE(http_.held.empty());
}

// Mac :175-195: code 0 and the account's own profile: it is kept, the
// credentials renewed (AuthManager.swift:1774-1789), then the step goes on;
// the saved name is the account's name from then on (:40-43).
TEST_F(NicknameSaveTest, ASuccessKeepsTheProfileRenewsAndGoesOn) {
  port_.tokens = {"T1", "T2"};
  save_.SetAccount(Ann("Ann"));
  ASSERT_TRUE(Submit("Bea"));
  ASSERT_EQ(1, port_.asked);
  http_.Reply(0, FakeHttp::Ok(ProfileAnswer(0, kSub, "Bea")));
  ASSERT_EQ(1u, port_.kept.size());
  EXPECT_EQ(kSub, port_.kept[0].auth0_id);
  EXPECT_EQ("Bea", port_.kept[0].name);
  EXPECT_EQ("ann@x.test", port_.kept[0].email);
  // The renewal: the cached token dropped and a new one asked for.
  EXPECT_EQ(1, port_.dropped);
  EXPECT_EQ(2, port_.asked);
  EXPECT_EQ(std::optional<bool>(true), outcome_);
  EXPECT_FALSE(save_.busy());
  EXPECT_TRUE(port_.logs.empty());
  // Bea is now the account's name: not sent again.
  outcome_.reset();
  EXPECT_TRUE(Submit("Bea"));
  EXPECT_EQ(std::optional<bool>(true), outcome_);
  EXPECT_EQ(1u, http_.held.size());
}

// Mac :184-188: a renewal that gives nothing is only logged.
TEST_F(NicknameSaveTest, ARenewalThatGivesNoTokenIsOnlyLogged) {
  port_.tokens = {"T1", ""};
  save_.SetAccount(Ann("Ann"));
  ASSERT_TRUE(Submit("Bea"));
  http_.Reply(0, FakeHttp::Ok(ProfileAnswer(0, kSub, "Bea")));
  EXPECT_EQ(1u, port_.kept.size());
  EXPECT_EQ(std::optional<bool>(true), outcome_);
  EXPECT_EQ(std::vector<std::string>{"nickname save: credentials not renewed"},
            port_.logs);
}

// Mac :175-195: an answer that decodes is no failure even when its code is
// not 0 or its profile is another account's: nothing is kept or renewed and
// the step goes on.
TEST_F(NicknameSaveTest, AnAnswerWithAnotherCodeOrAccountGoesOnUnkept) {
  for (const std::string& body :
       {ProfileAnswer(7, kSub, "Bea"), ProfileAnswer(0, "auth0|bob", "Bea")}) {
    NicknameSave save(port_, http_);
    save.SetAccount(Ann("Ann"));
    std::optional<bool> outcome;
    ASSERT_TRUE(save.Submit("Bea", [&](bool go_on) { outcome = go_on; }));
    http_.Reply(http_.held.size() - 1, FakeHttp::Ok(body));
    EXPECT_EQ(std::optional<bool>(true), outcome) << body;
    EXPECT_FALSE(save.busy());
  }
  EXPECT_TRUE(port_.kept.empty());
  EXPECT_EQ(0, port_.dropped);
  EXPECT_EQ(2, port_.asked) << "one token per save, no renewal";
}

// Mac :196-210 and APIClient.swift:167-175, :196-200: what throws keeps a
// name the user chose on the page; the press can be made again.
TEST_F(NicknameSaveTest, EachFailureKeepsAChosenNameOnThePage) {
  const std::vector<std::pair<HttpResponse, std::string>> failures = {
      {FakeHttp::NoAnswer(), "nickname save: no answer"},
      {FakeHttp::Status(500), "nickname save: HTTP 500"},
      {FakeHttp::Status(403), "nickname save: HTTP 403"},
      {FakeHttp::Ok("<html>"), "nickname save: unreadable answer"},
      {FakeHttp::Ok(R"({"code":7,"message":"no","data":null})"),
       "nickname save: unreadable answer"},
      {FakeHttp::Ok(R"({"code":0,"data":{"auth0_id":"auth0|ann"}})"),
       "nickname save: unreadable answer"},
  };
  save_.SetAccount(Ann("Ann"));
  for (size_t i = 0; i < failures.size(); ++i) {
    outcome_.reset();
    ASSERT_TRUE(Submit("Bea"));
    ASSERT_EQ(i + 1, http_.held.size());
    http_.Reply(i, failures[i].first);
    EXPECT_EQ(std::optional<bool>(false), outcome_) << failures[i].second;
    EXPECT_FALSE(save_.busy());
    ASSERT_EQ(i + 1, port_.logs.size());
    EXPECT_EQ(failures[i].second, port_.logs.back());
  }
  EXPECT_TRUE(port_.kept.empty());
  EXPECT_EQ(0, port_.dropped);
}

TEST_F(NicknameSaveTest, NoTokenSendsNothingAndKeepsTheNameOnThePage) {
  port_.tokens = {""};
  save_.SetAccount(Ann("Ann"));
  ASSERT_TRUE(Submit("Bea"));
  EXPECT_TRUE(http_.held.empty());
  EXPECT_EQ(std::optional<bool>(false), outcome_);
  EXPECT_EQ(
      std::vector<std::string>{"nickname save: not sent, no access token"},
      port_.logs);
}

// Mac :199-204: the prefilled local part of the email was not chosen by the
// user, so its failing does not block the step; the full address it came
// from is the account's name (:154: sent, it differs).
TEST_F(NicknameSaveTest, AFailureOfThePrefilledLocalPartGoesOn) {
  save_.SetAccount(Ann("ann@x.test"));
  ASSERT_TRUE(Submit("ann"));
  ASSERT_EQ(1u, http_.held.size());
  http_.Reply(0, FakeHttp::Status(500));
  EXPECT_EQ(std::optional<bool>(true), outcome_);
  EXPECT_EQ((std::vector<std::string>{
                "nickname save: HTTP 500",
                "nickname save: going on with the prefilled name"}),
            port_.logs);
  // Another name of the same account is still held on a failure.
  outcome_.reset();
  ASSERT_TRUE(Submit("Bea"));
  http_.Reply(1, FakeHttp::Status(500));
  EXPECT_EQ(std::optional<bool>(false), outcome_);
}

// A plain name gives no prefilled local part: its own failure holds it.
TEST_F(NicknameSaveTest, ANameThatIsNoEmailHasNoPrefilledExemption) {
  save_.SetAccount(Ann("Ann Lee"));
  ASSERT_TRUE(Submit("Ann"));
  http_.Reply(0, FakeHttp::Status(500));
  EXPECT_EQ(std::optional<bool>(false), outcome_);
}

// A 401 drops the cached token as the avatar does; Mac then
// fails (APIClient.swift:171-173 throws for every status, no second try).
TEST_F(NicknameSaveTest, A401DropsTheTokenAndFailsWithoutASecondTry) {
  port_.tokens = {"T1", "T2"};
  save_.SetAccount(Ann("Ann"));
  ASSERT_TRUE(Submit("Bea"));
  http_.Reply(0, FakeHttp::Status(401));
  EXPECT_EQ(1, port_.dropped);
  EXPECT_EQ(1, port_.asked);
  EXPECT_EQ(1u, http_.held.size());
  EXPECT_EQ(std::optional<bool>(false), outcome_);
  EXPECT_EQ(std::vector<std::string>{"nickname save: HTTP 401"}, port_.logs);
}

// No line holds the name, the address, the token or a body.
TEST_F(NicknameSaveTest, NoLogLineHoldsTheNameAddressTokenOrBody) {
  port_.tokens = {"SECRET-TOKEN"};
  save_.SetAccount(Ann("ann@x.test"));
  ASSERT_TRUE(Submit("ann"));
  http_.Reply(0, FakeHttp::Ok(R"({"leak":"BODY-TEXT"})"));
  ASSERT_TRUE(Submit("Zed Name"));
  HttpResponse refused = FakeHttp::Status(500);
  refused.body = "BODY-TEXT";
  http_.Reply(1, refused);
  ASSERT_FALSE(port_.logs.empty());
  for (const std::string& line : port_.logs) {
    for (const char* secret : {"ann", "Zed", "x.test", "127.0.0.1", "svc",
                               "SECRET", "BODY", "leak"}) {
      EXPECT_EQ(std::string::npos, line.find(secret)) << line;
    }
  }
}

// An answer that comes after the save is gone is dropped.
TEST_F(NicknameSaveTest, AnAnswerAfterTheSaveIsGoneIsDropped) {
  int outcomes = 0;
  {
    NicknameSave save(port_, http_);
    save.SetAccount(Ann("Ann"));
    ASSERT_TRUE(save.Submit("Bea", [&](bool) { ++outcomes; }));
  }
  http_.Reply(0, FakeHttp::Ok(ProfileAnswer(0, kSub, "Bea")));
  EXPECT_EQ(0, outcomes);
  EXPECT_TRUE(port_.kept.empty());
}

}  // namespace
}  // namespace phi_client
