// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_TEST_FAKE_UI_POSTER_H_
#define CLIENT_TEST_FAKE_UI_POSTER_H_

#include <algorithm>
#include <cstddef>
#include <vector>

#include "client/ui_channel.h"

namespace phi_client {

// A UiPoster with a manual clock. Tasks are run by the test, on the test's
// thread (the "UI thread"), in due-time order. Can also drop tasks, as the
// framework may at shutdown.
class FakeUiPoster : public UiPoster {
 public:
  // The tasks that never ran, and the dropped ones, run at the end so that
  // their contexts are freed (a real process leaks them at exit; a leak
  // check must not see them). The channels they refer to are shut down.
  ~FakeUiPoster() override {
    RunAll();
    for (Item& item : dropped_) {
      item.task(item.context);
    }
  }
  void PostToUi(void (*task)(void*), void* context, int delay_ms) override {
    pending_.push_back({task, context, now_ + delay_ms, seq_++});
    ++posted_;
  }

  // Runs everything due at the current time, and what that posts if due.
  int RunDue() {
    int ran = 0;
    for (;;) {
      auto due = std::min_element(
          pending_.begin(), pending_.end(), [](const Item& a, const Item& b) {
            return a.at != b.at ? a.at < b.at : a.seq < b.seq;
          });
      if (due == pending_.end() || due->at > now_) {
        return ran;
      }
      Item item = *due;
      pending_.erase(due);
      item.task(item.context);
      ++ran;
    }
  }
  int Advance(int ms) {
    now_ += ms;
    return RunDue();
  }
  // Forgets the pending tasks without running them.
  void Drop() {
    dropped_.insert(dropped_.end(), pending_.begin(), pending_.end());
    pending_.clear();
  }
  // Runs the pending tasks whatever their time (a late run).
  int RunAll() {
    now_ += 1000000;
    return RunDue();
  }
  size_t pending() const { return pending_.size(); }
  int posted() const { return posted_; }

 private:
  struct Item {
    void (*task)(void*);
    void* context;
    int at;
    int seq;
  };
  std::vector<Item> pending_;
  std::vector<Item> dropped_;
  int now_ = 0;
  int seq_ = 0;
  int posted_ = 0;
};

}  // namespace phi_client

#endif  // CLIENT_TEST_FAKE_UI_POSTER_H_
