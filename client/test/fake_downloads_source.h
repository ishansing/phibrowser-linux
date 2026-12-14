// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_TEST_FAKE_DOWNLOADS_SOURCE_H_
#define CLIENT_TEST_FAKE_DOWNLOADS_SOURCE_H_

#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "client/downloads_model.h"

namespace phi_client {

// The framework's two downloads lists per Browser, and what was asked of it.
// A Browser without a list set has none ("[]").
class FakeDownloadsSource : public DownloadsSource {
 public:
  std::string ListJson(int64_t window_id) override {
    reads.push_back(window_id);
    return lists.count(window_id) ? lists[window_id] : "[]";
  }
  std::string ExtraJson(int64_t window_id) override {
    extra_reads.push_back(window_id);
    return extras.count(window_id) ? extras[window_id] : "[]";
  }
  void Act(int64_t window_id, uint32_t id, const char* verb) override {
    acts.push_back(std::to_string(window_id) + " " + std::to_string(id) + " " +
                   verb);
  }
  std::map<int64_t, std::string> lists;
  std::map<int64_t, std::string> extras;
  std::vector<int64_t> reads;
  std::vector<int64_t> extra_reads;
  std::vector<std::string> acts;
};

}  // namespace phi_client

#endif  // CLIENT_TEST_FAKE_DOWNLOADS_SOURCE_H_
