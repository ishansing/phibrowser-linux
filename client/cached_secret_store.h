// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_CACHED_SECRET_STORE_H_
#define CLIENT_CACHED_SECRET_STORE_H_

#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "client/secret_service_store.h"
#include "client/secret_store.h"

namespace phi_client {

// A keyring behind a memory copy. The keyring is opened and
// read once on a worker thread; Load answers from the copy afterwards; Save
// and Remove change the copy at once and are done at the keyring by the
// worker, in order. The synchronous SecretStore port of the core is
// unchanged: no caller waits for the keyring after the first read.
//
// The wait for the first read is the caller's: WaitForFirstRead blocks until
// the keyring was opened (probed) and the `names` were read. What bounds it
// is the keyring client's own bound per D-Bus call (SecretServiceOptions::
// call_timeout_ms) times the calls of an open and of a read; there is no
// other deadline here. A locked keyring or one without a default collection
// is "not usable": nothing is asked of the user.
// What a write came to, told to the owner on its thread (SetOutcomeHandler).
enum class WriteOutcome {
  kWritten,           // A save or a remove worked: any earlier message is moot.
  kSaveFailed,        // The keyring refused a save: not kept for next start.
  kSessionMayReturn,  // A sign-out could neither remove the token nor
                      // overwrite it: the old session may come back.
};

class CachedSecretStore final : public SecretStore {
 public:
  // Runs on the worker: finds out what the machine offers and returns the
  // store (null when nothing can be saved).
  using Opener = std::function<TokenStoreChoice()>;
  // Runs `task` on the thread that owns the client (the UI thread). Null:
  // the task runs on the worker.
  // May be called from any thread: the framework's PostTask is not, so the
  // client's UiChannel (Post) is the usual one.
  using Poster = std::function<void(std::function<void()> task)>;
  // The caller's own bookkeeping around the writes: `begin` runs on the
  // caller's thread when a write is queued, `end` is posted when it is done
  // (the UiChannel only runs its tasks while someone holds it: Retain/Release).
  struct WriteHooks {
    std::function<void()> begin;
    std::function<void()> end;
  };

  // `names` are read after the open; `tombstone` is what a name is
  // overwritten with when the keyring cannot remove it (a value Restore reads
  // as signed out, so a session cannot come back at the next start).
  CachedSecretStore(Opener open,
                    std::vector<std::string> names,
                    std::string tombstone,
                    Poster post_to_owner,
                    WriteHooks hooks = {});
  // Lets the queued writes finish, then ends the worker.
  ~CachedSecretStore() override;

  // Blocks until the first read is done. The owner calls it before it decides
  // what to show.
  void WaitForFirstRead();
  // After the wait: what is saved, and why.
  TokenStorage storage() const;
  const std::string& why() const;

  // Called, via the poster, after each write has been tried.
  void SetOutcomeHandler(std::function<void(WriteOutcome)> handler);

  // Blocks until every write queued so far was tried at the keyring. For the
  // sign-out (the page is told "signed out" only after) and for the end of the
  // process. What bounds it is the keyring client's own per-call limit
  // (SecretServiceOptions::call_timeout_ms) times the calls of the writes.
  void Flush();

  // With no keyring at start, true means the save is queued and the keyring
  // is looked at again on the worker; it may still end unsaved.
  bool Save(const std::string& name, const std::string& value) override;
  std::optional<std::string> Load(const std::string& name) override;
  bool Remove(const std::string& name) override;

 private:
  void SavePendingWithReopen();
  void RemoveFromKeyring(const std::string& name);
  void Run();
  void Enqueue(std::function<void(SecretStore*)> work);
  void PostToOwner(std::function<void()> task);
  void Report(WriteOutcome outcome);

  const Opener open_;
  const std::vector<std::string> names_;
  const std::string tombstone_;
  const Poster post_;
  const WriteHooks hooks_;

  mutable std::mutex mutex_;
  std::condition_variable wake_;
  std::condition_variable idle_;
  bool ready_ = false;
  bool stop_ = false;
  bool busy_ = false;  // The worker is inside a write.
  // Values saved while no keyring was usable, and whether a job that re-opens
  // the keyring and saves them is waiting (at most one is).
  struct Pending {
    std::string value;
    uint64_t gen = 0;  // removed_gen_ of the name when the value was queued.
  };
  std::map<std::string, Pending> pending_;
  // Counts the Removes of a name made with no keyring: a queued value whose
  // count has moved on lost to a sign-out and is not written.
  std::map<std::string, uint64_t> removed_gen_;
  // Names to remove from the keyring once it is usable.
  std::set<std::string> remove_pending_;
  bool reopen_queued_ = false;
  TokenStorage storage_ = TokenStorage::kNone;
  std::string why_;
  std::map<std::string, std::string> copy_;
  std::deque<std::function<void(SecretStore*)>> queue_;
  std::unique_ptr<SecretStore> store_;  // The worker's; read by no other.
  std::function<void(WriteOutcome)> on_outcome_;
  std::thread worker_;
};

}  // namespace phi_client

#endif  // CLIENT_CACHED_SECRET_STORE_H_
