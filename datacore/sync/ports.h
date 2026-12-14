// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef DATACORE_SYNC_PORTS_H_
#define DATACORE_SYNC_PORTS_H_

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "datacore/runtime/core_api.h"
#include "datacore/sync/secret.h"

namespace phi_datacore::sync {

// What the platform gives the sync host layer. The structs carry no host_v1
// type, so that a platform's implementation needs no codec.

// Where the sync layer keeps its state: tasks run one after another, in the
// order they were posted, never two at once and never inside Post. Post may be
// called from any thread; false means the sequence takes no more tasks (|task|
// never runs). The sequence must outlive every callback the layer gave a port.
class SyncSequence {
 public:
  virtual ~SyncSequence() = default;
  virtual bool Post(std::function<void()> task) = 0;
};

// One request of the core's `http` effect (phi_host.proto, HttpRequest),
// with the header fields the layer fixed: Cache-Control: no-cache for a GET,
// Content-Type when there is a body. The platform sends it to its sync host
// with the account's bearer token and its own time limits, keeps no cookies,
// answers nothing from a cache and follows no redirect.
struct HttpCall {
  std::string method;  // "GET", "PUT", "POST" or "PATCH".
  std::string path;    // As the core gave it, query included.
  std::optional<std::string> body;
  std::vector<std::pair<std::string, std::string>> headers;

  bool operator==(const HttpCall&) const = default;
};

// What came back. |responded| is false for no connection, a timeout, no
// token, or an answer over the platform's read limit; otherwise |status|,
// |body| and every Date and Retry-After field are as they came.
struct HttpResult {
  bool responded = false;
  uint32_t status = 0;
  std::string body;
  std::vector<std::string> date;
  std::vector<std::string> retry_after;
};

class HttpPort {
 public:
  virtual ~HttpPort() = default;
  // |done| may be called from any thread, inside Send, late, more than
  // once, or never; the layer answers the effect at most once.
  virtual void Send(HttpCall call, std::function<void(HttpResult)> done) = 0;
};

// The head of an answer of the invalidation stream: its status and every
// Content-Type, Date and Retry-After field, one value each, as they came
// (phi_host.proto, StreamHead).
struct StreamResponseHead {
  uint32_t status = 0;
  std::vector<std::string> content_type;
  std::vector<std::string> date;
  std::vector<std::string> retry_after;
};

// What one connection of the stream reports, in its order. The layer's own
// object: each call may come from any thread, also inside StreamPort::Open
// and after StreamPort::Close (the layer then ignores it).
class StreamEvents {
 public:
  virtual ~StreamEvents() = default;
  virtual void OnHead(StreamResponseHead head) = 0;
  // A part of the body, as it was read.
  virtual void OnBytes(std::string bytes) = 0;
  // After a head: the body ended, or the connection failed.
  virtual void OnEnded() = 0;
  // Before a head: no connection, a timeout, or no token.
  virtual void OnNoResponse() = 0;
};

// The invalidation stream's connections (phi_host.proto,
// OpenInvalidationStream). Open sends |call| (a GET with the fields the
// layer fixed: Accept: text/event-stream) to the sync host with the bearer
// token and the platform's connect limit, keeps no cookies, answers nothing
// from a cache, follows no redirect and keeps the connection open after a
// 200; it returns the connection's id. Close ends that connection; it is
// idempotent.
class StreamPort {
 public:
  virtual ~StreamPort() = default;
  virtual uint64_t Open(HttpCall call,
                        std::shared_ptr<StreamEvents> events) = 0;
  virtual void Close(uint64_t id) = 0;
};

// Told of every answer of the layer's own that the core refused, for the
// platform's log: the effect's kind and the status, nothing of its token,
// path, query or body (Mac DataCoreEffects.swift:29-32). Called on the
// sequence.
class SyncNotes {
 public:
  virtual ~SyncNotes() = default;
  virtual void OnAnswerRefused(std::string_view kind,
                               runtime::CoreStatus status) = 0;
};

// What the platform's secret store answered for the device key of the
// account: kFound with the key (the platform's raw form, 32 bytes for a
// good one), kAbsent when the store was read and holds no key, and
// kUnreadable when the store could not be read now (locked, no default
// collection, the service gone): no answer about the key at all.
struct KeyRead {
  enum class Status { kFound, kAbsent, kUnreadable };
  Status status = Status::kUnreadable;
  SecretBytes key;  // With kFound.
};

// The account's device private key in the platform's secret store. Read with
// |create| = false reads the key; with true it reads it and, only when the
// store was read and holds no key, creates one and keeps it there before
// answering (phi_host.proto, create_device_key: "Reading and creating are one
// step of the secret store: two answers never name two keys"); kUnreadable
// never creates. |done| may be called from any thread, inside Read, late, more
// than once, or never; the layer takes the first answer of each Read and wipes
// every key it is given.
class DeviceKeyVault {
 public:
  virtual ~DeviceKeyVault() = default;
  virtual void Read(bool create, std::function<void(KeyRead)> done) = 0;
};

// Told, on the sequence, when the layer starts holding device-key effects
// because the store was unreadable (true) and when it holds none any more
// (false). The client's sync host binds it to
// SyncStateModel::SetKeyStoreLocked.
class KeyStoreListener {
 public:
  virtual ~KeyStoreListener() = default;
  virtual void OnKeyStoreUnreadable(bool unreadable) = 0;
};

// The X25519 public key of a device key, 32 bytes.
using PublicKey = std::array<uint8_t, 32>;

// The public keys of what the platform's secret store holds for one
// rotation of the device key: the active key, the candidate staged under
// the rotation's reference, and whether the key the activation replaced is
// still kept under that reference.
struct RotationView {
  std::optional<PublicKey> current_public;
  std::optional<PublicKey> candidate_public;
  bool old_kept = false;

  bool operator==(const RotationView&) const = default;
};

// The rotation of the account's device key in the platform's secret store
// (phi_host.proto, device_key_rotation; Mac AccountDataCore.swift,
// DataCoreKeychainDeviceKeys, stage / activate / hasOld / retire). A separate
// interface from DeviceKeyVault, so that a vault that only reads stays whole;
// the same platform object usually implements both. Each |done| may be called
// from any thread, inside the call, late, more than once, or never; the layer
// takes the first answer.
class DeviceKeyRotationVault {
 public:
  virtual ~DeviceKeyRotationVault() = default;
  // What the store holds for |reference|; nullopt when it cannot be read.
  virtual void Rotation(
      std::string reference,
      std::function<void(std::optional<RotationView>)> done) = 0;
  // Keeps |key| (the new private key, 32 bytes) as the candidate under
  // |reference|, unless one is staged there already: the first one stays.
  // The store keeps no other copy and wipes |key|. false: not kept.
  virtual void Stage(std::string reference,
                     SecretBytes key,
                     std::function<void(bool)> done) = 0;
  // Makes the candidate under |reference| the active key; the replaced key
  // is kept under |reference| (the first one kept stays) until Retire. With
  // no active key there is nothing to keep. false: nothing changed.
  virtual void Activate(std::string reference,
                        std::function<void(bool)> done) = 0;
  // Deletes the replaced key kept under |reference|; one that is absent
  // counts as deleted. false: not deleted.
  virtual void Retire(std::string reference,
                      std::function<void(bool)> done) = 0;
};

// The layer's durable record of the cleanup of one account's sync state
// (Mac DataCoreSyncCleanup.swift:50-99, DataCoreCleanupRecord): the barrier
// of quiesce_sync, the receipts of the artifact removals, and the cleanup
// work to send again while it is pending (host_v1::SyncCleanupMode). It
// holds no key.
struct CleanupRecord {
  struct Barrier {
    std::string reference;
    int64_t epoch = 0;

    bool operator==(const Barrier&) const = default;
  };

  std::optional<Barrier> barrier;
  std::vector<std::string> receipts;
  std::optional<int32_t> pending_mode;

  bool operator==(const CleanupRecord&) const = default;
};

// Where the platform keeps the CleanupRecord (a file beside the core's control
// directory, replaced atomically). Read gives the record (an empty one when
// there is none yet), nullopt when it cannot be read. Update reads the record,
// applies |change| and writes the result durably before
// |done|(true); a record it cannot read or write is left as it is and
// answers false. Calls are applied one after another, in order. Callable
// from any thread; |change| and |done| may run on any thread, |done| inside
// the call, late, more than once, or never.
class CleanupRecordStore {
 public:
  virtual ~CleanupRecordStore() = default;
  virtual void Read(std::function<void(std::optional<CleanupRecord>)> done) = 0;
  virtual void Update(std::function<void(CleanupRecord&)> change,
                      std::function<void(bool)> done) = 0;
};

// The app's durable record of a replace of the device's data by the account's
// (Mac DataCoreReplaceRecord, MACDC
// Sources/DataCore/DataCoreReplace.swift:14-58): the operation and the Profiles
// the work names (the same two again resume it), and whether the core answered
// REPLACED. It holds nothing secret.
struct ReplaceRecord {
  // The 16 bytes of ReplaceLocalData.operation.
  std::string operation;
  // The native ids of the Profiles the work names.
  std::vector<std::string> profiles;
  bool replaced = false;

  bool operator==(const ReplaceRecord&) const = default;
};

// A read of the ReplaceRecord: |readable| false when the record is there
// and cannot be read (Mac's read throws); otherwise |record|, nullopt when
// there is none.
struct ReplaceRecordRead {
  bool readable = false;
  std::optional<ReplaceRecord> record;

  bool operator==(const ReplaceRecordRead&) const = default;
};

// Where the platform keeps the ReplaceRecord (a file in the account's
// directory, replaced atomically). Write replaces the record durably;
// Remove deletes it (one that is absent counts as removed); each answers
// whether it did. Calls are applied one after another, in order. Callable
// from any thread; |done| may run on any thread, once, or never when the
// store is destroyed first.
class ReplaceRecordStore {
 public:
  virtual ~ReplaceRecordStore() = default;
  virtual void Read(std::function<void(ReplaceRecordRead)> done) = 0;
  virtual void Write(ReplaceRecord record, std::function<void(bool)> done) = 0;
  virtual void Remove(std::function<void(bool)> done) = 0;
};

}  // namespace phi_datacore::sync

#endif  // DATACORE_SYNC_PORTS_H_
