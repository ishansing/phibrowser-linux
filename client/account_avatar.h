// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_ACCOUNT_AVATAR_H_
#define CLIENT_ACCOUNT_AVATAR_H_

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "client/auth_json.h"
#include "client/http_client.h"

namespace phi_client {

// What the avatar needs of the account and the windows (ClientDelegate; a
// test's fake). UI thread.
class AccountAvatarPort {
 public:
  virtual ~AccountAvatarPort() = default;
  // AuthSession::GetAccessToken: "" when there is none to give.
  virtual void GetAccessToken(std::function<void(std::string)> done) = 0;
  // The account service answered 401: the session's cached token is dropped
  // (AuthSession::InvalidateAccessToken). Nothing else is touched.
  virtual void DropAccessToken() = 0;
  // AuthSession::AccountBaseUrl.
  virtual std::string AccountBaseUrl() const = 0;
  // The picture the avatar button shows: an image's bytes, or "" for the
  // placeholder.
  virtual void Show(const std::string& image) = 0;
  // A line for the client's log: what failed and its kind (not sent, no
  // answer, an HTTP status); never an address, a token or a body.
  virtual void Log(const std::string& line) = 0;
};

// Mac sets no cap (Account.swift:447-456 keeps whatever Kingfisher decoded);
// this is Windows kMaxAvatarBytes (phibrowser-win
// client/phi_account_profile.cc:38, the framework's own cap for an avatar the
// bridge hands over). A picture larger than this is a failed fetch.
inline constexpr size_t kMaxAvatarBytes = size_t{5} * 1024 * 1024;

// The files kept for an account in its data directory (FeedbackAccountDir):
// the account service's profile with the address its picture came from, and
// the picture's bytes (Windows phi_account_profile.cc:283-284; Mac keeps the
// profile in the account's defaults, cachedProfile, and the picture in
// Kingfisher's cache by its address, Account.swift:277-301).
inline constexpr char kAccountProfileFile[] = "PhiAccountProfile.json";
inline constexpr char kAccountAvatarFile[] = "PhiAvatar.img";

// Keeps `profile` as its account's (its auth0_id's) profile file, with the
// address of the picture kept so far (Mac caches the account service's
// profile as the account's cachedProfile, Account.swift:317-333,
// SetNameViewController.swift:180-183). False when it could not be written.
bool KeepAccountProfile(const std::string& user_data_dir,
                        const AccountProfile& profile);

// True when the answer of a picture's address is an image the button takes:
// its Content-Type is image/* (not SVG) and its bytes begin as a PNG, JPEG,
// GIF or WebP file, not empty, at most kMaxAvatarBytes.
bool IsAcceptableAvatar(std::string_view content_type, std::string_view bytes);

// The signed-in account's picture on the avatar button (Mac
// AccountController's avatar, Account.swift:277-493, and
// ProfileButton.updateAvatar, ProfileButton.swift:74-88).
//
// SetAccount names the account the Phi windows show while it is signed in
// (Mac activateAuthenticatedAccountIfNeeded, :170-178), "" otherwise (a
// guest, no account, the onboarding's pages). A change shows the placeholder
// at once; for an account, then its kept picture when its kept profile is its
// own (:283-301), then the profile is fetched (GET <account service>/api/auth/
// profile with the session's token, APIClient.swift:107-127) and taken only
// when its code is 0, the account is still the same and its auth0_id is the
// account's (:317-333); it is kept and its picture fetched. When the profile
// cannot be had, the kept profile's picture is fetched (:304-311). A picture
// is fetched as the address says, without the token, past any cache
// (:477-493); a fetched image is kept and shown; a failure leaves what is
// shown. An answer that comes after the account changed is dropped. No timer:
// the fetches happen at SetAccount only.
class AccountAvatar {
 public:
  AccountAvatar(AccountAvatarPort& port,
                HttpClient& http,
                std::string user_data_dir);
  ~AccountAvatar();
  AccountAvatar(const AccountAvatar&) = delete;
  AccountAvatar& operator=(const AccountAvatar&) = delete;

  void SetAccount(const std::string& sub);
  // A sign-out of `sub` (Mac clearCachedAccount, :376-400): its kept profile
  // and picture are removed, and the button shows the placeholder if it
  // showed that account.
  void Forget(const std::string& sub);

 private:
  void FetchProfile(uint64_t generation, bool dropped);
  void OnProfile(uint64_t generation, bool dropped, const HttpResponse& answer);
  void OnProfileFailed(uint64_t generation);
  void FetchPicture(uint64_t generation, const std::string& url);
  bool Current(uint64_t generation) const;
  // The path of the current account's kept file `name`.
  std::string KeptPath(const char* name) const;
  // The current account's kept profile and the address its kept picture came
  // from; nullopt when there is none or it is not readable.
  std::optional<AccountProfile> ReadKeptProfile(std::string* avatar_url) const;

  AccountAvatarPort& port_;
  HttpClient& http_;
  std::string user_data_dir_;
  std::string sub_;
  // The picture to fetch when the profile cannot be had: the kept profile's,
  // when it is this account's (Mac Account.swift:304-311), then the fetched
  // one's.
  std::string fallback_picture_;
  // Bumped at every change of account: an answer for an earlier one is
  // dropped.
  uint64_t generation_ = 0;
  // Cleared by the destructor: an answer that comes later is dropped.
  std::shared_ptr<bool> alive_;
};

}  // namespace phi_client

#endif  // CLIENT_ACCOUNT_AVATAR_H_
