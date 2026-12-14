// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_LIVING_DOWNLOADS_H_
#define CLIENT_LIVING_DOWNLOADS_H_

#include <cstdint>
#include <set>
#include <vector>

#include "client/downloads_model.h"

namespace phi_client {

// How recently a download not seen before must have started to get a toast
// when it is no longer running (Mac DownloadsManager.swift:224-229,
// maxCreationAge).
inline constexpr int64_t kNewDownloadAgeMs = 5000;

// Which downloads of one Phi window have a toast. Mac adds a toast on a
// download's "created"
// event when it started within 5 s (LivingDownloadsListView.swift:150-158);
// Linux's notification only says "look again" (rule 44), so a download is
// new when its id was in no earlier read, and it gets a toast when it is
// running or started within 5 s. The first read (the Phi window presented
// its first Browser) only records what is there (Windows
// phi_download_indicator.h:57-90). When a toast leaves is the overlay
// page's business (the 3 s count); this only forgets it. Pure: no
// clock, no I/O.
class LivingDownloads {
 public:
  bool started() const { return started_; }
  // The first read: records `rows`, gives no toast.
  void Start(const std::vector<DownloadRow>& rows);
  // A later read at `now_ms` (Unix ms). The toasts follow their rows (a
  // removed download loses its toast) and new downloads get one, appended.
  // Before Start it is the first read. True when the toasts changed.
  bool Update(const std::vector<DownloadRow>& rows, int64_t now_ms);
  // The toast of `id` left; the download stays and gets no toast again.
  // True when there was one.
  bool Dismiss(uint32_t id);
  // Whether `id` has a toast now.
  bool Has(uint32_t id) const;
  // The rows that have a toast, oldest toast first.
  const std::vector<DownloadRow>& toasts() const { return toasts_; }

 private:
  bool started_ = false;
  std::set<uint32_t> seen_;
  std::vector<DownloadRow> toasts_;
};

}  // namespace phi_client

#endif  // CLIENT_LIVING_DOWNLOADS_H_
