// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/living_downloads.h"

#include <algorithm>
#include <cstdint>
#include <ranges>
#include <utility>
#include <vector>

#include "client/downloads_model.h"

namespace phi_client {

void LivingDownloads::Start(const std::vector<DownloadRow>& rows) {
  started_ = true;
  for (const DownloadRow& row : rows) {
    seen_.insert(row.id);
  }
}

bool LivingDownloads::Update(const std::vector<DownloadRow>& rows,
                             int64_t now_ms) {
  if (!started_) {
    Start(rows);
    return false;
  }
  std::vector<DownloadRow> next;
  for (const DownloadRow& toast : toasts_) {
    const auto row =
        std::find_if(rows.begin(), rows.end(),
                     [&](const DownloadRow& r) { return r.id == toast.id; });
    if (row != rows.end()) {
      next.push_back(*row);
    }
  }
  // The list is newest first: the older of two new ones is appended first.
  for (const DownloadRow& row : std::ranges::reverse_view(rows)) {
    if (!seen_.insert(row.id).second) {
      continue;
    }
    const bool recent =
        row.start_ms > 0 && now_ms - row.start_ms <= kNewDownloadAgeMs;
    if (row.state == DownloadState::kInProgress || recent) {
      next.push_back(row);
    }
  }
  const bool changed = DownloadRowsJson(next) != DownloadRowsJson(toasts_);
  toasts_ = std::move(next);
  return changed;
}

bool LivingDownloads::Has(uint32_t id) const {
  return std::any_of(toasts_.begin(), toasts_.end(),
                     [id](const DownloadRow& r) { return r.id == id; });
}

bool LivingDownloads::Dismiss(uint32_t id) {
  const auto it =
      std::find_if(toasts_.begin(), toasts_.end(),
                   [id](const DownloadRow& r) { return r.id == id; });
  if (it == toasts_.end()) {
    return false;
  }
  toasts_.erase(it);
  return true;
}

}  // namespace phi_client
