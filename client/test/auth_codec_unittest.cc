// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/auth_codec.h"
#include <array>
#include <cstdint>
#include <optional>

#include <string>

#include "gtest/gtest.h"

namespace phi_client {
namespace {

std::string Hex(const std::array<uint8_t, 32>& digest) {
  static constexpr char kDigits[] = "0123456789abcdef";
  std::string out;
  for (uint8_t b : digest) {
    out += kDigits[b >> 4];
    out += kDigits[b & 0xF];
  }
  return out;
}

// FIPS 180-4 / NIST CSRC SHA-256 examples.
TEST(Sha256Test, KnownVectors) {
  EXPECT_EQ("e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855",
            Hex(Sha256("")));
  EXPECT_EQ("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",
            Hex(Sha256("abc")));
  EXPECT_EQ(
      "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1",
      Hex(Sha256("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq")));
}

TEST(Sha256Test, PaddingBoundaries) {
  // 55, 56 and 64 bytes: the tail fits one block, needs two, and is empty.
  EXPECT_EQ("9f4390f8d30c2dd92ec9f095b65e2b9ae9b0a925a5258e241c9f1e910f734318",
            Hex(Sha256(std::string(55, 'a'))));
  EXPECT_EQ("b35439a4ac6f0948b6d6f9e3c6af0f5f590ce20f1bde7090ef7970686ec6738a",
            Hex(Sha256(std::string(56, 'a'))));
  EXPECT_EQ("ffe054fe7ae0cb6dc65c3af9b61d5209f439851db43d0ba5997337df154668eb",
            Hex(Sha256(std::string(64, 'a'))));
}

TEST(Sha256Test, ALongInput) {
  // One million 'a' (FIPS 180-4 example).
  EXPECT_EQ("cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0",
            Hex(Sha256(std::string(1000000, 'a'))));
}

// RFC 4648 section 10 vectors, base64url without padding.
TEST(Base64UrlTest, EncodesRfc4648Vectors) {
  EXPECT_EQ("", Base64UrlEncode(""));
  EXPECT_EQ("Zg", Base64UrlEncode("f"));
  EXPECT_EQ("Zm8", Base64UrlEncode("fo"));
  EXPECT_EQ("Zm9v", Base64UrlEncode("foo"));
  EXPECT_EQ("Zm9vYg", Base64UrlEncode("foob"));
  EXPECT_EQ("Zm9vYmE", Base64UrlEncode("fooba"));
  EXPECT_EQ("Zm9vYmFy", Base64UrlEncode("foobar"));
}

TEST(Base64UrlTest, UsesTheUrlSafeAlphabet) {
  EXPECT_EQ("-_8", Base64UrlEncode(std::string("\xfb\xff", 2)));
}

TEST(Base64UrlTest, DecodesWithAndWithoutPadding) {
  EXPECT_EQ("foobar", Base64UrlDecode("Zm9vYmFy"));
  EXPECT_EQ("foob", Base64UrlDecode("Zm9vYg"));
  EXPECT_EQ("foob", Base64UrlDecode("Zm9vYg=="));
  EXPECT_EQ(std::string("\xfb\xff", 2), Base64UrlDecode("-_8"));
  EXPECT_EQ("", Base64UrlDecode(""));
}

TEST(Base64UrlTest, RefusesTheStandardAlphabetAndGarbage) {
  EXPECT_EQ(std::nullopt, Base64UrlDecode("+/8"));
  EXPECT_EQ(std::nullopt, Base64UrlDecode("Zm9v YmFy"));
  EXPECT_EQ(std::nullopt, Base64UrlDecode("Zm9v!"));
}

// RFC 7636 appendix B.
TEST(PkceTest, Rfc7636AppendixBVector) {
  EXPECT_EQ("E9Melhoa2OwvFrEMTJguCHaoeK1t8URWbuGJSstw-cM",
            PkceChallenge("dBjftJeZ4CVP-mB92K27uhbUJU1p1r_wW1gFWFOEjXk"));
}

TEST(UrlCodingTest, EncodesEverythingButTheUnreservedSet) {
  EXPECT_EQ("AZaz09-_.~", UrlEncode("AZaz09-_.~"));
  EXPECT_EQ("a%20b%2Bc%2Fd%3Fe%26f%3Dg", UrlEncode("a b+c/d?e&f=g"));
  EXPECT_EQ("%C3%A9", UrlEncode("\xc3\xa9"));
  EXPECT_EQ("com.phibrowser.Mac%3A%2F%2Fauth.phibrowser.com%2Fmacos",
            UrlEncode("com.phibrowser.Mac://auth.phibrowser.com/macos"));
}

TEST(UrlCodingTest, DecodesEscapesAndPlus) {
  EXPECT_EQ("a b+c/d", UrlDecode("a%20b%2Bc%2Fd"));
  EXPECT_EQ("a b", UrlDecode("a+b"));
  EXPECT_EQ("\xc3\xa9", UrlDecode("%c3%A9"));
}

TEST(UrlCodingTest, KeepsAMalformedEscapeAsItIs) {
  EXPECT_EQ("100%", UrlDecode("100%"));
  EXPECT_EQ("%zz", UrlDecode("%zz"));
  EXPECT_EQ("%4", UrlDecode("%4"));
}

TEST(UrlCodingTest, RoundTrips) {
  const std::string raw = "x y/z?&=%+~\xe2\x82\xac";
  EXPECT_EQ(raw, UrlDecode(UrlEncode(raw)));
}

TEST(CallbackUriTest, BuildsTheMacCallback) {
  EXPECT_EQ(
      "com.phibrowser.Mac://auth.phibrowser.com/macos/com.phibrowser.Mac/"
      "callback",
      CallbackUri("com.phibrowser.Mac", "auth.phibrowser.com"));
}

TEST(ParseCallbackUrlTest, ReadsTheSuccessRedirect) {
  const auto url = ParseCallbackUrl(
      "com.phibrowser.Mac://Auth.Phibrowser.com/macos/com.phibrowser.Mac/"
      "callback?code=ab%2Fcd&state=S1_x");
  if (!url.has_value()) {
    FAIL();
  }
  EXPECT_EQ("com.phibrowser.mac", url->scheme);
  EXPECT_EQ("auth.phibrowser.com", url->host);
  EXPECT_EQ("/macos/com.phibrowser.Mac/callback", url->path);
  EXPECT_EQ("ab/cd", url->code);
  EXPECT_EQ("S1_x", url->state);
  EXPECT_EQ("", url->error);
}

TEST(ParseCallbackUrlTest, ReadsARefusal) {
  const auto url = ParseCallbackUrl(
      "x://h/p?error=access_denied&error_description=No&state=s");
  if (!url.has_value()) {
    FAIL();
  }
  EXPECT_EQ("access_denied", url->error);
  EXPECT_EQ("", url->code);
  EXPECT_EQ("s", url->state);
}

TEST(ParseCallbackUrlTest, ReadsTheLogoutReturnWithNoQuery) {
  const auto url = ParseCallbackUrl("x://h/macos/x/callback");
  if (!url.has_value()) {
    FAIL();
  }
  EXPECT_EQ("", url->code);
  EXPECT_EQ("", url->state);
  EXPECT_EQ("/macos/x/callback", url->path);
}

TEST(ParseCallbackUrlTest, IgnoresTheFragmentAndKeepsTheLastDuplicate) {
  const auto url = ParseCallbackUrl("x://h/p?code=a&code=b#code=c");
  if (!url.has_value()) {
    FAIL();
  }
  EXPECT_EQ("b", url->code);
}

TEST(ParseCallbackUrlTest, AHostWithAQueryOnlyHasARootPath) {
  const auto url = ParseCallbackUrl("x://h?code=a");
  if (!url.has_value()) {
    FAIL();
  }
  EXPECT_EQ("h", url->host);
  EXPECT_EQ("/", url->path);
  EXPECT_EQ("a", url->code);
}

TEST(ParseCallbackUrlTest, RefusesWhatIsNoUrl) {
  EXPECT_EQ(std::nullopt, ParseCallbackUrl(""));
  EXPECT_EQ(std::nullopt, ParseCallbackUrl("no scheme"));
  EXPECT_EQ(std::nullopt, ParseCallbackUrl("://host/p"));
  EXPECT_EQ(std::nullopt, ParseCallbackUrl("x:///p"));
}

TEST(JwtPayloadTest, ReturnsTheMiddleSegmentDecoded) {
  // {"alg":"none"}.{"sub":"auth0|abc","name":"Ann"}.sig
  const std::string jwt =
      "eyJhbGciOiJub25lIn0." +
      Base64UrlEncode(R"({"sub":"auth0|abc","name":"Ann"})") + ".c2ln";
  EXPECT_EQ(R"({"sub":"auth0|abc","name":"Ann"})", JwtPayload(jwt));
}

TEST(JwtPayloadTest, RefusesAnythingButThreeSegments) {
  EXPECT_EQ(std::nullopt, JwtPayload("abc"));
  EXPECT_EQ(std::nullopt, JwtPayload("a.b"));
  EXPECT_EQ(std::nullopt, JwtPayload("a.!!!.c"));
}

TEST(AccountBaseUrlTest, StagingDomainGetsTheStagingService) {
#if !defined(PHI_CLIENT_RELEASE_CHANNEL)
  EXPECT_EQ("https://account.stag.phibrowser.com",
            AccountBaseUrlForDomain("auth.stag.phibrowser.com"));
#endif
  EXPECT_EQ("https://account.phibrowser.com",
            AccountBaseUrlForDomain("auth.phibrowser.com"));
}

}  // namespace
}  // namespace phi_client
