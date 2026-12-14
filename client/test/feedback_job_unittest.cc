// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// A feedback report queued on the device: the job
// directory and its manifest, written to a real temporary directory.

#include "client/feedback_job.h"

#include <unistd.h>

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <ios>
#include <iterator>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/values.h"
#include "client/feedback_outbox.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

namespace fs = std::filesystem;

constexpr char kId[] = "0A1B2C3D-0000-4000-8000-00000000ABCD";

FeedbackJob AJob() {
  FeedbackJob job;
  job.id = kId;
  job.created_at = 1764633600;
  job.description = "  The tab froze.\n";
  job.page_url = " http://127.0.0.1:8000/a.html ";
  job.page_title = "Page A";
  job.contact_email = "someone@example.test";
  job.version = "0.0.5";
  job.build_number = "7";
  job.channel = "canary";
  job.use_ntp = true;
  job.locale = "en_US";
  job.os_version = "24.04";
  return job;
}

base::DictValue Parse(const std::string& text) {
  std::optional<base::DictValue> dict =
      base::JSONReader::ReadDict(text, base::JSON_PARSE_RFC);
  EXPECT_TRUE(dict.has_value()) << text;
  return dict ? std::move(*dict) : base::DictValue();
}

std::string Str(const base::DictValue& dict, const char* path) {
  const std::string* value = dict.FindStringByDottedPath(path);
  return value ? *value : std::string("<absent>");
}

// Mac FeedbackOutbox.swift:407-423 (the new job), :1779-1805 (the keys),
// :1265-1295 and FeedbackV2.swift:87-141 (the metadata).
TEST(FeedbackManifestTest, HoldsMacsKeysWithTheTrimmedText) {
  const base::DictValue manifest =
      Parse(FeedbackManifestJson(AJob(), std::nullopt));
  EXPECT_EQ(kId, Str(manifest, "id"));
  EXPECT_EQ(1764633600.0, manifest.FindDouble("createdAt").value_or(0));
  EXPECT_EQ("The tab froze.", Str(manifest, "description"));
  EXPECT_EQ("someone@example.test", Str(manifest, "contactEmail"));
  EXPECT_EQ("queued", Str(manifest, "status"));
  EXPECT_EQ(0, manifest.FindInt("retryCount").value_or(-1));
  for (const char* key :
       {"sourceImages", "sourceFiles", "preparedAttachments"}) {
    const base::ListValue* list = manifest.FindList(key);
    ASSERT_TRUE(list) << key;
    EXPECT_TRUE(list->empty()) << key;
  }
  EXPECT_EQ("Phi Browser", Str(manifest, "metadata.browser.name"));
  EXPECT_EQ("0.0.5", Str(manifest, "metadata.browser.version"));
  EXPECT_EQ("canary", Str(manifest, "metadata.browser.channel"));
  EXPECT_EQ("7", Str(manifest, "metadata.browser.revision"));
  EXPECT_EQ(false, manifest.FindBoolByDottedPath("metadata.browser.ai_enabled")
                       .value_or(true));
  EXPECT_EQ(true, manifest.FindBoolByDottedPath("metadata.browser.use_ntp")
                      .value_or(false));
  EXPECT_EQ("http://127.0.0.1:8000/a.html", Str(manifest, "metadata.page.url"));
  EXPECT_EQ("Page A", Str(manifest, "metadata.page.title"));
  EXPECT_EQ("issue-report", Str(manifest, "metadata.client_context.category"));
  EXPECT_EQ("en_US", Str(manifest, "metadata.client_context.locale"));
  EXPECT_EQ(kId, Str(manifest, "metadata.client_context.trace_id"));
  ASSERT_TRUE(manifest.FindListByDottedPath("metadata.components"));
  EXPECT_TRUE(manifest.FindListByDottedPath("metadata.components")->empty());
  EXPECT_EQ("7", Str(manifest, "metadata.extra.build_number"));
  EXPECT_EQ("24.04", Str(manifest, "metadata.extra.os_version"));
  // No logs: no key (Swift's Codable leaves a nil optional out).
  EXPECT_FALSE(manifest.Find("chromiumSystemLogs"));
}

// Which Linux the report ran on. Mac has no such
// keys; its extra is a free string map (FeedbackV2.swift) whose optional
// maps leave out what they lack (FeedbackOutbox.swift:1250-1263).
FeedbackJob AJobWithItsMachine() {
  FeedbackJob job = AJob();
  job.os_name = "Ubuntu 24.04.1 LTS";
  job.os_id = "ubuntu";
  job.cpu_arch = "x86_64";
  job.kernel_version = "6.8.0-151-generic";
  job.desktop = "ubuntu:GNOME";
  job.session_type = "wayland";
  job.input_method = "ibus";
  job.chromium_version = "158.0.8127.106";
  job.framework_commit = "45771eb71560";
  return job;
}

std::vector<std::string> KeysOf(const base::DictValue* dict) {
  std::vector<std::string> keys;
  if (dict) {
    for (const auto [key, value] : *dict) {
      keys.push_back(key);
    }
  }
  return keys;
}

TEST(FeedbackManifestTest, ExtraSaysWhichLinuxTheReportRanOn) {
  const base::DictValue manifest =
      Parse(FeedbackManifestJson(AJobWithItsMachine(), std::nullopt));
  const base::DictValue* extra =
      manifest.FindDictByDottedPath("metadata.extra");
  ASSERT_TRUE(extra);
  // Exactly these keys, and nothing else of the machine (sorted, as
  // base::DictValue iterates).
  EXPECT_EQ((std::vector<std::string>{"build_number", "chromium_version",
                                      "cpu_arch", "desktop", "framework_commit",
                                      "input_method", "kernel_version", "os_id",
                                      "os_name", "os_version", "session_type"}),
            KeysOf(extra));
  EXPECT_EQ("7", Str(manifest, "metadata.extra.build_number"));
  EXPECT_EQ("24.04", Str(manifest, "metadata.extra.os_version"));
  EXPECT_EQ("Ubuntu 24.04.1 LTS", Str(manifest, "metadata.extra.os_name"));
  EXPECT_EQ("ubuntu", Str(manifest, "metadata.extra.os_id"));
  EXPECT_EQ("x86_64", Str(manifest, "metadata.extra.cpu_arch"));
  EXPECT_EQ("6.8.0-151-generic",
            Str(manifest, "metadata.extra.kernel_version"));
  EXPECT_EQ("ubuntu:GNOME", Str(manifest, "metadata.extra.desktop"));
  EXPECT_EQ("wayland", Str(manifest, "metadata.extra.session_type"));
  EXPECT_EQ("ibus", Str(manifest, "metadata.extra.input_method"));
  EXPECT_EQ("158.0.8127.106", Str(manifest, "metadata.extra.chromium_version"));
  EXPECT_EQ("45771eb71560", Str(manifest, "metadata.extra.framework_commit"));
}

TEST(FeedbackManifestTest, ExtraLeavesOutAValueNotFoundButKeepsOsVersion) {
  FeedbackJob job = AJobWithItsMachine();
  job.os_name.clear();
  job.os_id.clear();
  job.cpu_arch.clear();
  job.kernel_version.clear();
  job.desktop.clear();
  job.session_type.clear();
  job.input_method.clear();
  job.chromium_version.clear();
  job.framework_commit.clear();
  job.os_version.clear();
  const base::DictValue manifest =
      Parse(FeedbackManifestJson(job, std::nullopt));
  // os_version stays as before: present, also when empty.
  EXPECT_EQ((std::vector<std::string>{"build_number", "os_version"}),
            KeysOf(manifest.FindDictByDottedPath("metadata.extra")));
  EXPECT_EQ("", Str(manifest, "metadata.extra.os_version"));

  job = AJobWithItsMachine();
  job.input_method.clear();
  job.desktop.clear();
  const base::DictValue partial =
      Parse(FeedbackManifestJson(job, std::nullopt));
  EXPECT_FALSE(partial.FindByDottedPath("metadata.extra.input_method"));
  EXPECT_FALSE(partial.FindByDottedPath("metadata.extra.desktop"));
  EXPECT_EQ("wayland", Str(partial, "metadata.extra.session_type"));
}

TEST(FeedbackManifestTest, LeavesOutWhatIsEmpty) {
  FeedbackJob job = AJob();
  job.page_url = "  ";
  job.contact_email.clear();
  const base::DictValue manifest =
      Parse(FeedbackManifestJson(job, std::nullopt));
  EXPECT_FALSE(manifest.Find("contactEmail"));
  EXPECT_FALSE(manifest.FindByDottedPath("metadata.page.url"));
  EXPECT_EQ("Page A", Str(manifest, "metadata.page.title"));
  EXPECT_FALSE(manifest.FindByDottedPath("metadata.client_context.user_agent"));
}

// Mac FeedbackV2.swift:104-107: the title is an optional; Swift's Codable
// leaves a nil one out (the page of a changed address has none).
TEST(FeedbackManifestTest, LeavesOutAnEmptyTitle) {
  FeedbackJob job = AJob();
  job.page_title.clear();
  const base::DictValue manifest =
      Parse(FeedbackManifestJson(job, std::nullopt));
  EXPECT_FALSE(manifest.FindByDottedPath("metadata.page.title"));
  EXPECT_EQ("http://127.0.0.1:8000/a.html", Str(manifest, "metadata.page.url"));
}

// Mac :396-405: logs/system_logs.txt, text/plain, its size.
TEST(FeedbackManifestTest, NamesTheSystemLogsFile) {
  const base::DictValue manifest = Parse(FeedbackManifestJson(AJob(), 42));
  EXPECT_EQ("logs/system_logs.txt",
            Str(manifest, "chromiumSystemLogs.relativePath"));
  EXPECT_EQ("system_logs.txt", Str(manifest, "chromiumSystemLogs.filename"));
  EXPECT_EQ("text/plain", Str(manifest, "chromiumSystemLogs.mimeType"));
  EXPECT_EQ(
      42, manifest.FindIntByDottedPath("chromiumSystemLogs.size").value_or(-1));
}

// Mac :462-467: pretty printed, sorted keys.
TEST(FeedbackManifestTest, IsPrettyPrintedWithSortedKeys) {
  const std::string text = FeedbackManifestJson(AJob(), std::nullopt);
  EXPECT_NE(std::string::npos, text.find('\n'));
  EXPECT_LT(text.find("\"contactEmail\""), text.find("\"createdAt\""));
  EXPECT_LT(text.find("\"createdAt\""), text.find("\"description\""));
}

class FeedbackJobWriteTest : public testing::Test {
 protected:
  void SetUp() override {
    root_ = fs::temp_directory_path() /
            ("phi_feedback_job_" + std::to_string(::getpid()) + "_" +
             testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(root_);
    fs::create_directories(root_);
  }
  void TearDown() override { fs::remove_all(root_); }

  std::string AccountDir() const { return root_.string(); }
  fs::path JobDir() const { return root_ / "feedbackOutbox" / kId; }
  static std::string Read(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)),
                       std::istreambuf_iterator<char>());
  }

  fs::path root_;
};

// Mac :217, :223-225, :304-305 (the directory), :340-348 (its four
// subdirectories), :313-324 (the manifest last).
TEST_F(FeedbackJobWriteTest, WritesTheLogsThenTheManifest) {
  FeedbackJob job = AJob();
  job.system_logs = "key: value\n";
  bool asked = false;
  const std::string error = WriteFeedbackJob(AccountDir(), job, [&] {
    asked = true;
    // Asked right before the manifest: the logs are there, it is not.
    EXPECT_TRUE(fs::exists(JobDir() / "logs" / "system_logs.txt"));
    EXPECT_FALSE(fs::exists(JobDir() / "manifest.json"));
    return true;
  });
  EXPECT_EQ("", error);
  EXPECT_TRUE(asked);
  for (const char* sub : {"images", "files", "logs", "prepared"}) {
    EXPECT_TRUE(fs::is_directory(JobDir() / sub)) << sub;
  }
  EXPECT_EQ("key: value\n", Read(JobDir() / "logs" / "system_logs.txt"));
  const base::DictValue manifest = Parse(Read(JobDir() / "manifest.json"));
  EXPECT_EQ(
      11, manifest.FindIntByDottedPath("chromiumSystemLogs.size").value_or(-1));
  EXPECT_EQ("The tab froze.", Str(manifest, "description"));
}

TEST_F(FeedbackJobWriteTest, WithoutLogsTextThereIsNoLogsFile) {
  FeedbackJob job = AJob();
  job.system_logs = "";
  EXPECT_EQ("", WriteFeedbackJob(AccountDir(), job, [] { return true; }));
  EXPECT_FALSE(fs::exists(JobDir() / "logs" / "system_logs.txt"));
  EXPECT_FALSE(
      Parse(Read(JobDir() / "manifest.json")).Find("chromiumSystemLogs"));
}

// Mac :314-317 (the account checked again), :321-323 (the job removed).
TEST_F(FeedbackJobWriteTest, AnotherAccountAtTheEndRemovesTheJob) {
  FeedbackJob job = AJob();
  job.system_logs = "key: value\n";
  EXPECT_EQ("No account is available for feedback submission.",
            WriteFeedbackJob(AccountDir(), job, [] { return false; }));
  EXPECT_FALSE(fs::exists(JobDir()));
}

TEST_F(FeedbackJobWriteTest, AFailedWriteRemovesTheJob) {
  // The manifest's place is taken by a directory: its write fails.
  fs::create_directories(JobDir() / "manifest.json" / "x");
  bool asked = false;
  const std::string error = WriteFeedbackJob(AccountDir(), AJob(), [&] {
    asked = true;
    return true;
  });
  EXPECT_TRUE(asked);
  EXPECT_NE("", error);
  EXPECT_FALSE(fs::exists(JobDir()));
}

TEST_F(FeedbackJobWriteTest, AFailedLogsWriteRemovesTheJobAndAsksNothing) {
  fs::create_directories(JobDir() / "logs" / "system_logs.txt" / "x");
  FeedbackJob job = AJob();
  job.system_logs = "key: value\n";
  bool asked = false;
  EXPECT_NE("", WriteFeedbackJob(AccountDir(), job, [&] {
              asked = true;
              return true;
            }));
  EXPECT_FALSE(asked);
  EXPECT_FALSE(fs::exists(JobDir()));
}

// Mac :114-117.
TEST_F(FeedbackJobWriteTest, AnEmptyDescriptionIsRefused) {
  FeedbackJob job = AJob();
  job.description = " \n\t ";
  EXPECT_EQ("Feedback description is empty.",
            WriteFeedbackJob(AccountDir(), job, [] { return true; }));
  EXPECT_FALSE(fs::exists(root_ / "feedbackOutbox"));
}

// --- The log snapshot (Mac :424, :604-646) ---------------------------------

class FeedbackJobLogSnapshotTest : public FeedbackJobWriteTest {
 protected:
  void SetUp() override {
    FeedbackJobWriteTest::SetUp();
    logs_ = (root_ / "PhiLogs").string();
    fs::create_directories(logs_);
    std::ofstream(logs_ + "/phi-2026-12-03--01-02-03-004.log")
        << "[PhiClient] a line of this run\n";
  }
  FeedbackJob JobWithLogs() const {
    FeedbackJob job = AJob();
    job.system_logs = "system\n";
    job.phi_logs_dir = logs_;
    return job;
  }
  std::string logs_;
};

TEST_F(FeedbackJobLogSnapshotTest, TheSnapshotIsTakenAtSendAndFoundAgain) {
  EXPECT_EQ("",
            WriteFeedbackJob(AccountDir(), JobWithLogs(), [] { return true; }));
  const std::string text = Read(JobDir() / "manifest.json");
  // Mac's key (:1804), the snapshot as Codable writes it.
  const base::DictValue manifest = Parse(text);
  const base::ListValue* primary =
      manifest.FindListByDottedPath("logSnapshot.primary");
  ASSERT_TRUE(primary);
  ASSERT_EQ(2u, primary->size());
  const base::ListValue* sentinel =
      manifest.FindListByDottedPath("logSnapshot.sentinel");
  ASSERT_TRUE(sentinel);
  EXPECT_TRUE(sentinel->empty());

  // Read back, as the uploader reads a job after a restart.
  const std::optional<FeedbackOutboxManifest> read =
      ParseFeedbackOutboxManifest(text);
  if (!read || !read->log_snapshot) {
    FAIL() << "no snapshot read back";
  }
  const std::vector<FeedbackLogFile>& snapshot = *read->log_snapshot;
  ASSERT_EQ(2u, snapshot.size());
  const FeedbackLogFile& system = snapshot[0];
  EXPECT_EQ("system_logs.txt", system.archive_path);
  EXPECT_EQ("logs/primary/system_logs.txt", system.relative_path);
  const FeedbackLogFile& log = snapshot[1];
  EXPECT_EQ("PhiLogs/phi-2026-12-03--01-02-03-004.log", log.archive_path);
  EXPECT_EQ("logs/primary/PhiLogs/phi-2026-12-03--01-02-03-004.log",
            log.relative_path);
  EXPECT_EQ(31, log.original_bytes.value_or(-1));
  EXPECT_EQ(0, log.offset);
  EXPECT_EQ(31, log.collected_bytes);
  EXPECT_FALSE(log.truncated);
  EXPECT_EQ("collected", log.status);
  EXPECT_GT(log.captured_at, 0);
  EXPECT_EQ("[PhiClient] a line of this run\n",
            Read(JobDir() / log.relative_path));
  // The system logs stay where Mac's legacy path finds them too.
  EXPECT_EQ("system\n", Read(JobDir() / "logs" / "system_logs.txt"));
}

TEST_F(FeedbackJobLogSnapshotTest, NoLogDirectoryInTheJobIsTheOldFormat) {
  FeedbackJob job = JobWithLogs();
  job.phi_logs_dir.reset();
  EXPECT_EQ("", WriteFeedbackJob(AccountDir(), job, [] { return true; }));
  const std::string text = Read(JobDir() / "manifest.json");
  EXPECT_FALSE(Parse(text).Find("logSnapshot"));
  EXPECT_FALSE(fs::exists(JobDir() / "logs" / "primary"));
  const std::optional<FeedbackOutboxManifest> read =
      ParseFeedbackOutboxManifest(text);
  if (!read) {
    FAIL() << "the manifest is not read";
  }
  EXPECT_FALSE(read->log_snapshot.has_value());
}

TEST_F(FeedbackJobLogSnapshotTest, AMissingDirectoryStillMakesASnapshot) {
  FeedbackJob job = JobWithLogs();
  job.phi_logs_dir = (root_ / "nowhere").string();
  EXPECT_EQ("", WriteFeedbackJob(AccountDir(), job, [] { return true; }));
  const std::optional<FeedbackOutboxManifest> read =
      ParseFeedbackOutboxManifest(Read(JobDir() / "manifest.json"));
  if (!read || !read->log_snapshot) {
    FAIL() << "no snapshot read back";
  }
  const std::vector<FeedbackLogFile>& snapshot = *read->log_snapshot;
  ASSERT_EQ(2u, snapshot.size());
  EXPECT_EQ("PhiLogs/missing.txt", snapshot[1].archive_path);
}

TEST_F(FeedbackJobLogSnapshotTest, AnUploaderRewriteKeepsTheSnapshot) {
  EXPECT_EQ("",
            WriteFeedbackJob(AccountDir(), JobWithLogs(), [] { return true; }));
  std::optional<FeedbackOutboxManifest> read =
      ParseFeedbackOutboxManifest(Read(JobDir() / "manifest.json"));
  if (!read) {
    FAIL() << "the manifest is not read";
  }
  read->status = "uploading";
  // A library that does not know the key rewrites from the text: the key
  // stays (the text holds it whatever the reader makes of it).
  const base::DictValue rewritten = Parse(FeedbackOutboxManifestJson(*read));
  EXPECT_TRUE(rewritten.FindListByDottedPath("logSnapshot.primary"));
  EXPECT_EQ("uploading", Str(rewritten, "status"));
}

TEST_F(FeedbackJobLogSnapshotTest, ASnapshotThatDoesNotDecodeIsNoManifest) {
  EXPECT_EQ("",
            WriteFeedbackJob(AccountDir(), JobWithLogs(), [] { return true; }));
  base::DictValue dict = Parse(Read(JobDir() / "manifest.json"));
  base::ListValue bad;
  bad.Append("not a record");
  base::DictValue snapshot;
  snapshot.Set("primary", std::move(bad));
  snapshot.Set("sentinel", base::ListValue());
  dict.Set("logSnapshot", std::move(snapshot));
  std::string broken;
  ASSERT_TRUE(base::JSONWriter::Write(dict, &broken));
  EXPECT_FALSE(ParseFeedbackOutboxManifest(broken).has_value());
}

// A chosen file is checked as Mac
// selectedAttachmentInfo does (FeedbackOutbox.swift:237-263).
class FeedbackFileCheckTest : public FeedbackJobWriteTest {
 protected:
  std::string Make(const std::string& name, size_t size) {
    const fs::path path = root_ / name;
    std::ofstream(path, std::ios::binary) << std::string(size, 'x');
    return path.string();
  }
};

TEST_F(FeedbackFileCheckTest, ARegularFileOfAtMostTenMegabytesPasses) {
  FeedbackFileInfo info;
  EXPECT_EQ("", CheckFeedbackFile(Make("notes.txt", 5), &info));
  EXPECT_EQ(5, info.size);
  EXPECT_FALSE(info.is_image);
  EXPECT_EQ("text/plain", info.mime_type);
  // Mac :212: 10 * 1024 * 1024 is the most; one byte more is too large
  // (:254-257, :196).
  EXPECT_EQ(
      "", CheckFeedbackFile(Make("big.bin", size_t{10} * 1024 * 1024), &info));
  EXPECT_EQ(10 * 1024 * 1024, info.size);
  EXPECT_EQ("application/octet-stream", info.mime_type);
  EXPECT_EQ("bigger.bin is larger than 10 MB.",
            CheckFeedbackFile(
                Make("bigger.bin", (size_t{10} * 1024 * 1024) + 1), &info));
}

// Choice: the type by the name's extension, in any
// case (Mac asks the system's UTType, :259-262); no extension: not an image.
TEST_F(FeedbackFileCheckTest, AnImageIsKnownByItsType) {
  FeedbackFileInfo info;
  EXPECT_EQ("", CheckFeedbackFile(Make("Shot.PNG", 3), &info));
  EXPECT_TRUE(info.is_image);
  EXPECT_EQ("image/png", info.mime_type);
  EXPECT_EQ("", CheckFeedbackFile(Make("a.jpeg", 3), &info));
  EXPECT_TRUE(info.is_image);
  EXPECT_EQ("image/jpeg", info.mime_type);
  EXPECT_EQ("", CheckFeedbackFile(Make("noextension", 3), &info));
  EXPECT_FALSE(info.is_image);
}

// Mac :245-252: a symbolic link, a directory or anything but a regular file.
TEST_F(FeedbackFileCheckTest, OnlyRegularFilesCanBeAttached) {
  FeedbackFileInfo info;
  const std::string target = Make("target.txt", 3);
  fs::create_symlink(target, root_ / "link.txt");
  fs::create_directories(root_ / "folder");
  constexpr char kOnly[] = "Only regular files can be attached.";
  EXPECT_EQ(kOnly, CheckFeedbackFile((root_ / "link.txt").string(), &info));
  EXPECT_EQ(kOnly, CheckFeedbackFile((root_ / "folder").string(), &info));
  EXPECT_EQ(kOnly, CheckFeedbackFile("/dev/null", &info));
  // Not there at all: the system's own text (Mac shows its error's text).
  EXPECT_EQ("No such file or directory",
            CheckFeedbackFile((root_ / "gone.txt").string(), &info));
}

// Mac checks the file's attributes only (:238-245): a file that cannot be
// read passes here and fails at Send's copy.
TEST_F(FeedbackFileCheckTest, AnUnreadableFilePassesTheCheck) {
  const std::string path = Make("secret.txt", 4);
  fs::permissions(path, fs::perms::none);
  FeedbackFileInfo info;
  EXPECT_EQ("", CheckFeedbackFile(path, &info));
  EXPECT_EQ(4, info.size);
}

// Mac addFileURLs (:73-81): "<name>: <error>" a line each, the first three,
// then "+N more".
TEST(FeedbackAttachmentErrorsTest, ShowsTheFirstThreeThenHowManyMore) {
  EXPECT_EQ("", JoinAttachmentErrors({}));
  EXPECT_EQ("a: x", JoinAttachmentErrors({"a: x"}));
  EXPECT_EQ("a: x\nb: y\nc: z", JoinAttachmentErrors({"a: x", "b: y", "c: z"}));
  EXPECT_EQ("a: x\nb: y\nc: z\n+2 more",
            JoinAttachmentErrors({"a: x", "b: y", "c: z", "d: w", "e: v"}));
}

// Send stores the attachments with the job (Mac
// prepareJob, FeedbackOutbox.swift:350-394): a pasted image in images/ as
// PNG, a chosen file checked again and copied, an image to images/, another
// file to files/, each under a name free there (:1397-1417); the manifest
// lists {relativePath, filename, mimeType, size} (:1323-1335, :1807-1812),
// the size the copy's.
class FeedbackJobAttachmentsTest : public FeedbackFileCheckTest {
 protected:
  static FeedbackAttachment Chosen(const std::string& path) {
    FeedbackAttachment attachment;
    attachment.filename = fs::path(path).filename().string();
    attachment.path = path;
    return attachment;
  }
  static FeedbackAttachment Pasted(const std::string& name,
                                   const std::string& png) {
    FeedbackAttachment attachment;
    attachment.filename = name;
    attachment.is_image = true;
    attachment.png = png;
    return attachment;
  }
  // [relativePath, filename, mimeType, size] of the manifest's list `key`.
  std::vector<std::string> Entries(const char* key) {
    std::vector<std::string> out;
    const base::DictValue manifest = Parse(Read(JobDir() / "manifest.json"));
    const base::ListValue* list = manifest.FindList(key);
    EXPECT_TRUE(list) << key;
    if (!list) {
      return out;
    }
    for (const base::Value& entry : *list) {
      const base::DictValue& dict = entry.GetDict();
      out.push_back(Str(dict, "relativePath") + " " + Str(dict, "filename") +
                    " " + Str(dict, "mimeType") + " " +
                    std::to_string(dict.FindInt("size").value_or(-1)));
    }
    return out;
  }
};

TEST_F(FeedbackJobAttachmentsTest, CopiesImagesAndFilesAndListsThem) {
  fs::create_directories(root_ / "one");
  fs::create_directories(root_ / "two");
  const std::string notes = Make("one/notes.txt", 5);
  const std::string same = Make("two/notes.txt", 7);
  const std::string shot = Make("one/shot.png", 9);
  FeedbackJob job = AJob();
  job.attachments = {Pasted("image-1.png", "PNGDATA"), Chosen(notes),
                     Chosen(shot), Chosen(same), Chosen(notes)};
  ASSERT_EQ("", WriteFeedbackJob(AccountDir(), job, [] { return true; }));
  EXPECT_EQ(
      Entries("sourceImages"),
      (std::vector<std::string>{"images/image-1.png image-1.png image/png 7",
                                "images/shot.png shot.png image/png 9"}));
  EXPECT_EQ(
      Entries("sourceFiles"),
      (std::vector<std::string>{"files/notes.txt notes.txt text/plain 5",
                                "files/notes-2.txt notes-2.txt text/plain 7",
                                "files/notes-3.txt notes-3.txt text/plain 5"}));
  EXPECT_EQ("PNGDATA", Read(JobDir() / "images" / "image-1.png"));
  EXPECT_EQ(std::string(7, 'x'), Read(JobDir() / "files" / "notes-2.txt"));
  // The user's own files stay as they were.
  EXPECT_EQ(std::string(5, 'x'), Read(notes));
  EXPECT_EQ(std::string(9, 'x'), Read(shot));
}

// Mac :1397-1417: a name free in its directory, "/ : \" made "-", trimmed,
// "attachment" when nothing is left; no extension: "base-2".
TEST_F(FeedbackJobAttachmentsTest, NamesAreMadeFreeAndClean) {
  const std::string colon = Make("a:b\\c", 1);
  const std::string blank = Make(" ", 2);
  FeedbackJob job = AJob();
  job.attachments = {Chosen(colon), Chosen(colon), Chosen(blank),
                     Pasted("image-1.png", "1"), Pasted("image-1.png", "22")};
  ASSERT_EQ("", WriteFeedbackJob(AccountDir(), job, [] { return true; }));
  EXPECT_EQ(Entries("sourceFiles"),
            (std::vector<std::string>{
                "files/a-b-c a-b-c application/octet-stream 1",
                "files/a-b-c-2 a-b-c-2 application/octet-stream 1",
                "files/attachment attachment application/octet-stream 2"}));
  EXPECT_EQ(Entries("sourceImages"),
            (std::vector<std::string>{
                "images/image-1.png image-1.png image/png 1",
                "images/image-1-2.png image-1-2.png image/png 2"}));
}

// Mac :376 (checked again), :313-324, :337-338 (a failure removes the job;
// nothing is asked of the account).
TEST_F(FeedbackJobAttachmentsTest, AFileThatChangedSinceFailsTheJob) {
  const std::string grown = Make("grown.bin", (size_t{10} * 1024 * 1024) + 1);
  const std::string link = (root_ / "link.txt").string();
  fs::create_symlink(Make("target.txt", 1), link);
  const std::string gone = (root_ / "gone.txt").string();
  for (const auto& [path, want] :
       std::vector<std::pair<std::string, std::string>>{
           {grown, "grown.bin is larger than 10 MB."},
           {link, "Only regular files can be attached."},
           {gone, "No such file or directory"}}) {
    FeedbackJob job = AJob();
    job.attachments = {Chosen(Make("fine.txt", 1)), Chosen(path)};
    bool asked = false;
    EXPECT_EQ(want, WriteFeedbackJob(AccountDir(), job, [&] {
                asked = true;
                return true;
              }));
    EXPECT_FALSE(asked);
    EXPECT_FALSE(fs::exists(JobDir())) << path;
  }
}

TEST_F(FeedbackJobAttachmentsTest, AFileThatCannotBeReadFailsTheJob) {
  const std::string path = Make("secret.txt", 4);
  fs::permissions(path, fs::perms::none);
  if (::access(path.c_str(), R_OK) == 0) {
    GTEST_SKIP() << "the test runs with the right to read any file";
  }
  FeedbackJob job = AJob();
  job.attachments = {Chosen(path)};
  EXPECT_EQ("The feedback could not be saved on this device.",
            WriteFeedbackJob(AccountDir(), job, [] { return true; }));
  EXPECT_FALSE(fs::exists(JobDir()));
  fs::permissions(path, fs::perms::owner_all);
  EXPECT_EQ(std::string(4, 'x'), Read(path));
}

TEST(FeedbackJobIdTest, IsAnUpperCaseUuid) {
  const std::string id = NewFeedbackJobId();
  ASSERT_EQ(36u, id.size());
  EXPECT_EQ('-', id[8]);
  EXPECT_EQ('4', id[14]);
  EXPECT_NE(id, NewFeedbackJobId());
  for (char c : id) {
    EXPECT_TRUE((c >= '0' && c <= '9') || (c >= 'A' && c <= 'F') || c == '-');
  }
}

}  // namespace
}  // namespace phi_client
