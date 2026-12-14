// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_SECRET_STORE_H_
#define CLIENT_SECRET_STORE_H_

#include <optional>
#include <string>
#include <string_view>

namespace phi_client {

// Where the refresh token lives between runs. Mac: Keychain
// (AuthManager.swift:273-302); Windows: a DPAPI file, PhiAuth.dat
// (phi_auth.cc WriteSession).
class SecretStore {
 public:
  virtual ~SecretStore() = default;
  // Stores `value` under `name`, replacing any earlier one. False when it
  // could not be stored (then nothing is left half-written).
  virtual bool Save(const std::string& name, const std::string& value) = 0;
  virtual std::optional<std::string> Load(const std::string& name) = 0;
  // True when nothing is left under `name` afterwards (also when there never
  // was anything).
  virtual bool Remove(const std::string& name) = 0;
};

// What may be saved, decided by what the machine offers.
enum class TokenStorage {
  // Plain Linux desktop with no keyring: the refresh token is not saved, the
  // user signs in again at every start.
  kNone,
  // A keyring (Secret Service) holds it. No implementation yet: it needs
  // D-Bus, a new system dependency.
  kKeyring,
  // FydeOS: cryptohome protects the user's data, so a file in the user data
  // directory is saved always, keyring or not.
  kCryptohome,
};

// FydeOS saves; elsewhere a keyring is needed.
TokenStorage ChooseTokenStorage(bool keyring_available, bool on_fydeos);

// True when the text of /etc/lsb-release names a ChromiumOS release: a line
// that starts with a CHROMEOS_RELEASE_ key (the way FydeOS is
// recognised; no FydeOS device has been read).
bool IsFydeOs(std::string_view lsb_release);

// The text of the file at `path` ("" when it cannot be read); the default is
// where the system keeps it. The path is a parameter so a test can use its
// own file.
std::string ReadLsbRelease(const std::string& path = "/etc/lsb-release");

}  // namespace phi_client

#endif  // CLIENT_SECRET_STORE_H_
