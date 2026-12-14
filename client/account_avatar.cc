// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/account_avatar.h"

#include <stdio.h>

#include <cctype>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/strings/string_number_conversions.h"
#include "client/auth_json.h"
#include "client/feedback_job.h"
#include "client/feedback_outbox.h"
#include "client/http_client.h"

// "AC" below is phibrowser-mac Sources/AccountController/Account.swift
// (10286e03).

namespace phi_client {

namespace {

constexpr char kProfilePath[] = "/api/auth/profile";

std::string Lower(std::string_view text) {
  std::string out(text);
  for (char& c : out) {
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  }
  return out;
}

bool Is2xx(int status) {
  return status >= 200 && status <= 299;
}

// The kind of a failed request, as the feedback upload states it:
// no answer, or the HTTP status.
std::string FailureOf(const HttpResponse& answer) {
  return answer.transport_ok ? "HTTP " + base::NumberToString(answer.status)
                             : "no answer";
}

}  // namespace

bool IsAcceptableAvatar(std::string_view content_type, std::string_view bytes) {
  // What the answer says it is: the media type before any parameter.
  std::string type = Lower(content_type.substr(0, content_type.find(';')));
  while (!type.empty() && (type.back() == ' ' || type.back() == '\t')) {
    type.pop_back();
  }
  if (!type.starts_with("image/") || type == "image/svg+xml") {
    return false;
  }
  if (bytes.empty() || bytes.size() > kMaxAvatarBytes) {
    return false;
  }
  // What it is: the signature of a raster format the page decodes.
  return bytes.starts_with(std::string_view("\x89PNG\r\n\x1a\n", 8)) ||
         bytes.starts_with("\xff\xd8\xff") || bytes.starts_with("GIF87a") ||
         bytes.starts_with("GIF89a") ||
         (bytes.size() >= 12 && bytes.starts_with("RIFF") &&
          bytes.substr(8, 4) == "WEBP");
}

bool KeepAccountProfile(const std::string& user_data_dir,
                        const AccountProfile& profile) {
  const std::string dir = FeedbackAccountDir(user_data_dir, profile.auth0_id);
  const std::string path = dir + "/" + kAccountProfileFile;
  std::string kept_url;
  if (const std::optional<std::string> json = ReadFeedbackFile(path)) {
    ParseKeptProfile(*json, &kept_url);
  }
  return MakeFeedbackDirectory(dir) &&
         WriteFeedbackFile(path, EncodeKeptProfile(profile, kept_url));
}

AccountAvatar::AccountAvatar(AccountAvatarPort& port,
                             HttpClient& http,
                             std::string user_data_dir)
    : port_(port),
      http_(http),
      user_data_dir_(std::move(user_data_dir)),
      alive_(std::make_shared<bool>(true)) {}

AccountAvatar::~AccountAvatar() {
  *alive_ = false;
}

void AccountAvatar::SetAccount(const std::string& sub) {
  // Mac activatedAuthenticatedAccount (Account.swift:172-176): the same
  // account again starts nothing.
  if (sub == sub_) {
    return;
  }
  ++generation_;
  sub_ = sub;
  // Never another account's picture, not for a moment.
  port_.Show(std::string());
  if (sub_.empty()) {
    return;
  }
  // Mac AC:283-301: the kept profile counts only when it is this account's;
  // its picture is shown from the disk, without the network.
  std::string kept_url;
  const std::optional<AccountProfile> kept = ReadKeptProfile(&kept_url);
  fallback_picture_.clear();
  if (kept && kept->auth0_id == sub_ && !kept->picture.empty()) {
    fallback_picture_ = kept->picture;
    // Kingfisher's copy is found by the picture's address (AC:296-300).
    if (kept_url == kept->picture) {
      const std::optional<std::string> image =
          ReadFeedbackFile(KeptPath(kAccountAvatarFile));
      // Checked when it was fetched; its signature and size again here
      // (the file is the user's to change).
      if (image && IsAcceptableAvatar("image/*", *image)) {
        port_.Show(*image);
      }
    }
  }
  FetchProfile(generation_, false);
}

void AccountAvatar::Forget(const std::string& sub) {
  if (sub.empty()) {
    return;
  }
  const std::string dir = FeedbackAccountDir(user_data_dir_, sub) + "/";
  ::remove((dir + kAccountProfileFile).c_str());
  ::remove((dir + kAccountAvatarFile).c_str());
  if (sub == sub_) {
    ++generation_;
    sub_.clear();
    port_.Show(std::string());
  }
}

bool AccountAvatar::Current(uint64_t generation) const {
  return generation == generation_ && !sub_.empty();
}

void AccountAvatar::FetchProfile(uint64_t generation, bool dropped) {
  std::shared_ptr<bool> alive = alive_;
  port_.GetAccessToken([this, alive, generation,
                        dropped](const std::string& token) {
    if (!*alive || !Current(generation)) {
      return;
    }
    if (token.empty()) {
      port_.Log("account profile: not sent, no access token");
      OnProfileFailed(generation);
      return;
    }
    // Mac APIClient.swift:107-116.
    HttpRequest request;
    request.method = "GET";
    request.url = port_.AccountBaseUrl() + kProfilePath;
    request.headers = {{"Authorization", "Bearer " + token}};
    http_.Send(request,
               [this, alive, generation, dropped](const HttpResponse& answer) {
                 if (*alive) {
                   OnProfile(generation, dropped, answer);
                 }
               });
  });
}

void AccountAvatar::OnProfile(uint64_t generation,
                              bool dropped,
                              const HttpResponse& answer) {
  if (!Current(generation)) {
    return;
  }
  // As the feedback upload: a 401 drops the cached token once
  // and the request is made again with a fresh one.
  if (answer.transport_ok && answer.status == 401 && !dropped) {
    port_.DropAccessToken();
    FetchProfile(generation, true);
    return;
  }
  // APIClient.swift:123-125: a status outside 200 to 299 is a failure.
  if (!answer.transport_ok || !Is2xx(answer.status)) {
    port_.Log("account profile: " + FailureOf(answer));
    OnProfileFailed(generation);
    return;
  }
  // AC:321-326: code 0, and the account's own profile.
  const std::optional<AccountProfile> profile = ParseProfileAnswer(answer.body);
  if (!profile || profile->auth0_id != sub_) {
    port_.Log(profile ? "account profile: another account's"
                      : "account profile: unreadable answer");
    OnProfileFailed(generation);
    return;
  }
  if (!KeepAccountProfile(user_data_dir_, *profile)) {
    port_.Log("account profile: could not be kept");
  }
  fallback_picture_ = profile->picture;
  FetchPicture(generation, profile->picture);
}

void AccountAvatar::OnProfileFailed(uint64_t generation) {
  // AC:304-311: the kept profile's picture, when it is this account's.
  FetchPicture(generation, fallback_picture_);
}

void AccountAvatar::FetchPicture(uint64_t generation, const std::string& url) {
  // AC:478: no address, no fetch.
  if (url.empty()) {
    return;
  }
  // The address as the account service gave it, without the token
  // (the HTTP client sends no cookie); past any cache, as Mac .forceRefresh
  // (AC:483) and Windows FetchAvatar (phi_account_profile.cc:124).
  HttpRequest request;
  request.method = "GET";
  request.url = url;
  request.headers = {{"Cache-Control", "no-cache"}, {"Pragma", "no-cache"}};
  std::shared_ptr<bool> alive = alive_;
  http_.Send(
      request, [this, alive, generation, url](const HttpResponse& answer) {
        if (!*alive || !Current(generation)) {
          return;
        }
        if (!answer.transport_ok || !Is2xx(answer.status)) {
          port_.Log("account picture: " + FailureOf(answer));
          return;
        }
        if (!IsAcceptableAvatar(answer.content_type, answer.body)) {
          port_.Log("account picture: not an image of at most 5 MB");
          return;
        }
        // A failure leaves what is shown (Mac falls back to its disk copy,
        // AC:487-489, which is what is shown here already).
        std::string kept_url;
        const std::optional<AccountProfile> kept = ReadKeptProfile(&kept_url);
        if (kept && kept->auth0_id == sub_ &&
            (!MakeFeedbackDirectory(FeedbackAccountDir(user_data_dir_, sub_)) ||
             !WriteFeedbackFile(KeptPath(kAccountAvatarFile), answer.body) ||
             !WriteFeedbackFile(KeptPath(kAccountProfileFile),
                                EncodeKeptProfile(*kept, url)))) {
          port_.Log("account picture: could not be kept");
        }
        port_.Show(answer.body);
      });
}

std::string AccountAvatar::KeptPath(const char* name) const {
  return FeedbackAccountDir(user_data_dir_, sub_) + "/" + name;
}

std::optional<AccountProfile> AccountAvatar::ReadKeptProfile(
    std::string* avatar_url) const {
  const std::optional<std::string> json =
      ReadFeedbackFile(KeptPath(kAccountProfileFile));
  return json ? ParseKeptProfile(*json, avatar_url) : std::nullopt;
}

}  // namespace phi_client
