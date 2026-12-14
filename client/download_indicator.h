// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_DOWNLOAD_INDICATOR_H_
#define CLIENT_DOWNLOAD_INDICATOR_H_

#include <cstdint>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "client/downloads_model.h"
#include "client/shell_json.h"

namespace phi_client {

// One running download as Mac's total counts it (DownloadsManager.swift:
// 300-348): bytes, and the percentage Chromium gives (-1: none).
struct DownloadAmount {
  double received = 0;
  double total = 0;
  int percent = -1;
};

// The total progress, 0 to 1, of the running downloads `running`, by Mac's
// formula: those of known size weighted by bytes, those with only a
// percentage by their mean, the two mixed by their share of the count. 0
// for none.
double TotalDownloadProgress(const std::vector<DownloadAmount>& running);

// What one Phi window's sidebar footer shows of the downloads (Mac
// DownloadButtonViewModel, DownloadButton.swift:
// 14-55). A download is new when no earlier read of this window had it and
// it started within kNewDownloadAgeMs (Mac counts a created download that is
// newly created, DownloadButton.swift:44, DownloadsManager.swift:224-229);
// one whose start time is not known yet counts while it runs. Downloads are
// told apart by profile and id: each profile numbers its own. The first read
// only records what is there. Pure: no clock, no I/O.
class DownloadIndicator {
 public:
  // The rows of the profile `profile_id`, which the window presents, read at
  // `now_ms` (Unix ms). True when view() changed, and on the first read.
  bool Update(const std::string& profile_id,
              const std::vector<DownloadRow>& rows,
              int64_t now_ms);
  // The window presents nothing: no download is shown, the count stays.
  // True when view() changed.
  bool Hide();
  // Whether there was a read.
  bool started() const { return started_; }
  const DownloadIndicatorView& view() const { return view_; }

 private:
  bool started_ = false;
  std::set<std::pair<std::string, uint32_t>> seen_;
  DownloadIndicatorView view_;
};

}  // namespace phi_client

#endif  // CLIENT_DOWNLOAD_INDICATOR_H_
