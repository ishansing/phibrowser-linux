// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// What the sidebar footer's downloads button shows (client/
// download_indicator.h): Mac's total progress
// (DownloadsManager.swift:300-348) and its count of new downloads
// (DownloadButton.swift:38-55).

#include "client/download_indicator.h"

#include <cstdint>
#include <string>
#include <vector>

#include "client/downloads_model.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

constexpr int64_t kNow = 1795605760000;

TEST(TotalDownloadProgressTest, NothingRunningIsZero) {
  EXPECT_DOUBLE_EQ(TotalDownloadProgress({}), 0);
}

TEST(TotalDownloadProgressTest, KnownSizesAreWeightedByBytes) {
  // 10 of 100 and 290 of 300: 300 of 400, not the mean of 10% and 97%.
  EXPECT_DOUBLE_EQ(TotalDownloadProgress({{10, 100, 10}, {290, 300, 96}}),
                   0.75);
}

TEST(TotalDownloadProgressTest, NoSizeAndNoPercentIsLeftOut) {
  EXPECT_DOUBLE_EQ(TotalDownloadProgress({{500, 0, -1}}), 0);
  EXPECT_DOUBLE_EQ(TotalDownloadProgress({{500, 0, -1}, {1, 4, 25}}), 0.25);
}

TEST(TotalDownloadProgressTest, OnlyPercentagesGiveTheirMean) {
  EXPECT_DOUBLE_EQ(TotalDownloadProgress({{0, 0, 20}, {0, 0, 60}}), 0.4);
}

TEST(TotalDownloadProgressTest, AMixIsWeightedByTheShareOfTheCount) {
  // Mac's weights: the percentage-only ones n of all, the known ones the
  // rest, a download with neither counted among the rest (:336-337).
  EXPECT_DOUBLE_EQ(TotalDownloadProgress({{50, 100, 50}, {0, 0, 20}}), 0.35);
  EXPECT_DOUBLE_EQ(
      TotalDownloadProgress({{30, 100, 30}, {0, 0, 90}, {7, 0, -1}}),
      0.3 * 2 / 3 + 0.9 / 3);
}

TEST(TotalDownloadProgressTest, StaysWithinZeroAndOne) {
  EXPECT_DOUBLE_EQ(TotalDownloadProgress({{200, 100, 100}}), 1);
}

DownloadRow Row(uint32_t id,
                double received = 0,
                double total = 100,
                int64_t start_ms = kNow,
                DownloadState state = DownloadState::kInProgress) {
  DownloadRow row;
  row.id = id;
  row.received = received;
  row.total = total;
  row.start_ms = start_ms;
  row.state = state;
  return row;
}

TEST(DownloadIndicatorTest, ShowsTheRunningDownloadsOnly) {
  DownloadIndicator indicator;
  EXPECT_FALSE(indicator.started());
  EXPECT_TRUE(indicator.Update("p1", {}, kNow));
  EXPECT_TRUE(indicator.started());
  EXPECT_FALSE(indicator.view().active);

  EXPECT_TRUE(indicator.Update(
      "p1",
      {Row(1, 25), Row(2, 100, 100, kNow, DownloadState::kComplete),
       Row(3, 90, 100, kNow, DownloadState::kCancelled),
       Row(4, 90, 100, kNow, DownloadState::kInterrupted)},
      kNow));
  EXPECT_TRUE(indicator.view().active);
  EXPECT_EQ(indicator.view().permille, 250);

  EXPECT_TRUE(indicator.Update(
      "p1", {Row(1, 100, 100, kNow, DownloadState::kComplete)}, kNow));
  EXPECT_FALSE(indicator.view().active);
  EXPECT_EQ(indicator.view().permille, 0);
}

// Mac's state stays inProgress while a download is paused.
TEST(DownloadIndicatorTest, APausedDownloadStillCounts) {
  DownloadIndicator indicator;
  DownloadRow paused = Row(1, 40);
  paused.paused = true;
  indicator.Update("p1", {paused}, kNow);
  EXPECT_TRUE(indicator.view().active);
  EXPECT_EQ(indicator.view().permille, 400);
}

TEST(DownloadIndicatorTest, SaysNothingWhenNothingChanged) {
  DownloadIndicator indicator;
  indicator.Update("p1", {Row(1, 25)}, kNow);
  EXPECT_FALSE(indicator.Update("p1", {Row(1, 25)}, kNow));
}

// Mac: what a new window finds sends no .created event.
TEST(DownloadIndicatorTest, TheFirstReadCountsNothing) {
  DownloadIndicator indicator;
  indicator.Update("p1", {Row(1), Row(2)}, kNow);
  EXPECT_EQ(indicator.view().started, 0u);
}

TEST(DownloadIndicatorTest, EachNewDownloadCountsOnce) {
  DownloadIndicator indicator;
  indicator.Update("p1", {}, kNow);
  EXPECT_TRUE(indicator.Update("p1", {Row(1)}, kNow));
  EXPECT_EQ(indicator.view().started, 1u);
  indicator.Update("p1", {Row(1, 50)}, kNow);
  EXPECT_EQ(indicator.view().started, 1u);
  // Two in one read, one of them already finished (isNewlyCreate asks for
  // the age only).
  indicator.Update("p1",
                   {Row(3, 100, 100, kNow - 5000, DownloadState::kComplete),
                    Row(2), Row(1, 60)},
                   kNow);
  EXPECT_EQ(indicator.view().started, 3u);
}

// A paused or resumed download is the same download.
TEST(DownloadIndicatorTest, AResumedOneDoesNotCountAgain) {
  DownloadIndicator indicator;
  indicator.Update("p1", {}, kNow);
  indicator.Update("p1", {Row(1)}, kNow);
  indicator.Update("p1", {Row(1, 10, 100, kNow, DownloadState::kInterrupted)},
                   kNow);
  indicator.Update("p1", {Row(1, 10)}, kNow);
  EXPECT_EQ(indicator.view().started, 1u);
}

// Mac DownloadsManager.swift:224-229: newly created is within 5 s.
TEST(DownloadIndicatorTest, OneThatStartedLongerAgoIsNotNew) {
  DownloadIndicator indicator;
  indicator.Update("p1", {}, kNow);
  indicator.Update("p1", {Row(1, 0, 100, kNow - 5001)}, kNow);
  EXPECT_EQ(indicator.view().started, 0u);
  EXPECT_TRUE(indicator.view().active);
}

// Choice: Linux's start time comes from the agent list, which may not have
// the row yet (no target path); Mac's event always has the download's.
TEST(DownloadIndicatorTest, ARunningOneWithoutAStartTimeIsNew) {
  DownloadIndicator indicator;
  indicator.Update("p1", {}, kNow);
  indicator.Update(
      "p1", {Row(1, 0, 100, 0), Row(2, 100, 100, 0, DownloadState::kComplete)},
      kNow);
  EXPECT_EQ(indicator.view().started, 1u);
}

// The window changes to a Space of another profile and back: that profile's
// downloads only, no count for what was there, and each profile numbers its
// downloads itself.
TEST(DownloadIndicatorTest, FollowsTheProfileTheWindowPresents) {
  DownloadIndicator indicator;
  indicator.Update("p1", {}, kNow);
  indicator.Update("p1", {Row(1, 50)}, kNow);
  EXPECT_EQ(indicator.view().started, 1u);

  indicator.Update("p2", {}, kNow + 60000);
  EXPECT_FALSE(indicator.view().active);
  EXPECT_EQ(indicator.view().started, 1u);

  indicator.Update("p2", {Row(1, 0, 100, kNow + 61000)}, kNow + 61000);
  EXPECT_EQ(indicator.view().started, 2u);

  indicator.Update("p1", {Row(1, 70)}, kNow + 62000);
  EXPECT_EQ(indicator.view().started, 2u);
  EXPECT_EQ(indicator.view().permille, 700);
}

}  // namespace
}  // namespace phi_client
