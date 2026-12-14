// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/auth_json.h"

#include <optional>
#include <utility>

#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/values.h"
#include "client/auth_codec.h"

namespace phi_client {

namespace {

std::string StringOf(const base::DictValue& dict, const char* key) {
  const std::string* value = dict.FindString(key);
  return value ? *value : std::string();
}

std::optional<base::DictValue> ReadObject(std::string_view json) {
  return base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC);
}

base::DictValue UserToDict(const AuthUser& user) {
  base::DictValue dict;
  dict.Set("sub", user.sub);
  dict.Set("name", user.name);
  dict.Set("email", user.email);
  dict.Set("picture", user.picture);
  return dict;
}

AuthUser UserFromDict(const base::DictValue& dict) {
  AuthUser user;
  user.sub = StringOf(dict, "sub");
  user.name = StringOf(dict, "name");
  user.email = StringOf(dict, "email");
  user.picture = StringOf(dict, "picture");
  return user;
}

std::string Write(const base::DictValue& dict) {
  return base::WriteJson(dict).value_or(std::string());
}

}  // namespace

std::optional<TokenResponse> ParseTokenResponse(std::string_view json) {
  const std::optional<base::DictValue> dict = ReadObject(json);
  if (!dict) {
    return std::nullopt;
  }
  TokenResponse response;
  response.access_token = StringOf(*dict, "access_token");
  response.refresh_token = StringOf(*dict, "refresh_token");
  response.id_token = StringOf(*dict, "id_token");
  response.error = StringOf(*dict, "error");
  return response;
}

std::optional<AuthUser> UserFromIdToken(std::string_view id_token) {
  const std::optional<std::string> payload = JwtPayload(id_token);
  if (!payload) {
    return std::nullopt;
  }
  const std::optional<base::DictValue> claims = ReadObject(*payload);
  if (!claims) {
    return std::nullopt;
  }
  AuthUser user = UserFromDict(*claims);
  if (user.sub.empty()) {
    return std::nullopt;
  }
  return user;
}

std::string EncodeStoredSession(const StoredSession& session) {
  base::DictValue dict;
  dict.Set("refreshToken", session.refresh_token);
  dict.Set("user", UserToDict(session.user));
  dict.Set("reauthRequired", session.reauth_required);
  return Write(dict);
}

std::optional<StoredSession> ParseStoredSession(std::string_view json) {
  const std::optional<base::DictValue> dict = ReadObject(json);
  if (!dict) {
    return std::nullopt;
  }
  const base::DictValue* user = dict->FindDict("user");
  if (!user) {
    return std::nullopt;
  }
  StoredSession session;
  session.user = UserFromDict(*user);
  if (session.user.sub.empty()) {
    return std::nullopt;
  }
  session.refresh_token = StringOf(*dict, "refreshToken");
  session.reauth_required = dict->FindBool("reauthRequired").value_or(false);
  return session;
}

std::string EncodeRevokeBody(const std::string& client_id,
                             const std::string& token) {
  base::DictValue dict;
  dict.Set("client_id", client_id);
  dict.Set("token", token);
  return Write(dict);
}

namespace {

AccountProfile ProfileFromDict(const base::DictValue& dict) {
  AccountProfile profile;
  profile.id = dict.FindInt("id").value_or(0);
  profile.auth0_id = StringOf(dict, "auth0_id");
  profile.email = StringOf(dict, "email");
  profile.name = StringOf(dict, "name");
  profile.picture = StringOf(dict, "picture");
  profile.last_login = StringOf(dict, "last_login");
  profile.created_at = StringOf(dict, "created_at");
  return profile;
}

base::DictValue ProfileToDict(const AccountProfile& profile) {
  base::DictValue dict;
  dict.Set("id", profile.id);
  dict.Set("auth0_id", profile.auth0_id);
  dict.Set("email", profile.email);
  dict.Set("name", profile.name);
  dict.Set("picture", profile.picture);
  dict.Set("last_login", profile.last_login);
  dict.Set("created_at", profile.created_at);
  return dict;
}

}  // namespace

std::optional<AccountProfile> ParseProfile(std::string_view json) {
  const std::optional<base::DictValue> dict = ReadObject(json);
  if (!dict) {
    return std::nullopt;
  }
  return ProfileFromDict(*dict);
}

std::string EncodeProfile(const AccountProfile& profile) {
  return Write(ProfileToDict(profile));
}

std::optional<AccountProfile> ParseProfileAnswer(std::string_view json) {
  int code = -1;
  std::optional<AccountProfile> profile = ParseProfileEnvelope(json, &code);
  return code == 0 ? profile : std::nullopt;
}

std::optional<AccountProfile> ParseProfileEnvelope(std::string_view json,
                                                   int* code) {
  const std::optional<base::DictValue> dict = ReadObject(json);
  if (!dict) {
    return std::nullopt;
  }
  const std::optional<int> found = dict->FindInt("code");
  const base::DictValue* data = dict->FindDict("data");
  if (!found || !dict->FindString("message") || !data) {
    return std::nullopt;
  }
  *code = *found;
  return ProfileFromDict(*data);
}

std::string EncodeKeptProfile(const AccountProfile& profile,
                              const std::string& avatar_url) {
  base::DictValue dict = ProfileToDict(profile);
  dict.Set("avatarUrl", avatar_url);
  return Write(dict);
}

std::optional<AccountProfile> ParseKeptProfile(std::string_view json,
                                               std::string* avatar_url) {
  const std::optional<base::DictValue> dict = ReadObject(json);
  if (!dict) {
    return std::nullopt;
  }
  *avatar_url = StringOf(*dict, "avatarUrl");
  return ProfileFromDict(*dict);
}

std::string EncodeProfileNameBody(const std::string& name) {
  base::DictValue dict;
  dict.Set("name", name);
  return Write(dict);
}

NicknameProblem CheckNickname(std::string_view name) {
  size_t first = 0;
  while (first < name.size() && (name[first] == ' ' || name[first] == '\t')) {
    ++first;
  }
  if (first == name.size()) {
    return NicknameProblem::kEmpty;
  }
  int length = 0;
  for (unsigned char c : name) {
    length += (c & 0xC0) != 0x80;  // Not a UTF-8 continuation byte.
  }
  return length > kMaxNicknameLength ? NicknameProblem::kTooLong
                                     : NicknameProblem::kNone;
}

namespace {

bool IsAsciiSpace(char c) {
  return c == ' ' || (c >= '\t' && c <= '\r');
}

// ^[^@\s]+@[^@\s]+\.[^@\s]+$ : one @ with something before it, and after it
// a dot that has something on both sides.
bool LooksLikeEmail(std::string_view name) {
  const size_t at = name.find('@');
  if (at == std::string_view::npos || at == 0 ||
      name.find('@', at + 1) != std::string_view::npos) {
    return false;
  }
  for (char c : name) {
    if (IsAsciiSpace(c)) {
      return false;
    }
  }
  const std::string_view domain = name.substr(at + 1);
  for (size_t i = 1; i + 1 < domain.size(); ++i) {
    if (domain[i] == '.') {
      return true;
    }
  }
  return false;
}

}  // namespace

std::string PrefillNickname(const AuthUser& user) {
  if (LooksLikeEmail(user.name)) {
    return user.name.substr(0, user.name.find('@'));
  }
  return user.name;
}

}  // namespace phi_client
