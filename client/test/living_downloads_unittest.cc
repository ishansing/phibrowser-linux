// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Which downloads of a Phi window have a toast (client/living_downloads.h;
// Mac
// LivingDownloadsListView.swift:150-158, DownloadsManager.swift:224-229; the
// silent first read: Windows phi_download_indicator.h:57-90).

#include "client/living_downloads.h"

#include <cstdint>
#include <string>
#include <vector>

#include "client/downloads_model.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

constexpr int64_t kNow = 1795605760000;

DownloadRow Row(uint32_t id,
                DownloadState state = DownloadState::kInProgress,
                int64_t start_ms = 0) {
  DownloadRow row;
  row.id = id;
  row.name = "f" + std::to_string(id);
  row.state = state;
  row.start_ms = start_ms;
  return row;
}

std::vector<uint32_t> Ids(const LivingDownloads& living) {
  std::vector<uint32_t> ids;
  ids.reserve(living.toasts().size());
  for (const DownloadRow& row : living.toasts()) {
    ids.push_back(row.id);
  }
  return ids;
}

// What is there when the Phi window appears is not new, even a
// download that is still running.
TEST(LivingDownloadsTest, TheFirstReadOnlyRecords) {
  LivingDownloads living;
  EXPECT_FALSE(living.started());
  living.Start({Row(1), Row(2, DownloadState::kComplete, kNow)});
  EXPECT_TRUE(living.started());
  EXPECT_TRUE(living.toasts().empty());
  EXPECT_FALSE(
      living.Update({Row(1), Row(2, DownloadState::kComplete, kNow)}, kNow));
  EXPECT_TRUE(living.toasts().empty());
}

// An update before the first read is that first read.
TEST(LivingDownloadsTest, AnUpdateBeforeTheStartOnlyRecords) {
  LivingDownloads living;
  EXPECT_FALSE(living.Update({Row(1)}, kNow));
  EXPECT_TRUE(living.started());
  EXPECT_TRUE(living.toasts().empty());
}

TEST(LivingDownloadsTest, ARunningDownloadNotSeenBeforeGetsAToast) {
  LivingDownloads living;
  living.Start({Row(1)});
  EXPECT_TRUE(living.Update({Row(2), Row(1)}, kNow));
  EXPECT_EQ(Ids(living), (std::vector<uint32_t>{2}));
  // Seen once is enough: it is not added again.
  EXPECT_FALSE(living.Update({Row(2), Row(1)}, kNow));
  EXPECT_EQ(Ids(living), (std::vector<uint32_t>{2}));
}

// Mac: a created download that started within 5 s (maxCreationAge,
// DownloadsManager.swift:224-229). A short one may have ended before the
// first read after its start.
TEST(LivingDownloadsTest, ANewEndedOneGetsAToastOnlyIfItStartedWithinFiveS) {
  LivingDownloads living;
  living.Start({});
  living.Update({Row(3, DownloadState::kComplete, kNow - 5000),
                 Row(4, DownloadState::kComplete, kNow - 5001),
                 Row(5, DownloadState::kCancelled, 0)},
                kNow);
  EXPECT_EQ(Ids(living), (std::vector<uint32_t>{3}));
}

// Mac appends (LivingDownloadsListView.swift:182-197).
TEST(LivingDownloadsTest, NewToastsAreAppendedOldestFirst) {
  LivingDownloads living;
  living.Start({});
  living.Update({Row(7)}, kNow);
  // The list is newest first.
  living.Update({Row(9), Row(8), Row(7)}, kNow);
  EXPECT_EQ(Ids(living), (std::vector<uint32_t>{7, 8, 9}));
}

// The toast shows the row as it is now; a removed download loses
// its toast (Mac .removed, LivingDownloadsListView.swift:166-169).
TEST(LivingDownloadsTest, AToastFollowsItsRowAndGoesWithIt) {
  LivingDownloads living;
  living.Start({});
  living.Update({Row(1)}, kNow);
  DownloadRow more = Row(1);
  more.received = 50;
  EXPECT_TRUE(living.Update({more}, kNow));
  EXPECT_EQ(living.toasts()[0].received, 50);
  EXPECT_TRUE(living.Update({Row(1, DownloadState::kComplete)}, kNow));
  ASSERT_EQ(living.toasts().size(), 1u);
  EXPECT_EQ(living.toasts()[0].state, DownloadState::kComplete);
  EXPECT_TRUE(living.Update({}, kNow));
  EXPECT_TRUE(living.toasts().empty());
}

// A toast that left (its time ran out) does not come back; the download
// stays (a Linux choice).
TEST(LivingDownloadsTest, AToastThatLeftDoesNotComeBack) {
  LivingDownloads living;
  living.Start({});
  living.Update({Row(1), Row(2)}, kNow);
  EXPECT_TRUE(living.Dismiss(1));
  EXPECT_FALSE(living.Dismiss(1));
  EXPECT_FALSE(living.Update({Row(1), Row(2)}, kNow));
  EXPECT_EQ(Ids(living), (std::vector<uint32_t>{2}));
}

}  // namespace
}  // namespace phi_client
