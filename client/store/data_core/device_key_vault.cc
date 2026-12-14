// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/store/data_core/device_key_vault.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <utility>

#include "client/secret_service_store.h"
#include "client/secret_store.h"
#include "client/store/device_key_crypto.h"
#include "client/store/device_key_files.h"
#include "datacore/sync/ports.h"
#include "datacore/sync/secret.h"

namespace phi_client {

namespace {

using phi_datacore::sync::KeyRead;
using phi_datacore::sync::PublicKey;
using phi_datacore::sync::RotationView;
using phi_datacore::sync::SecretBytes;

// Mac's item: service com.phibrowser.sync.device-key, account
// device-x25519-v1:<account id> (DeviceKeyStore.swift:21-26,
// AccountDataCore.swift:1114); here the item's name.
constexpr char kItemPrefix[] = "device-x25519-v1:";
// The raw 32 bytes, as Mac keeps them.
constexpr char kItemContentType[] = "application/octet-stream";
// In the account directory, as Windows keeps its key file per account
// (phi_key_api_win.h:98-103).
constexpr char kKeyFile[] = "sync-device-key";
constexpr size_t kKeySize = 32;
// The rotation's items, beside the active one (Mac AccountDataCore.swift:
// 1114-1116).
constexpr char kCandidateItem[] = ":candidate:";
constexpr char kOldItem[] = ":old:";
constexpr char kCandidateFile[] = ".candidate.";
constexpr char kOldFile[] = ".old.";

// Every step of every vault of the process holds it: reading "no key" and
// creating one are one step of the secret store (phi_host.proto,
// create_device_key), also for two vaults of one account.
std::mutex& ProcessLock() {
  static std::mutex lock;
  return lock;
}

// The reference in a file name: each '/' made '_'. nullopt for a reference that
// could not be told apart from another one that way, or that is no file name:
// empty, "." or "..", or holding a '_' or a byte outside [A-Za-z0-9./-]. The
// core's form, phi.device.rotation.v1/<64 hex> (phi-store
// data_rotation.rs:423-447), always maps.
std::optional<std::string> FileReference(const std::string& reference) {
  if (reference.empty() || reference == "." || reference == "..") {
    return std::nullopt;
  }
  std::string mapped;
  mapped.reserve(reference.size());
  for (const char c : reference) {
    const bool kept = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                      (c >= '0' && c <= '9') || c == '.' || c == '-';
    if (c == '/') {
      mapped += '_';
    } else if (kept) {
      mapped += c;
    } else {
      return std::nullopt;
    }
  }
  return mapped;
}

void Ignore(std::span<const uint8_t> /*bytes*/) {}

}  // namespace

// The store chosen at construction: the key files on FydeOS, else the
// keyring. Its methods run on the worker, each under the process-wide
// lock.
class PlatformDeviceKeyVault::Store {
 public:
  explicit Store(Config config) {
    if (IsFydeOs(config.lsb_release)) {
      active_ = config.account_dir + "/" + kKeyFile;
    } else {
      keyring_ =
          std::make_unique<SecretServiceStore>(std::move(config.keyring));
      active_ = kItemPrefix + config.storage_id;
    }
  }

  KeyRead Read(bool create) {
    std::lock_guard<std::mutex> lock(ProcessLock());
    KeyRead result;
    result.status = Load(active_, [&](std::span<const uint8_t> bytes) {
      result.key = SecretBytes(bytes);
    });
    if (result.status != KeyRead::Status::kAbsent || !create) {
      return result;
    }
    // Mac DeviceKeyStore.swift:61-63: generate, keep, answer. A write that
    // fails kept nothing: no key, and nothing that could be orphaned.
    KeyBuffer fresh;
    NewDeviceKey(fresh.storage().first<kKeySize>());
    fresh.SetSize(kKeySize);
    if (Write(active_, fresh.bytes())) {
      result.status = KeyRead::Status::kFound;
      result.key = SecretBytes(fresh.bytes());
    }
    return result;
  }

  bool Usable() {
    std::lock_guard<std::mutex> lock(ProcessLock());
    return !keyring_ || keyring_->Probe().usable;
  }

  // Mac DataCoreSyncCleanup.swift:256-258 and AccountDataCore.swift:
  // 1171-1173, 1192-1194.
  std::optional<RotationView> Rotation(const std::string& reference) {
    std::lock_guard<std::mutex> lock(ProcessLock());
    const std::optional<std::string> candidate =
        Where(Slot::kCandidate, reference);
    const std::optional<std::string> old = Where(Slot::kOld, reference);
    if (!candidate || !old) {
      return std::nullopt;
    }
    RotationView view;
    const std::optional<bool> old_kept = Exists(*old);
    if (!PublicOf(active_, &view.current_public) ||
        !PublicOf(*candidate, &view.candidate_public) || !old_kept) {
      return std::nullopt;
    }
    view.old_kept = *old_kept;
    return view;
  }

  // Mac AccountDataCore.swift:1175-1178: the first candidate stays.
  bool Stage(const std::string& reference, std::span<const uint8_t> key) {
    std::lock_guard<std::mutex> lock(ProcessLock());
    const std::optional<std::string> candidate =
        Where(Slot::kCandidate, reference);
    if (!candidate || key.size() != kKeySize) {
      return false;
    }
    const std::optional<bool> staged = Exists(*candidate);
    if (!staged) {
      return false;
    }
    return *staged || Write(*candidate, key);
  }

  // Mac AccountDataCore.swift:1180-1190 for what is kept; how: the candidate
  // replaces the active key in one write, the active key is never deleted (Mac
  // DeviceKeyStore.swift:83-93).
  bool Activate(const std::string& reference) {
    std::lock_guard<std::mutex> lock(ProcessLock());
    const std::optional<std::string> candidate_at =
        Where(Slot::kCandidate, reference);
    const std::optional<std::string> old_at = Where(Slot::kOld, reference);
    if (!candidate_at || !old_at) {
      return false;
    }
    KeyBuffer candidate;
    if (LoadKey(*candidate_at, &candidate) != Got::kKey) {
      return false;
    }
    KeyBuffer current;
    switch (LoadKey(active_, &current)) {
      case Got::kKey:
        break;
      case Got::kNone:
        // No active key: nothing to keep (proto DeviceKeyRotation).
        return Write(active_, candidate.bytes());
      case Got::kNotAKey:
      case Got::kUnreadable:
        return false;
    }
    if (std::ranges::equal(current.bytes(), candidate.bytes())) {
      return true;
    }
    // The first old key kept stays.
    const std::optional<bool> old_kept = Exists(*old_at);
    if (!old_kept || (!*old_kept && !Write(*old_at, current.bytes()))) {
      return false;
    }
    return Write(active_, candidate.bytes());
  }

  // Mac AccountDataCore.swift:1196-1198.
  bool Retire(const std::string& reference) {
    std::lock_guard<std::mutex> lock(ProcessLock());
    const std::optional<std::string> old = Where(Slot::kOld, reference);
    if (!old) {
      return false;
    }
    return keyring_ ? keyring_->Remove(*old) : RemoveKeyFile(*old);
  }

 private:
  enum class Slot { kCandidate, kOld };
  enum class Got { kKey, kNone, kNotAKey, kUnreadable };

  // The item's name or the file's path of |slot| under |reference|.
  std::optional<std::string> Where(Slot slot,
                                   const std::string& reference) const {
    if (keyring_) {
      return active_ + (slot == Slot::kCandidate ? kCandidateItem : kOldItem) +
             reference;
    }
    const std::optional<std::string> mapped = FileReference(reference);
    if (!mapped) {
      return std::nullopt;
    }
    return active_ + (slot == Slot::kCandidate ? kCandidateFile : kOldFile) +
           *mapped;
  }

  KeyRead::Status Load(
      const std::string& where,
      const std::function<void(std::span<const uint8_t>)>& use) {
    if (!keyring_) {
      switch (ReadKeyFile(where, use)) {
        case KeyFileRead::kFound:
          return KeyRead::Status::kFound;
        case KeyFileRead::kAbsent:
          return KeyRead::Status::kAbsent;
        case KeyFileRead::kUnreadable:
          return KeyRead::Status::kUnreadable;
      }
      return KeyRead::Status::kUnreadable;
    }
    switch (keyring_->LoadBytes(where, use)) {
      case LoadStatus::kFound:
        return KeyRead::Status::kFound;
      case LoadStatus::kAbsent:
        return KeyRead::Status::kAbsent;
      case LoadStatus::kError:
        return KeyRead::Status::kUnreadable;
    }
    return KeyRead::Status::kUnreadable;
  }

  // Whether there is an item at |where| (its bytes are not kept); nullopt
  // when the store cannot be read.
  std::optional<bool> Exists(const std::string& where) {
    switch (Load(where, Ignore)) {
      case KeyRead::Status::kFound:
        return true;
      case KeyRead::Status::kAbsent:
        return false;
      case KeyRead::Status::kUnreadable:
        return std::nullopt;
    }
    return std::nullopt;
  }

  // The key at |where| into |key| when it is one (32 bytes).
  Got LoadKey(const std::string& where, KeyBuffer* key) {
    size_t size = 0;
    const KeyRead::Status status =
        Load(where, [&](std::span<const uint8_t> bytes) {
          size = bytes.size();
          if (size == kKeySize) {
            std::ranges::copy(bytes, key->storage().begin());
            key->SetSize(size);
          }
        });
    switch (status) {
      case KeyRead::Status::kFound:
        return size == kKeySize ? Got::kKey : Got::kNotAKey;
      case KeyRead::Status::kAbsent:
        return Got::kNone;
      case KeyRead::Status::kUnreadable:
        return Got::kUnreadable;
    }
    return Got::kUnreadable;
  }

  // The public key of the key at |where| into |out| (none when there is no
  // key); false when it cannot be read or is not a key.
  bool PublicOf(const std::string& where, std::optional<PublicKey>* out) {
    KeyBuffer key;
    switch (LoadKey(where, &key)) {
      case Got::kKey:
        *out = X25519PublicKey(key.bytes().first<kKeySize>());
        return true;
      case Got::kNone:
        return true;
      case Got::kNotAKey:
      case Got::kUnreadable:
        return false;
    }
    return false;
  }

  bool Write(const std::string& where, std::span<const uint8_t> key) {
    return keyring_ ? keyring_->SaveBytes(where, key, kItemContentType)
                    : WriteKeyFile(where, key);
  }

  std::unique_ptr<SecretServiceStore> keyring_;
  // The active key's item name, or its file's path.
  std::string active_;
};

PlatformDeviceKeyVault::PlatformDeviceKeyVault(Config config)
    : store_(std::make_unique<Store>(std::move(config))) {}

PlatformDeviceKeyVault::~PlatformDeviceKeyVault() = default;

void PlatformDeviceKeyVault::Read(
    bool create,
    std::function<void(phi_datacore::sync::KeyRead)> done) {
  worker_.Post(
      [this, create, done = std::move(done)] { done(store_->Read(create)); });
}

void PlatformDeviceKeyVault::Availability(
    std::function<void(bool usable)> done) {
  worker_.Post([this, done = std::move(done)] { done(store_->Usable()); });
}

void PlatformDeviceKeyVault::Rotation(
    std::string reference,
    std::function<void(std::optional<RotationView>)> done) {
  worker_.Post([this, reference = std::move(reference),
                done = std::move(done)] { done(store_->Rotation(reference)); });
}

void PlatformDeviceKeyVault::Stage(std::string reference,
                                   SecretBytes key,
                                   std::function<void(bool)> done) {
  // std::function needs a copyable job: the key is shared by the job's
  // copies, and wiped when the last goes (also when the job is dropped).
  auto held = std::make_shared<SecretBytes>(std::move(key));
  worker_.Post([this, reference = std::move(reference), held = std::move(held),
                done = std::move(done)] {
    const bool kept = store_->Stage(reference, held->bytes());
    held->Wipe();
    done(kept);
  });
}

void PlatformDeviceKeyVault::Activate(std::string reference,
                                      std::function<void(bool)> done) {
  worker_.Post([this, reference = std::move(reference),
                done = std::move(done)] { done(store_->Activate(reference)); });
}

void PlatformDeviceKeyVault::Retire(std::string reference,
                                    std::function<void(bool)> done) {
  worker_.Post([this, reference = std::move(reference),
                done = std::move(done)] { done(store_->Retire(reference)); });
}

}  // namespace phi_client
