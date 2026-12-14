// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/cached_secret_store.h"

#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "client/secret_service_store.h"
#include "client/secret_store.h"

namespace phi_client {

CachedSecretStore::CachedSecretStore(Opener open,
                                     std::vector<std::string> names,
                                     std::string tombstone,
                                     Poster post_to_owner,
                                     WriteHooks hooks)
    : open_(std::move(open)),
      names_(std::move(names)),
      tombstone_(std::move(tombstone)),
      post_(std::move(post_to_owner)),
      hooks_(std::move(hooks)),
      worker_([this] { Run(); }) {}

CachedSecretStore::~CachedSecretStore() {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    stop_ = true;
  }
  wake_.notify_all();
  worker_.join();
}

void CachedSecretStore::Run() {
  TokenStoreChoice choice = open_();
  store_ = std::move(choice.store);
  SecretStore* const first = store_.get();
  std::map<std::string, std::string> read;
  if (first && choice.storage == TokenStorage::kKeyring) {
    for (const std::string& name : names_) {
      if (std::optional<std::string> value = first->Load(name)) {
        read[name] = std::move(*value);
      }
    }
  }
  {
    std::lock_guard<std::mutex> lock(mutex_);
    storage_ = first ? choice.storage : TokenStorage::kNone;
    why_ = std::move(choice.why);
    copy_ = std::move(read);
    ready_ = true;
  }
  wake_.notify_all();
  for (;;) {
    std::function<void(SecretStore*)> work;
    {
      std::unique_lock<std::mutex> lock(mutex_);
      wake_.wait(lock, [this] { return stop_ || !queue_.empty(); });
      if (queue_.empty()) {
        return;  // Stopped, nothing left to write.
      }
      work = std::move(queue_.front());
      queue_.pop_front();
      busy_ = true;
    }
    work(store_.get());
    if (hooks_.end) {
      PostToOwner(hooks_.end);
    }
    {
      std::lock_guard<std::mutex> lock(mutex_);
      busy_ = false;
    }
    idle_.notify_all();
  }
}

void CachedSecretStore::WaitForFirstRead() {
  std::unique_lock<std::mutex> lock(mutex_);
  wake_.wait(lock, [this] { return ready_; });
}

TokenStorage CachedSecretStore::storage() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return storage_;
}

const std::string& CachedSecretStore::why() const {
  return why_;
}

void CachedSecretStore::SetOutcomeHandler(
    std::function<void(WriteOutcome)> handler) {
  std::lock_guard<std::mutex> lock(mutex_);
  on_outcome_ = std::move(handler);
}

void CachedSecretStore::Flush() {
  std::unique_lock<std::mutex> lock(mutex_);
  idle_.wait(lock, [this] { return queue_.empty() && !busy_; });
}

void CachedSecretStore::PostToOwner(std::function<void()> task) {
  if (post_) {
    post_(std::move(task));
  } else {
    task();
  }
}

void CachedSecretStore::Enqueue(std::function<void(SecretStore*)> work) {
  if (hooks_.begin) {
    hooks_.begin();
  }
  {
    std::lock_guard<std::mutex> lock(mutex_);
    queue_.push_back(std::move(work));
  }
  wake_.notify_all();
}

void CachedSecretStore::Report(WriteOutcome outcome) {
  std::function<void(WriteOutcome)> handler;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    handler = on_outcome_;
  }
  if (handler) {
    PostToOwner([handler, outcome] { handler(outcome); });
  }
}

bool CachedSecretStore::Save(const std::string& name,
                             const std::string& value) {
  bool reopen = false;
  bool queue_job = false;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    reopen = storage_ != TokenStorage::kKeyring;
    if (!reopen) {
      copy_[name] = value;
    } else {
      // Newest value wins; one waiting job serves every Save made before it
      // starts (a probe is up to five D-Bus calls, so one per Save would
      // stack N of them in front of the exit flush).
      pending_[name] = Pending{value, removed_gen_[name]};
      queue_job = !reopen_queued_;
      reopen_queued_ = true;
    }
  }
  if (reopen) {
    // No keyring at start: look again on the worker, now that a sign-in has
    // something to keep; it may have been unlocked since. Nothing is
    // asked of the user. Still unusable: nothing is saved and nothing is
    // said, as before. The start-up read is not touched.
    if (queue_job) {
      Enqueue([this](SecretStore*) { SavePendingWithReopen(); });
    }
    return true;
  }
  Enqueue([this, name, value](SecretStore* store) {
    Report(store && store->Save(name, value) ? WriteOutcome::kWritten
                                             : WriteOutcome::kSaveFailed);
  });
  return true;
}

void CachedSecretStore::SavePendingWithReopen() {
  std::map<std::string, Pending> pending;
  bool have_keyring = false;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    reopen_queued_ = false;  // A Save from now on queues the next job.
    pending.swap(pending_);
    have_keyring = storage_ == TokenStorage::kKeyring;
  }
  if (!have_keyring) {
    TokenStoreChoice choice = open_();
    if (!choice.store || choice.storage != TokenStorage::kKeyring) {
      return;
    }
    store_ = std::move(choice.store);
    std::lock_guard<std::mutex> lock(mutex_);
    storage_ = TokenStorage::kKeyring;
    why_ = std::move(choice.why);
  }
  // Removes that came while there was no keyring (or while this job ran) go
  // first: an item an earlier run left there must go too.
  std::set<std::string> removes;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    removes.swap(remove_pending_);
  }
  for (const std::string& name : removes) {
    RemoveFromKeyring(name);
  }
  for (const auto& [name, entry] : pending) {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      // A Remove made after this value was queued wins over it.
      if (removed_gen_[name] != entry.gen) {
        continue;
      }
      copy_[name] = entry.value;
    }
    Report(store_->Save(name, entry.value) ? WriteOutcome::kWritten
                                           : WriteOutcome::kSaveFailed);
  }
}

void CachedSecretStore::RemoveFromKeyring(const std::string& name) {
  if (store_->Remove(name)) {
    Report(WriteOutcome::kWritten);
    return;
  }
  // A session that stays in the keyring would sign the user in again at the
  // next start: overwrite it with the marker.
  Report(store_->Save(name, tombstone_) ? WriteOutcome::kWritten
                                        : WriteOutcome::kSessionMayReturn);
}

std::optional<std::string> CachedSecretStore::Load(const std::string& name) {
  std::lock_guard<std::mutex> lock(mutex_);
  auto it = copy_.find(name);
  if (it == copy_.end()) {
    return std::nullopt;
  }
  return it->second;
}

bool CachedSecretStore::Remove(const std::string& name) {
  bool queue_job = false;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (storage_ != TokenStorage::kKeyring) {
      // No keyring yet: a re-open that is running or may come later must not
      // write this name's older value, and a keyring that has become usable
      // may hold an item an earlier run left, which goes too.
      pending_.erase(name);
      ++removed_gen_[name];
      remove_pending_.insert(name);
      queue_job = !reopen_queued_;
      reopen_queued_ = true;
    } else {
      copy_.erase(name);
    }
  }
  if (queue_job) {
    Enqueue([this](SecretStore*) { SavePendingWithReopen(); });
    return true;
  }
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (storage_ != TokenStorage::kKeyring) {
      return true;  // The job that is waiting applies it.
    }
  }
  Enqueue([this, name](SecretStore* store) {
    if (!store) {
      return;
    }
    RemoveFromKeyring(name);
  });
  return true;
}

}  // namespace phi_client
