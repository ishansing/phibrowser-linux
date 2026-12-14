// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/feedback_prepare.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/strings/string_number_conversions.h"
#include "client/feedback_job.h"
#include "client/feedback_outbox.h"
#include "client/feedback_zip.h"

namespace phi_client {

namespace {

// Mac ArchiveItem (:1862-1868) of a saved copy: its place in the archive and
// the copy, whose size the manifest records.
struct Item {
  std::string archive_path;
  const FeedbackSourceEntry* source = nullptr;
};

struct Context {
  const FeedbackSourceAccess& access;
  int64_t now = 0;
  const FeedbackPrepareLimits& limits;
  std::vector<std::string>* warnings;
  std::string error;
};

FeedbackPlannedAttachment NewAttachment(const std::string& relative_path,
                                        const std::string& filename,
                                        const std::string& mime_type,
                                        int64_t size,
                                        const char* type) {
  FeedbackPlannedAttachment planned;
  FeedbackPreparedAttachment& r = planned.record;
  r.id = NewFeedbackJobId();
  r.relative_path = relative_path;
  r.filename = filename;
  r.mime_type = mime_type;
  r.size = size;
  r.attachment_type = type;
  r.required = true;
  r.status = "queued";
  return planned;
}

// Mac trimPreparedAttachments (:841-853): what is cut is never written.
void Trim(std::vector<FeedbackPlannedAttachment>* list,
          size_t limit,
          Context* ctx) {
  if (list->size() > limit) {
    ctx->warnings->push_back(
        "Feedback attachments trimmed to satisfy the submit budget: kept=" +
        base::NumberToString(limit) +
        " total=" + base::NumberToString(list->size()));
    list->resize(limit);
  }
}

// Mac zipArchiveItems (:1172) plus fileSize: the archive of `items`, "" when
// a copy is missing (`ctx->error` says so). A stored archive is larger than
// its items, so one whose items alone pass the limit is over it without
// being built (Mac writes it and measures it, :1086-1089).
std::optional<std::string> Zip(const std::vector<Item>& items, Context* ctx) {
  std::vector<ZipEntry> entries;
  int64_t total = 0;
  for (const Item& item : items) {
    total += item.source->size;
  }
  if (total > ctx->limits.max_attachment_bytes) {
    return std::string();
  }
  for (const Item& item : items) {
    std::optional<std::string> bytes = ctx->access.read(*item.source);
    if (!bytes) {
      ctx->error = kFeedbackInvalidManifest;
      return std::nullopt;
    }
    entries.push_back({item.archive_path, std::move(*bytes)});
  }
  return StoredZip(entries, ctx->now);
}

// Mac bucketArchiveItems (:1150-1170): by the items' own sizes.
std::vector<std::vector<Item>> Bucket(const std::vector<Item>& items,
                                      int64_t planning_bytes) {
  std::vector<std::vector<Item>> buckets;
  std::vector<Item> current;
  int64_t current_size = 0;
  for (const Item& item : items) {
    const int64_t size = item.source->size;
    if (!current.empty() && current_size + size > planning_bytes) {
      buckets.push_back(std::move(current));
      current.clear();
      current_size = 0;
    }
    current.push_back(item);
    current_size += size;
  }
  if (!current.empty()) {
    buckets.push_back(std::move(current));
  }
  return buckets;
}

FeedbackPlannedAttachment ZipAttachment(const std::string& filename,
                                        std::string zip,
                                        const char* type) {
  FeedbackPlannedAttachment planned =
      NewAttachment("prepared/" + filename, filename, "application/zip",
                    static_cast<int64_t>(zip.size()), type);
  planned.bytes = std::move(zip);
  return planned;
}

// Mac makeZipAttachments (:1075-1147), always required. It stops once it has
// more than `cap` archives: the caller cuts to `cap` (or only needs to know
// there are more), so the archives after that are never built (Mac builds
// and removes them); the archives it returns are the same ones.
std::vector<FeedbackPlannedAttachment> MakeZips(const std::vector<Item>& items,
                                                const std::string& single_name,
                                                const std::string& prefix,
                                                const char* type,
                                                size_t cap,
                                                Context* ctx) {
  std::vector<FeedbackPlannedAttachment> result;
  const int64_t limit = ctx->limits.max_attachment_bytes;
  // :1086-1103: one archive when it fits.
  std::optional<std::string> single = Zip(items, ctx);
  if (!single) {
    return result;
  }
  if (!single->empty() && static_cast<int64_t>(single->size()) <= limit) {
    result.push_back(ZipAttachment(single_name, std::move(*single), type));
    return result;
  }
  std::vector<std::vector<Item>> pending =
      Bucket(items, ctx->limits.zip_planning_bytes);
  bool numbered = pending.size() > 1;
  int ordinal = 1;
  size_t next = 0;
  while (next < pending.size() && result.size() <= cap) {
    std::vector<Item> bucket = pending[next++];
    const std::string filename =
        numbered ? prefix + "-" + base::NumberToString(ordinal) + ".zip"
                 : single_name;
    std::optional<std::string> zip = Zip(bucket, ctx);
    if (!zip) {
      return result;
    }
    if (zip->empty() || static_cast<int64_t>(zip->size()) > limit) {
      if (bucket.size() > 1) {
        // :1121-1135: halved, the halves next, in order.
        numbered = true;
        const std::ptrdiff_t midpoint =
            std::max<std::ptrdiff_t>(std::ssize(bucket) / 2, 1);
        pending.erase(pending.begin(),
                      pending.begin() + static_cast<std::ptrdiff_t>(next));
        next = 0;
        pending.insert(
            pending.begin(),
            std::vector<Item>(bucket.begin() + midpoint, bucket.end()));
        pending.insert(
            pending.begin(),
            std::vector<Item>(bucket.begin(), bucket.begin() + midpoint));
        continue;
      }
      // :1137-1143.
      ctx->warnings->push_back(
          "Feedback required zip skipped because it exceeds the limit: " +
          filename);
      continue;
    }
    result.push_back(ZipAttachment(filename, std::move(*zip), type));
    ++ordinal;
  }
  return result;
}

FeedbackPlannedAttachment DirectImage(const FeedbackSourceEntry& source) {
  // Mac directImageAttachment (:544-557).
  return NewAttachment(source.relative_path, source.filename, source.mime_type,
                       source.size, "screenshot");
}

std::vector<FeedbackPlannedAttachment> ImageZips(
    const std::vector<const FeedbackSourceEntry*>& images,
    size_t cap,
    Context* ctx) {
  // Mac makeImageZipAttachments (:559-582).
  std::vector<Item> items;
  items.reserve(images.size());
  for (const FeedbackSourceEntry* image : images) {
    items.push_back({"images/" + image->filename, image});
  }
  return MakeZips(items, "images.zip", "images", "screenshot", cap, ctx);
}

std::vector<FeedbackPlannedAttachment> PrepareImages(
    const std::vector<FeedbackSourceEntry>& sources,
    size_t preferred_slots,
    size_t max_slots,
    Context* ctx) {
  // Mac prepareImageAttachments (:506-542).
  std::vector<FeedbackPlannedAttachment> result;
  if (sources.empty()) {
    return result;
  }
  if (max_slots == 0) {
    ctx->warnings->push_back(
        "Feedback images skipped because no submit slots are available");
    return result;
  }
  std::vector<const FeedbackSourceEntry*> images;
  for (const FeedbackSourceEntry& source : sources) {
    // :584-602: a larger image is encoded again as JPEG on Mac; none of this
    // size can be attached on Linux (a chosen or pasted image is at most
    // kFeedbackMaxFileBytes), so it fails as Mac's failed encoding does.
    if (source.size > ctx->limits.max_attachment_bytes) {
      ctx->error =
          "The image attachment could not be prepared: " + source.filename +
          ".";
      return result;
    }
    if (!ctx->access.exists(source)) {
      ctx->error = kFeedbackInvalidManifest;
      return result;
    }
    images.push_back(&source);
  }
  const size_t preferred = std::min(preferred_slots, max_slots);
  if (images.size() <= preferred) {
    for (const FeedbackSourceEntry* image : images) {
      result.push_back(DirectImage(*image));
    }
    return result;
  }
  size_t direct = preferred > 1 ? std::min(preferred - 1, images.size()) : 0;
  while (true) {
    std::vector<FeedbackPlannedAttachment> zipped = ImageZips(
        std::vector<const FeedbackSourceEntry*>(
            images.begin() + static_cast<std::ptrdiff_t>(direct), images.end()),
        max_slots - direct, ctx);
    if (!ctx->error.empty()) {
      return {};
    }
    if (direct + zipped.size() <= max_slots) {
      for (size_t i = 0; i < direct; ++i) {
        result.push_back(DirectImage(*images[i]));
      }
      for (FeedbackPlannedAttachment& zip : zipped) {
        result.push_back(std::move(zip));
      }
      return result;
    }
    // :532-540: every image zipped before an archive is dropped.
    if (direct == 0) {
      Trim(&zipped, max_slots, ctx);
      return zipped;
    }
    direct = 0;
  }
}

std::vector<FeedbackPlannedAttachment> PrepareFiles(
    const std::vector<FeedbackSourceEntry>& sources,
    size_t available_slots,
    Context* ctx) {
  // Mac prepareUserFileAttachments (:824-839) and
  // prepareUserFileZipAttachments (:855-888).
  std::vector<FeedbackPlannedAttachment> result;
  if (sources.empty()) {
    return result;
  }
  if (available_slots == 0) {
    ctx->warnings->push_back(
        "Feedback files skipped because no submit slots are available");
    return result;
  }
  std::vector<Item> items;
  for (const FeedbackSourceEntry& source : sources) {
    if (source.size > ctx->limits.max_attachment_bytes) {
      ctx->warnings->push_back(
          "Feedback file skipped because it exceeds the limit: " +
          source.filename);
      continue;
    }
    items.push_back({source.filename, &source});
  }
  if (items.empty()) {
    return result;
  }
  result =
      MakeZips(items, "others.zip", "others", "other", available_slots, ctx);
  if (!ctx->error.empty()) {
    return {};
  }
  Trim(&result, available_slots, ctx);
  return result;
}

}  // namespace

std::string PlanFeedbackAttachments(
    std::vector<FeedbackPlannedAttachment> logs,
    const std::vector<FeedbackSourceEntry>& images,
    const std::vector<FeedbackSourceEntry>& files,
    const FeedbackSourceAccess& access,
    int64_t now,
    const FeedbackPrepareLimits& limits,
    std::vector<FeedbackPlannedAttachment>* out,
    std::vector<std::string>* warnings) {
  out->clear();
  Context ctx{access, now, limits, warnings, std::string()};
  Trim(&logs, limits.max_logs, &ctx);
  const size_t user_slots =
      limits.max_submit > logs.size() ? limits.max_submit - logs.size() : 0;
  const bool reserve_file_slot = !files.empty() && user_slots > 1;
  std::vector<FeedbackPlannedAttachment> image_attachments = PrepareImages(
      images, user_slots - (reserve_file_slot ? 1 : 0), user_slots, &ctx);
  if (!ctx.error.empty()) {
    return ctx.error;
  }
  std::vector<FeedbackPlannedAttachment> file_attachments =
      PrepareFiles(files,
                   user_slots > image_attachments.size()
                       ? user_slots - image_attachments.size()
                       : 0,
                   &ctx);
  if (!ctx.error.empty()) {
    return ctx.error;
  }
  std::vector<FeedbackPlannedAttachment> all = std::move(logs);
  for (FeedbackPlannedAttachment& a : image_attachments) {
    all.push_back(std::move(a));
  }
  for (FeedbackPlannedAttachment& a : file_attachments) {
    all.push_back(std::move(a));
  }
  // Mac attachmentsWithinSubmitLimit (:890-899).
  Trim(&all, limits.max_submit, &ctx);
  *out = std::move(all);
  return std::string();
}

}  // namespace phi_client
