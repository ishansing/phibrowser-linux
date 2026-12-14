// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/auth_json.h"
#include <optional>

#include <string>

#include "client/auth_codec.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

std::string Jwt(const std::string& claims) {
  return Base64UrlEncode(R"({"alg":"none"})") + "." + Base64UrlEncode(claims) +
         ".sig";
}

TEST(ParseTokenResponseTest, ReadsASuccessAnswer) {
  const auto r = ParseTokenResponse(
      R"({"access_token":"AT","refresh_token":"RT","id_token":"IT",)"
      R"("expires_in":86400,"token_type":"Bearer"})");
  if (!r.has_value()) {
    FAIL();
  }
  EXPECT_EQ("AT", r->access_token);
  EXPECT_EQ("RT", r->refresh_token);
  EXPECT_EQ("IT", r->id_token);
  EXPECT_EQ("", r->error);
}

TEST(ParseTokenResponseTest, ReadsAnErrorAnswer) {
  const auto r = ParseTokenResponse(
      R"({"error":"invalid_grant","error_description":"Unknown refresh token"})");
  if (!r.has_value()) {
    FAIL();
  }
  EXPECT_EQ("invalid_grant", r->error);
  EXPECT_EQ("", r->access_token);
}

TEST(ParseTokenResponseTest, RefusesWhatIsNotAnObject) {
  EXPECT_EQ(std::nullopt, ParseTokenResponse(""));
  EXPECT_EQ(std::nullopt, ParseTokenResponse("<html>502</html>"));
  EXPECT_EQ(std::nullopt, ParseTokenResponse("[]"));
}

TEST(UserFromIdTokenTest, ReadsTheClaims) {
  const auto user = UserFromIdToken(Jwt(
      R"({"sub":"auth0|abc","name":"Ann","email":"a@x.org","picture":"https://p/a.png","iss":"x"})"));
  if (!user.has_value()) {
    FAIL();
  }
  EXPECT_EQ("auth0|abc", user->sub);
  EXPECT_EQ("Ann", user->name);
  EXPECT_EQ("a@x.org", user->email);
  EXPECT_EQ("https://p/a.png", user->picture);
}

TEST(UserFromIdTokenTest, ASubIsRequired) {
  EXPECT_EQ(std::nullopt, UserFromIdToken(Jwt(R"({"name":"Ann"})")));
  EXPECT_EQ(std::nullopt, UserFromIdToken(Jwt(R"({"sub":""})")));
  EXPECT_EQ(std::nullopt, UserFromIdToken(Jwt(R"({"sub":5})")));
}

TEST(UserFromIdTokenTest, GarbageIsRefused) {
  EXPECT_EQ(std::nullopt, UserFromIdToken("not-a-jwt"));
  EXPECT_EQ(std::nullopt, UserFromIdToken(Jwt("not json")));
  EXPECT_EQ(std::nullopt, UserFromIdToken(Jwt("[1]")));
}

TEST(StoredSessionTest, RoundTrips) {
  StoredSession in;
  in.refresh_token = "RT-1";
  in.user = {"auth0|abc", "Ann \xc3\xa9", "a@x.org", "https://p/a.png"};
  in.reauth_required = true;
  const auto out = ParseStoredSession(EncodeStoredSession(in));
  if (!out.has_value()) {
    FAIL();
  }
  EXPECT_EQ("RT-1", out->refresh_token);
  EXPECT_EQ(in.user, out->user);
  EXPECT_TRUE(out->reauth_required);
}

TEST(StoredSessionTest, ASessionWithoutASubIsRefused) {
  EXPECT_EQ(std::nullopt, ParseStoredSession(R"({"refreshToken":"x"})"));
  EXPECT_EQ(std::nullopt,
            ParseStoredSession(R"({"refreshToken":"x","user":{"sub":""}})"));
  EXPECT_EQ(std::nullopt, ParseStoredSession("garbage"));
}

TEST(StoredSessionTest, TheFlagDefaultsToFalse) {
  const auto out =
      ParseStoredSession(R"({"refreshToken":"x","user":{"sub":"s"}})");
  if (!out.has_value()) {
    FAIL();
  }
  EXPECT_FALSE(out->reauth_required);
}

TEST(EncodeBodiesTest, RevokeBodyIsTheTwoMembersAuth0Wants) {
  EXPECT_EQ(R"({"client_id":"C","token":"T"})", EncodeRevokeBody("C", "T"));
  // Quotes in a token cannot break out of the string.
  EXPECT_EQ(R"({"client_id":"C","token":"a\"b"})",
            EncodeRevokeBody("C", "a\"b"));
}

TEST(EncodeBodiesTest, ProfileNameBody) {
  EXPECT_EQ(R"({"name":"Ann"})", EncodeProfileNameBody("Ann"));
}

TEST(ProfileTest, ReadsTheAccountServiceRecord) {
  const auto p = ParseProfile(
      R"({"id":7,"auth0_id":"auth0|abc","email":"a@x.org","name":"Ann",)"
      R"("picture":"https://p","last_login":"2026-11-01T00:00:00Z",)"
      R"("created_at":"2026-10-01T00:00:00Z","extra":1})");
  if (!p.has_value()) {
    FAIL();
  }
  EXPECT_EQ(7, p->id);
  EXPECT_EQ("auth0|abc", p->auth0_id);
  EXPECT_EQ("Ann", p->name);
  EXPECT_EQ("2026-10-01T00:00:00Z", p->created_at);
  const auto again = ParseProfile(EncodeProfile(*p));
  if (!again.has_value()) {
    FAIL();
  }
  EXPECT_EQ(*p, *again);
}

TEST(ProfileTest, MissingMembersStayEmptyAndANonObjectIsRefused) {
  const auto p = ParseProfile(R"({"auth0_id":"s"})");
  if (!p.has_value()) {
    FAIL();
  }
  EXPECT_EQ("", p->name);
  EXPECT_EQ(std::nullopt, ParseProfile("nope"));
}

// The answer of GET /api/auth/profile (Mac Response<Profile>).
TEST(ProfileAnswerTest, TakesTheDataOfAnAnswerWithCodeZero) {
  const auto p = ParseProfileAnswer(
      R"({"code":0,"message":"ok","data":{"id":7,"auth0_id":"auth0|abc",)"
      R"("email":"a@x.org","name":"Ann","picture":"https://p/a.png",)"
      R"("last_login":"l","created_at":"c"}})");
  if (!p.has_value()) {
    FAIL();
  }
  EXPECT_EQ("auth0|abc", p->auth0_id);
  EXPECT_EQ("https://p/a.png", p->picture);
}

TEST(ProfileAnswerTest, RefusesAnErrorCodeAndAnAnswerWithoutData) {
  EXPECT_EQ(std::nullopt,
            ParseProfileAnswer(
                R"({"code":3,"message":"no","data":{"auth0_id":"s"}})"));
  EXPECT_EQ(std::nullopt, ParseProfileAnswer(R"({"code":0,"message":"ok"})"));
  EXPECT_EQ(std::nullopt,
            ParseProfileAnswer(R"({"message":"ok","data":{"auth0_id":"s"}})"));
  EXPECT_EQ(std::nullopt,
            ParseProfileAnswer(R"({"code":0,"data":{"auth0_id":"s"}})"));
  EXPECT_EQ(std::nullopt, ParseProfileAnswer(R"({"auth0_id":"s"})"));
  EXPECT_EQ(std::nullopt, ParseProfileAnswer("<html>"));
}

// The answer of PUT /api/auth/profile as Mac decodes it
// (Response<Profile>, Models/Response.swift:6-10): any code, a message and
// a data object; the code is handed out.
TEST(ProfileEnvelopeTest, TakesAnyCodeWithAMessageAndAData) {
  int code = -1;
  const auto p = ParseProfileEnvelope(
      R"({"code":7,"message":"no","data":{"auth0_id":"auth0|abc",)"
      R"("name":"Bea"}})",
      &code);
  if (!p.has_value()) {
    FAIL();
  }
  EXPECT_EQ(7, code);
  EXPECT_EQ("auth0|abc", p->auth0_id);
  EXPECT_EQ("Bea", p->name);
  EXPECT_TRUE(ParseProfileEnvelope(
                  R"({"code":0,"message":"ok","data":{"auth0_id":"s"}})", &code)
                  .has_value());
  EXPECT_EQ(0, code);
}

TEST(ProfileEnvelopeTest, RefusesWhatMacCannotDecode) {
  int code = 0;
  for (const char* json :
       {R"({"code":0,"message":"ok"})",
        R"({"code":0,"message":"ok","data":null})",
        R"({"message":"ok","data":{}})",
        R"({"code":"0","message":"ok","data":{}})", R"({"code":0,"data":{}})",
        R"({"code":0,"message":3,"data":{}})", "<html>", "[]"}) {
    EXPECT_EQ(std::nullopt, ParseProfileEnvelope(json, &code)) << json;
  }
}

TEST(KeptProfileTest, KeepsTheRecordAndThePicturesAddress) {
  AccountProfile profile;
  profile.id = 3;
  profile.auth0_id = "auth0|abc";
  profile.picture = "https://p/new.png";
  std::string url;
  const auto back =
      ParseKeptProfile(EncodeKeptProfile(profile, "https://p/old.png"), &url);
  if (!back.has_value()) {
    FAIL();
  }
  EXPECT_EQ(profile, *back);
  EXPECT_EQ("https://p/old.png", url);
  url = "x";
  EXPECT_EQ(std::nullopt, ParseKeptProfile("[]", &url));
}

TEST(CheckNicknameTest, FollowsTheMacRules) {
  EXPECT_EQ(NicknameProblem::kNone, CheckNickname("Ann"));
  EXPECT_EQ(NicknameProblem::kEmpty, CheckNickname(""));
  EXPECT_EQ(NicknameProblem::kEmpty, CheckNickname("    "));
  EXPECT_EQ(NicknameProblem::kEmpty, CheckNickname(" \t "));
  EXPECT_EQ(NicknameProblem::kNone, CheckNickname(std::string(100, 'a')));
  EXPECT_EQ(NicknameProblem::kTooLong, CheckNickname(std::string(101, 'a')));
  // Counted in characters, not bytes: 100 two-byte characters are fine.
  std::string wide;
  for (int i = 0; i < 100; ++i) {
    wide += "\xc3\xa9";
  }
  EXPECT_EQ(NicknameProblem::kNone, CheckNickname(wide));
  EXPECT_EQ(NicknameProblem::kTooLong, CheckNickname(wide + "\xc3\xa9"));
}

// Mac SetNameViewController.swift:14-36 (origin/dev f616b194): the field
// starts with the name; a name that is an email address by
// ^[^@\s]+@[^@\s]+\.[^@\s]+$ gives its part before the first @; no name
// leaves the field empty (not the email's local part).
TEST(PrefillNicknameTest, FollowsTheMacRule) {
  EXPECT_EQ("Ann Lee", PrefillNickname({"s", "Ann Lee", "ann@x.org", ""}));
  EXPECT_EQ("ann", PrefillNickname({"s", "ann@x.org", "ann@x.org", ""}));
  EXPECT_EQ("ann.b", PrefillNickname({"s", "ann.b@mail.x.org", "", ""}));
  // An @ that is not an email by the pattern: the name whole.
  EXPECT_EQ("ann@x", PrefillNickname({"s", "ann@x", "", ""}));
  EXPECT_EQ("ann@x.", PrefillNickname({"s", "ann@x.", "", ""}));
  EXPECT_EQ("ann@.x", PrefillNickname({"s", "ann@.x", "", ""}));
  EXPECT_EQ("@x.org", PrefillNickname({"s", "@x.org", "", ""}));
  EXPECT_EQ("a@b@x.org", PrefillNickname({"s", "a@b@x.org", "", ""}));
  EXPECT_EQ("ann lee@x.org", PrefillNickname({"s", "ann lee@x.org", "", ""}));
  EXPECT_EQ("@ann", PrefillNickname({"s", "@ann", "", ""}));
  // An empty name stays empty even with an email.
  EXPECT_EQ("", PrefillNickname({"s", "", "ann@x.org", ""}));
  EXPECT_EQ("", PrefillNickname({"s", "", "", ""}));
}

}  // namespace
}  // namespace phi_client
