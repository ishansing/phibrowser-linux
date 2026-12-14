// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_SECRET_SERVICE_STORE_H_
#define CLIENT_SECRET_SERVICE_STORE_H_

#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "client/secret_store.h"

namespace phi_client {

struct SecretServiceOptions {
  // Empty: the session bus (DBUS_SESSION_BUS_ADDRESS, as libdbus reads it).
  std::string bus_address;
  // libdbus-1, found with dlopen at run time (RTLD_LOCAL); the client links
  // no D-Bus library. Chromium's own D-Bus code talks to the same service
  // the same way (components/os_crypt/async/browser/
  // freedesktop_secret_key_provider.cc).
  std::vector<std::string> sonames = {"libdbus-1.so.3"};
  // Each blocking call to the service is bounded by this.
  int call_timeout_ms = 5000;
  // The thread that must never call the store (the UI thread): a call from
  // it fails at once with a reason, no D-Bus traffic. Default: none. The
  // port is synchronous, so this is how "off the UI thread" is enforced.
  std::thread::id refuse_thread;
  // A secret larger than this is refused on Save and is an error on Load.
  size_t max_secret_bytes = size_t{1024} * 1024;
  // Items are found by these attributes: application, and a name per secret.
  std::string application = "phi-browser";
  // Names the user data directory the items belong to: added as the
  // attribute user_data_dir, so one directory's sign-in and sign-out never
  // touch another's. Empty: no such attribute (the old machine-wide item).
  std::string user_data_scope;
};

// What a load found. kError is not "signed out": the keyring could not be
// read (locked, gone, slow, or it answered with something that is not a
// secret). An item whose secret is empty counts as kAbsent: a refresh token
// is never empty, so there is nothing usable, and Save refuses an empty value
// so that this store never writes one.
enum class LoadStatus { kFound, kAbsent, kError };
struct LoadResult {
  LoadStatus status = LoadStatus::kError;
  std::string value;   // Only for kFound.
  std::string reason;  // For kAbsent (empty secret) and kError; never a secret.
};

struct KeyringProbe {
  bool usable = false;
  // Why not, in words for a log: never a secret.
  std::string reason;
};

// A SecretStore in the desktop keyring, through the Secret Service API
// (org.freedesktop.secrets: GNOME Keyring, KWallet's Secret Service, KeePassXC
// and others). Each secret is one item in the default collection ("login")
// with the attributes application and name.
//
// Blocking: one Save, Load, Remove or Probe is four or five D-Bus round
// trips (session, default collection, lock state, the operation, session
// close), each bounded by call_timeout_ms, so up to five times that; the
// first call also connects to the bus, which has no timeout of its own (a
// stuck socket or an autolaunch can take longer). OpenTokenStore probes the
// same way. Call them off the UI thread. The SecretStore port is synchronous,
// so a caller on the UI thread blocks for that long at worst (an async
// port or a worker would avoid that).
// Thread safe: calls are serialized.
//
// "Usable" is not "the library is there": Probe() asks the service. A keyring
// that is locked (needs a prompt), a missing default collection, no session
// bus, no service, no libdbus are all "not usable", and then Save and Load
// fail and nothing is stored (no keyring, no saving). The
// session is the "plain" algorithm, as Chromium's: the secret crosses the
// user's session bus unencrypted, a bus only the same user may join.
class SecretServiceStore : public SecretStore {
 public:
  explicit SecretServiceStore(SecretServiceOptions options = {});
  ~SecretServiceStore() override;

  KeyringProbe Probe();

  bool Save(const std::string& name, const std::string& value) override;
  // The port's Load: found, or nullopt for both absent and error.
  std::optional<std::string> Load(const std::string& name) override;
  // The same, telling the caller which.
  LoadResult LoadDetailed(const std::string& name);
  bool Remove(const std::string& name) override;

  // The byte path, for a secret that must not pass through a std::string
  // (the data core's device key). LoadBytes calls `use` exactly
  // once with the item's secret, while the service's reply holds it, and
  // answers kFound; an item whose secret is EMPTY is found too, with no
  // bytes (unlike LoadDetailed: a device key that is not a key is not
  // "no key"). kAbsent (no item) and kError (anything else, as for
  // LoadDetailed) never call `use`; `why` (optional) says why for kError,
  // never with a secret or a name in it. `use` runs while the store's calls
  // are serialized: it must not call this store.
  LoadStatus LoadBytes(const std::string& name,
                       const std::function<void(std::span<const uint8_t>)>& use,
                       std::string* why = nullptr);
  // As Save, with these bytes and this content type of the item; an empty
  // value is refused.
  bool SaveBytes(const std::string& name,
                 std::span<const uint8_t> value,
                 std::string_view content_type,
                 std::string* why = nullptr);

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

// What to do on this machine:
//   FydeOS (/etc/lsb-release has CHROMEOS_RELEASE_*): always save, in a
//     file in `cryptohome_dir` (kCryptohome), whatever the keyring is.
//   elsewhere: a usable keyring (kKeyring); else nothing is saved (kNone,
//     `store` null) and `why` says why.
struct TokenStoreChoice {
  TokenStorage storage = TokenStorage::kNone;
  std::unique_ptr<SecretStore> store;
  std::string why;
};
TokenStoreChoice OpenTokenStore(std::string_view lsb_release,
                                const std::string& cryptohome_dir,
                                SecretServiceOptions keyring_options = {});

}  // namespace phi_client

#endif  // CLIENT_SECRET_SERVICE_STORE_H_
