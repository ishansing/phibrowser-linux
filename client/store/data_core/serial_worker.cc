// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/store/data_core/serial_worker.h"

#include <deque>
#include <functional>
#include <mutex>
#include <thread>
#include <utility>

namespace phi_client {

SerialWorker::~SerialWorker() {
  std::deque<std::function<void()>> dropped;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    stopping_ = true;
    dropped.swap(jobs_);
  }
  wake_.notify_all();
  if (thread_.joinable()) {
    thread_.join();
  }
}

void SerialWorker::Post(std::function<void()> job) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (stopping_) {
    return;
  }
  if (!thread_.joinable()) {
    thread_ = std::thread(&SerialWorker::Run, this);
  }
  jobs_.push_back(std::move(job));
  wake_.notify_one();
}

void SerialWorker::Run() {
  for (;;) {
    std::function<void()> job;
    {
      std::unique_lock<std::mutex> lock(mutex_);
      wake_.wait(lock, [this] { return stopping_ || !jobs_.empty(); });
      if (stopping_) {
        return;
      }
      job = std::move(jobs_.front());
      jobs_.pop_front();
    }
    job();
  }
}

}  // namespace phi_client
