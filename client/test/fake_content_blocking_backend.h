// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_TEST_FAKE_CONTENT_BLOCKING_BACKEND_H_
#define CLIENT_TEST_FAKE_CONTENT_BLOCKING_BACKEND_H_

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "client/content_blocking.h"

namespace phi_client {

// The framework's content blocking calls, recorded in order. Request ids
// count from 100, so calls[n] has the id 100 + n while nothing is refused.
// It answers nothing by itself: the test hands a reply or a change to
// ContentBlocking (or to the delegate) when and in the order it wants.
class FakeContentBlockingBackend final : public ContentBlockingBackend {
 public:
  // A call's name and its arguments as text, the profile first.
  using Call = std::vector<std::string>;

  int64_t RequestContentBlockingSettings(
      const std::string& profile_id) override {
    return Record({"read", profile_id});
  }
  int64_t SetContentBlockingCategory(const std::string& profile_id,
                                     ContentBlockingCategory category,
                                     bool enabled) override {
    return Record(
        {"category", profile_id, Name(category), enabled ? "on" : "off"});
  }
  int64_t SetContentBlockingList(const std::string& profile_id,
                                 const std::string& list_id,
                                 bool checked) override {
    return Record({"list", profile_id, list_id, checked ? "on" : "off"});
  }
  int64_t AddContentBlockingCustomList(const std::string& profile_id,
                                       const std::string& name,
                                       const std::string& url,
                                       const std::string& rules) override {
    return Record({"add", profile_id, name, url, rules});
  }
  int64_t RemoveContentBlockingCustomList(const std::string& profile_id,
                                          const std::string& list_id) override {
    return Record({"remove", profile_id, list_id});
  }
  int64_t DownloadContentBlockingLists(
      const std::string& profile_id,
      const std::string& list_ids_json) override {
    return Record({"download", profile_id, list_ids_json});
  }

  std::vector<Call> calls;
  int64_t next_id = 100;
  bool refuse = false;  // Every call starts nothing and answers 0.

 private:
  static std::string Name(ContentBlockingCategory category) {
    switch (category) {
      case ContentBlockingCategory::kAds:
        return "ads";
      case ContentBlockingCategory::kCookieBanners:
        return "cookie banners";
      case ContentBlockingCategory::kTrackers:
        return "trackers";
    }
    return "";
  }
  int64_t Record(Call call) {
    calls.push_back(std::move(call));
    return refuse ? 0 : next_id++;
  }
};

}  // namespace phi_client

#endif  // CLIENT_TEST_FAKE_CONTENT_BLOCKING_BACKEND_H_
