// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/store/data_core/sync_sequence.h"

#include <atomic>
#include <functional>
#include <mutex>
#include <thread>
#include <utility>

namespace phi_client::data_core {

ThreadSyncSequence::~ThreadSyncSequence() {
  Stop();
  if (thread_.joinable()) {
    thread_.join();
  }
}

bool ThreadSyncSequence::Post(std::function<void()> task) {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (stopped_) {
      return false;
    }
    tasks_.push_back(std::move(task));
    if (!thread_.joinable()) {
      thread_ = std::thread([this] { Run(); });
    }
  }
  wake_.notify_one();
  return true;
}

void ThreadSyncSequence::Stop() {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    stopped_ = true;
  }
  wake_.notify_one();
}

void ThreadSyncSequence::Run() {
  for (;;) {
    std::function<void()> task;
    {
      std::unique_lock<std::mutex> lock(mutex_);
      wake_.wait(lock, [this] { return stopped_ || !tasks_.empty(); });
      if (stopped_) {
        return;
      }
      task = std::move(tasks_.front());
      tasks_.pop_front();
    }
    task();
  }
}

namespace {

// Set once the process's sequence was made.
std::atomic<ThreadSyncSequence*>& MadeSequence() {
  static std::atomic<ThreadSyncSequence*> made{nullptr};
  return made;
}

}  // namespace

ThreadSyncSequence& ProcessSyncSequence() {
  // Never destroyed: other threads post to it until the process ends.
  static ThreadSyncSequence* const kSequence = [] {
    auto* sequence = new ThreadSyncSequence();
    MadeSequence().store(sequence);
    return sequence;
  }();
  return *kSequence;
}

void StopProcessSyncSequence() {
  if (ThreadSyncSequence* sequence = MadeSequence().load()) {
    sequence->Stop();
  }
}

}  // namespace phi_client::data_core
