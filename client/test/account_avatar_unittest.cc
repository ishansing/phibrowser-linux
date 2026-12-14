// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The avatar button's picture (Mac Account.swift:
// 277-493): the avatar over a fake HTTP port and a fake account, with the
// kept files in a real temporary directory.

#include "client/account_avatar.h"

#include <stdlib.h>

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "client/auth_json.h"
#include "client/feedback_job.h"
#include "client/feedback_outbox.h"
#include "client/http_client.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

namespace fs = std::filesystem;

constexpr char kSub[] = "auth0|ann";
constexpr char kOther[] = "auth0|bob";
constexpr char kBase[] = "http://127.0.0.1:9/svc";
constexpr char kPicture[] = "http://127.0.0.1:9/pic/ann.png";
constexpr char kOldPicture[] = "http://127.0.0.1:9/pic/ann-old.png";

std::string Png(const std::string& tail) {
  return std::string("\x89PNG\r\n\x1a\n", 8) + tail;
}

// Requests are held until the test answers them; Answer can also be called
// before the request (the next one gets it at once).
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
  static HttpResponse Ok(const std::string& body,
                         const std::string& type = "application/json") {
    HttpResponse r;
    r.transport_ok = true;
    r.status = 200;
    r.body = body;
    r.content_type = type;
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

class FakePort : public AccountAvatarPort {
 public:
  void GetAccessToken(std::function<void(std::string)> done) override {
    ++asked;
    done(tokens.empty() ? std::string() : tokens.front());
    if (tokens.size() > 1) {
      tokens.erase(tokens.begin());
    }
  }
  void DropAccessToken() override { ++dropped; }
  std::string AccountBaseUrl() const override { return kBase; }
  void Show(const std::string& image) override { shown.push_back(image); }
  void Log(const std::string& line) override { logs.push_back(line); }

  std::vector<std::string> tokens = {"T1"};
  int asked = 0;
  int dropped = 0;
  std::vector<std::string> shown;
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

std::string ProfileAnswer(const std::string& sub, const std::string& picture) {
  return R"({"code":0,"message":"ok","data":{"id":1,"auth0_id":")" + sub +
         R"(","email":"a@x.test","name":"Ann","picture":")" + picture +
         R"(","last_login":"l","created_at":"c"}})";
}

class AccountAvatarTest : public ::testing::Test {
 protected:
  void SetUp() override {
    char pattern[] = "/tmp/phi-account-avatar-XXXXXX";
    ASSERT_NE(nullptr, mkdtemp(pattern));
    root_ = pattern;
  }
  void TearDown() override {
    avatar_.reset();
    std::error_code ignored;
    fs::remove_all(root_, ignored);
  }
  AccountAvatar& Avatar() {
    if (!avatar_) {
      avatar_ = std::make_unique<AccountAvatar>(port_, http_, root_);
    }
    return *avatar_;
  }
  std::string Dir(const std::string& sub) {
    return FeedbackAccountDir(root_, sub);
  }
  // The account's kept files, as an earlier run left them.
  void Keep(const std::string& sub,
            const std::string& owner,
            const std::string& picture,
            const std::string& image) {
    ASSERT_TRUE(MakeFeedbackDirectory(Dir(sub)));
    AccountProfile profile;
    profile.auth0_id = owner;
    profile.picture = picture;
    ASSERT_TRUE(WriteFeedbackFile(Dir(sub) + "/" + kAccountProfileFile,
                                  EncodeKeptProfile(profile, picture)));
    ASSERT_TRUE(WriteFeedbackFile(Dir(sub) + "/" + kAccountAvatarFile, image));
  }
  std::optional<std::string> Kept(const std::string& sub, const char* file) {
    return ReadFeedbackFile(Dir(sub) + "/" + file);
  }

  std::string root_;
  FakeHttp http_;
  FakePort port_;
  std::unique_ptr<AccountAvatar> avatar_;
};

TEST_F(AccountAvatarTest, TheAccountsProfileIsFetchedKeptAndItsPictureShown) {
  Avatar().SetAccount(kSub);
  // The placeholder at once (Mac PB:82-86 while no bytes of this account).
  ASSERT_EQ(std::vector<std::string>{""}, port_.shown);
  ASSERT_EQ(1u, http_.held.size());
  const HttpRequest& profile = http_.held[0].request;
  EXPECT_EQ("GET", profile.method);
  EXPECT_EQ(std::string(kBase) + "/api/auth/profile", profile.url);
  EXPECT_EQ("Bearer T1", Header(profile, "Authorization"));
  http_.Reply(0, FakeHttp::Ok(ProfileAnswer(kSub, kPicture)));

  ASSERT_EQ(2u, http_.held.size());
  const HttpRequest& picture = http_.held[1].request;
  EXPECT_EQ("GET", picture.method);
  EXPECT_EQ(kPicture, picture.url);
  // No token to the picture's host; past any cache (Mac
  // .forceRefresh, AC:483; Windows phi_account_profile.cc:124).
  EXPECT_EQ("", Header(picture, "Authorization"));
  EXPECT_EQ("no-cache", Header(picture, "Cache-Control"));
  http_.Reply(1, FakeHttp::Ok(Png("ann"), "image/png"));

  EXPECT_EQ((std::vector<std::string>{"", Png("ann")}), port_.shown);
  std::string url;
  const std::optional<std::string> kept = Kept(kSub, kAccountProfileFile);
  if (!kept.has_value()) {
    FAIL();
  }
  const auto profile_kept = ParseKeptProfile(*kept, &url);
  if (!profile_kept.has_value()) {
    FAIL();
  }
  EXPECT_EQ(kSub, profile_kept->auth0_id);
  EXPECT_EQ(kPicture, url);
  EXPECT_EQ(Png("ann"), Kept(kSub, kAccountAvatarFile));
}

TEST_F(AccountAvatarTest, AProfileOfAnotherAccountIsNotTaken) {
  Avatar().SetAccount(kSub);
  http_.Reply(0, FakeHttp::Ok(ProfileAnswer(kOther, kPicture)));
  EXPECT_EQ(1u, http_.held.size());  // No picture asked for.
  EXPECT_EQ(std::vector<std::string>{""}, port_.shown);
  EXPECT_FALSE(Kept(kSub, kAccountProfileFile).has_value());
}

TEST_F(AccountAvatarTest, AnAnswerWithAnErrorCodeIsAFailure) {
  Avatar().SetAccount(kSub);
  http_.Reply(0, FakeHttp::Ok(R"({"code":5,"message":"no","data":null})"));
  EXPECT_EQ(1u, http_.held.size());
  EXPECT_FALSE(Kept(kSub, kAccountProfileFile).has_value());
}

TEST_F(AccountAvatarTest, TheKeptPictureIsShownFirstThenTheFetchedOne) {
  Keep(kSub, kSub, kOldPicture, Png("old"));
  Avatar().SetAccount(kSub);
  // Before any answer (Mac AC:294-301: from the disk, no network).
  EXPECT_EQ((std::vector<std::string>{"", Png("old")}), port_.shown);
  http_.Reply(0, FakeHttp::Ok(ProfileAnswer(kSub, kPicture)));
  ASSERT_EQ(2u, http_.held.size());
  EXPECT_EQ(kPicture, http_.held[1].request.url);
  http_.Reply(1, FakeHttp::Ok(Png("new"), "image/png"));
  EXPECT_EQ((std::vector<std::string>{"", Png("old"), Png("new")}),
            port_.shown);
  EXPECT_EQ(Png("new"), Kept(kSub, kAccountAvatarFile));
}

TEST_F(AccountAvatarTest, AKeptProfileOfAnotherAccountIsIgnored) {
  Keep(kSub, kOther, kOldPicture, Png("old"));
  Avatar().SetAccount(kSub);
  EXPECT_EQ(std::vector<std::string>{""}, port_.shown);
  // Nor is its picture fetched when the profile fails (Mac AC:285-287).
  http_.Reply(0, FakeHttp::Status(503));
  EXPECT_EQ(1u, http_.held.size());
}

TEST_F(AccountAvatarTest, AFailedProfileFetchFetchesTheKeptProfilesPicture) {
  Keep(kSub, kSub, kOldPicture, Png("old"));
  Avatar().SetAccount(kSub);
  http_.Reply(0, FakeHttp::Status(503));
  ASSERT_EQ(2u, http_.held.size());
  EXPECT_EQ(kOldPicture, http_.held[1].request.url);
  http_.Reply(1, FakeHttp::Ok(Png("fresh"), "image/png"));
  EXPECT_EQ((std::vector<std::string>{"", Png("old"), Png("fresh")}),
            port_.shown);
  EXPECT_FALSE(port_.logs.empty());
}

TEST_F(AccountAvatarTest, NoAnswerAndNoKeptProfileLeaveThePlaceholder) {
  Avatar().SetAccount(kSub);
  http_.Reply(0, FakeHttp::NoAnswer());
  EXPECT_EQ(1u, http_.held.size());
  EXPECT_EQ(std::vector<std::string>{""}, port_.shown);
}

TEST_F(AccountAvatarTest, NoTokenIsAFailedProfileFetchWithoutARequest) {
  port_.tokens.clear();
  Keep(kSub, kSub, kOldPicture, Png("old"));
  Avatar().SetAccount(kSub);
  ASSERT_EQ(1u, http_.held.size());
  EXPECT_EQ(kOldPicture, http_.held[0].request.url);
}

TEST_F(AccountAvatarTest, A401DropsTheTokenOnceAndAsksAgain) {
  port_.tokens = {"T1", "T2"};
  Avatar().SetAccount(kSub);
  http_.Reply(0, FakeHttp::Status(401));
  EXPECT_EQ(1, port_.dropped);
  ASSERT_EQ(2u, http_.held.size());
  EXPECT_EQ("Bearer T2", Header(http_.held[1].request, "Authorization"));
  http_.Reply(1, FakeHttp::Status(401));
  // Once per fetch: the second 401 is a failure.
  EXPECT_EQ(1, port_.dropped);
  EXPECT_EQ(2u, http_.held.size());
}

TEST_F(AccountAvatarTest, AFailedPictureFetchKeepsWhatIsShown) {
  Keep(kSub, kSub, kOldPicture, Png("old"));
  Avatar().SetAccount(kSub);
  http_.Reply(0, FakeHttp::Ok(ProfileAnswer(kSub, kPicture)));
  http_.Reply(1, FakeHttp::Status(404));
  EXPECT_EQ((std::vector<std::string>{"", Png("old")}), port_.shown);
  EXPECT_EQ(Png("old"), Kept(kSub, kAccountAvatarFile));
}

TEST_F(AccountAvatarTest, NotAnImageIsAFailedFetch) {
  Avatar().SetAccount(kSub);
  http_.Reply(0, FakeHttp::Ok(ProfileAnswer(kSub, kPicture)));
  http_.Reply(1, FakeHttp::Ok(Png("ann"), "text/html"));
  EXPECT_EQ(std::vector<std::string>{""}, port_.shown);
  EXPECT_FALSE(Kept(kSub, kAccountAvatarFile).has_value());
}

TEST_F(AccountAvatarTest, AProfileAnswerAfterAChangeOfAccountIsDropped) {
  Avatar().SetAccount(kSub);
  Avatar().SetAccount(kOther);
  ASSERT_EQ(2u, http_.held.size());
  http_.Reply(0, FakeHttp::Ok(ProfileAnswer(kSub, kPicture)));
  EXPECT_EQ(2u, http_.held.size());  // No picture for the old account.
  EXPECT_FALSE(Kept(kSub, kAccountProfileFile).has_value());
}

TEST_F(AccountAvatarTest, APictureAnswerAfterAChangeOfAccountIsDropped) {
  Avatar().SetAccount(kSub);
  http_.Reply(0, FakeHttp::Ok(ProfileAnswer(kSub, kPicture)));
  Avatar().SetAccount(kOther);
  http_.Reply(1, FakeHttp::Ok(Png("ann"), "image/png"));
  EXPECT_EQ((std::vector<std::string>{"", ""}), port_.shown);
  EXPECT_FALSE(Kept(kSub, kAccountAvatarFile).has_value());
}

TEST_F(AccountAvatarTest, AChangeOfAccountShowsThePlaceholderAtOnce) {
  Keep(kSub, kSub, kOldPicture, Png("old"));
  Avatar().SetAccount(kSub);
  Avatar().SetAccount(kOther);
  EXPECT_EQ((std::vector<std::string>{"", Png("old"), ""}), port_.shown);
}

TEST_F(AccountAvatarTest, AGuestGetsThePlaceholderAndNoRequest) {
  Keep(kSub, kSub, kOldPicture, Png("old"));
  Avatar().SetAccount(kSub);
  Avatar().SetAccount("");
  EXPECT_EQ((std::vector<std::string>{"", Png("old"), ""}), port_.shown);
  EXPECT_EQ(1u, http_.held.size());
}

TEST_F(AccountAvatarTest, TheSameAccountAgainFetchesNothingNew) {
  Avatar().SetAccount(kSub);
  Avatar().SetAccount(kSub);
  EXPECT_EQ(1u, http_.held.size());
  EXPECT_EQ(std::vector<std::string>{""}, port_.shown);
}

TEST_F(AccountAvatarTest, ASignOutRemovesTheKeptDataAndShowsThePlaceholder) {
  Keep(kSub, kSub, kOldPicture, Png("old"));
  Keep(kOther, kOther, kOldPicture, Png("bob"));
  Avatar().SetAccount(kSub);
  Avatar().Forget(kSub);
  EXPECT_EQ((std::vector<std::string>{"", Png("old"), ""}), port_.shown);
  EXPECT_FALSE(Kept(kSub, kAccountProfileFile).has_value());
  EXPECT_FALSE(Kept(kSub, kAccountAvatarFile).has_value());
  // Another account's are not touched.
  EXPECT_TRUE(Kept(kOther, kAccountAvatarFile).has_value());
  // An answer that comes after it keeps nothing.
  http_.Reply(0, FakeHttp::Ok(ProfileAnswer(kSub, kPicture)));
  EXPECT_FALSE(Kept(kSub, kAccountProfileFile).has_value());
  EXPECT_EQ(1u, http_.held.size());
}

TEST_F(AccountAvatarTest, AnAnswerAfterTheDestructorChangesNothing) {
  Avatar().SetAccount(kSub);
  avatar_.reset();
  http_.Reply(0, FakeHttp::Ok(ProfileAnswer(kSub, kPicture)));
  EXPECT_EQ(1u, http_.held.size());
}

TEST(IsAcceptableAvatarTest, TakesARasterImageThatSaysItIsOne) {
  EXPECT_TRUE(IsAcceptableAvatar("image/png", Png("x")));
  EXPECT_TRUE(IsAcceptableAvatar("Image/PNG; charset=binary", Png("x")));
  EXPECT_TRUE(IsAcceptableAvatar("image/jpeg", "\xff\xd8\xff\xe0rest"));
  EXPECT_TRUE(IsAcceptableAvatar("image/gif", "GIF89a..."));
  EXPECT_TRUE(IsAcceptableAvatar("image/webp",
                                 std::string("RIFF\x10\0\0\0WEBPVP8 ", 16)));
  // A picture host that says image/jpeg for a PNG: what it is, is an image.
  EXPECT_TRUE(IsAcceptableAvatar("image/jpeg", Png("x")));
}

TEST(IsAcceptableAvatarTest, RefusesWhatIsNotAnImage) {
  EXPECT_FALSE(IsAcceptableAvatar("text/html", Png("x")));
  EXPECT_FALSE(IsAcceptableAvatar("", Png("x")));
  EXPECT_FALSE(IsAcceptableAvatar("image/png", "<html>"));
  EXPECT_FALSE(IsAcceptableAvatar("image/png", ""));
  EXPECT_FALSE(IsAcceptableAvatar("image/svg+xml", "<svg xmlns='x'></svg>"));
  EXPECT_FALSE(IsAcceptableAvatar("application/octet-stream", Png("x")));
}

TEST(IsAcceptableAvatarTest, RefusesOneOverTheLimit) {
  EXPECT_TRUE(IsAcceptableAvatar("image/png",
                                 Png(std::string(kMaxAvatarBytes - 8, 'a'))));
  EXPECT_FALSE(IsAcceptableAvatar("image/png",
                                  Png(std::string(kMaxAvatarBytes - 7, 'a'))));
}

}  // namespace
}  // namespace phi_client
