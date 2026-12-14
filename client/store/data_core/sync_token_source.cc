// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/store/data_core/sync_token_source.h"

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <utility>

#include "client/access_controller.h"
#include "client/auth_session.h"

namespace phi_client {

// The Gets whose task has not run yet, by number: whoever takes a `done` out
// (the task, the task's destruction unrun, or the source's destructor)
// answers it, so it is answered once.
struct AuthSyncTokenSource::State {
  std::string sub;
  AuthSession* session = nullptr;
  std::mutex mutex;
  // False once the source's destructor began: a task still queued touches
  // nothing.
  bool alive = true;
  uint64_t next = 1;
  std::map<uint64_t, std::function<void(std::string)>> pending;

  std::function<void(std::string)> Take(uint64_t id) {
    std::lock_guard<std::mutex> lock(mutex);
    auto it = pending.find(id);
    if (it == pending.end()) {
      return nullptr;
    }
    std::function<void(std::string)> done = std::move(it->second);
    pending.erase(it);
    return done;
  }
};

namespace {

// Held by the posted task: answers "" when the task is destroyed without
// having run (the framework dropped it at shutdown).
class GetTask {
 public:
  GetTask(std::shared_ptr<AuthSyncTokenSource::State> state, uint64_t id)
      : state_(std::move(state)), id_(id) {}
  GetTask(const GetTask&) = delete;
  GetTask& operator=(const GetTask&) = delete;
  ~GetTask() {
    if (state_) {
      if (auto done = state_->Take(id_)) {
        done(std::string());
      }
    }
  }

  // On the UI thread.
  void Run() {
    std::shared_ptr<AuthSyncTokenSource::State> state = std::move(state_);
    std::function<void(std::string)> done = state->Take(id_);
    if (!done) {
      return;  // The source is gone and answered it.
    }
    AuthSession* session = state->session;
    const SessionView view = session->View();
    // Mac DataCoreSyncBackend.swift:52-55 (boundToken).
    if (!view.signed_in || view.sub != state->sub) {
      done(std::string());
      return;
    }
    // A refresh may run first; the account is checked again when the token
    // comes, as Mac reads both at once.
    session->GetAccessToken([session, sub = state->sub,
                             done = std::move(done)](std::string token) {
      const SessionView now = session->View();
      done(now.signed_in && now.sub == sub ? std::move(token) : std::string());
    });
  }

 private:
  std::shared_ptr<AuthSyncTokenSource::State> state_;
  uint64_t id_;
};

}  // namespace

AuthSyncTokenSource::AuthSyncTokenSource(std::string sub,
                                         AuthSession* session,
                                         Post post)
    : state_(std::make_shared<State>()), post_(std::move(post)) {
  state_->sub = std::move(sub);
  state_->session = session;
}

AuthSyncTokenSource::~AuthSyncTokenSource() {
  std::map<uint64_t, std::function<void(std::string)>> pending;
  {
    std::lock_guard<std::mutex> lock(state_->mutex);
    state_->alive = false;
    pending.swap(state_->pending);
  }
  for (auto& [id, done] : pending) {
    done(std::string());
  }
}

void AuthSyncTokenSource::Get(std::function<void(std::string)> done) {
  uint64_t id = 0;
  {
    std::lock_guard<std::mutex> lock(state_->mutex);
    id = state_->next++;
    state_->pending.emplace(id, std::move(done));
  }
  // std::function needs a copyable callable: the task is shared, and the
  // last copy's destruction answers an unrun Get.
  auto task = std::make_shared<GetTask>(state_, id);
  if (!post_ || !post_([task] { task->Run(); })) {
    // Refused: answered here (the task copy above goes with this scope).
    if (auto refused = state_->Take(id)) {
      refused(std::string());
    }
  }
}

void AuthSyncTokenSource::Invalidate(std::string token) {
  if (!post_) {
    return;
  }
  post_([state = state_, token = std::move(token)] {
    {
      std::lock_guard<std::mutex> lock(state->mutex);
      if (!state->alive) {
        return;
      }
    }
    state->session->InvalidateAccessToken(token);
  });
}

}  // namespace phi_client
