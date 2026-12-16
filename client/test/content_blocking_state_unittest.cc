// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The framework's content blocking settings JSON, read into the client's
// state (phi_framework_api.h, RequestContentBlockingSettings).

#include "client/content_blocking_state.h"

#include <string>
#include <vector>

#include "gtest/gtest.h"

namespace phi_client {
namespace {

using Status = ContentBlockingState::Status;

TEST(ContentBlockingStateTest, ReadsTheSwitchesTheStatusAndTheLists) {
  const ContentBlockingState state = ParseContentBlockingState(R"({
        "blockAds":true,"blockCookieBanners":false,"blockTrackers":true,
        "status":"degraded","statusDetail":"bad rule",
        "sessionBlockedCount":12,"generationId":5000000000,
        "lastBuildLog":"2 network rules",
        "siteExceptions":["example.com","example.org"],
        "lists":[
          {"id":"easylist","category":"ads","name":"","custom":false,
           "homepage":"https://easylist.to","license":"GPL","langs":["de"],
           "sourceUrl":"","checked":true,"defaultChecked":true,
           "available":false,"downloading":true,"downloadedBytes":3000000000,
           "totalBytes":4000000000,"fetchedAt":0,"lastError":"timed out"},
          {"id":"custom-1","category":"custom","name":"Mine","custom":true,
           "homepage":"","license":"","langs":[],
           "sourceUrl":"http://127.0.0.1/list.txt","checked":false,
           "defaultChecked":true,"available":true,"downloading":false,
           "downloadedBytes":0,"totalBytes":-1,
           "fetchedAt":1765871999123.5,"lastError":""}]})")
                                         .value_or(ContentBlockingState());
  EXPECT_TRUE(state.block_ads);
  EXPECT_FALSE(state.block_cookie_banners);
  EXPECT_TRUE(state.block_trackers);
  EXPECT_EQ(state.status, Status::kDegraded);
  EXPECT_EQ(state.status_detail, "bad rule");
  EXPECT_EQ(state.generation_id, 5000000000);
  EXPECT_EQ(state.site_exceptions,
            (std::vector<std::string>{"example.com", "example.org"}));
  ASSERT_EQ(state.lists.size(), 2u);

  const ContentBlockingList& catalog = state.lists[0];
  EXPECT_EQ(catalog.id, "easylist");
  EXPECT_EQ(catalog.category, "ads");
  EXPECT_EQ(catalog.name, "");
  EXPECT_FALSE(catalog.custom);
  EXPECT_EQ(catalog.source_url, "");
  EXPECT_EQ(catalog.homepage, "https://easylist.to");
  EXPECT_EQ(catalog.license, "GPL");
  EXPECT_TRUE(catalog.checked);
  EXPECT_FALSE(catalog.available);
  EXPECT_TRUE(catalog.downloading);
  EXPECT_EQ(catalog.downloaded_bytes, 3000000000);
  EXPECT_EQ(catalog.total_bytes, 4000000000);
  EXPECT_EQ(catalog.fetched_at_ms, 0);
  EXPECT_EQ(catalog.last_error, "timed out");

  const ContentBlockingList& custom = state.lists[1];
  EXPECT_EQ(custom.id, "custom-1");
  EXPECT_EQ(custom.category, "custom");
  EXPECT_EQ(custom.name, "Mine");
  EXPECT_TRUE(custom.custom);
  EXPECT_EQ(custom.source_url, "http://127.0.0.1/list.txt");
  EXPECT_EQ(custom.homepage, "");
  EXPECT_EQ(custom.license, "");
  EXPECT_FALSE(custom.checked);
  EXPECT_TRUE(custom.available);
  EXPECT_FALSE(custom.downloading);
  EXPECT_EQ(custom.total_bytes, -1);
  EXPECT_EQ(custom.fetched_at_ms, 1765871999123);
  EXPECT_EQ(custom.last_error, "");
}

TEST(ContentBlockingStateTest, NamesEveryStatus) {
  const auto status = [](const std::string& name) {
    return ParseContentBlockingState(R"({"status":")" + name + "\"}")
        .value()
        .status;
  };
  EXPECT_EQ(status("active"), Status::kActive);
  EXPECT_EQ(status("building"), Status::kBuilding);
  EXPECT_EQ(status("degraded"), Status::kDegraded);
  EXPECT_EQ(status("disabled"), Status::kDisabled);
  EXPECT_EQ(status("no_lists"), Status::kNoLists);
  EXPECT_EQ(status("something new"), Status::kDisabled);
}

TEST(ContentBlockingStateTest, WhatIsMissingOrOfAnotherTypeIsTheDefault) {
  EXPECT_EQ(ParseContentBlockingState("{}"), ContentBlockingState());
  const ContentBlockingState state =
      ParseContentBlockingState(
          R"({"blockAds":1,"status":2,"generationId":1e300,"future":{"a":[]},)"
          R"("siteExceptions":[3,"example.com"],)"
          R"("lists":[7,{"category":"ads"},{"id":"a","totalBytes":"big"}]})")
          .value_or(ContentBlockingState());
  ContentBlockingState expected;
  expected.site_exceptions = {"example.com"};
  expected.lists.resize(1);
  expected.lists[0].id = "a";
  EXPECT_EQ(state, expected);
  EXPECT_EQ(state.lists[0].total_bytes, -1);
}

TEST(ContentBlockingStateTest, AHomepageOrLicenceThatIsNoTextIsNone) {
  const ContentBlockingState state =
      ParseContentBlockingState(
          R"({"lists":[{"id":"a","homepage":1,"license":[]},{"id":"b"}]})")
          .value_or(ContentBlockingState());
  ASSERT_EQ(state.lists.size(), 2u);
  for (const ContentBlockingList& list : state.lists) {
    EXPECT_EQ(list.homepage, "") << list.id;
    EXPECT_EQ(list.license, "") << list.id;
  }
}

TEST(ContentBlockingStateTest, ATextThatIsNoJsonObjectIsNoState) {
  EXPECT_FALSE(ParseContentBlockingState(""));
  EXPECT_FALSE(ParseContentBlockingState("unknown profile"));
  EXPECT_FALSE(ParseContentBlockingState("[]"));
  EXPECT_FALSE(ParseContentBlockingState(R"({"blockAds":true)"));
}

}  // namespace
}  // namespace phi_client
