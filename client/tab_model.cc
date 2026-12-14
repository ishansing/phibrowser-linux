// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/tab_model.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_framework_api.h"
#include "client/tab_backend.h"
#include "client/tab_state.h"

namespace phi_client {

namespace {

// FNV-1a over the size and the pixels: tells a changed image from the same
// one. A collision would only keep an old revision for new pixels.
uint64_t HashBitmap(const FaviconBitmap& bitmap) {
  uint64_t hash = 14695981039346656037ull;
  auto mix = [&hash](uint8_t byte) {
    hash ^= byte;
    hash *= 1099511628211ull;
  };
  for (int value : {bitmap.width, bitmap.height}) {
    for (int shift = 0; shift < 32; shift += 8) {
      mix(static_cast<uint8_t>((static_cast<uint32_t>(value) >> shift) & 0xFF));
    }
  }
  for (uint8_t byte : bitmap.bgra) {
    mix(byte);
  }
  return hash;
}

}  // namespace

void TabModel::Clear() {
  ++generation_;
  window_ = 0;
  state_ = TabsSnapshot();
  RetireFavicons();
}

void TabModel::RetireFavicons() {
  for (const auto& [id, record] : favicons_) {
    uint32_t& kept = retired_[id];
    kept = std::max(kept, record.counter);
  }
  favicons_.clear();
}

void TabModel::Load(int64_t window) {
  if (window <= 0) {
    Clear();
    return;
  }
  const uint64_t generation = ++generation_;
  TabsSnapshot snapshot;
  if (backend_) {
    backend_->Snapshot(window, &snapshot);  // Unknown window: stays empty.
  }
  if (generation_ != generation) {
    return;  // The backend called back with something newer.
  }
  Apply(window, std::move(snapshot), phi_framework::WindowChangeReason::kBulk);
}

void TabModel::SetPageColor(int64_t window, const std::string& page_color) {
  if (window != 0 && window == window_) {
    state_.nav.page_color = page_color;
  }
}

void TabModel::Apply(int64_t window,
                     TabsSnapshot snapshot,
                     phi_framework::WindowChangeReason reason) {
  if (!backend_) {
    return;
  }
  const uint64_t generation = ++generation_;
  if (incognito_space_) {
    NameIncognitoNewTabs(&snapshot);
  }
  NameHistoryTabs(&snapshot);
  if (!off_the_record_) {
    NameDownloadsTabs(&snapshot);
  }
  if (snapshot.nav_of_surface && window == window_) {
    // The address row keeps what it showed of the origin:
    // the framework's navigation state was the Reader page's.
    snapshot.nav = state_.nav;
    // The origin's colour is not the surface page's (ActivePageColor).
    snapshot.nav.page_color.clear();
  } else {
    // The cue is read for a web page only (the menu says nothing of
    // Chromium's own pages), when the window changes, not by the
    // framework's snapshot.
    snapshot.nav.not_secure.clear();
    if (snapshot.nav.url.starts_with("http:") ||
        snapshot.nav.url.starts_with("https:")) {
      snapshot.nav.not_secure = backend_->NotSecure(window);
      if (generation_ != generation) {
        return;
      }
    }
  }
  const bool new_window = window != window_;
  if (new_window) {
    RetireFavicons();
  }
  const bool read_all =
      new_window || reason == phi_framework::WindowChangeReason::kBulk ||
      reason == phi_framework::WindowChangeReason::kFaviconReady;

  // What was read for each tab, kept aside until every read is done: a read
  // may call back, and then the newer snapshot is the one to keep.
  struct Read {
    bool done = false;
    bool present = false;
    uint64_t hash = 0;
  };
  std::vector<Read> reads(snapshot.items.size());
  for (size_t i = 0; i < snapshot.items.size(); ++i) {
    const TabItem& item = snapshot.items[i];
    const auto known = favicons_.find(item.id);
    if (!read_all && known != favicons_.end() &&
        known->second.url == item.url && known->second.present) {
      continue;
    }
    FaviconBitmap bitmap;
    const bool got = backend_->FaviconBgra(window, item.id, &bitmap);
    if (generation_ != generation) {
      return;
    }
    reads[i].done = true;
    if (got && bitmap.Valid()) {
      reads[i].present = true;
      reads[i].hash = HashBitmap(bitmap);
    }
  }

  std::map<int32_t, Favicon> next;
  for (size_t i = 0; i < snapshot.items.size(); ++i) {
    TabItem& item = snapshot.items[i];
    const auto known = favicons_.find(item.id);
    Favicon record = known == favicons_.end() ? Favicon() : known->second;
    if (known == favicons_.end()) {
      // A tab seen before in another life of the model (its Space was left)
      // goes on counting: the page still holds the images of the old numbers.
      const auto old = retired_.find(item.id);
      if (old != retired_.end()) {
        record.counter = old->second;
      }
    }
    if (reads[i].done) {
      record.url = item.url;
      if (reads[i].present &&
          (!record.present || record.hash != reads[i].hash)) {
        ++record.counter;
      }
      record.present = reads[i].present;
      record.hash = reads[i].hash;
    }
    item.favicon = record.present ? record.counter : 0;
    next[item.id] = record;
  }
  // A tab that left the list keeps its numbers for when it comes back.
  for (const auto& [id, record] : favicons_) {
    if (next.find(id) == next.end()) {
      uint32_t& kept = retired_[id];
      kept = std::max(kept, record.counter);
    }
  }
  window_ = window;
  favicons_ = std::move(next);
  state_ = std::move(snapshot);
}

}  // namespace phi_client
