// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The popup list's rows (client/downloads_model.h). The JSON samples have
// the shapes the real binary gave.

#include "client/downloads_model.h"

#include <cstdint>
#include <limits>
#include <string>
#include <vector>

#include "client/test/json_equal.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

std::string ListRow(int id,
                    const std::string& name,
                    const std::string& state,
                    const std::string& extra = "") {
  return "{\"id\":" + std::to_string(id) + ",\"name\":\"" + name +
         "\",\"url\":\"http://h/" + name + "\",\"host\":\"h\",\"path\":\"/d/" +
         name + "\",\"state\":\"" + state +
         "\",\"paused\":false,\"received\":10.0,\"total\":40.0,"
         "\"speed\":5.0,\"endTime\":-11644473600.0,\"exists\":true,"
         "\"danger\":\"normal\"" +
         extra + "}";
}

std::string AgentRow(const std::string& name,
                     const std::string& mime,
                     double start,
                     bool can_resume = false,
                     bool insecure = false) {
  return std::string("{\"guid\":\"g\",\"url\":\"http://h/") + name +
         "\",\"filename\":\"" + name + "\",\"mimeType\":\"" + mime +
         "\",\"state\":\"complete\",\"canResume\":" +
         (can_resume ? "true" : "false") +
         ",\"startTime\":" + std::to_string(start) + ",\"targetPath\":\"/d/" +
         name + "\",\"insecure\":" + (insecure ? "true" : "false") + "}";
}

std::vector<uint32_t> Ids(const std::vector<DownloadRow>& rows) {
  std::vector<uint32_t> ids;
  ids.reserve(rows.size());
  for (const DownloadRow& row : rows) {
    ids.push_back(row.id);
  }
  return ids;
}

TEST(DownloadsModelTest, ReadsTheCappedListsMembers) {
  const std::vector<DownloadRow> rows = ParseDownloadList(
      "[{\"id\":2,\"name\":\"a.bin\",\"url\":\"http://h:1/slow/a.bin\","
      "\"host\":\"h\",\"path\":\"/d/a.bin\",\"state\":\"complete\","
      "\"paused\":true,\"received\":300000.0,\"total\":4000000.0,"
      "\"speed\":300000.0,\"endTime\":1795605768.0,\"exists\":false,"
      "\"danger\":\"warning\"}]");
  ASSERT_EQ(rows.size(), 1u);
  EXPECT_EQ(rows[0].id, 2u);
  EXPECT_EQ(rows[0].name, "a.bin");
  EXPECT_EQ(rows[0].url, "http://h:1/slow/a.bin");
  EXPECT_EQ(rows[0].host, "h");
  EXPECT_EQ(rows[0].path, "/d/a.bin");
  EXPECT_EQ(rows[0].state, DownloadState::kComplete);
  EXPECT_TRUE(rows[0].paused);
  EXPECT_EQ(rows[0].received, 300000.0);
  EXPECT_EQ(rows[0].total, 4000000.0);
  EXPECT_EQ(rows[0].speed, 300000.0);
  EXPECT_EQ(rows[0].end_time, 1795605768);
  EXPECT_FALSE(rows[0].exists);
  EXPECT_EQ(rows[0].danger, DownloadDanger::kWarning);
  EXPECT_FALSE(rows[0].joined);
}

// The one place a danger value is read: an unknown one skips the row, as the
// overlay page does (parseRow), so the client never allows an action on a row
// the page drops; none at all is normal.
TEST(DownloadsModelTest, ADangerIsReadInOnePlaceAndAnUnknownOneSkipsTheRow) {
  struct Case {
    const char* json;
    DownloadDanger danger;
  };
  for (const Case& c :
       {Case{"normal", DownloadDanger::kNormal},
        Case{"scanning", DownloadDanger::kScanning},
        Case{"warning", DownloadDanger::kWarning},
        Case{"blocked", DownloadDanger::kBlocked},
        Case{"policyBlocked", DownloadDanger::kPolicyBlocked}}) {
    std::string row = ListRow(1, "a", "complete");
    row.replace(row.find("\"normal\""), 8, std::string("\"") + c.json + "\"");
    const std::vector<DownloadRow> rows = ParseDownloadList("[" + row + "]");
    ASSERT_EQ(rows.size(), 1u) << c.json;
    EXPECT_EQ(rows[0].danger, c.danger) << c.json;
  }
  std::string unknown = ListRow(1, "a", "complete");
  unknown.replace(unknown.find("\"normal\""), 8, "\"quarantined\"");
  EXPECT_TRUE(ParseDownloadList("[" + unknown + "]").empty());
  // A row without the member is normal.
  std::string none = ListRow(1, "a", "complete");
  const std::string member = ",\"danger\":\"normal\"";
  none.replace(none.find(member), member.size(), "");
  const std::vector<DownloadRow> rows = ParseDownloadList("[" + none + "]");
  ASSERT_EQ(rows.size(), 1u);
  EXPECT_EQ(rows[0].danger, DownloadDanger::kNormal);
}

TEST(DownloadsModelTest, ANullEndTimeIsNone) {
  const std::vector<DownloadRow> rows =
      ParseDownloadList("[" + ListRow(1, "a", "in_progress") + "]");
  ASSERT_EQ(rows.size(), 1u);
  EXPECT_EQ(rows[0].end_time, 0);
}

TEST(DownloadsModelTest, EveryStateIsRead) {
  const std::vector<DownloadRow> rows = ParseDownloadList(
      "[" + ListRow(1, "a", "in_progress") + "," + ListRow(2, "b", "complete") +
      "," + ListRow(3, "c", "cancelled") + "," +
      ListRow(4, "d", "interrupted") + "]");
  ASSERT_EQ(rows.size(), 4u);
  EXPECT_EQ(rows[0].state, DownloadState::kInProgress);
  EXPECT_EQ(rows[1].state, DownloadState::kComplete);
  EXPECT_EQ(rows[2].state, DownloadState::kCancelled);
  EXPECT_EQ(rows[3].state, DownloadState::kInterrupted);
}

TEST(DownloadsModelTest, UnreadableRowsAreSkippedAndBadJsonGivesNothing) {
  EXPECT_TRUE(ParseDownloadList("not json").empty());
  EXPECT_TRUE(ParseDownloadList("{}").empty());
  const std::vector<DownloadRow> rows = ParseDownloadList(
      "[1,{\"name\":\"no id\"},{\"id\":-1,\"name\":\"x\"}," +
      ListRow(5, "ok", "complete") + "," + ListRow(6, "bad", "weird") + "]");
  EXPECT_EQ(Ids(rows), std::vector<uint32_t>({5}));
}

TEST(DownloadsModelTest, TheAgentListIsJoinedByUrlAndTargetPath) {
  std::vector<DownloadRow> rows =
      ParseDownloadList("[" + ListRow(1, "a.pdf", "complete") + "," +
                        ListRow(2, "b.zip", "interrupted") + "]");
  const std::vector<DownloadExtra> extras = ParseDownloadExtras(
      "[" + AgentRow("b.zip", "application/zip", 1795605758924.0, true, true) +
      "," + AgentRow("other", "text/plain", 1.0) + "]");
  ASSERT_EQ(extras.size(), 2u);
  rows = ArrangeDownloads(rows, extras);
  ASSERT_EQ(rows.size(), 2u);
  EXPECT_FALSE(rows[0].joined);
  EXPECT_EQ(rows[0].mime, "");
  EXPECT_TRUE(rows[1].joined);
  EXPECT_EQ(rows[1].mime, "application/zip");
  EXPECT_EQ(rows[1].start_ms, 1795605758924);
  EXPECT_TRUE(rows[1].can_resume);
  EXPECT_TRUE(rows[1].insecure);
}

TEST(DownloadsModelTest, ARowWhoseUrlMatchesButNotItsPathIsNotJoined) {
  std::vector<DownloadRow> rows =
      ParseDownloadList("[" + ListRow(1, "a.pdf", "complete") + "]");
  rows[0].path = "/d/a (1).pdf";  // The second download of the same URL.
  rows = ArrangeDownloads(
      rows, ParseDownloadExtras("[" + AgentRow("a.pdf", "x/y", 2) + "]"));
  EXPECT_FALSE(rows[0].joined);
}

TEST(DownloadsModelTest, DownloadsInProgressComeFirstTheRestKeepTheirOrder) {
  const std::vector<DownloadRow> rows = ArrangeDownloads(
      ParseDownloadList("[" + ListRow(1, "a", "complete") + "," +
                        ListRow(2, "b", "in_progress") + "," +
                        ListRow(3, "c", "cancelled") + "," +
                        ListRow(4, "d", "in_progress") + "," +
                        ListRow(5, "e", "interrupted") + "]"),
      {});
  EXPECT_EQ(Ids(rows), std::vector<uint32_t>({2, 4, 1, 3, 5}));
}

TEST(DownloadsModelTest,
     ALocalFileWithoutATargetInProgressOrCancelledIsHidden) {
  std::vector<DownloadRow> rows = ParseDownloadList(
      "[" + ListRow(1, "a", "in_progress") + "," +
      ListRow(2, "b", "cancelled") + "," + ListRow(3, "c", "complete") + "," +
      ListRow(4, "d", "in_progress") + "]");
  for (int i = 0; i < 3; ++i) {
    rows[i].url = "file:///tmp/x";
    rows[i].path = "";
  }
  rows[3].url = "file:///tmp/y";  // It has a target: shown.
  EXPECT_EQ(Ids(ArrangeDownloads(rows, {})), std::vector<uint32_t>({4, 3}));
}

DownloadRow Row(DownloadState state,
                DownloadDanger danger = DownloadDanger::kNormal) {
  DownloadRow row;
  row.id = 7;
  row.state = state;
  row.danger = danger;
  return row;
}

std::string Buttons(const DownloadRow& row) {
  std::string out;
  for (const DownloadButton& button : RowButtons(row)) {
    out += (out.empty() ? "" : " ") + button.id + (button.enabled ? "" : "-");
  }
  return out;
}

// DownloadItemRow.swift:307-326.
TEST(DownloadsModelTest, ARunningRowHasCopyPauseCancelAndPausedHasResume) {
  DownloadRow row = Row(DownloadState::kInProgress);
  EXPECT_EQ(Buttons(row), "copy pause cancel");
  row.paused = true;
  EXPECT_EQ(Buttons(row), "copy resume cancel");
}

// DownloadItemRow.swift:328-348 (the "..." menu is commented out there,
// :350-351, so there is none).
TEST(DownloadsModelTest, AFinishedRowHasCopyShowRemoveShowGreyWhenDeleted) {
  DownloadRow row = Row(DownloadState::kComplete);
  EXPECT_EQ(Buttons(row), "copy show remove");
  row.exists = false;
  EXPECT_EQ(Buttons(row), "copy show- remove");
}

// DownloadItemRow.swift:353-373: cancelled and failed alike; Retry only when
// it can resume.
TEST(DownloadsModelTest,
     ACancelledOrFailedRowHasCopyRemoveAndRetryIfResumable) {
  for (DownloadState state :
       {DownloadState::kCancelled, DownloadState::kInterrupted}) {
    DownloadRow row = Row(state);
    EXPECT_EQ(Buttons(row), "copy remove");
    row.can_resume = true;
    EXPECT_EQ(Buttons(row), "copy retry remove");
  }
}

// DownloadItemRow.swift:276-300: the safety buttons replace the others.
TEST(DownloadsModelTest, SafetyStatesHaveOnlyTheirButtons) {
  EXPECT_EQ(Buttons(Row(DownloadState::kInProgress, DownloadDanger::kScanning)),
            "cancel");
  EXPECT_EQ(Buttons(Row(DownloadState::kInProgress, DownloadDanger::kWarning)),
            "keep discard");
  EXPECT_EQ(Buttons(Row(DownloadState::kComplete, DownloadDanger::kWarning)),
            "keep discard");
  EXPECT_EQ(Buttons(Row(DownloadState::kInterrupted, DownloadDanger::kBlocked)),
            "discard");
  EXPECT_EQ(
      Buttons(Row(DownloadState::kInterrupted, DownloadDanger::kPolicyBlocked)),
      "discard");
}

// DownloadItemRow.swift:81-90.
TEST(DownloadsModelTest, OnlyAFinishedSafeFileThatIsThereOpens) {
  DownloadRow row = Row(DownloadState::kComplete);
  EXPECT_TRUE(CanOpen(row));
  row.exists = false;
  EXPECT_FALSE(CanOpen(row));
  EXPECT_FALSE(
      CanOpen(Row(DownloadState::kComplete, DownloadDanger::kWarning)));
  EXPECT_FALSE(CanOpen(Row(DownloadState::kInProgress)));
  EXPECT_FALSE(CanOpen(Row(DownloadState::kCancelled)));
}

TEST(DownloadsModelTest, ThePageMayAskOnlyForWhatTheRowOffers) {
  DownloadRow running = Row(DownloadState::kInProgress);
  EXPECT_TRUE(ActionAllowed(running, "pause"));
  EXPECT_TRUE(ActionAllowed(running, "cancel"));
  EXPECT_FALSE(ActionAllowed(running, "resume"));
  EXPECT_FALSE(ActionAllowed(running, "remove"));
  EXPECT_FALSE(ActionAllowed(running, "open"));
  EXPECT_FALSE(ActionAllowed(running, "copy"));  // The page copies.
  DownloadRow done = Row(DownloadState::kComplete);
  EXPECT_TRUE(ActionAllowed(done, "open"));
  EXPECT_TRUE(ActionAllowed(done, "show"));
  done.exists = false;
  EXPECT_FALSE(ActionAllowed(done, "show"));
  EXPECT_FALSE(ActionAllowed(done, "open"));
  EXPECT_TRUE(ActionAllowed(done, "remove"));
  EXPECT_FALSE(ActionAllowed(Row(DownloadState::kInterrupted), "retry"));
  EXPECT_TRUE(ActionAllowed(
      Row(DownloadState::kInterrupted, DownloadDanger::kBlocked), "discard"));
  EXPECT_FALSE(ActionAllowed(
      Row(DownloadState::kInterrupted, DownloadDanger::kBlocked), "keep"));
  EXPECT_FALSE(ActionAllowed(running, "rm -rf"));
}

// What a toast offers (Toasts.tsx buttonsOf, LivingDownloadsListView.swift:
// 456-545), not what the popup's row does: a running one only its ring
// (Cancel), a finished one Show in Folder and the double click, a failed one
// Retry where it can resume, a cancelled one nothing; a safety state its own.
std::string ToastActions(const DownloadRow& row) {
  std::string out;
  for (const char* action : {"open", "cancel", "pause", "resume", "show",
                             "remove", "retry", "keep", "discard", "copy"}) {
    if (ToastActionAllowed(row, action)) {
      out += (out.empty() ? "" : " ") + std::string(action);
    }
  }
  return out;
}

TEST(DownloadsModelTest, AToastAllowsOnlyItsOwnButtons) {
  DownloadRow running = Row(DownloadState::kInProgress);
  EXPECT_EQ(ToastActions(running), "cancel");
  running.paused = true;
  EXPECT_EQ(ToastActions(running), "cancel");
  DownloadRow done = Row(DownloadState::kComplete);
  EXPECT_EQ(ToastActions(done), "open show");
  done.exists = false;
  EXPECT_EQ(ToastActions(done), "");
  DownloadRow failed = Row(DownloadState::kInterrupted);
  EXPECT_EQ(ToastActions(failed), "");
  failed.can_resume = true;
  EXPECT_EQ(ToastActions(failed), "retry");
  EXPECT_EQ(ToastActions(Row(DownloadState::kCancelled)), "");
}

TEST(DownloadsModelTest, AToastsSafetyStateHasItsOwnButtons) {
  EXPECT_EQ(
      ToastActions(Row(DownloadState::kInProgress, DownloadDanger::kScanning)),
      "cancel");
  EXPECT_EQ(
      ToastActions(Row(DownloadState::kComplete, DownloadDanger::kWarning)),
      "keep discard");
  EXPECT_EQ(
      ToastActions(Row(DownloadState::kInProgress, DownloadDanger::kBlocked)),
      "discard");
  EXPECT_EQ(ToastActions(Row(DownloadState::kInterrupted,
                             DownloadDanger::kPolicyBlocked)),
            "discard");
}

TEST(DownloadsModelTest, TheRowsJsonSaysWhetherTheRowCanResume) {
  DownloadRow row = Row(DownloadState::kInterrupted);
  EXPECT_NE(DownloadRowsJson({row}).find("\"can_resume\":false"),
            std::string::npos);
  row.can_resume = true;
  EXPECT_NE(DownloadRowsJson({row}).find("\"can_resume\":true"),
            std::string::npos);
}

TEST(DownloadsModelTest, RetryIsResumeAndDiscardIsRemove) {
  EXPECT_EQ(FrameworkVerb("retry"), "resume");
  EXPECT_EQ(FrameworkVerb("discard"), "remove");
  EXPECT_EQ(FrameworkVerb("keep"), "keep");
  EXPECT_EQ(FrameworkVerb("open"), "open");
  EXPECT_EQ(FrameworkVerb("show"), "show");
}

TEST(DownloadsModelTest, PercentIsOfTheKnownSizeElseUnknown) {
  DownloadRow row = Row(DownloadState::kInProgress);
  row.received = 300000;
  row.total = 4000000;
  EXPECT_EQ(Percent(row), 7);
  row.total = 0;
  EXPECT_EQ(Percent(row), -1);
}

TEST(DownloadsModelTest, ANumberThatIsNoByteCountIsWrittenAsZero) {
  const double kInf = std::numeric_limits<double>::infinity();
  DownloadRow row = Row(DownloadState::kInProgress);
  row.received = kInf;
  row.total = 10;
  row.speed = 1e19;
  const std::string both = DownloadRowsJson({row});
  EXPECT_NE(both.find("\"percent\":100"), std::string::npos) << both;
  EXPECT_NE(both.find("\"speed\":0"), std::string::npos) << both;
  EXPECT_NE(both.find("\"received\":0"), std::string::npos) << both;
  row.received = 5;
  row.total = kInf;
  row.speed = 9223372036854775808.0;  // 2^63
  const std::string other = DownloadRowsJson({row});
  EXPECT_NE(other.find("\"percent\":0"), std::string::npos) << other;
  EXPECT_NE(other.find("\"speed\":0"), std::string::npos) << other;
  EXPECT_NE(other.find("\"total\":0"), std::string::npos) << other;
}

TEST(DownloadsModelTest, TheRowsJsonCarriesWhatThePageDraws) {
  DownloadRow row = Row(DownloadState::kComplete);
  row.name = "a \"q\".pdf";
  row.url = "http://h/a.pdf";
  row.host = "h";
  row.received = 10;
  row.total = 40;
  row.end_time = 1795605768;
  row.exists = false;
  row.mime = "application/pdf";
  row.insecure = true;
  EXPECT_TRUE(JsonEq(
      "[{\"id\":7,\"name\":\"a \\\"q\\\".pdf\",\"url\":\"http://h/a.pdf\","
      "\"host\":\"h\",\"state\":\"complete\",\"paused\":false,"
      "\"received\":10,\"total\":40,\"speed\":0,\"percent\":25,"
      "\"end_time\":1795605768,\"exists\":false,\"danger\":\"normal\","
      "\"insecure\":true,\"mime\":\"application/pdf\",\"can_open\":false,"
      "\"can_resume\":false,\"buttons\":[{\"id\":\"copy\",\"enabled\":true},"
      "{\"id\":\"show\",\"enabled\":false},"
      "{\"id\":\"remove\",\"enabled\":true}]}]",
      DownloadRowsJson({row})));
  EXPECT_EQ(DownloadRowsJson({}), "[]");
}

}  // namespace
}  // namespace phi_client
