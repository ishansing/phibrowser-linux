// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_STORE_DATA_CORE_DEVICE_KEY_VAULT_H_
#define CLIENT_STORE_DATA_CORE_DEVICE_KEY_VAULT_H_

#include <functional>
#include <memory>
#include <optional>
#include <string>

#include "client/secret_service_store.h"
#include "client/store/data_core/serial_worker.h"
#include "datacore/sync/ports.h"
#include "datacore/sync/secret.h"

namespace phi_client {

// The account's device private key in the platform's secret store, for the data
// core's sync (the port is datacore/sync/ports.h, DeviceKeyVault). The store is
// chosen once, as the token's is: on FydeOS a file in the account directory,
// <account dir>/sync-device-key, mode 0600; elsewhere the desktop keyring, an
// item named device-x25519-v1:<storage id> (Mac's name, Mac
// AccountDataCore.swift:1114, DeviceKeyStore.swift:21-26) with the keyring
// options' attributes (the user data directory's scope). There is no other
// store and no fallback from the keyring to a file.
//
// The rotation of the key (the port DeviceKeyRotationVault) keeps the candidate
// and the replaced key beside the active one, under Mac's names
// (AccountDataCore.swift:1114-1116): in the keyring the items
// device-x25519-v1:<storage id>:candidate:<reference> and ...:old:<reference>;
// on FydeOS the files <account dir>/sync-device-key.candidate.<R> and
// sync-device-key.old.<R>, where R is the reference with each '/' made '_'. A
// reference that is empty, is "." or "..", or holds a '_' or a byte outside
// [A-Za-z0-9./-] has no file name there: each step for it fails and writes
// nothing. Activation writes the candidate over the active key with one
// replacing write and never deletes the active key, so the active key is the
// old one or the candidate at every moment (Mac's own rule,
// DeviceKeyStore.swift:83-93).
//
// Every call runs on the vault's own worker thread (started at the first
// call) and answers there, never inside the call: the keyring's calls block
// (Mac answers from a detached task, DataCoreEffects.swift:85-90). Every
// step of every vault of the process runs under one process-wide lock, so
// that reading "no key" and creating one are one step of the secret store
// (phi_host.proto, create_device_key). No copy of the key is kept between
// calls: each Read reads the store (Mac AccountDataCore.swift:1109-1112).
// The key leaves only as the KeyRead's SecretBytes; every buffer of ours
// that held it is wiped. Nothing is logged. There is no timer and no retry:
// an unreadable store is asked again only when the caller asks again.
//
// Destruction stops taking calls, drops the calls not yet started (their
// `done` never runs), waits for the one in hand (bounded by the keyring's
// per-call limit, SecretServiceOptions::call_timeout_ms, times the calls of
// one step) and joins the worker. No `done` runs after it returned. A
// `done` must not destroy the vault: it runs on the worker, which the
// destructor joins.
class PlatformDeviceKeyVault final
    : public phi_datacore::sync::DeviceKeyVault,
      public phi_datacore::sync::DeviceKeyRotationVault {
 public:
  struct Config {
    // The account's id as the data core's host knows it
    // (DataCoreAccount::storage_id), in the keyring item's name.
    std::string storage_id;
    // The account's directory (DataCoreAccount::account_dir), for the file.
    std::string account_dir;
    // The text of /etc/lsb-release (IsFydeOs).
    std::string lsb_release;
    // The keyring's options: the user data directory's scope and the
    // thread that must not block (the UI thread).
    SecretServiceOptions keyring;
  };

  explicit PlatformDeviceKeyVault(Config config);
  PlatformDeviceKeyVault(const PlatformDeviceKeyVault&) = delete;
  PlatformDeviceKeyVault& operator=(const PlatformDeviceKeyVault&) = delete;
  ~PlatformDeviceKeyVault() override;

  // DeviceKeyVault. kFound with the bytes as they are kept (any size, also
  // none); kAbsent when the store was read and holds no key; kUnreadable when
  // it could not be read (locked, no default collection, no bus or service or
  // libdbus, a reply against the contract, a file read error). With |create|,
  // and only when the store was read and holds no key, a new key is made and
  // kept with one write and then answered; when that write fails nothing was
  // kept and the answer is kAbsent (Mac DeviceKeyStore.swift:62-63 throws,
  // which DataCoreDeviceKey.swift:48-53 answers missing).
  void Read(bool create,
            std::function<void(phi_datacore::sync::KeyRead)> done) override;

  // Whether the store can be used now, for "Set up sync": on FydeOS always;
  // else whether the keyring answers and is unlocked
  // (SecretServiceStore::Probe). Answered once, on the worker.
  void Availability(std::function<void(bool usable)> done);

  // DeviceKeyRotationVault (Mac AccountDataCore.swift:1171-1198). Each
  // answers once, on the worker, under the process-wide lock.
  //
  // Rotation: the public keys of the active key and of the candidate, and
  // whether a replaced key is kept. nullopt when a store cannot be read, and
  // also when the active key or the candidate is not 32 bytes: Mac cannot read
  // such a key and answers the rotation unavailable
  // (DataCoreSyncCleanup.swift:268-271).
  void Rotation(
      std::string reference,
      std::function<void(std::optional<phi_datacore::sync::RotationView>)> done)
      override;
  // Keeps |key| (32 bytes, else refused) as the candidate unless one is
  // kept already, which stays (true).
  void Stage(std::string reference,
             phi_datacore::sync::SecretBytes key,
             std::function<void(bool)> done) override;
  // Needs a 32-byte candidate, and an active key of 32 bytes or none.
  // Equal keys: true, nothing written. Else the active key is kept as the
  // old one unless one is kept already, then the candidate replaces it.
  void Activate(std::string reference, std::function<void(bool)> done) override;
  // Deletes the old key; none counts as deleted.
  void Retire(std::string reference, std::function<void(bool)> done) override;

 private:
  class Store;

  std::unique_ptr<Store> store_;
  // Declared after |store_|, so that it is joined before the store goes.
  SerialWorker worker_;
};

}  // namespace phi_client

#endif  // CLIENT_STORE_DATA_CORE_DEVICE_KEY_VAULT_H_
