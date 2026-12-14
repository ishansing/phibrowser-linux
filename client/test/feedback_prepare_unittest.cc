// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The attachments of a report as Mac prepares them (Mac
// FeedbackOutbox.swift :474-504, :506-542, :824-839, :1075-1170, and
// Tests/PhiBrowserTests/FeedbackOutboxArchiveTests.swift :28, :413, :435,
// :469, :508, :553, :565, :589, :715, :800): the plan over sources held in
// memory, with the limits injected where a test needs small ones.

#include "client/feedback_prepare.h"

#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <ios>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "client/feedback_job.h"
#include "client/feedback_outbox.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

constexpr int64_t kNow = 1796212800;

class FeedbackPrepareTest : public ::testing::Test {
 protected:
  void SetUp() override {
    char pattern[] = "/tmp/phi-feedback-prepare-XXXXXX";
    ASSERT_NE(nullptr, mkdtemp(pattern));
    root_ = pattern;
    access_.exists = [this](const FeedbackSourceEntry& entry) {
      auto it = store_.find(entry.relative_path);
      return it != store_.end() &&
             static_cast<int64_t>(it->second.size()) == entry.size;
    };
    access_.read =
        [this](const FeedbackSourceEntry& entry) -> std::optional<std::string> {
      ++reads_;
      auto it = store_.find(entry.relative_path);
      if (it == store_.end() ||
          static_cast<int64_t>(it->second.size()) != entry.size) {
        return std::nullopt;
      }
      return it->second;
    };
  }
  void TearDown() override {
    std::error_code ignored;
    std::filesystem::remove_all(root_, ignored);
  }

  // A source the job holds: `bytes` of the given size when `bytes` is empty.
  FeedbackSourceEntry Source(const std::string& dir,
                             const std::string& name,
                             const std::string& mime,
                             std::string bytes) {
    FeedbackSourceEntry entry{dir + "/" + name, name, mime,
                              static_cast<int64_t>(bytes.size())};
    store_[entry.relative_path] = std::move(bytes);
    return entry;
  }
  std::vector<FeedbackSourceEntry> Images(int count, size_t bytes = 8) {
    std::vector<FeedbackSourceEntry> list;
    for (int i = 1; i <= count; ++i) {
      list.push_back(Source("images", "image-" + std::to_string(i) + ".png",
                            "image/png",
                            std::string(bytes, static_cast<char>('a' + i))));
    }
    return list;
  }
  std::vector<FeedbackSourceEntry> Files(int count, size_t bytes = 8) {
    std::vector<FeedbackSourceEntry> list;
    for (int i = 1; i <= count; ++i) {
      list.push_back(Source("files", "file-" + std::to_string(i) + ".txt",
                            "text/plain",
                            std::string(bytes, static_cast<char>('A' + i))));
    }
    return list;
  }
  static FeedbackPlannedAttachment Log(const std::string& name) {
    FeedbackPlannedAttachment log;
    log.record.id = "LOG-" + name;
    log.record.relative_path = "prepared/" + name;
    log.record.filename = name;
    log.record.mime_type = "application/zip";
    log.record.size = 3;
    log.record.attachment_type = "log";
    log.record.required = true;
    log.record.status = "queued";
    log.bytes = "zip";
    return log;
  }
  static std::vector<FeedbackPlannedAttachment> Logs(int count) {
    std::vector<FeedbackPlannedAttachment> list;
    for (int i = 1; i <= count; ++i) {
      list.push_back(Log(i == 1 ? "logs.zip" : "logs-" + std::to_string(i)));
    }
    return list;
  }

  std::string Plan(std::vector<FeedbackPlannedAttachment> logs,
                   const std::vector<FeedbackSourceEntry>& images,
                   const std::vector<FeedbackSourceEntry>& files,
                   const FeedbackPrepareLimits& limits = {}) {
    out_.clear();
    warnings_.clear();
    return PlanFeedbackAttachments(std::move(logs), images, files, access_,
                                   kNow, limits, &out_, &warnings_);
  }
  std::vector<std::string> Names() const {
    std::vector<std::string> names;
    names.reserve(out_.size());
    for (const FeedbackPlannedAttachment& a : out_) {
      names.push_back(a.record.filename);
    }
    return names;
  }
  size_t Count(const std::string& type) const {
    size_t n = 0;
    for (const FeedbackPlannedAttachment& a : out_) {
      n += a.record.attachment_type == type;
    }
    return n;
  }
  const FeedbackPlannedAttachment* Find(const std::string& name) const {
    for (const FeedbackPlannedAttachment& a : out_) {
      if (a.record.filename == name) {
        return &a;
      }
    }
    return nullptr;
  }
  // Info-ZIP's unzip over the archive of `name`.
  std::string Unzip(const std::string& name,
                    const std::string& flag,
                    const std::string& entry = "") {
    const FeedbackPlannedAttachment* a = Find(name);
    if (!a || !a->bytes) {
      return "<no archive>";
    }
    const std::string path = root_ + "/a.zip";
    std::ofstream(path, std::ios::binary) << *a->bytes;
    std::string out;
    FILE* pipe = popen(
        ("/usr/bin/unzip " + flag + " " + path + " " + entry).c_str(), "r");
    if (!pipe) {
      return "<no unzip>";
    }
    char buffer[4096];
    size_t got = 0;
    while ((got = fread(buffer, 1, sizeof(buffer), pipe)) > 0) {
      out.append(buffer, got);
    }
    pclose(pipe);
    return out;
  }
  static bool HaveUnzip() { return access("/usr/bin/unzip", X_OK) == 0; }

  std::string root_;
  std::map<std::string, std::string> store_;
  FeedbackSourceAccess access_;
  int reads_ = 0;
  std::vector<FeedbackPlannedAttachment> out_;
  std::vector<std::string> warnings_;
};

using NameList = std::vector<std::string>;

// --- The slot table (Mac :474-504) ----------------------------------------

TEST_F(FeedbackPrepareTest, WithoutSourcesTheListIsTheLogs) {
  EXPECT_EQ("", Plan(Logs(1), {}, {}));
  EXPECT_EQ(NameList({"logs.zip"}), Names());
  EXPECT_EQ("", Plan({}, {}, {}));
  EXPECT_TRUE(out_.empty());
}

// Mac :512-514, :544-557 (and test :435-467): when the images fit the
// preferred slots each is an attachment of its own, pointing at the copy.
TEST_F(FeedbackPrepareTest, ImagesWithinThePreferredNumberAreSentAsTheyAre) {
  std::vector<FeedbackSourceEntry> images = Images(9);
  images[1].mime_type = "image/jpeg";
  ASSERT_EQ("", Plan(Logs(1), images, {}));
  ASSERT_EQ(10u, out_.size());
  EXPECT_EQ("logs.zip", out_[0].record.filename);
  std::set<std::string> ids;
  for (size_t i = 0; i < 9; ++i) {
    const FeedbackPreparedAttachment& r = out_[i + 1].record;
    EXPECT_EQ(images[i].filename, r.filename);
    EXPECT_EQ(images[i].relative_path, r.relative_path);
    EXPECT_EQ(images[i].mime_type, r.mime_type);
    EXPECT_EQ(images[i].size, r.size);
    EXPECT_EQ("screenshot", r.attachment_type);
    EXPECT_TRUE(r.required);
    EXPECT_EQ("queued", r.status);
    EXPECT_EQ(0, r.retry_count);
    EXPECT_EQ("", r.object_key);
    EXPECT_FALSE(out_[i + 1].bytes.has_value()) << "the copy is sent as it is";
    EXPECT_FALSE(r.id.empty());
    ids.insert(r.id);
  }
  EXPECT_EQ(9u, ids.size());
  EXPECT_EQ(0, reads_);
}

// Mac :474-504: a slot is kept for the files.
TEST_F(FeedbackPrepareTest, AFileKeepsOneSlotFromTheImages) {
  ASSERT_EQ("", Plan(Logs(1), Images(8), Files(1)));
  EXPECT_EQ(10u, out_.size());
  EXPECT_EQ(Count("screenshot"), 8u);
  ASSERT_FALSE(out_.empty());
  EXPECT_EQ("others.zip", out_.back().record.filename);
  EXPECT_EQ("other", out_.back().record.attachment_type);
  EXPECT_TRUE(out_.back().record.required);
  EXPECT_EQ("application/zip", out_.back().record.mime_type);
  EXPECT_EQ("prepared/others.zip", out_.back().record.relative_path);
  ASSERT_TRUE(out_.back().bytes.has_value());
  EXPECT_EQ(static_cast<int64_t>(out_.back().bytes.value_or("").size()),
            out_.back().record.size);
}

// Mac :522-526 (and test :435-467): one image more than the preferred number,
// no files: all but one preferred slot are images, the rest go into
// images.zip under images/<file name>.
TEST_F(FeedbackPrepareTest, OneImageMoreThanPreferredGoesIntoImagesZip) {
  if (!HaveUnzip()) {
    GTEST_SKIP() << "no /usr/bin/unzip";
  }
  const std::vector<FeedbackSourceEntry> images = Images(10);
  ASSERT_EQ("", Plan(Logs(1), images, {}));
  ASSERT_EQ(10u, out_.size());
  NameList expected = {"logs.zip"};
  for (int i = 1; i <= 8; ++i) {
    expected.push_back("image-" + std::to_string(i) + ".png");
  }
  expected.push_back("images.zip");
  EXPECT_EQ(expected, Names());
  const FeedbackPlannedAttachment& zip = out_.back();
  EXPECT_EQ("screenshot", zip.record.attachment_type);
  EXPECT_TRUE(zip.record.required);
  EXPECT_EQ("application/zip", zip.record.mime_type);
  EXPECT_EQ("prepared/images.zip", zip.record.relative_path);
  EXPECT_EQ("images/image-9.png\nimages/image-10.png\n",
            Unzip("images.zip", "-Z1"));
  EXPECT_EQ(store_["images/image-10.png"],
            Unzip("images.zip", "-p", "images/image-10.png"));
}

// The same with a file: the preferred number is one less (Mac :474-504).
TEST_F(FeedbackPrepareTest, OneImageMoreThanPreferredWithAFile) {
  ASSERT_EQ("", Plan(Logs(1), Images(9), Files(2)));
  // 1 log, 7 direct images, images.zip, others.zip: the file had its slot.
  NameList expected = {"logs.zip"};
  for (int i = 1; i <= 7; ++i) {
    expected.push_back("image-" + std::to_string(i) + ".png");
  }
  expected.push_back("images.zip");
  expected.push_back("others.zip");
  EXPECT_EQ(expected, Names());
}

// Mac :527-541 (test :469-506): when the images left over do not fit the
// slots as archives, every image is zipped; what is still over is cut.
TEST_F(FeedbackPrepareTest, ImagesNeverFittingOneArchiveAreAllZippedThenCut) {
  FeedbackPrepareLimits limits;
  limits.max_attachment_bytes = 400;
  limits.zip_planning_bytes = 250;
  limits.max_submit = 4;
  const std::vector<FeedbackSourceEntry> images = Images(5, 100);
  ASSERT_EQ("", Plan({}, images, {}, limits));
  // Preferred 4: three direct images and the other two as images-1 and
  // images-2 (a zip of both is 446 bytes, over 400): 5 archives for 4 slots;
  // so all five images are zipped (each alone, as two together are over 400:
  // five archives) and cut to the 4 slots.
  EXPECT_EQ(NameList({"images-1.zip", "images-2.zip", "images-3.zip",
                      "images-4.zip"}),
            Names());
  for (const FeedbackPlannedAttachment& a : out_) {
    EXPECT_LE(a.record.size, limits.max_attachment_bytes);
    EXPECT_EQ("screenshot", a.record.attachment_type);
    EXPECT_TRUE(a.bytes.has_value());
  }
}

// Mac :527-541: more archives than slots with no direct image: cut to the
// slots, and the cut archive is not written.
TEST_F(FeedbackPrepareTest, ArchivesBeyondTheMostAreCutAndNotWritten) {
  FeedbackPrepareLimits limits;
  limits.max_attachment_bytes = 300;
  limits.zip_planning_bytes = 200;
  limits.max_submit = 2;
  const std::vector<FeedbackSourceEntry> images = Images(3, 150);
  ASSERT_EQ("", Plan({}, images, {}, limits));
  EXPECT_EQ(NameList({"images-1.zip", "images-2.zip"}), Names());
  EXPECT_EQ(nullptr, Find("images-3.zip"));
  for (const FeedbackPlannedAttachment& a : out_) {
    EXPECT_TRUE(a.bytes.has_value());
  }
}

// Mac :827-830: files with no slot left are left out.
TEST_F(FeedbackPrepareTest, FilesWithNoSlotLeftAreLeftOut) {
  FeedbackPrepareLimits limits;
  limits.max_submit = 2;
  ASSERT_EQ("", Plan(Logs(1), Images(1), Files(2), limits));
  // One user slot: the image has it (no slot is kept when there is one).
  EXPECT_EQ(NameList({"logs.zip", "image-1.png"}), Names());
}

// Mac :474-504: the unused log slots go to the user (test :800-819); ten in
// all, five of them logs (test :715-771).
TEST_F(FeedbackPrepareTest, TenInAllAndLogsCutToFive) {
  ASSERT_EQ("", Plan(Logs(7), Images(9), Files(1)));
  EXPECT_EQ(10u, out_.size());
  EXPECT_EQ(5u, Count("log"));
  // 5 user slots, a file keeps one: 3 direct images and images.zip, then
  // others.zip in the slot that was kept.
  EXPECT_EQ(4u, Count("screenshot"));
  EXPECT_EQ(1u, Count("other"));
  EXPECT_NE(nullptr, Find("images.zip"));
}

// Mac :474-504 with ten slots over seven images and a file (test :800-819).
TEST_F(FeedbackPrepareTest, SevenImagesAndAFileAllFit) {
  if (!HaveUnzip()) {
    GTEST_SKIP() << "no /usr/bin/unzip";
  }
  std::vector<FeedbackSourceEntry> files;
  files.push_back(Source("files", "selected.txt", "text/plain", "file"));
  ASSERT_EQ("", Plan({}, Images(7), files));
  EXPECT_EQ(8u, out_.size());
  EXPECT_EQ(7u, Count("screenshot"));
  EXPECT_EQ("file", Unzip("others.zip", "-p", "selected.txt"));
}

// --- The archives ---------------------------------------------------------

// Mac :859-888 (test :508-551).
TEST_F(FeedbackPrepareTest, OthersZipHoldsTheFilesUnderTheirNames) {
  if (!HaveUnzip()) {
    GTEST_SKIP() << "no /usr/bin/unzip";
  }
  std::vector<FeedbackSourceEntry> files = Files(2, 5);
  ASSERT_EQ("", Plan({}, {}, files));
  ASSERT_EQ(NameList({"others.zip"}), Names());
  EXPECT_EQ("file-1.txt\nfile-2.txt\n", Unzip("others.zip", "-Z1"));
  EXPECT_EQ(store_["files/file-2.txt"],
            Unzip("others.zip", "-p", "file-2.txt"));
  EXPECT_NE(std::string::npos, Unzip("others.zip", "-t").find("No errors"));
}

// Mac :862-865: a source over the limit is left out with a warning; the
// others are sent.
TEST_F(FeedbackPrepareTest, AFileOverTheLimitIsLeftOutWithAWarning) {
  FeedbackPrepareLimits limits;
  limits.max_attachment_bytes = 500;
  limits.zip_planning_bytes = 400;
  std::vector<FeedbackSourceEntry> files;
  files.push_back(Source("files", "big.bin", "application/octet-stream",
                         std::string(501, 'x')));
  files.push_back(Source("files", "small.txt", "text/plain", "small"));
  ASSERT_EQ("", Plan({}, {}, files, limits));
  EXPECT_EQ(NameList({"others.zip"}), Names());
  EXPECT_EQ(1u, warnings_.size());
  // Alone, it leaves no archive.
  ASSERT_EQ("", Plan({}, {}, {files[0]}, limits));
  EXPECT_TRUE(out_.empty());
}

// Mac :584-602 encodes it again; Linux cannot: the failure
// names the file.
TEST_F(FeedbackPrepareTest, AnImageOverTheLimitFailsAndNamesTheFile) {
  FeedbackPrepareLimits limits;
  limits.max_attachment_bytes = 500;
  limits.zip_planning_bytes = 400;
  std::vector<FeedbackSourceEntry> images;
  images.push_back(
      Source("images", "huge.png", "image/png", std::string(501, 'x')));
  const std::string error = Plan({}, images, {}, limits);
  EXPECT_NE(std::string::npos, error.find("huge.png")) << error;
  EXPECT_TRUE(out_.empty());
}

// Mac :1108-1170, test :28-46: the buckets are by the items' own sizes.
TEST_F(FeedbackPrepareTest, ItemsAreBucketedByPlannedSize) {
  FeedbackPrepareLimits limits;
  limits.max_attachment_bytes = 400;
  limits.zip_planning_bytes = 250;
  std::vector<FeedbackSourceEntry> files;
  for (const char* name : {"a", "b", "c"}) {
    files.push_back(
        Source("files", name, "text/plain", std::string(100, name[0])));
  }
  ASSERT_EQ("", Plan({}, {}, files, limits));
  // One archive of the three would be 556 bytes (over 400): [a, b] and [c].
  EXPECT_EQ(NameList({"others-1.zip", "others-2.zip"}), Names());
  for (const FeedbackPlannedAttachment& a : out_) {
    EXPECT_EQ("other", a.record.attachment_type);
    EXPECT_LE(a.record.size, 400);
  }
  ASSERT_EQ(2u, out_.size());
  EXPECT_EQ(378, out_[0].record.size);
  EXPECT_EQ(200, out_[1].record.size);
}

// Mac :1121-1135: a bucket over the limit is halved and written again.
TEST_F(FeedbackPrepareTest, ABucketOverTheLimitIsHalved) {
  FeedbackPrepareLimits limits;
  limits.max_attachment_bytes = 400;
  limits.zip_planning_bytes = 350;
  std::vector<FeedbackSourceEntry> files;
  for (const char* name : {"a", "b", "c"}) {
    files.push_back(
        Source("files", name, "text/plain", std::string(100, name[0])));
  }
  ASSERT_EQ("", Plan({}, {}, files, limits));
  // The one bucket [a, b, c] is 556 bytes: halved at 3 / 2 = 1: [a], [b, c].
  EXPECT_EQ(NameList({"others-1.zip", "others-2.zip"}), Names());
  ASSERT_EQ(2u, out_.size());
  EXPECT_EQ(200, out_[0].record.size);
  EXPECT_EQ(378, out_[1].record.size);
}

// Mac :1137-1143: a single item that does not fit is left out.
TEST_F(FeedbackPrepareTest, ASingleItemOverTheArchiveLimitIsLeftOut) {
  FeedbackPrepareLimits limits;
  limits.max_attachment_bytes = 190;
  limits.zip_planning_bytes = 180;
  std::vector<FeedbackSourceEntry> files;
  // 100 bytes are within the limit, its archive (200) is not.
  files.push_back(Source("files", "a", "text/plain", std::string(100, 'a')));
  files.push_back(Source("files", "b", "text/plain", std::string(80, 'b')));
  ASSERT_EQ("", Plan({}, {}, files, limits));
  // One archive of both is 358 bytes and the one bucket [a, b] is halved:
  // [a] is 200 bytes, over 190, and left out; [b] is 180 and kept, under the
  // first number (the ordinal counts what was kept).
  EXPECT_EQ(NameList({"others-1.zip"}), Names());
  ASSERT_EQ(1u, out_.size());
  EXPECT_EQ(180, out_[0].record.size);
  EXPECT_FALSE(warnings_.empty());
}

// --- The copies -----------------------------------------------------------

TEST_F(FeedbackPrepareTest, AMissingOrChangedCopyFailsThePreparation) {
  std::vector<FeedbackSourceEntry> images = Images(2);
  store_.erase("images/image-2.png");
  EXPECT_EQ(kFeedbackInvalidManifest, Plan(Logs(1), images, {}));
  images = Images(2);
  store_["images/image-1.png"] += "more";
  EXPECT_EQ(kFeedbackInvalidManifest, Plan(Logs(1), images, {}));
  std::vector<FeedbackSourceEntry> files = Files(1);
  store_.erase("files/file-1.txt");
  EXPECT_EQ(kFeedbackInvalidManifest, Plan(Logs(1), {}, files));
}

}  // namespace
}  // namespace phi_client
