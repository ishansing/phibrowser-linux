// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/reader_offer.h"

#include <cctype>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "client/reader_json.h"

namespace phi_client {

namespace {

// Mac String.isLocalUrlString (Tab.swift:1199-1205), plus Chromium's new tab
// page address, which a Linux new tab commits (linux_shell_controller.cc
// treats it as the new tab page too).
constexpr std::string_view kLocalPrefixes[] = {
    "chrome://newtab",    "phi://newtab",    "chrome://conversation",
    "phi://skills",       "chrome://skills", "chrome://new-tab-page",
    "phi://new-tab-page",
};

// The path of `url` (after the scheme and the host, before the query and
// the fragment).
std::string_view PathOf(std::string_view url) {
  const size_t scheme = url.find("://");
  if (scheme != std::string_view::npos) {
    url.remove_prefix(scheme + 3);
    const size_t path = url.find_first_of("/?#");
    url.remove_prefix(path == std::string_view::npos ? url.size() : path);
  }
  return url.substr(0, url.find_first_of("?#"));
}

}  // namespace

bool ReaderAddressGate(const std::string& url) {
  if (url.empty()) {
    return false;
  }
  for (std::string_view prefix : kLocalPrefixes) {
    if (url.starts_with(prefix)) {
      return false;
    }
  }
  // URL.pathExtension: the last path component's text after its last dot.
  std::string_view path = PathOf(url);
  const size_t slash = path.rfind('/');
  if (slash != std::string_view::npos) {
    path.remove_prefix(slash + 1);
  }
  const size_t dot = path.rfind('.');
  if (dot == std::string_view::npos) {
    return true;
  }
  std::string extension(path.substr(dot + 1));
  for (char& c : extension) {
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  }
  return extension != "pdf";
}

ReaderOffer::ReaderOffer(ReaderOfferPort& port) : port_(port) {}

ReaderOffer::~ReaderOffer() {
  *alive_ = false;
}

void ReaderOffer::OnWindowTabs(int64_t window,
                               const std::vector<OfferTab>& tabs) {
  std::set<int32_t> listed;
  for (const OfferTab& tab : tabs) {
    listed.insert(tab.id);
    auto [it, added] = tabs_.try_emplace(tab.id);
    Record& record = it->second;
    // A record no Browser held (a tab that left one, or one Chromium judged
    // before any snapshot listed it) is this Browser's now, with what it
    // kept.
    record.window = window;
    // Mac's two publishers (Tab.swift:298-300): the address changing, and
    // loading falling (both deduplicated). A new record is Mac's first
    // value of each.
    const bool moved = record.url != tab.url;
    const bool load_finished = record.loading && !tab.loading;
    record.url = tab.url;
    record.loading = tab.loading;
    if (added || moved || load_finished) {
      Wait(tab.id, record);
    }
  }
  // A record no Browser held since an earlier snapshot goes now (its tab
  // closed); a tab this Browser no longer lists is held by none until the
  // next snapshot of any Browser: a tab moved to another Browser keeps its
  // record when the one it left reports first (Mac keeps the state on the
  // Tab, which moves). So at most the tabs that left since the last
  // snapshot are kept for nobody.
  for (auto it = tabs_.begin(); it != tabs_.end();) {
    const bool unlisted = listed.count(it->first) == 0;
    if (unlisted && it->second.window == 0) {
      it = tabs_.erase(it);
      continue;
    }
    if (unlisted && it->second.window == window) {
      it->second.window = 0;
    }
    ++it;
  }
}

void ReaderOffer::OnBrowserClosing(int64_t window) {
  std::erase_if(tabs_, [window](const auto& item) {
    return item.second.window == window;
  });
}

void ReaderOffer::OnDistillable(int32_t tab, bool distillable) {
  // A verdict for a tab no snapshot listed yet is kept for it (Mac reads
  // the wrapper's last value whenever it judges), held by no Browser.
  Record& record = tabs_[tab];
  const bool rose = distillable && !record.distillable;
  record.distillable = distillable;
  // Tab.swift:460-473: only a rising "yes", and only while not readable; a
  // tab no Browser holds is judged when one lists it.
  if (rose && !record.readable && record.window != 0) {
    Judge(tab, record);
  }
}

void ReaderOffer::OnOfferable(const std::string& payload_json) {
  // ReaderExtensionBridge.swift:91-111: only offerable true, for a tab the
  // browser holds.
  const std::optional<ReaderOfferableReport> report =
      ReadReaderOfferable(payload_json);
  if (!report || !report->offerable || report->tab_id <= 0 ||
      report->tab_id > INT32_MAX) {
    return;
  }
  const auto tab = static_cast<int32_t>(report->tab_id);
  auto it = tabs_.find(tab);
  if (it == tabs_.end() || it->second.window == 0) {
    return;
  }
  // Tab.swift:160-166: the address is remembered, and the tab is readable at
  // once (not judged).
  it->second.offered_url = report->url;
  Set(tab, it->second, true);
}

bool ReaderOffer::Readable(int32_t tab) const {
  auto it = tabs_.find(tab);
  return it != tabs_.end() && it->second.readable;
}

void ReaderOffer::Wait(int32_t tab, Record& record) {
  // The host's task cannot be taken back: a wait that finds a later number
  // was overtaken, one that finds no record had its tab closed, and none
  // runs after the module is gone.
  const uint64_t generation = ++record.generation;
  std::weak_ptr<bool> alive = alive_;
  port_.PostDelayed(kReaderOfferDebounceMs, [this, alive, tab, generation] {
    if (alive.expired()) {
      return;
    }
    auto it = tabs_.find(tab);
    if (it != tabs_.end() && it->second.window != 0 &&
        it->second.generation == generation) {
      Judge(tab, it->second);
    }
  });
}

void ReaderOffer::Judge(int32_t tab, Record& record) {
  // Tab.swift:338-344.
  Set(tab, record,
      ReaderAddressGate(record.url) &&
          (record.distillable ||
           (!record.offered_url.empty() && record.offered_url == record.url)));
}

void ReaderOffer::Set(int32_t tab, Record& record, bool readable) {
  if (record.readable == readable) {
    return;
  }
  record.readable = readable;
  port_.Changed(record.window, tab);
}

}  // namespace phi_client
