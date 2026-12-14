// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_AUTH_CODEC_H_
#define CLIENT_AUTH_CODEC_H_

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace phi_client {

// The pure half of the Auth0 sign-in (Windows phi_auth_codec.h: PKCE, URL
// coding, callback parsing, JWT payload). No I/O and no JSON: the JSON half
// is client/store/auth_json.h. Written against RFC 7636 (PKCE), RFC 4648
// (base64url), RFC 3986 (percent-coding) and FIPS 180-4 (SHA-256); the
// Windows code is the reference for what the Phi flow needs, not a source.

// base64url without padding (RFC 4648 section 5).
std::string Base64UrlEncode(std::string_view bytes);
// With or without padding; nullopt on a character outside the alphabet.
std::optional<std::string> Base64UrlDecode(std::string_view text);

std::array<uint8_t, 32> Sha256(std::string_view data);

// base64url(SHA-256(verifier)) (RFC 7636 section 4.2).
std::string PkceChallenge(std::string_view verifier);

// Everything outside the RFC 3986 unreserved set is %XX (upper-case hex).
std::string UrlEncode(std::string_view in);
// %XX and '+' (form encoding: a space). A malformed escape stays as it is.
std::string UrlDecode(std::string_view in);

// The callback the Phi apps register with Auth0:
// <bundle_id>://<domain>/macos/<bundle_id>/callback (Mac: Auth0.swift's
// default redirect for macOS; Windows phi_auth_codec.cc PhiMacCallbackUri).
std::string CallbackUri(std::string_view bundle_id, std::string_view domain);

struct CallbackUrl {
  std::string scheme;  // Lower case.
  std::string host;    // Lower case.
  std::string path;
  std::string code;   // Decoded.
  std::string state;  // Decoded.
  std::string error;  // Decoded: Auth0's `error` parameter, if any.
};
// nullopt when `url` has no "<scheme>://<host>" at the start.
std::optional<CallbackUrl> ParseCallbackUrl(std::string_view url);

// The payload segment of a compact JWS, decoded to its JSON text. The
// signature is not checked: the id_token comes straight from the issuer over
// the code exchange's TLS channel (the trust Mac's SDK and Windows place in
// it). nullopt when it is not three segments or not base64url.
std::optional<std::string> JwtPayload(std::string_view jwt);

// The account service behind a tenant: staging for a ".stag." domain,
// production otherwise (Mac APIClient accountBaseURL; Windows
// PhiAccountBaseUrlForDomain).
std::string AccountBaseUrlForDomain(std::string_view domain);

}  // namespace phi_client

#endif  // CLIENT_AUTH_CODEC_H_
