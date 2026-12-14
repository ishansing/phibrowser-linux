// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/download_indicator.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

#include "client/downloads_model.h"
#include "client/living_downloads.h"
#include "client/shell_json.h"

namespace phi_client {

double TotalDownloadProgress(const std::vector<DownloadAmount>& running) {
  double received = 0;
  double total = 0;
  int percent_only = 0;
  int percents = 0;
  for (const DownloadAmount& one : running) {
    if (one.total > 0) {
      received += one.received;
      total += one.total;
    } else if (one.percent >= 0) {
      ++percent_only;
      percents += one.percent;
    }
  }
  const double mean =
      percent_only > 0 ? percents / (percent_only * 100.0) : 0.0;
  double progress = mean;
  if (total > 0) {
    // Mac weighs by the share of the count, a download with neither among
    // the known ones (DownloadsManager.swift:329-340).
    const double share =
        static_cast<double>(percent_only) / static_cast<double>(running.size());
    progress = received / total * (1 - share) + mean * share;
  }
  return std::clamp(progress, 0.0, 1.0);
}

bool DownloadIndicator::Update(const std::string& profile_id,
                               const std::vector<DownloadRow>& rows,
                               int64_t now_ms) {
  const bool first = !started_;
  started_ = true;
  DownloadIndicatorView next;
  next.started = view_.started;
  std::vector<DownloadAmount> running;
  for (const DownloadRow& row : rows) {
    const bool in_progress = row.state == DownloadState::kInProgress;
    if (in_progress) {
      running.push_back({row.received, row.total, Percent(row)});
    }
    const bool recent = row.start_ms > 0
                            ? now_ms - row.start_ms <= kNewDownloadAgeMs
                            : in_progress;
    if (seen_.insert({profile_id, row.id}).second && recent && !first) {
      ++next.started;
    }
  }
  next.active = !running.empty();
  // Cut, not rounded: a bar 14 wide cannot show the difference.
  next.permille = static_cast<int>(TotalDownloadProgress(running) * 1000);
  const bool changed = first || next != view_;
  view_ = next;
  return changed;
}

bool DownloadIndicator::Hide() {
  const DownloadIndicatorView hidden{false, 0, view_.started};
  const bool changed = hidden != view_;
  view_ = hidden;
  return changed;
}

}  // namespace phi_client
