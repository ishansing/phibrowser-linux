// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_STORE_DATA_CORE_SERIAL_WORKER_H_
#define CLIENT_STORE_DATA_CORE_SERIAL_WORKER_H_

#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>

namespace phi_client {

// One thread of its own that runs the jobs posted to it one after another,
// in order, never inside Post: for the sync ports whose calls block on the
// disk or the keyring (the device key vault, the cleanup record). The
// thread starts at the first job. Destruction stops taking jobs, drops the
// jobs not yet started (destroyed on the destroying thread; they never
// run), waits for the job in hand and joins the thread. A job must not
// destroy its worker.
class SerialWorker {
 public:
  SerialWorker() = default;
  SerialWorker(const SerialWorker&) = delete;
  SerialWorker& operator=(const SerialWorker&) = delete;
  ~SerialWorker();

  // Queues |job|; dropped when the worker is being destroyed.
  void Post(std::function<void()> job);

 private:
  void Run();

  std::mutex mutex_;
  std::condition_variable wake_;
  std::deque<std::function<void()>> jobs_;
  bool stopping_ = false;
  std::thread thread_;
};

}  // namespace phi_client

#endif  // CLIENT_STORE_DATA_CORE_SERIAL_WORKER_H_
