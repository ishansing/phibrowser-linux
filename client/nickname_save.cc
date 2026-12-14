// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/nickname_save.h"

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/strings/string_number_conversions.h"
#include "client/auth_json.h"
#include "client/http_client.h"

namespace phi_client {

namespace {

constexpr char kProfilePath[] = "/api/auth/profile";

}  // namespace

NicknameSave::NicknameSave(NicknameSavePort& port, HttpClient& http)
    : port_(port), http_(http), alive_(std::make_shared<bool>(true)) {}

NicknameSave::~NicknameSave() {
  *alive_ = false;
}

void NicknameSave::SetAccount(const AuthUser& user) {
  sub_ = user.sub;
  original_name_ = user.name;
  // Mac SetNameViewController.swift:26-31: set only when the name is an email
  // address, whose local part the field was prefilled with.
  const std::string prefilled = PrefillNickname(user);
  prefilled_local_part_ = prefilled != user.name ? prefilled : std::string();
}

bool NicknameSave::Submit(const std::string& name,
                          std::function<void(bool)> done) {
  // Mac SetNameViewController.swift:94-109: Next is off while the save runs.
  if (busy_) {
    return false;
  }
  // No account: nothing to save it at (a guest never reaches the page).
  // Mac SetNameViewController.swift:154-158: the account's own name is not
  // sent.
  if (sub_.empty() || name == original_name_) {
    done(true);
    return true;
  }
  busy_ = true;
  name_ = name;
  done_ = std::move(done);
  std::shared_ptr<bool> alive = alive_;
  port_.GetAccessToken([this, alive](const std::string& token) {
    if (*alive) {
      Send(token);
    }
  });
  return true;
}

void NicknameSave::Send(const std::string& token) {
  // Mac APIClient.swift:196-200: no token is a failure.
  if (token.empty()) {
    Failed("not sent, no access token");
    return;
  }
  // Mac APIClient.swift:153-163.
  HttpRequest request;
  request.method = "PUT";
  request.url = port_.AccountBaseUrl() + kProfilePath;
  request.headers = {{"Authorization", "Bearer " + token},
                     {"Content-Type", "application/json"}};
  request.body = EncodeProfileNameBody(name_);
  std::shared_ptr<bool> alive = alive_;
  http_.Send(request, [this, alive](const HttpResponse& answer) {
    if (*alive) {
      OnAnswer(answer);
    }
  });
}

void NicknameSave::OnAnswer(const HttpResponse& answer) {
  if (!answer.transport_ok) {
    Failed("no answer");
    return;
  }
  // APIClient.swift:171-173: every status outside 200 to 299 throws, a 401
  // too (no second try). The cached token is dropped on a 401, as the
  // avatar's and the feedback's requests do.
  if (answer.status == 401) {
    port_.DropAccessToken();
  }
  if (answer.status < 200 || answer.status > 299) {
    Failed("HTTP " + base::NumberToString(answer.status));
    return;
  }
  // APIClient.swift:175: a body that is not Response<Profile> throws.
  int code = 0;
  const std::optional<AccountProfile> profile =
      ParseProfileEnvelope(answer.body, &code);
  if (!profile) {
    Failed("unreadable answer");
    return;
  }
  // SetNameViewController.swift:192: the saved name is the account's from
  // here on (applySavedName).
  original_name_ = name_;
  // SetNameViewController.swift:175-189: the profile is kept and the
  // credentials renewed only when it is the account's own; any answer that
  // decoded goes on (:190-195).
  if (code != 0 || profile->auth0_id != sub_) {
    Finish(true);
    return;
  }
  port_.KeepProfile(*profile);
  Renew();
}

void NicknameSave::Renew() {
  // AuthManager.renewStagedOnboardingCredentials (AuthManager.swift:1774-
  // 1789) renews with the refresh token so the identity takes the new name:
  // here the cached token is dropped and a new one asked for, which
  // refreshes the session (AuthSession::GetAccessToken).
  port_.DropAccessToken();
  std::shared_ptr<bool> alive = alive_;
  port_.GetAccessToken([this, alive](const std::string& token) {
    if (!*alive) {
      return;
    }
    // SetNameViewController.swift:184-188: a failed renewal is only logged.
    if (token.empty()) {
      port_.Log("nickname save: credentials not renewed");
    }
    Finish(true);
  });
}

void NicknameSave::Failed(const std::string& kind) {
  port_.Log("nickname save: " + kind);
  // SetNameViewController.swift:199-204: the prefilled local part was not
  // chosen by the user, so its failing does not block the step.
  if (!prefilled_local_part_.empty() && name_ == prefilled_local_part_) {
    port_.Log("nickname save: going on with the prefilled name");
    Finish(true);
    return;
  }
  Finish(false);
}

void NicknameSave::Finish(bool go_on) {
  busy_ = false;
  std::function<void(bool)> done = std::move(done_);
  done_ = nullptr;
  done(go_on);
}

}  // namespace phi_client
