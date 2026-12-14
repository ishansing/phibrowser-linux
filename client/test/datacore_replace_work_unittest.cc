// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The replace's record rules and its resume at a mount
// (datacore/sync/replace_work.h). The contract is Mac's
// data-core branch (MACDC = phibrowser-mac origin/integration/phi-data-core
// 84ad0715): "REPL:N" = Sources/DataCore/DataCoreReplace.swift, "ADC:N" =
// Sources/DataCore/AccountDataCore.swift; the data core's phi_host.proto
// (pin 823f8e2, "proto:N").

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "datacore/codec/host_v1.h"
#include "datacore/sync/ports.h"
#include "datacore/sync/replace_work.h"
#include "gtest/gtest.h"

namespace phi_datacore::sync {
namespace {

using Outcome = host_v1::LocalReplacementOutcome;
using Change = ReplaceRecordChange;

constexpr char kStore[] = "store-1";

// 16 bytes 0x00, 0x11, ..., 0xff.
std::string Bytes() {
  std::string bytes;
  for (int i = 0; i < 16; ++i) {
    bytes.push_back(static_cast<char>(i * 0x11));
  }
  return bytes;
}

// REPL:77-87, row by row.
TEST(DatacoreReplaceWorkTest, RecordChangeFollowsMacsTable) {
  struct Row {
    Outcome outcome;
    Change change;
  };
  const Row rows[] = {
      {Outcome::kReplaced, Change::kMarkReplaced},
      {Outcome::kProfilesRemain, Change::kKeep},
      {Outcome::kBusy, Change::kKeep},
      {Outcome::kUnspecified, Change::kKeep},
      {static_cast<Outcome>(99), Change::kKeep},
      {Outcome::kPaired, Change::kRemove},
      {Outcome::kNothingReviewed, Change::kRemove},
      {Outcome::kAccountEmpty, Change::kRemove},
      {Outcome::kDefaultUnavailable, Change::kRemove},
      {Outcome::kHistory, Change::kRemove},
      {Outcome::kPendingWork, Change::kRemove},
      {Outcome::kImportedData, Change::kRemove},
      {Outcome::kProfileNotDeletable, Change::kRemove},
      {Outcome::kOperationReused, Change::kRemove},
      {Outcome::kPlanChanged, Change::kRemove},
  };
  for (const Row& row : rows) {
    SCOPED_TRACE(static_cast<int>(row.outcome));
    EXPECT_EQ(row.change, RecordChangeAfter(row.outcome));
  }
}

// The UUID text form, upper case written, either case read.
TEST(DatacoreReplaceWorkTest, OperationTextIsAnUpperCaseUuid) {
  EXPECT_EQ("00112233-4455-6677-8899-AABBCCDDEEFF", OperationText(Bytes()));
  EXPECT_EQ("", OperationText("short"));
  EXPECT_EQ(Bytes(), OperationFromText("00112233-4455-6677-8899-AABBCCDDEEFF"));
  EXPECT_EQ(Bytes(), OperationFromText("00112233-4455-6677-8899-aabbccddeeff"));
  // Not a UUID: wrong length, dashes elsewhere, a letter that is no digit.
  EXPECT_FALSE(OperationFromText("").has_value());
  EXPECT_FALSE(
      OperationFromText("00112233445566778899AABBCCDDEEFF").has_value());
  EXPECT_FALSE(
      OperationFromText("0011223-34455-6677-8899-AABBCCDDEEFF").has_value());
  EXPECT_FALSE(
      OperationFromText("00112233-4455-6677-8899-AABBCCDDEEFG").has_value());
  EXPECT_FALSE(
      OperationFromText("00112233-4455-6677-8899-AABBCCDDEEFF0").has_value());
}

// The resume over a scripted core and a scripted record.
struct ResumeHarness {
  std::vector<host_v1::Submission> sent;
  uint64_t next_ticket = 40;
  bool accept = true;
  int reads = 0;
  std::vector<ReplaceRecord> writes;
  int removes = 0;
  std::vector<std::string> log;
  ReplaceResume resume{
      kStore,
      [this](const host_v1::Submission& submission) {
        ReplaceResume::Submitted submitted;
        if (!accept) {
          return submitted;
        }
        sent.push_back(submission);
        submitted.status = ReplaceResume::SubmitStatus::kAccepted;
        submitted.ticket = next_ticket++;
        return submitted;
      },
      [this] { ++reads; },
      [this](ReplaceRecord record) { writes.push_back(std::move(record)); },
      [this] { ++removes; },
      [this](const std::string& line) { log.push_back(line); }};

  static ReplaceRecordRead Holding(bool replaced) {
    ReplaceRecordRead read;
    read.readable = true;
    ReplaceRecord record;
    record.operation = Bytes();
    record.profiles = {"Profile 2", "Profile 3"};
    record.replaced = replaced;
    read.record = record;
    return read;
  }

  bool Answer(Outcome outcome) {
    host_v1::LocalReplacement answer;
    answer.outcome = outcome;
    host_v1::Completed completed;
    completed.ticket = next_ticket - 1;
    completed.result.emplace<host_v1::Completed::kLocalReplacement>(answer);
    return resume.OnCompleted(completed);
  }
};

// REPL:95-107, ADC:817-826: a record not replaced is sent again, with its
// operation and Profiles; the answer updates the record; one line with the
// outcome only.
TEST(DatacoreReplaceWorkTest, ResumeSendsTheRecordsWorkOnce) {
  ResumeHarness h;
  h.resume.OnMountReady();
  EXPECT_EQ(1, h.reads);
  // Once per mount.
  h.resume.OnMountReady();
  EXPECT_EQ(1, h.reads);
  h.resume.OnRecordRead(ResumeHarness::Holding(false));
  ASSERT_EQ(1u, h.sent.size());
  const auto* work =
      std::get_if<host_v1::Submission::kReplaceLocalData>(&h.sent[0].work);
  ASSERT_NE(nullptr, work);
  EXPECT_EQ(kStore, work->store);
  EXPECT_EQ(Bytes(), work->operation);
  EXPECT_EQ((std::vector<std::string>{"Profile 2", "Profile 3"}),
            work->profiles);

  // Another ticket is not this work's.
  host_v1::Completed other;
  other.ticket = 7;
  EXPECT_FALSE(h.resume.OnCompleted(other));

  EXPECT_TRUE(h.Answer(Outcome::kReplaced));
  ASSERT_EQ(1u, h.writes.size());
  EXPECT_TRUE(h.writes[0].replaced);
  EXPECT_EQ(Bytes(), h.writes[0].operation);
  EXPECT_EQ(h.log, std::vector<std::string>());
  h.resume.OnRecordChanged(true);
  EXPECT_EQ(
      (std::vector<std::string>{"[replace] resumed at the mount: replaced"}),
      h.log);
  // Nothing more.
  h.resume.OnMountReady();
  EXPECT_EQ(1, h.reads);
  EXPECT_EQ(1u, h.sent.size());
}

// The rest of the table: removed after a "nothing changed" answer, kept
// after PROFILES_REMAIN (logged at once).
TEST(DatacoreReplaceWorkTest, ResumeRemovesOrKeepsTheRecordByTheAnswer) {
  {
    ResumeHarness h;
    h.resume.OnMountReady();
    h.resume.OnRecordRead(ResumeHarness::Holding(false));
    EXPECT_TRUE(h.Answer(Outcome::kNothingReviewed));
    EXPECT_EQ(1, h.removes);
    EXPECT_TRUE(h.writes.empty());
    h.resume.OnRecordChanged(true);
    EXPECT_EQ((std::vector<std::string>{
                  "[replace] resumed at the mount: nothingReviewed"}),
              h.log);
  }
  {
    ResumeHarness h;
    h.resume.OnMountReady();
    h.resume.OnRecordRead(ResumeHarness::Holding(false));
    EXPECT_TRUE(h.Answer(Outcome::kProfilesRemain));
    EXPECT_EQ(0, h.removes);
    EXPECT_TRUE(h.writes.empty());
    EXPECT_EQ((std::vector<std::string>{
                  "[replace] resumed at the mount: profilesRemain"}),
              h.log);
  }
}

// REPL:99: no record, or one that says REPLACED: nothing is sent, nothing
// logged.
TEST(DatacoreReplaceWorkTest, ResumeSendsNothingWithoutAWorkToResume) {
  for (const bool replaced : {false, true}) {
    ResumeHarness h;
    h.resume.OnMountReady();
    if (replaced) {
      h.resume.OnRecordRead(ResumeHarness::Holding(true));
    } else {
      ReplaceRecordRead none;
      none.readable = true;
      h.resume.OnRecordRead(none);
    }
    EXPECT_TRUE(h.sent.empty());
    EXPECT_TRUE(h.log.empty());
    EXPECT_EQ(0, h.removes);
  }
}

// REPL:101-103: an unreadable record is one line without content,
// nothing is sent and the file is not removed.
TEST(DatacoreReplaceWorkTest, ResumeLeavesAnUnreadableRecord) {
  ResumeHarness h;
  h.resume.OnMountReady();
  h.resume.OnRecordRead(ReplaceRecordRead());
  EXPECT_TRUE(h.sent.empty());
  EXPECT_EQ(0, h.removes);
  EXPECT_TRUE(h.writes.empty());
  EXPECT_EQ((std::vector<std::string>{"[replace] the record cannot be read"}),
            h.log);
}

// REPL:109-111: a work that does not complete (refused, failed) is logged
// and the record kept; a failed record change is logged as such.
TEST(DatacoreReplaceWorkTest, ResumeLogsAWorkThatDidNotComplete) {
  {
    ResumeHarness h;
    h.accept = false;
    h.resume.OnMountReady();
    h.resume.OnRecordRead(ResumeHarness::Holding(false));
    EXPECT_TRUE(h.sent.empty());
    EXPECT_EQ((std::vector<std::string>{
                  "[replace] the resumed work failed: not accepted"}),
              h.log);
  }
  {
    ResumeHarness h;
    h.resume.OnMountReady();
    h.resume.OnRecordRead(ResumeHarness::Holding(false));
    host_v1::Completed failed;
    failed.ticket = h.next_ticket - 1;
    failed.result.emplace<host_v1::Completed::kInterrupted>();
    EXPECT_TRUE(h.resume.OnCompleted(failed));
    EXPECT_EQ(0, h.removes);
    EXPECT_TRUE(h.writes.empty());
    EXPECT_EQ((std::vector<std::string>{
                  "[replace] the resumed work failed: no answer"}),
              h.log);
  }
  {
    ResumeHarness h;
    h.resume.OnMountReady();
    h.resume.OnRecordRead(ResumeHarness::Holding(false));
    EXPECT_TRUE(h.Answer(Outcome::kReplaced));
    h.resume.OnRecordChanged(false);
    EXPECT_EQ((std::vector<std::string>{
                  "[replace] the resumed work failed: the record was not "
                  "changed"}),
              h.log);
  }
}

// After the end nothing acts.
TEST(DatacoreReplaceWorkTest, ResumeDoesNothingAfterTheEnd) {
  ResumeHarness h;
  h.resume.OnMountReady();
  h.resume.OnEnded();
  h.resume.OnRecordRead(ResumeHarness::Holding(false));
  EXPECT_TRUE(h.sent.empty());
  ResumeHarness late;
  late.resume.OnEnded();
  late.resume.OnMountReady();
  EXPECT_EQ(0, late.reads);
}

}  // namespace
}  // namespace phi_datacore::sync
