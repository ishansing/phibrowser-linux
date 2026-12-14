// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_TEST_FAKE_HISTORY_BACKEND_H_
#define CLIENT_TEST_FAKE_HISTORY_BACKEND_H_

#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "client/history_page.h"

namespace phi_client {

// The framework's history calls, recorded. Request ids start at 100.
class FakeHistoryBackend final : public HistoryBackend {
 public:
  struct Query {
    std::string profile;
    std::string json;
  };
  int64_t QueryHistory(const std::string& profile_id,
                       const std::string& query_json) override {
    queries.push_back({profile_id, query_json});
    return refuse ? 0 : next_id++;
  }
  void CancelHistoryRequest(const std::string& profile_id,
                            int64_t request_id) override {
    cancels.emplace_back(profile_id, request_id);
  }
  std::string NormalizeHistoryHost(const std::string& input) override {
    const auto it = hosts.find(input);
    return it == hosts.end() ? "" : it->second;
  }
  int64_t DeleteHistoryVisits(const std::string& profile_id,
                              const std::string& ids_json) override {
    deletes.push_back({profile_id, ids_json});
    return refuse ? 0 : next_id++;
  }
  int64_t ExistingHistoryVisits(const std::string& profile_id,
                                const std::string& ids_json) override {
    existings.push_back({profile_id, ids_json});
    return refuse ? 0 : next_id++;
  }

  int64_t ClearHistoryData(const std::string& profile_id,
                           int period,
                           bool include_site_data) override {
    clears.push_back({profile_id, period, include_site_data});
    return refuse ? 0 : next_id++;
  }

  struct Clear {
    std::string profile;
    int period = 0;
    bool include_site_data = false;
  };
  std::vector<Clear> clears;
  std::vector<Query> queries;
  // DeleteHistoryVisits and ExistingHistoryVisits: the profile and the ids.
  std::vector<Query> deletes;
  std::vector<Query> existings;
  std::vector<std::pair<std::string, int64_t>> cancels;
  std::map<std::string, std::string> hosts;
  int64_t next_id = 100;
  bool refuse = false;
};

}  // namespace phi_client

#endif  // CLIENT_TEST_FAKE_HISTORY_BACKEND_H_
