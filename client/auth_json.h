// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_AUTH_JSON_H_
#define CLIENT_AUTH_JSON_H_

#include <optional>
#include <string>
#include <string_view>

namespace phi_client {

// The JSON half of the Auth0 and account-service code. Declared here, written
// in client/store/auth_json.cc, which is compiled with the core's JSON
// reader (the rest of the client has none).

// The identity from the id_token's claims (Windows PhiAuthUser).
struct AuthUser {
  std::string sub;  // The account key; never empty in a valid user.
  std::string name;
  std::string email;
  std::string picture;
  bool operator==(const AuthUser&) const = default;
};

// An answer of POST https://<domain>/oauth/token. `error` is Auth0's `error`
// member ("invalid_grant", ...), empty on success.
struct TokenResponse {
  std::string access_token;
  std::string refresh_token;
  std::string id_token;
  std::string error;
};
// nullopt when `json` is not a JSON object.
std::optional<TokenResponse> ParseTokenResponse(std::string_view json);

// The claims of an id_token: `sub` is required (Mac and Windows refuse an
// account without one); name, email and picture are optional.
std::optional<AuthUser> UserFromIdToken(std::string_view id_token);

// What is kept between runs: the refresh token and the identity, and whether
// the tenant refused the session (Windows PhiAuth.dat holds
// {refreshToken, user{sub,name,email,picture}} and the reauth flag).
struct StoredSession {
  std::string refresh_token;
  AuthUser user;
  bool reauth_required = false;
};
std::string EncodeStoredSession(const StoredSession& session);
// nullopt for anything that is not an object with a user whose sub is not
// empty.
std::optional<StoredSession> ParseStoredSession(std::string_view json);

// {"client_id": ..., "token": ...} for POST /oauth/revoke.
std::string EncodeRevokeBody(const std::string& client_id,
                             const std::string& token);

// The account service's profile record (Mac Profile.swift; Windows
// PhiAccountProfile): GET and PUT /api/auth/profile.
struct AccountProfile {
  int id = 0;
  std::string auth0_id;  // Must equal the session's sub or it is ignored.
  std::string email;
  std::string name;
  std::string picture;
  std::string last_login;
  std::string created_at;
  bool operator==(const AccountProfile&) const = default;
};
// nullopt when `json` is not an object. Missing members stay empty.
std::optional<AccountProfile> ParseProfile(std::string_view json);
std::string EncodeProfile(const AccountProfile& profile);
// The profile in an answer of GET /api/auth/profile, Mac's Response<Profile>
// (Models/Response.swift:6-10): nullopt unless it is an object whose `code`
// is 0, with a `message` and a `data` object (APIClient's callers take only
// code 0: Account.swift:323-326).
std::optional<AccountProfile> ParseProfileAnswer(std::string_view json);
// The profile in an answer of PUT /api/auth/profile as Mac decodes it
// (Response<Profile>; APIClient.swift:175): an object with an integer `code`,
// whatever it is, which is put in `code`, a `message` and a `data` object;
// nullopt otherwise.
std::optional<AccountProfile> ParseProfileEnvelope(std::string_view json,
                                                   int* code);
// The profile kept for an account: the record's
// members and `avatarUrl`, the address the kept picture came from (Windows
// PhiAccountProfile.json, phi_account_profile.cc:283-289).
std::string EncodeKeptProfile(const AccountProfile& profile,
                              const std::string& avatar_url);
// nullopt when `json` is not an object.
std::optional<AccountProfile> ParseKeptProfile(std::string_view json,
                                               std::string* avatar_url);
// {"name": ...} for PUT /api/auth/profile.
std::string EncodeProfileNameBody(const std::string& name);

// Mac SetNameViewController.validateUserName (:216-231): a name that is
// empty once spaces and tabs are trimmed is refused ("Name cannot be empty"),
// and one of more than 100 characters ("Name is too long (maximum 100
// characters)"). The Mac counts Swift Characters; this counts code points (the
// difference only shows for combined characters).
inline constexpr int kMaxNicknameLength = 100;
enum class NicknameProblem { kNone, kEmpty, kTooLong };
NicknameProblem CheckNickname(std::string_view name);

// What the nickname field starts with (Mac SetNameViewController.swift:14-36):
// the account's name; when the name is an email address by
// ^[^@\s]+@[^@\s]+\.[^@\s]+$ (ASCII whitespace here) the part before its
// first @; empty when the account has no name (the email is not used).
std::string PrefillNickname(const AuthUser& user);

}  // namespace phi_client

#endif  // CLIENT_AUTH_JSON_H_
