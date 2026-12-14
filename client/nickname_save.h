// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_NICKNAME_SAVE_H_
#define CLIENT_NICKNAME_SAVE_H_

#include <functional>
#include <memory>
#include <string>

#include "client/auth_json.h"
#include "client/http_client.h"

namespace phi_client {

// What the nickname's save needs of the account (ClientDelegate; a test's
// fake). UI thread.
class NicknameSavePort {
 public:
  virtual ~NicknameSavePort() = default;
  // AuthSession::GetAccessToken: "" when there is none to give.
  virtual void GetAccessToken(std::function<void(std::string)> done) = 0;
  // AuthSession::InvalidateAccessToken.
  virtual void DropAccessToken() = 0;
  // AuthSession::AccountBaseUrl.
  virtual std::string AccountBaseUrl() const = 0;
  // The account service's answer is kept as the account's profile (Mac
  // caches it as the account's cachedProfile).
  virtual void KeepProfile(const AccountProfile& profile) = 0;
  // A line for the client's log: what failed and its kind; never the name,
  // an address, a token or a body.
  virtual void Log(const std::string& line) = 0;
};

// The onboarding name step's save at the account service (Mac
// SetNameViewController.nextButtonTapped, SetNameViewController.swift:
// 144-212; APIClient.updateOnboardingProfile, APIClient.swift:136-176).
// The name was checked before (CheckNickname).
//
// - A name equal to the account's name is not sent (:154-158).
// - Otherwise one PUT <account service>/api/auth/profile with the session's
//   token and {"name": ...}; while it is under way Submit sends nothing more.
// - An answer of 200 to 299 whose body is Mac's Response<Profile> (code,
//   message, data) is no failure: when its code is 0 and its profile is the
//   account's, the profile is kept and the credentials renewed (the cached
//   token dropped and a new one asked for, so the session's identity takes
//   the new name; a renewal that gives none is only logged), then the step
//   goes on; with another code or account it goes on at once (:175-195).
// - A failure (no token, no answer, another status, a body that is not such
//   an answer) goes on only when the name is the email's local part the
//   field was prefilled with; otherwise the step stays (:196-210). A 401
//   drops the cached token and is such a failure: Mac does not retry.
// - No account (a guest): nothing is sent and the step goes on.
// No timer: a request that never answers ends at the HTTP client's limits.
class NicknameSave {
 public:
  NicknameSave(NicknameSavePort& port, HttpClient& http);
  ~NicknameSave();
  NicknameSave(const NicknameSave&) = delete;
  NicknameSave& operator=(const NicknameSave&) = delete;

  // The account the step is for: its sub ("" for none) and the name it has
  // (Mac originalUserName, SetNameViewController.swift:14-38), from which the
  // field was prefilled (PrefillNickname).
  void SetAccount(const AuthUser& user);
  // Saves `name`; `done(true)` goes on to the next page, `done(false)` stays
  // with the failure shown. Returns false, and never calls `done`, while a
  // save is under way.
  bool Submit(const std::string& name, std::function<void(bool)> done);
  bool busy() const { return busy_; }

 private:
  void Send(const std::string& token);
  void OnAnswer(const HttpResponse& answer);
  void Renew();
  void Failed(const std::string& kind);
  void Finish(bool go_on);

  NicknameSavePort& port_;
  HttpClient& http_;
  std::string sub_;
  std::string original_name_;
  // The email's local part the field was prefilled with; "" when the
  // account's name is no email address (Mac prefilledEmailLocalPart,
  // SetNameViewController.swift:30).
  std::string prefilled_local_part_;
  bool busy_ = false;
  std::string name_;
  std::function<void(bool)> done_;
  // Cleared by the destructor: an answer that comes later is dropped.
  std::shared_ptr<bool> alive_;
};

}  // namespace phi_client

#endif  // CLIENT_NICKNAME_SAVE_H_
